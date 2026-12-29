// The SP-16 pattern editor and six-encoder banks. Only the masthead and eye are shared with the MPC page.
#include "screen_sp16.h"
#include "engine.h"
#include "ui/masthead.h"
#include "ui/orbit.h"
#include "ui/sp16_canvas.h"
#include "ui/sp16_layout.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sys/time.h>

namespace psychic
{
namespace
{
using namespace ParamId;
using sp16::Canvas;
using sp16::Clip;
using sp16::Ink;
namespace L = sp16::layout;
constexpr auto control = sp16::Control, large = sp16::Value;
constexpr int capControl = 11; // capital heights of the baked sizes

using sp16::mix;
constexpr Ink ground = 0xff0c0b1b, panel = 0xff1c1c32, well = 0xff111325, rule = 0xff393b59;
constexpr Ink light = 0xfff7f7ff, muted = 0xffbbbfd8, dim = 0xff858cae, lavender = 0xffb5a4ff;
constexpr Ink mint = 0xff51f2d2, apricot = 0xffffa06b, pink = 0xffff87c7, gold = 0xffffe28a;
constexpr Ink laneInk[] = { mint, apricot };

// The same six assignments drive the strips, host labels and encoders. A lane's clock,
// range and length are also available beside the steps they control. Buttons stay on PATTERN.
struct PageSpec
{
    const char* name;
    const char* section;
    uint32_t ids[6];
};
constexpr PageSpec pages[ScreenSp16::pageCount] = {
    { "OSC", "Voice", { vcoFreq, vcoEg1Amt, vcoSeq1Amt, modFreq, modEg1Amt, modSeq2Amt } },
    { "MIX", "Voice", { fmAmt, vcoLevel, modLevel, ringLevel, noiseLevel, noiseTone } },
    { "VCW", "Voice", { fold, bias, vcwEg1Amt, vcwSeq1Amt, modFold, order } },
    { "VCF", "Voice", { cutoff, resonance, filterMode, vcfEg1Amt, vcfSeq2Amt, modCutoff } },
    { "EG/OUT", "Voice", { eg1Decay, eg2Decay, egTrigMix, drone, blend, volume } },
    { "CLOCK", "Sequencer", { clockDiv, clock2, swing, run, chain, quantize } },
    { "SEQ A", "Sequencer", { corrupt1, cvRange1, length1, writeHead1, bits1, clockDiv } },
    { "SEQ B", "Sequencer", { corrupt2, cvRange2, length2, writeHead2, bits2, clock2 } },
    { "A 1-4", "Steps", { cv1First, cv1First + 1, cv1First + 2, cv1First + 3, cvRange1, length1 } },
    { "A 5-8", "Steps", { cv1First + 4, cv1First + 5, cv1First + 6, cv1First + 7, cvRange1, length1 } },
    { "B 1-4", "Steps", { cv2First, cv2First + 1, cv2First + 2, cv2First + 3, cvRange2, length2 } },
    { "B 5-8", "Steps", { cv2First + 4, cv2First + 5, cv2First + 6, cv2First + 7, cvRange2, length2 } },
};
constexpr int patternPage = 8; // the pattern's encoders: the four cells around the selected one

enum Tab { pattern, voice, sequencer };
constexpr const char* tabNames[L::tabCount] = { "PATTERN", "VOICE", "SEQ" };
constexpr int firstPage[L::tabCount] = { patternPage, 0, 5 }, bankCount[L::tabCount] = { 1, 5, 7 };

struct Button
{
    uint32_t id;
    const char* label;
    Ink accent;
};
constexpr Button buttons[L::buttonCount] = {
    { trigger, "TRIG", lavender }, { advance, "ADV", lavender },    { reset, "RESET", lavender },
    { bitFlip1, "FLIP A", mint }, { bitShift1, "SHIFT A", mint }, { bitFlip2, "FLIP B", apricot },
    { bitShift2, "SHIFT B", apricot }, { save, "SAVE", pink },        { recall, "RECALL", pink },
};

// The regions a render repaints on their own. They tile the canvas, so a forced render paints every pixel.
enum PatternRegion { lanes = 2, readout, firstColumn, buttonRow = firstColumn + 8 };
enum BankRegion { chips = 2, firstSlot };
constexpr Clip headerArea { 0, 0, L::width, L::headerH };
constexpr int mastW = masthead::width * 4 / 5, mastH = masthead::height * 4 / 5;
constexpr Clip eyeArea { L::mastX + orbit::x * 4 / 5, L::mastY, L::mastX + mastW, L::mastY + mastH };
constexpr int bodyEnd = L::buttonY - 4;
constexpr Clip laneArea { 0, L::headerH, L::column (0), bodyEnd };
constexpr Clip readArea { L::column (8), L::headerH, L::width, bodyEnd };
constexpr Clip buttonArea { 0, bodyEnd, L::width, L::height };
constexpr Clip columnArea (int k) { return { L::column (k), L::headerH, L::column (k + 1), bodyEnd }; }
constexpr Clip chipArea { 0, L::headerH, L::width, L::slotY0 - 6 };
constexpr Clip slotArea (int s) { return { L::divider (s), chipArea.y1, L::divider (s + 1), L::height }; }
int sourceLane (uint32_t id);

uint32_t cvId (int cell) { return (cell < 8 ? cv1First : cv2First) + uint32_t (cell % 8); }
uint32_t bitsId (int lane) { return lane ? bits2 : bits1; }
uint32_t lengthId (int lane) { return lane ? length2 : length1; }
const Param& parameter (uint32_t id) { return paramTable[paramIndex (id)]; }
bool bit (float mask, int k) { return (int (mask) & (1 << k)) != 0; }
int wrap (int value, int delta, int n) { return int (((int64_t (value) + delta) % n + n) % n); }

// Wall time: only for the timer to guess how long since the last render (glibc 2.13 keeps clock_gettime in librt).
uint32_t wallMs()
{
    timeval t {};
    gettimeofday (&t, nullptr);
    return uint32_t (uint64_t (t.tv_sec) * 1000u + uint64_t (t.tv_usec) / 1000u);
}

struct Hash
{
    uint64_t h = 1469598103934665603ull;
    template <class T>
    Hash& operator<< (const T& v)
    {
        const auto* b = reinterpret_cast<const unsigned char*> (&v);
        for (size_t i = 0; i < sizeof (T); ++i)
            h = (h ^ b[i]) * 1099511628211ull;
        return *this;
    }
};

// Compose the eye in the original indexed artwork before reducing it to
// four fifths. An eye-only update samples the same pixels as a full header.
void drawMasthead (const Canvas& c, int frame)
{
    uint8_t picture[sizeof masthead::pixels];
    std::memcpy (picture, masthead::pixels, sizeof picture);
    if (frame)
    {
        const auto* run = orbit::spans + orbit::offsets[frame];
        const auto* end = orbit::spans + orbit::offsets[frame + 1];
        while (run < end)
        {
            int pixel = run[0] | (int (run[1]) << 8);
            const int length = run[2];
            run += 3;
            for (int n = 0; n < length; ++n, ++pixel)
                picture[(orbit::y + pixel / orbit::width) * masthead::width + orbit::x + pixel % orbit::width] = *run++;
        }
    }
    for (int y = 0; y < mastH; ++y)
        for (int x = std::max (0, c.clip.x0 - L::mastX); x < mastW; ++x)
        {
            const auto* p = picture + y * 5 / 4 * masthead::width + x * 5 / 4;
            const unsigned fx = 32 + (x % 4) * 64, fy = 32 + (y % 4) * 64;
            auto sample = [&] (int row) {
                return mix (masthead::palette[p[row]], masthead::palette[p[row + 1]], fx);
            };
            c.dot (L::mastX + x, L::mastY + y, mix (sample (0), sample (masthead::width), fy));
        }
}

void diamond (const Canvas& c, int x, int y, Ink ink)
{
    for (int j = -4; j <= 4; ++j)
        c.box (x - 4 + std::abs (j), y + j, 9 - 2 * std::abs (j), 1, ink);
}
} // namespace

bool ScreenSp16::remotePage (uint32_t index, clap_remote_controls_page_t* page)
{
    if (page == nullptr || index >= pageCount)
        return false;
    *page = {};
    std::snprintf (page->section_name, sizeof (page->section_name), "%s", pages[index].section);
    page->page_id = pageId (index);
    std::snprintf (page->page_name, sizeof (page->page_name), "%s", pages[index].name);
    for (int i = 0; i < CLAP_REMOTE_CONTROLS_COUNT; ++i)
        page->param_ids[i] = i < 6 ? pages[index].ids[i] : CLAP_INVALID_ID;
    page->is_for_preset = false;
    return true;
}

uint32_t ScreenSp16::page() const { return uint32_t (tab == pattern ? patternPage + selection / 4 : firstPage[tab] + bank[tab]); }

void ScreenSp16::knobs (uint32_t ids[6], char* name, size_t size) const
{
    const auto& p = pages[page()];
    std::copy (p.ids, p.ids + 6, ids);
    if (name != nullptr && size > 0)
        std::snprintf (name, size, "PSYCHIC %s", p.name);
}

void ScreenSp16::setMemory (const std::array<float, seqStateCount>& savedValues, bool full)
{
    memory = savedValues;
    haveMemory = full;
}

float ScreenSp16::current (uint32_t id) const { return feed.value (values, paramIndex (id)); }

bool ScreenSp16::cellChanged (int cell) const
{
    const uint32_t bits = bitsId (cell / 8), cv = cvId (cell);
    return haveMemory && (bit (float (int (live[bits]) ^ int (saved (bits))), cell % 8) || live[cv] != saved (cv));
}

// EDIT shows the repeating gate pattern, including holds across a loop boundary.
// The raw value on an off step remains editable. No line implies no gate in the ring.
int ScreenSp16::loopSource (int cell) const
{
    int lane = cell / 8, k = cell % 8;
    if (k >= int (plotted (lengthId (lane)))) return -1;
    do
    {
        if (bit (plotted (bitsId (lane)), k)) return lane * 8 + k;
        if (--k < 0)
        {
            if (plotted (chain) >= .5f) lane = 1 - lane;
            k = int (plotted (lengthId (lane))) - 1;
        }
    }
    while (lane * 8 + k != cell);
    return -1;
}

// Input -------------------------------------------------------------------------------------------------------------

void ScreenSp16::open (int w, int h)
{
    canvasW = w;
    canvasH = h;
    painted = flow = drawMode = cancelled = false;
    drag = Drag::none;
    gesture = false;
    slot = bitIndex = -1;
    axis = 0;
}

void ScreenSp16::finish (Sp16Edits& out)
{
    if (gesture)
        out.add (Sp16Edit::end, dragId);
    gesture = false;
    cancelled = false;
    drag = Drag::none;
    slot = bitIndex = -1;
    axis = 0;
}

void ScreenSp16::close (Sp16Edits& out)
{
    finish (out);
    pressPending = false;
    pressed = -1;
}

void ScreenSp16::cancelDrag()
{
    // Consume the rest of an old touch without applying its position to the new sound.
    gesture = false;
    cancelled = drag != Drag::none;
    drawMode = false;
}

// A drag's value: the host hears a gesture begin before the first value that differs, and its end when the finger lifts.
// Inside the gesture a value goes only when the finger asks for a new one, so a state loaded under a still finger stays.
void ScreenSp16::sendValue (uint32_t id, float value, Sp16Edits& out)
{
    value = clampParam (parameter (id), value);
    if (value == (gesture ? lastSent : current (id)))
        return;
    if (! gesture)
        out.add (Sp16Edit::begin, id);
    gesture = true;
    lastSent = value;
    out.add (Sp16Edit::change, id, value);
}

// A tap's edit, a gesture of its own.
void ScreenSp16::standalone (uint32_t id, float value, Sp16Edits& out)
{
    if (gesture)
        out.add (Sp16Edit::end, dragId);
    gesture = false;
    value = clampParam (parameter (id), value);
    if (value == current (id))
        return;
    out.add (Sp16Edit::begin, id);
    out.add (Sp16Edit::change, id, value);
    out.add (Sp16Edit::end, id);
}

// Draw absolute CVs in the lane where the stroke started. A slow host can deliver a whole
// sweep in one MOVE (or just UP). Fill skipped steps and close each gesture before the next.
void ScreenSp16::drawTo (int x, int y, Sp16Edits& out)
{
    const int lane = selection / 8;
    const int target = lane * 8 + (std::clamp (x, L::column (0), L::column (8) - 1) - L::columnX0) / L::columnPitch;
    const int centre = L::lane (lane) + L::zeroY;
    const float value = float (centre - std::clamp (y, centre - L::excursion, centre + L::excursion)) / L::excursion;
    const int steps = std::abs (target - selection);
    const float start = originValue;
    for (int i = 1; i <= steps; ++i)
    {
        if (gesture)
            out.add (Sp16Edit::end, dragId);
        gesture = false;
        selection += target > selection ? 1 : -1;
        dragId = cvId (selection);
        if (i < steps)
            sendValue (dragId, start + (value - start) * float (i) / float (steps), out);
    }
    sendValue (dragId, value, out);
    originValue = value;
}

void ScreenSp16::move (int x, int y, Sp16Edits& out)
{
    if (drag == Drag::none)
        return;
    if (cancelled)
        return; // cancelled by a load: the finger holds until it lifts, sending nothing over the load
    if (drag == Drag::compare)
        return;
    if (drag == Drag::draw)
        return drawTo (x, y, out);
    const int dx = x - originX, dy = originY - y;
    if (! axis && std::max (std::abs (dx), std::abs (dy)) > 4)
        axis = std::abs (dy) > std::abs (dx) ? 2 : 1;
    if (! axis || drag == Drag::bit)
        return;
    if (drag == Drag::cell)
    {
        // A cell's voltage: up and down only, the whole range over 160 pixels.
        if (axis == 2 && ! onGate)
            sendValue (dragId, originValue + float (dy) * (2.0f / 160.0f), out);
        return;
    }
    const Param& p = parameter (dragId);
    const int distance = axis == 2 ? dy : dx;
    if (p.kind == Kind::continuous)
    {
        // The cap follows the finger. Drag above the track or sideways for finer adjustment.
        const bool onFader = axis == 2 && originY >= L::faderY - 8;
        const float travel = onFader ? float (L::faderTravel) : 200.0f;
        sendValue (dragId, originValue + float (distance) * (p.max - p.min) / travel, out);
    }
    else
        sendValue (dragId, originValue + std::round (float (distance) / 16.0f), out);
}

bool ScreenSp16::touchPattern (int x, int y, Sp16Edits& out)
{
    if (y >= L::buttonY && y < L::buttonY + L::buttonH)
    {
        const int i = (x - L::buttonX0) / L::buttonPitch;
        if (x < L::buttonX0 || i >= L::buttonCount || (x - L::buttonX0) % L::buttonPitch >= L::buttonW)
            return false;
        out.add (Sp16Edit::press, buttons[i].id);
        pressed = i;
        pressPending = true;
        return true;
    }
    if (x >= L::readX && x < L::readX + L::readW)
    {
        if (y >= L::modeY && y < L::modeY + L::modeH)
        {
            drawMode = x >= L::readX + L::readW / 2;
            return true;
        }
        if (y >= L::compareY && y < L::modeY && haveMemory)
        {
            drag = Drag::compare;
            return true;
        }
        return false;
    }
    if (y < L::laneY0 || y >= L::lane (2) || x < 8 || x >= L::column (8))
        return false;
    const int lane = (y - L::laneY0) / L::lanePitch, localY = y - L::lane (lane);
    if (localY >= L::laneH)
        return false;
    if (x < L::columnX0)
    {
        tab = sequencer;
        bank[tab] = 1 + lane;
        drawMode = false;
        return true;
    }
    selection = lane * 8 + (x - L::columnX0) / L::columnPitch;
    onGate = localY >= L::gateY;
    drag = drawMode && ! onGate ? Drag::draw : Drag::cell;
    dragId = cvId (selection);
    originValue = current (dragId);
    originX = x;
    originY = y;
    if (drag == Drag::draw)
        drawTo (x, y, out);
    return true;
}

bool ScreenSp16::touchBank (int x, int y, Sp16Edits& out)
{
    if (y >= L::chipY && y < L::chipY + L::chipH)
    {
        const int pitch = L::chipPitch (bankCount[tab]), i = (x - L::chipX0) / pitch;
        if (x < L::chipX0 || i >= bankCount[tab])
            return false;
        bank[tab] = i;
        out.selectedPage = true;
        return true;
    }
    for (int s = 0; s < 6; ++s)
    {
        const int sx = L::slotX (s), sy = L::slotY0;
        if (x < sx || x >= sx + L::slotW || y < sy || y >= sy + L::slotH)
            continue;
        const uint32_t id = pages[page()].ids[s];
        drag = parameter (id).unit == Unit::bits ? Drag::bit : Drag::slot;
        slot = s;
        dragId = id;
        originValue = current (id);
        originX = x;
        originY = y;
        axis = 0;
        if (drag == Drag::bit)
            for (int k = 0; k < 8; ++k)
                if (x >= L::bitX (s, k) && x < L::bitX (s, k) + L::bitW && y >= L::bitY (k) && y < L::bitY (k) + L::bitH)
                    bitIndex = k;
        return true;
    }
    return false;
}

bool ScreenSp16::touchFlow (int x, int y)
{
    if (x < 8 || x >= L::width - 8 || y < L::flowY || y >= L::flowBottom)
        return false;
    const int lane = (y - L::flowY) / L::flowPitch;
    if (y >= L::flowAudio)
    {
        tab = voice;
        const bool filterEnd = y >= (L::flowAudio + L::flowBottom) / 2;
        bank[voice] = x < L::flowFxX ? 1 : x < L::flowBlendX ? (filterEnd ? 3 : 2) : 4;
    }
    else if (x >= L::flowEgX)
        tab = voice, bank[voice] = 4;
    else if (lane > 1 || (y - L::flowY) % L::flowPitch >= L::flowH)
        return false;
    else if (x < L::flowPitchX)
        tab = sequencer, bank[sequencer] = 1 + lane;
    else
        tab = voice, bank[voice] = x < L::flowShapeX ? 0 : 2 + lane;
    flow = drawMode = false;
    return true;
}

bool ScreenSp16::touch (int phase, int x, int y, Sp16Edits& out)
{
    if (phase == SIXTEEN_TOUCH_DOWN)
    {
        finish (out); // a stroke whose release never came
        if (y < L::headerH)
        {
            if (x >= L::runX && x < L::runX + L::runW && y >= L::runY && y < L::runY + L::runH)
            {
                standalone (run, current (run) < 0.5f ? 1.0f : 0.0f, out);
                return true;
            }
            if (x >= L::flowX && x < L::clockX)
            {
                flow = ! flow;
                drawMode = false;
                return true;
            }
            if (x >= L::clockX && x < L::runX)
            {
                flow = false;
                tab = sequencer;
                bank[tab] = 0;
                out.selectedPage = true;
                drawMode = false;
                return true;
            }
            for (int t = 0; t < L::tabCount; ++t)
                if (x >= L::tabX + t * L::tabPitch && x < L::tabX + t * L::tabPitch + L::tabW)
                {
                    flow = false;
                    tab = t;
                    out.selectedPage = true;
                    drawMode = false;
                    return true;
                }
            return false;
        }
        if (flow)
        {
            out.selectedPage = touchFlow (x, y);
            return out.selectedPage;
        }
        return tab == pattern ? touchPattern (x, y, out) : touchBank (x, y, out);
    }
    if (drag == Drag::none || (phase != SIXTEEN_TOUCH_MOVE && phase != SIXTEEN_TOUCH_UP))
        return false;
    move (x, y, out);
    if (phase == SIXTEEN_TOUCH_UP)
    {
        if (! axis && ! cancelled) // a tap
        {
            if (drag == Drag::cell && onGate)
                standalone (bitsId (selection / 8), float (int (current (bitsId (selection / 8))) ^ (1 << (selection % 8))), out);
            else if (drag == Drag::bit && bitIndex >= 0)
                standalone (dragId, float (int (current (dragId)) ^ (1 << bitIndex)), out);
            else if (drag == Drag::slot && parameter (dragId).kind != Kind::continuous)
            {
                const Param& p = parameter (dragId);
                const float next = current (dragId) + 1.0f;
                standalone (dragId, next > p.max ? p.min : next, out);
            }
        }
        finish (out);
    }
    return true;
}

bool ScreenSp16::turn (int delta, Sp16Edits& out)
{
    finish (out);
    if (delta == 0)
        return false;
    if (flow)
    {
        flow = false;
        return true;
    }
    if (tab == pattern)
    {
        selection = wrap (selection, delta, 16);
        return true;
    }
    const int next = wrap (bank[tab], delta, bankCount[tab]);
    if (next == bank[tab])
        return false;
    bank[tab] = next;
    return true;
}

bool ScreenSp16::push (Sp16Edits& out)
{
    finish (out);
    if (flow)
    {
        flow = false;
        return true;
    }
    if (tab == pattern)
    {
        const uint32_t id = bitsId (selection / 8);
        standalone (id, float (int (current (id)) ^ (1 << (selection % 8))), out);
    }
    else
        tab = (tab + 1) % L::tabCount;
    return true;
}

// Animation ---------------------------------------------------------------------------------------------------------

// The eye turns once every four quarter notes at the song's tempo, carried between audio blocks by the UI clock.
int ScreenSp16::orbitAt (uint32_t now, uint64_t clock, bool fresh) const
{
    const double phase = double (clock % ScreenFeed::ticksPerTurn) / ScreenFeed::ticksPerTurn;
    const double bpm = double (clock / ScreenFeed::ticksPerTurn) / 1000.0;
    const double turns = phase + (fresh ? 0.0 : double (int32_t (now - orbitAnchor)) * bpm / 240000.0);
    return int ((turns - std::floor (turns)) * orbit::frames) % orbit::frames;
}

int ScreenSp16::flashAt (int s, uint32_t now, uint32_t serial) const
{
    const uint32_t age = serial != hits[s] ? 0u : now - hitAt[s];
    return serial && age < 160 ? 4 - int (age / 40) : 0;
}

int ScreenSp16::buttonAt (uint32_t now) const { return pressPending || (pressed >= 0 && now - pressedAt < 180) ? 1 : 0; }

int ScreenSp16::meter (int s) const
{
    return std::clamp (int (feed.envelope[s].load (std::memory_order_relaxed) * 100 + 0.5f), 0, 100);
}

bool ScreenSp16::animationDue() const
{
    if (! painted)
        return false;
    const uint32_t now = shownNow + (wallMs() - shownSteady);
    int frame = 0;
    if (playing.load (std::memory_order_relaxed))
    {
        const uint64_t clock = feed.orbitClock.load (std::memory_order_relaxed);
        frame = orbitAt (now, clock, ! spinning || clock != lastOrbitClock);
    }
    if (frame != ringFrame)
        return true;
    if (flow)
        return meter (0) != meters[0] || meter (1) != meters[1];
    if (tab == pattern)
    {
        for (int s = 0; s < 2; ++s)
            if (flashAt (s, now, feed.hits[s].load (std::memory_order_acquire)) != flash[s])
                return true;
        if (buttonAt (now) != buttonLevel)
            return true;
    }
    return false;
}

// Painting ----------------------------------------------------------------------------------------------------------

uint32_t ScreenSp16::render (uint32_t* pixels, int w, int h, int stride, uint32_t now, bool force, sixteen_screen_rect_t* rects,
                             uint32_t maxRects)
{
    if (pixels == nullptr || w <= 0 || h <= 0 || stride < w)
        return 0;
    if (rects == nullptr || maxRects == 0)
    {
        if (force)
            painted = false; // what this one should have painted waits for the next
        return 0;
    }

    // What the page shows now.
    for (uint32_t i = 0; i < paramCount; ++i)
        live[paramTable[i].id] = feed.value (values, int (i));
    heads = feed.heads.load (std::memory_order_acquire);
    for (int s = 0; s < 2; ++s)
    {
        heldCv[s] = feed.held[s].load (std::memory_order_relaxed);
        shift[s] = feed.shift[s].load (std::memory_order_relaxed);
        meters[s] = meter (s);
        const uint32_t serial = feed.hits[s].load (std::memory_order_acquire);
        flash[s] = flashAt (s, now, serial);
        if (serial != hits[s])
            hits[s] = serial, hitAt[s] = now;
    }
    if (pressPending)
        pressPending = false, pressedAt = now;
    buttonLevel = buttonAt (now);
    if (! buttonLevel)
        pressed = -1;
    if (playing.load (std::memory_order_relaxed))
    {
        const uint64_t clock = feed.orbitClock.load (std::memory_order_relaxed);
        const bool fresh = ! spinning || clock != lastOrbitClock || int32_t (now - orbitAnchor) < 0;
        if (fresh)
            lastOrbitClock = clock, orbitAnchor = now;
        spinning = true;
        ringFrame = orbitAt (now, clock, fresh);
    }
    else
        spinning = false, ringFrame = 0;
    shownNow = now;
    shownSteady = wallMs();

    const int view = flow ? L::tabCount : tab;
    const bool full = force || ! painted || w != canvasW || h != canvasH;
    for (int r = 0; r < regionMax; ++r)
        if (full || (view != shownTab && r > eye))
            shown[r].valid = false;
    canvasW = w;
    canvasH = h;
    shownTab = view;
    painted = true;

    sixteen_screen_rect_t list[regionMax];
    uint32_t count = 0;
    // Each region repaints whole, clipped to itself, when what it shows changed.
    auto paint = [&] (int region, Clip area, uint64_t signature, auto&& draw) {
        if (shown[region].valid && shown[region].signature == signature)
            return false;
        shown[region] = { signature, true };
        const Clip clip { std::max (area.x0, 0), std::max (area.y0, 0), std::min (area.x1, w), std::min (area.y1, h) };
        if (clip.x1 <= clip.x0 || clip.y1 <= clip.y0)
            return true;
        draw (Canvas { pixels, stride, clip });
        list[count++] = { int16_t (clip.x0), int16_t (clip.y0), uint16_t (clip.x1 - clip.x0), uint16_t (clip.y1 - clip.y0) };
        return true;
    };

    const uint64_t eyeSignature = (Hash() << ringFrame).h;
    Hash top;
    top << view << live[clockDiv] << live[chain] << live[run] << live[quantize];
    if (paint (header, headerArea, top.h, [&] (const Canvas& c) { paintHeader (c); }))
        shown[eye] = { eyeSignature, true };
    paint (eye, eyeArea, eyeSignature, [&] (const Canvas& c) {
        drawMasthead (c, ringFrame);
    });

    if (flow)
    {
        for (int s = 0; s < 2; ++s)
        {
            Hash row;
            row << head (s, false) << heldCv[s] << shift[s] << live[quantize] << live[s ? cvRange2 : cvRange1]
                << live[s ? modSeq2Amt : vcoSeq1Amt] << live[s ? vcfSeq2Amt : vcwSeq1Amt]
                << live[bits1] << live[bits2] << live[length1] << live[length2];
            const Clip area { 0, s ? L::flowY + L::flowPitch : L::headerH, L::flowEgX,
                              s ? L::flowAudio : L::flowY + L::flowPitch };
            paint (2 + s, area, row.h, [&] (const Canvas& c) { paintFlowLane (c, s); });
        }
        paint (4, { L::flowEgX, L::headerH, width, L::flowAudio },
               (Hash() << meters << live[egTrigMix] << live[drone]).h, [&] (const Canvas& c) { paintFlowEg (c); });
        Hash path;
        path << live[order] << live[blend] << live[volume] << live[fmAmt] << live[vcoLevel] << live[modLevel]
             << live[ringLevel] << live[noiseLevel] << live[run] << live[chain] << live[drone];
        paint (5, { 0, L::flowAudio, width, height }, path.h, [&] (const Canvas& c) { paintFlowAudio (c); });
    }
    else if (tab == pattern)
    {
        const bool compare = comparing();
        paint (lanes, laneArea, (Hash() << compare << plotted (length1) << plotted (length2)).h,
               [&] (const Canvas& c) { paintLanes (c); });
        Hash cell;
        cell << selection << live[bitsId (selection / 8)] << live[cvId (selection)] << haveMemory << memory << compare << drawMode;
        cell << live[lengthId (selection / 8)] << live[selection < 8 ? cvRange1 : cvRange2] << live[quantize];
        if (! haveMemory) cell << heldCv;
        for (int i = 0; i < 16; ++i)
            cell << cellChanged (i);
        paint (readout, readArea, cell.h, [&] (const Canvas& c) { paintReadout (c); });

        for (int k = 0; k < 8; ++k)
        {
            Hash column;
            column << compare << drawMode;
            for (int lane = 0; lane < 2; ++lane)
            {
                const int at = lane * 8 + k;
                column << bit (plotted (bitsId (lane)), k) << (k < int (plotted (lengthId (lane)))) << cellChanged (at)
                       << (selection == at) << (selection == at && (drag == Drag::cell || drag == Drag::draw));
                column << plotted (cvId (at));
                if (drawMode && ! compare)
                {
                    if (k) column << plotted (cvId (at - 1));
                    if (k < 7) column << plotted (cvId (at + 1));
                }
                else
                {
                    // A gate edit can change the whole run of rests after it.
                    for (int j = k ? at - 1 : at; j <= at; ++j)
                    {
                        const int source = loopSource (j);
                        column << source;
                        if (source >= 0) column << plotted (cvId (source));
                    }
                }
                if (! compare)
                    for (int s = 0; s < 2; ++s)
                        column << (head (s, false) == at ? flash[s] + 1 : 0) << (head (s, true) == at);
            }
            paint (firstColumn + k, columnArea (k), column.h, [&] (const Canvas& c) { paintColumn (c, k); });
        }
        Hash row;
        row << haveMemory << pressed << buttonLevel;
        paint (buttonRow, buttonArea, row.h, [&] (const Canvas& c) { paintButtons (c); });
    }
    else
    {
        paint (chips, chipArea, (Hash() << tab << bank[tab]).h, [&] (const Canvas& c) { paintChips (c); });
        for (int s = 0; s < 6; ++s)
        {
            const uint32_t id = pages[page()].ids[s];
            Hash strip;
            strip << page() << id << live[id] << (drag != Drag::none && slot == s);
            const int lane = sourceLane (id);
            if (id >= cv1First && id <= cv2Last)
                strip << live[quantize] << live[lane ? cvRange2 : cvRange1];
            if (id == writeHead1 || id == writeHead2) strip << head (lane, true);
            if (id == clock2 && ! live[clock2]) strip << live[clockDiv];
            if (id == eg2Decay) strip << live[drone];
            if (id == noiseTone) strip << live[noiseLevel];
            if (lane >= 0)
            {
                strip << live[bitsId (lane)] << live[lengthId (lane)];
                // Gates shows the mask and length alone. CV edits only change the plots.
                if (id != bits1 && id != bits2)
                    for (int k = 0; k < 8; ++k)
                        strip << live[cvId (lane * 8 + k)];
            }
            paint (firstSlot + s, slotArea (s), strip.h, [&] (const Canvas& c) { paintSlot (c, s); });
        }
    }

    if (count == 0)
        return 0;
    if (full || count > maxRects)
    {
        int x0 = w, y0 = h, x1 = 0, y1 = 0;
        for (uint32_t i = 0; i < count; ++i)
        {
            x0 = std::min<int> (x0, list[i].x), y0 = std::min<int> (y0, list[i].y);
            x1 = std::max (x1, list[i].x + list[i].width), y1 = std::max (y1, list[i].y + list[i].height);
        }
        if (full)
            x0 = y0 = 0, x1 = w, y1 = h;
        rects[0] = { int16_t (x0), int16_t (y0), uint16_t (x1 - x0), uint16_t (y1 - y0) };
        return 1;
    }
    std::copy (list, list + count, rects);
    return count;
}

namespace
{
void clear (const Canvas& c)
{
    c.box (c.clip.x0, c.clip.y0, c.clip.x1 - c.clip.x0, c.clip.y1 - c.clip.y0, ground);
}

void key (const Canvas& c, int x, int y, int w, int h, Ink fill, Ink edge)
{
    c.rounded (x, y, w, h, 6, edge);
    c.rounded (x + 1, y + 1, w - 2, h - 2, 5, fill);
}

void dot (const Canvas& c, int x, int y, int r, Ink colour)
{
    c.rounded (x - r, y - r, 2 * r + 1, 2 * r + 1, r, colour);
}

// One column of a smooth plot through the actual step values. The horizontal tangents at the
// nodes keep the trace in range, including when two adjacent steps are at opposite extremes.
void trace (const Canvas& c, int x, int top, int bottom, int dx, int pitch, float left, float right, Ink colour)
{
    const float t = float (dx) / float (pitch);
    const float y = left + (right - left) * (t * t * (3.0f - 2.0f * t));
    const int row = int (y);
    const unsigned f = unsigned ((y - float (row)) * 256.0f);
    // A vertical phosphor falloff and a faint grid, clipped to this step's tile.
    const int depth = bottom - row;
    for (int j = 2; j < depth; ++j)
        c.blend (x, row + j, colour, unsigned ((x % 3 ? 65 : 38) * (depth - j) / depth));
    for (int j = 2; j <= 5 && row - j >= top; ++j)
        c.blend (x, row - j, colour, unsigned ((6 - j) * 10));
    c.blend (x, row - 1, colour, 256 - f);
    c.dot (x, row, colour);
    c.dot (x, row + 1, colour);
    c.blend (x, row + 2, colour, f);
}

// The same scale search as the voice. This is an interval before depth, keyboard and pad transposition.
float interval (float cv, float range, float scale)
{
    return quantizeSemitones (cv * range * seqOctaves * 12.0f, int (scale));
}

void arrow (const Canvas& c, int left, int x, int y, Ink ink)
{
    c.box (left, y - 1, x - left, 2, ink);
    for (int j = 0; j < 5; ++j)
        c.box (x - j, y - 1 - j, 1, 2 + j * 2, ink);
}

} // namespace

void ScreenSp16::paintHeader (const Canvas& c) const
{
    clear (c);
    drawMasthead (c, ringFrame);
    const int selected = flow ? L::tabCount : tab;
    c.rounded (L::tabX, L::tabY, L::clockX - L::tabX, L::tabH, 6, panel);
    for (int t = 0; t <= L::tabCount; ++t)
    {
        const int x = L::tabX + t * L::tabPitch;
        const bool map = t == L::tabCount, active = t == selected;
        if (active)
            c.rounded (x + 2, L::tabY + 2, L::tabW - 4, L::tabH - 4, 4, map ? gold : lavender);
        else if (t && t - 1 != selected)
            c.box (x, L::tabY + 9, 1, L::tabH - 18, rule);
        c.center (x, 17, L::tabW, map ? (flow ? "BACK" : "FLOW") : tabNames[t], active ? ground : light, control);
    }
    char text[48];
    std::snprintf (text, sizeof (text), "%s%s", live[chain] >= 0.5f ? "CHAIN  " : "", clockDivChoices[int (live[clockDiv])]);
    c.center (L::clockX, 8, L::runX - L::clockX, text, light, control);
    c.center (L::clockX, 26, L::runX - L::clockX, quantizeChoices[int (live[quantize])], muted);
    const bool running = live[run] >= .5f;
    const Ink ink = running ? mint : pink;
    key (c, L::runX, L::runY, L::runW, L::runH, mix (well, ink, 30), mix (well, ink, 90));
    const char* label = running ? "RUN" : "STOP";
    const int start = L::runX + (L::runW - 16 - Canvas::measure (label, control)) / 2;
    if (running)
        for (int i = 0; i < 10; ++i)
            c.box (start + i, 16 + i * 2 / 3, 1, 14 - 2 * (i * 2 / 3), ink);
    else
        c.box (start, 18, 10, 10, ink);
    c.text (start + 16, 17, label, ink, control);
}

// The playhead and the voltage it left behind are independent. Even a rewrite at the
// current position must not replace the held voltage until that step plays again.
void ScreenSp16::paintFlowLane (const Canvas& c, int s) const
{
    clear (c);
    const int y = L::flowY + L::flowPitch * s, at = head (s, false);
    const Ink ink = laneInk[s];
    key (c, 8, y, L::flowLaneW, L::flowH, mix (well, ink, 22), mix (panel, ink, 109));
    c.text (19, y + 10, s ? "B" : "A", ink, large);
    const int lane = at < 16 ? at / 8 : s;
    for (int j = 0; j < 8; ++j)
    {
        const int x = 44 + j * 18;
        const bool on = bit (live[bitsId (lane)], j), here = at == lane * 8 + j;
        const Ink fill = j >= int (live[lengthId (lane)]) ? panel : on ? laneInk[lane] : rule;
        c.rounded (x, y + 12, 14, 12, 2, fill);
        if (here) c.frame (x - 2, y + 10, 18, 16, light, 2);
    }
    char text[40];
    if (at < 16)
        std::snprintf (text, sizeof (text), "%c%02d", lane ? 'B' : 'A', at % 8 + 1);
    else
        std::snprintf (text, sizeof (text), "---");
    c.text (19, y + 37, text, muted, control);
    c.text (66, y + 38, "HELD", ink);
    std::snprintf (text, sizeof (text), "%+.2f V", heldCv[s] * 5);
    c.right (186, y + 37, text, light, control);
    arrow (c, 200, L::flowPitchX - 4, y + 30, ink);

    // Both destinations take the same ranged and quantized CV. Show only the
    // contribution of this lane, not the oscillator's base pitch or envelope.
    const float st = interval (heldCv[s], live[s ? cvRange2 : cvRange1], live[quantize]) + 12 * shift[s];
    auto route = [&] (int x, const char* name, float amount, float offset, const char* unit) {
        constexpr int w = L::flowRouteW;
        const bool on = amount > 0;
        key (c, x, y, w, L::flowH, panel, rule);
        c.text (x + 11, y + 10, name, on ? ink : muted, control);
        if (on)
        {
            std::snprintf (text, sizeof (text), "%+.1f %s", std::fabs (offset) < 0.05f ? 0.0f : offset, unit);
            c.text (x + 11, y + 29, text, light, large);
        }
        else
            c.text (x + 11, y + 31, "Depth off", dim, control);
        c.box (x + 11, y + 51, w - 22, 3, rule);
        c.box (x + 11, y + 51, int ((w - 22) * amount + .5f), 3, ink);
    };
    const float pitch = seqAmtScale (live[s ? modSeq2Amt : vcoSeq1Amt]), shape = live[s ? vcfSeq2Amt : vcwSeq1Amt];
    route (L::flowPitchX, s ? "MOD PITCH" : "SINE PITCH", pitch, st * pitch, "st");
    route (L::flowShapeX, s ? "CUTOFF" : "FOLD", shape, st * shape * (s ? 1 : 100 / (12 * seqOctaves)), s ? "st" : "%");
}

void ScreenSp16::paintFlowEg (const Canvas& c) const
{
    clear (c);
    constexpr int x = L::flowEgX, y = L::flowY, w = width - 8 - x;
    key (c, x, y, w, L::flowPitch + L::flowH, panel, rule);
    const int b = int (std::lround (live[egTrigMix] * 100));
    char text[24];
    std::snprintf (text, sizeof (text), "A %d%%", 100 - b);
    c.text (x + 12, y + 12, text, mint, control);
    c.center (x, y + 13, w, "GATE MIX", muted);
    std::snprintf (text, sizeof (text), "B %d%%", b);
    c.right (x + w - 12, y + 12, text, apricot, control);
    const int split = (w - 24) * (100 - b) / 100;
    c.box (x + 12, y + 31, split, 5, mint);
    c.box (x + 12 + split, y + 31, w - 24 - split, 5, apricot);
    for (int i = 0; i < 2; ++i)
    {
        const int row = y + 50 + 39 * i;
        const bool bypass = i && live[drone] >= .5f;
        const Ink ink = bypass ? gold : i ? pink : lavender;
        c.text (x + 12, row, bypass ? "DRONE" : i ? "EG2" : "EG1", ink, control);
        c.right (x + w - 12, row, bypass ? "Sustained" : i ? "Loudness" : "Pitch & tone", light, control);
        c.box (x + 12, row + 18, w - 24, 6, well);
        c.box (x + 12, row + 18, (w - 24) * meters[i] / 100, 6, ink);
    }
}

void ScreenSp16::paintFlowAudio (const Canvas& c) const
{
    clear (c);
    constexpr int y = L::flowAudio, h = L::flowBottom - y;
    const bool silent = live[vcoLevel] == 0 && live[modLevel] == 0 && live[ringLevel] == 0 && live[noiseLevel] == 0;
    char text[40];
    auto block = [&] (int x, int w, const char* title, const char* detail, Ink ink) {
        key (c, x, y, w, h, panel, rule);
        c.center (x, y + 16, w, title, ink, control);
        c.center (x, y + 41, w, detail, light, control);
    };
    std::snprintf (text, sizeof (text), "FM %.0f%%", live[fmAmt] * 100);
    block (8, L::flowLaneW, "MIXER", silent ? "All muted" : text, silent ? pink : lavender);
    // Each path ends at its own tap. In series the first tap remains available at Blend.
    const int mode = int (live[order]), b = int (std::lround (100 * live[blend]));
    constexpr int start = L::flowFxX, end = L::flowFxEnd, arm = L::flowBranchW / 2;
    constexpr int meterW = 88, meterX = end - 64 - meterW;
    c.box (start - 2 * arm, y + 33, arm, 2, lavender);
    c.box (start - arm, y + 16, 2, 36, lavender);
    c.box (end + arm - 2, y + 16, 2, 36, lavender);
    arrow (c, end + arm - 2, L::flowBlendX - 3, y + 34, lavender);
    for (int i = 0; i < 2; ++i)
    {
        const int row = y + i * 36, share = i ? b : 100 - b;
        const Ink ink = share ? lavender : dim;
        arrow (c, start - arm, start - 3, row + 16, lavender);
        key (c, start, row, end - start, 32, share ? panel : well, rule);
        const char* path = i ? (mode == 1 ? "Fold > Filter" : "Filter") : (mode == 2 ? "Filter > Fold" : "Fold");
        c.text (start + 11, row + 10, path, share ? light : dim, control);
        std::snprintf (text, sizeof (text), "%d%%", share);
        c.right (end - 11, row + 10, text, ink, control);
        c.box (meterX, row + 13, meterW, 6, rule);
        c.box (meterX, row + 13, share * meterW / 100, 6, ink);
        c.box (end, row + 15, arm, 2, ink);
    }
    block (L::flowBlendX, L::flowOutputW, "BLEND", mode ? "Series" : "Parallel", lavender);
    arrow (c, L::flowBlendX + L::flowOutputW, L::flowOutX - 4, y + 34, lavender);
    std::snprintf (text, sizeof (text), "%.0f%%", live[volume] * 100);
    block (L::flowOutX, L::flowOutputW, "VOLUME", live[volume] == 0 ? "Muted" : text, live[volume] ? pink : dim);
    const char* tip = silent ? "Raise a source in MIX to hear the voice." :
                      live[volume] == 0 ? "Raise Volume in EG/OUT to hear the voice." :
                      live[run] < .5f ? "RUN is off. Pads play notes and the heads stay still." :
                      live[chain] >= .5f ? "Both heads read one loop of A followed by B." :
                      "A lit step sets the voltage. A dark step holds it.";
    c.text (9, 264, tip, muted, control);
    c.right (770, 264, "Tap a block to edit", gold, control);
}

void ScreenSp16::paintLanes (const Canvas& c) const
{
    clear (c);
    for (int lane = 0; lane < 2; ++lane)
    {
        const int y = L::lane (lane);
        const Ink accent = comparing() ? pink : laneInk[lane];
        key (c, 8, y, 36, L::laneH, mix (well, accent, 22), mix (well, accent, 85));
        c.center (8, y + 12, 36, lane ? "B" : "A", accent, large);
        const char length[] = { char ('0' + int (plotted (lengthId (lane)))), 0 };
        c.center (8, y + 42, 36, "LEN", muted);
        c.center (8, y + 60, 36, length, light, control);
        for (int i = 0; i < 3; ++i)
            c.box (20 + 5 * i, y + 79, 2, 2, accent);
    }
}

void ScreenSp16::paintReadout (const Canvas& c) const
{
    clear (c);
    constexpr int x = L::readX, y = L::readY, w = L::readW, right = x + w - 10;
    const uint32_t cv = cvId (selection), bits = bitsId (selection / 8);
    const bool compare = comparing(), on = bit (plotted (bits), selection % 8);
    const Ink accent = compare ? pink : laneInk[selection / 8];
    key (c, x, y, w, 64, mix (well, accent, 22), mix (well, accent, 83));
    char text[32];
    std::snprintf (text, sizeof (text), "%c%02d", selection < 8 ? 'A' : 'B', selection % 8 + 1);
    c.text (x + 10, y + 10, text, accent, control);
    c.right (right - 16, y + 11, compare ? (on ? "SAVED ON" : "SAVED OFF") : (on ? "GATE ON" : "GATE OFF"), on ? light : muted);
    std::snprintf (text, sizeof (text), "%+.2f V", 5.0f * plotted (cv));
    c.text (x + 10, y + 26, text, light, large);
    const bool inLoop = selection % 8 < int (plotted (lengthId (selection / 8)));
    const float st = interval (plotted (cv), live[selection < 8 ? cvRange1 : cvRange2], plotted (quantize));
    std::snprintf (text, sizeof (text), "%+.1f semitones", st);
    c.text (x + 10, y + 48, ! inLoop ? "Outside loop" : on ? text : "Holds previous", accent);
    const int v = int (std::lround (plotted (cv) * 17));
    c.box (right - 4, y + 13, 2, 37, rule);
    c.box (right - 7, y + 30 - std::max (0, v), 8, 3 + std::abs (v), accent);

    constexpr int sy = L::compareY;
    key (c, x, sy, w, 72, compare ? mix (panel, pink, 52) : panel, compare ? pink : rule);
    if (haveMemory)
    {
        int changed = 0;
        for (int i = 0; i < 16; ++i)
            changed += cellChanged (i);
        c.text (x + 10, sy + 10, compare ? "LIVE" : "HOLD TO COMPARE", pink);
        std::snprintf (text, sizeof (text), "%+.2f V", (compare ? live[cv] : saved (cv)) * 5.0f);
        c.text (x + 10, sy + 29, text, light, control);
        c.right (right, sy + 30, bit (compare ? live[bits] : saved (bits), selection % 8) ? "ON" : "OFF", muted);
        std::snprintf (text, sizeof (text), "%d CHANGED", changed);
        c.box (x + 11, sy + 53, 7, 7, changed ? pink : dim);
        c.text (x + 25, sy + 52, text, muted);
    }
    else
    {
        c.center (x, sy + 9, w, "HELD VOLTAGE", muted);
        for (int s = 0; s < 2; ++s)
        {
            c.text (x + 12, sy + 28 + 21 * s, s ? "B" : "A", laneInk[s], control);
            std::snprintf (text, sizeof (text), "%+.2f V", 5 * heldCv[s]);
            c.right (right, sy + 28 + 21 * s, text, light, control);
        }
    }
    key (c, x, L::modeY, w, L::modeH, panel, rule);
    c.rounded (x + 3 + (drawMode ? w / 2 : 0), L::modeY + 3, w / 2 - 6, L::modeH - 6, 4, drawMode ? gold : lavender);
    c.center (x, L::modeY + 13, w / 2, "EDIT", drawMode ? light : ground, control);
    c.center (x + w / 2, L::modeY + 13, w / 2, "DRAW", drawMode ? ground : light, control);
}

void ScreenSp16::paintColumn (const Canvas& c, int k) const
{
    clear (c);
    const int x = L::column (k);
    constexpr int w = L::columnPitch, half = w / 2;
    for (int lane = 0; lane < 2; ++lane)
    {
        const int at = lane * 8 + k, y = L::lane (lane), gate = y + L::gateY;
        const bool selected = selection == at, held = selected && (drag == Drag::cell || drag == Drag::draw);
        const bool enabled = k < int (plotted (lengthId (lane))), on = bit (plotted (bitsId (lane)), k);
        const Ink colour = comparing() ? pink : laneInk[lane];
        const Ink accent = enabled ? colour : mix (panel, colour, 98);
        const bool playingHere = ! comparing() && (head (0, false) == at || head (1, false) == at);
        const Ink background = mix (well, accent, held ? 64 : playingHere ? 42 : selected ? 30 : (k & 1) ? 6 : 12);
        c.box (x, y, w, L::gateY - 2, background);
        c.box (x, y, 1, L::gateY - 2, mix (background, muted, 33));
        c.box (x, y + L::zeroY, w, 1, mix (background, accent, 45));
        for (int i = 0; i < w; i += 9)
            for (int j : { -L::excursion, -L::excursion / 2, L::excursion / 2, L::excursion })
                c.dot (x + i, y + L::zeroY + j, mix (background, muted, 95));

        auto level = [&] (int cell) {
            return float (y + L::zeroY) - plotted (cvId (cell)) * L::excursion;
        };
        const float value = level (at);
        const int cx = x + half, cy = int (std::lround (value));
        if (drawMode && ! comparing())
        {
            const float prev = k ? level (at - 1) : value, next = k < 7 ? level (at + 1) : value;
            for (int i = 0; i < w; ++i)
                trace (c, x + i, y, gate - 2, (i + half) % w, w, i < half ? prev : value, i < half ? value : next, accent);
        }
        else if (const int source = loopSource (at); source >= 0)
        {
            const float step = level (source);
            const int row = int (std::lround (step));
            if (on && k)
            {
                // This gate guarantees a source somewhere in the previous cell's ring.
                const int old = int (std::lround (level (loopSource (at - 1))));
                c.box (x, std::min (old, row), 2, std::abs (row - old) + 1, accent);
            }
            const Ink line = on ? accent : mix (background, accent, 145);
            for (int i = 0; i < w; ++i)
                trace (c, x + i, y, gate - 2, 0, w, step, step, line);
            if (! on)
                for (int j = std::min (cy, row) + 3; j < std::max (cy, row); j += 4)
                    c.box (cx - 1, j, 2, 1, dim);
        }
        dot (c, cx, cy, selected ? 8 : 6, ground);
        dot (c, cx, cy, selected ? 6 : 4, selected ? light : accent);
        if (! on || selected)
            dot (c, cx, cy, selected ? 4 : 2, on ? colour : well);

        // Leave the brightest ink for the voltage trace and the moving heads.
        const Ink fill = on ? mix (well, accent, 60) : well;
        key (c, x + 2, gate, w - 4, L::gateH, fill, on ? mix (panel, accent, 133) : rule);
        if (on)
            c.box (x + 9, gate + L::gateH - 5, w - 18, 2, accent);
        const char number[] = { '0', char ('1' + k), 0 };
        c.center (x, gate + 8, w, number, enabled ? (on ? light : muted) : dim, control);
        if (selected)
            c.frame (x, y, w, L::laneH, held ? gold : light, 2);
        if (cellChanged (at))
        {
            c.rounded (x + w - 16, gate + 9, 10, 10, 2, ground);
            c.box (x + w - 14, gate + 11, 6, 6, pink);
        }
        if (comparing())
            continue;
        for (int s = 0; s < 2; ++s)
        {
            // The two heads can be in the same step in chained mode.
            if (head (s, false) == at)
            {
                const bool both = head (1 - s, false) == at;
                const int px = x + 4 + (both ? s * (half - 3) : 0);
                const Ink hit = mix (laneInk[s], light, unsigned (flash[s] * 64));
                c.box (px, y + 2, both ? half - 5 : w - 8, 3 + flash[s] / 2, hit);
            }
            if (head (s, true) == at)
                diamond (c, x + 11 + 9 * s, gate + 14, laneInk[s]);
        }
    }
}

void ScreenSp16::paintButtons (const Canvas& c) const
{
    clear (c);
    for (int i = 0; i < L::buttonCount; ++i)
    {
        const int x = L::buttonX0 + i * L::buttonPitch;
        const bool lit = pressed == i && buttonLevel;
        const Ink accent = buttons[i].id == recall && ! haveMemory ? dim : buttons[i].accent;
        key (c, x, L::buttonY, L::buttonW, L::buttonH, lit ? accent : panel, lit ? light : rule);
        c.center (x, L::buttonY + 13, L::buttonW, buttons[i].label, lit ? ground : accent, control);
    }
}

void ScreenSp16::paintChips (const Canvas& c) const
{
    clear (c);
    const int n = bankCount[tab], pitch = L::chipPitch (n);
    constexpr const char* voiceNames[] = { "OSCILLATORS", "MIXER / FM", "FOLD (VCW)", "FILTER (VCF)", "EG / OUTPUT" };
    c.box (L::chipX0, L::chipY + L::chipH - 1, width - 2 * L::chipX0, 1, rule);
    for (int i = 0; i < n; ++i)
    {
        const int x = L::chipX0 + i * pitch, w = pitch - L::chipGap;
        const bool on = i == bank[tab];
        const Ink colour = tab == voice || ! i ? lavender : laneInk[i == 2 || i >= 5];
        const char* title = tab == voice ? voiceNames[i] : pages[firstPage[tab] + i].name;
        c.center (x, L::chipY + 9, w, title, on ? colour : muted, control);
        if (on)
            c.box (x, L::chipY + L::chipH - 3, w, 3, colour);
    }
}

namespace
{
// A parameter sketch above each fader. The oscillator and envelope shapes illustrate
// the control, while modulation and step views use the actual lane voltages.
int sourceLane (uint32_t id)
{
    if (id == vcoSeq1Amt || id == vcwSeq1Amt || id == cvRange1 || id == length1 || id == writeHead1 ||
        id == bits1 || (id >= cv1First && id < cv1First + 8))
        return 0;
    if (id == modSeq2Amt || id == vcfSeq2Amt || id == cvRange2 || id == length2 || id == writeHead2 ||
        id == bits2 || (id >= cv2First && id < cv2First + 8))
        return 1;
    return -1;
}

// The host owns names and numerical values. Explain each source or destination
// here, with the current consequence below it. No extra parameter or saved state.
struct Cue
{
    const char* title;
    const char* effect;
};

Cue cue (uint32_t id, float v, char (&detail)[48])
{
    const char* bend = v == 0 ? "No bend" : v > 0 ? "Starts high" : "Starts low";
    const char* depth = v == 0 ? "Disconnected" : v >= qtzFrom ? "Full intervals" : "Smaller steps";
    const char* source = v == 0 ? "Muted" : 3 * v * v > 1 ? "Above unity" : "To mixer";
    switch (id)
    {
        case vcoFreq: return { "Main sine", "Base pitch" };
        case modFreq: return { "Triangle", "Mod pitch" };
        case vcoEg1Amt: return { "EG1 > sine", bend };
        case modEg1Amt: return { "EG1 > mod", bend };
        case vcoSeq1Amt: return { "A > sine", depth };
        case modSeq2Amt: return { "B > mod", depth };
        case fmAmt: return { "Mod > sine", v == 0 ? "FM off" : "Bends pitch" };
        case vcoLevel: return { "Main sine", source };
        case modLevel: return { "Triangle", v == 0 ? "Direct off" : source };
        case ringLevel: return { "Sine x mod", v == 0 ? "Muted" : "Metallic tone" };
        case noiseLevel: return { "Noise", source };
        case noiseTone: return { "Noise color", v < .5f ? "Darker" : v > .5f ? "Brighter" : "White noise" };
        case fold: return { "Harmonics", "Up adds folds" };
        case bias: return { "Asymmetry", v == 0 ? "Centered" : v < 0 ? "Shift down" : "Shift up" };
        case vcwEg1Amt: return { "EG1 > fold", v == 0 ? "No sweep" : v > 0 ? "Starts folded" : "Starts softer" };
        case vcwSeq1Amt: return { "A > fold", v == 0 ? "Disconnected" : "Tone per step" };
        case modFold: return { "Mod > fold", v == 0 ? "Disconnected" : v < 0 ? "Inverted" : "Follows mod" };
        case order: return { "Audio path", v == 0 ? "Parallel" : v == 1 ? "Fold > filter" : "Filter > fold" };
        case cutoff: return { "Filter edge", "Up raises Hz" };
        case resonance: return { "Emphasis", "At cutoff" };
        case filterMode: return { "Pass band", v == 0 ? "Low pass" : v == 1 ? "Band pass" : "Low + band" };
        case vcfEg1Amt: return { "EG1 > filter", v == 0 ? "No sweep" : v > 0 ? "Starts high" : "Starts low" };
        case vcfSeq2Amt: return { "B > filter", v == 0 ? "Disconnected" : "Cutoff per step" };
        case modCutoff: return { "Mod > filter", v == 0 ? "Disconnected" : v < 0 ? "Inverted" : "Follows mod" };
        case eg1Decay: return { "Motion", "Pitch & tone" };
        case eg2Decay: return { "Loudness", "Note tail" };
        case egTrigMix:
        {
            const int b = int (std::lround (v * 100));
            std::snprintf (detail, sizeof (detail), "A %d%%  B %d%%", 100 - b, b);
            return { "Gate hits", detail };
        }
        case drone: return { "Sustain", v ? "Always open" : "EG2 shapes it" };
        case blend: return { "Output mix", v < .5f ? "More fold" : v > .5f ? "More filter" : "Equal mix" };
        case volume: return { "Output", v ? "Final level" : "Muted" };
        case clockDiv: return { "A speed", "Host synced" };
        case clock2: return { "B speed", v ? "Own division" : "Follows A" };
        case swing: return { "Timing", v == .5f ? "Straight" : "Late offbeats" };
        case run: return { "Pads play", v ? "Steps" : "Notes" };
        case chain: return { "Loop mode", v ? "A then B" : "Two loops" };
        case quantize: return { "Both lanes", v ? "Snap to scale" : "Free pitch" };
        case corrupt1: case corrupt2:
            return { "Randomize", v == 0 ? "No changes" : v <= .5f ? "Voltage only" : "Volts + gates" };
        case cvRange1: case cvRange2:
            std::snprintf (detail, sizeof (detail), "+/- %.1f st", 12 * seqOctaves * v);
            return { "Step span", detail };
        case length1: case length2:
            std::snprintf (detail, sizeof (detail), v == 1 ? "Step 1 only" : "Steps 1 to %d", int (v));
            return { "In loop", detail };
        default: return { "", "" }; // Gate grids and individual CVs have their own readout.
    }
}

Ink stripInk (uint32_t id, int lane)
{
    if (lane >= 0) return laneInk[lane];
    switch (id)
    {
        case clockDiv: case corrupt1: case vcoFreq: case vcoLevel: return mint;
        case clock2: case corrupt2: case modFreq: case modLevel: case modFold: case modCutoff: case fmAmt: return apricot;
        case eg2Decay: case drone: case volume: return pink;
        case noiseTone: case noiseLevel: case ringLevel: return gold;
        default: return lavender;
    }
}

void sketch (const Canvas& c, int x, int y, uint32_t id, float value, Ink ink)
{
    constexpr int w = L::plotW - 8;
    const float amount = 2 * value - 1;
    float previous = 0;
    for (int i = 0; i < w; ++i)
    {
        const float t = float (i) / (w - 1);
        float level;
        switch (id)
        {
            case vcoEg1Amt: case modEg1Amt: case vcwEg1Amt: case vcfEg1Amt:
                level = amount * (1 - t) * (1 - t);
                break;
            case eg1Decay: case eg2Decay:
                level = std::max (0.0f, 1 - t / (0.1f + value));
                level *= level;
                break;
            case cutoff: case resonance: case filterMode:
            {
                const float d = t - (id == cutoff ? value : 0.55f);
                const float peak = 1.0f / (1 + 120 * d * d);
                const float low = std::clamp (0.5f - 3 * d, 0.0f, 1.0f);
                const float response = id == filterMode ? low + value * (peak - low)
                                     : 0.67f * low + (id == resonance ? 0.6f * value : 0.14f) * peak;
                level = 1.8f * response - 0.85f;
                break;
            }
            case noiseLevel: case noiseTone: case corrupt1: case corrupt2:
                level = (float ((i * i * 23 + i * 41) % 97) / 48 - 1) * value;
                break;
            case clockDiv: case clock2: case swing: case run: case drone: case chain:
            {
                const int period = id == clockDiv || id == clock2 ? 34 - int (value * 24) : 26;
                const int pulse = id == swing ? 7 + int (value * 12) : period / 2;
                const bool active = id == swing || id == clockDiv || id == clock2 || value > 0;
                level = active && i % period < pulse ? .72f : -.72f;
                break;
            }
            case quantize:
                level = (float (int (t * (3 + value * 9))) / (3 + value * 9)) * 1.8f - .85f;
                break;
            case vcoFreq: case vcoLevel:
                level = .88f * (id == vcoLevel ? value : 1) * std::sin (6.283185f * (id == vcoLevel ? 2 : 1 + 3.5f * value) * t);
                break;
            case modFreq: case modLevel:
            {
                const float phase = t * (id == modLevel ? 2 : 1 + 3.5f * value);
                level = .88f * (id == modLevel ? value : 1) * (4 * std::fabs (phase - std::round (phase)) - 1);
                break;
            }
            case bias:
                level = .45f * std::sin (12.56637f * t) + .5f * amount;
                break;
            case modCutoff: case modFold:
                level = amount * (4 * std::fabs (t * 2 - std::round (t * 2)) - 1);
                break;
            case fold: case fmAmt:
                level = .88f * std::sin (12.56637f * t + value * 3 * std::sin (18.84956f * t));
                break;
            default:
                level = .9f * value * std::sin (12.56637f * t);
                break;
        }
        const float pos = y - 12 * level;
        // Connect steep parts of a trace without gaps between samples.
        const float start = i ? previous : pos;
        const int top = int (std::min (start, pos)), bottom = int (std::max (start, pos));
        c.blend (x + i, top - 1, ink, 256 - unsigned ((std::min (start, pos) - top) * 256));
        c.box (x + i, top, 1, bottom - top + 1, ink);
        c.blend (x + i, bottom + 1, ink, unsigned ((std::max (start, pos) - bottom) * 256));
        previous = pos;
    }
}

// The cap moves over a common travel even for stepped controls. A bipolar strip lights from the middle.
void fader (const Canvas& c, int cx, int y, const Param& p, float norm, Ink colour, bool held)
{
    constexpr int travel = L::faderTravel;
    const int at = y + travel - int (std::lround (norm * travel));
    const int anchor = y + (p.min < 0 ? travel / 2 : travel);
    c.rounded (cx - 7, y - 5, 14, travel + 11, 6, ground);
    c.rounded (cx - 3, y, 6, travel + 1, 3, rule);
    c.box (cx - 3, std::min (at, anchor), 6, std::abs (at - anchor) + 1, colour);
    // Keep the tick marks clear of the cap, even when they share its row.
    constexpr int capHalf = 21, tickStart = capHalf + 4;
    const int intervals = p.kind == Kind::continuous ? 16 : int (p.max - p.min);
    for (int i = 0; i <= intervals; ++i)
    {
        const int row = y + (i * travel + intervals / 2) / intervals;
        const bool major = i % 4 == 0 || i == intervals || p.kind != Kind::continuous;
        const int len = major ? 10 : 5;
        const Ink tick = row == anchor ? muted : major ? mix (dim, panel, 64) : rule;
        c.box (cx - tickStart - len, row, len, 1, tick);
        c.box (cx + tickStart, row, len, 1, tick);
    }
    const Ink face = held ? light : colour;
    c.rounded (cx - capHalf, at - 8, 2 * capHalf, 17, 4, ground);
    c.rounded (cx - capHalf + 2, at - 6, 2 * capHalf - 4, 13, 3, face);
    c.box (cx - 13, at - 1, 26, 3, ground);
    c.box (cx - 2, at - 3, 4, 7, ground);
    c.box (cx - 1, at - 2, 2, 5, light);
}
} // namespace

void ScreenSp16::paintSlot (const Canvas& c, int s) const
{
    clear (c);
    const int cx = L::slotCentre (s), y = L::slotY0;
    constexpr int w = L::captionW;
    const int x = cx - w / 2;
    const uint32_t id = pages[page()].ids[s];
    const Param& p = parameter (id);
    const bool held = drag != Drag::none && slot == s;
    const int lane = sourceLane (id);
    const Ink accent = stripInk (id, lane);
    c.rounded (L::panelX (s), y, L::panelW, L::slotH, 6, panel);
    const float v = live[id], norm = (v - p.min) / (p.max - p.min);

    // Give the gate grid the same heading and footer as the five faders.
    char text[48];
    if (p.unit == Unit::bits)
    {
        const int length = int (live[lengthId (lane)]);
        int active = 0;
        c.center (x, L::titleY, w, "Gates", light, control);
        for (int j = 0; j < 8; ++j)
        {
            const int bx = L::bitX (s, j), by = L::bitY (j);
            const char step[] = { '0', char ('1' + j), 0 };
            const bool on = bit (v, j);
            const Ink colour = j < length ? accent : dim;
            active += on && j < length;
            key (c, bx, by, L::bitW, L::bitH, on ? mix (panel, colour, 54) : well, on ? colour : rule);
            c.center (bx, by + (L::bitH - capControl) / 2, L::bitW, step, on ? colour : dim, control);
        }
        std::snprintf (text, sizeof (text), "%d of %d on", active, length);
        c.center (x, L::hintY, w, text, muted);
        return;
    }

    Cue hint = cue (id, v, text);
    if (p.unit == Unit::volts)
    {
        const int k = int (id - cvId (lane * 8));
        const bool on = bit (live[bitsId (lane)], k), active = k < int (live[lengthId (lane)]);
        const float st = interval (v, live[lane ? cvRange2 : cvRange1], live[quantize]);
        std::snprintf (text, sizeof (text), "%+.1f st", st);
        hint = { text, ! active ? "Outside loop" : on ? "Gate on" : "Hold previous" };
    }
    if (p.unit == Unit::ahead)
    {
        const int write = head (lane, true);
        std::snprintf (text, sizeof (text), "Writes %c%02d", write < 8 ? 'A' : 'B', write % 8 + 1);
        hint = { "Flip target", text };
    }
    if (id == eg2Decay && live[drone]) hint.effect = "Drone is on";
    if (id == noiseTone && live[noiseLevel] == 0) hint.effect = "Noise muted";
    const auto titleSize = Canvas::measure (hint.title, control) <= w ? control : sp16::Label;
    c.center (x, L::titleY, w, hint.title, held ? accent : light, titleSize);
    c.center (x, L::hintY, w, hint.effect, muted);
    fader (c, cx, L::faderY, p, norm, accent, held);

    constexpr int mid = L::plotY + L::plotH / 2;
    if (held)
    {
        // Replace only the drawing during a gesture. Neither text row moves.
        formatParam (p, v, text, sizeof (text));
        const auto size = Canvas::measure (text, large) <= w ? large :
                          Canvas::measure (text, control) <= w ? control : sp16::Label;
        c.center (x, mid - (size == large ? 8 : 5), w, text, accent, size);
        return;
    }
    c.rounded (cx - L::plotW / 2, L::plotY, L::plotW, L::plotH, 4, well);
    constexpr int span = L::plotW - 8;
    const int start = cx - span / 2;
    if (id == egTrigMix || id == blend)
    {
        const int a = int (std::lround (span * (1 - v)));
        const Ink first = id == egTrigMix ? mint : lavender, last = id == egTrigMix ? apricot : pink;
        c.box (start, mid - 4, a, 8, first);
        c.box (start + a, mid - 4, span - a, 8, last);
        c.box (start - 1 + a, mid - 9, 2, 18, light);
    }
    else if (id == order)
    {
        for (int tap = 0; tap < 2; ++tap)
        {
            const int row = mid + (tap ? 7 : -7);
            if (v == (tap ? 1 : 2))
                c.rounded (cx - 35, row - 4, 16, 8, 2, tap ? lavender : pink);
            arrow (c, cx - 18, cx - 2, row, muted);
            c.rounded (cx, row - 4, 16, 8, 2, tap ? pink : lavender);
            arrow (c, cx + 17, cx + 34, row, muted);
        }
    }
    else if (lane < 0)
    {
        const float amount = id == clock2 ? (v ? v - 1 : live[clockDiv]) / parameter (clockDiv).max : norm;
        c.box (start, mid, span, 1, rule);
        sketch (c, start, mid, id, amount, accent);
    }
    else
    {
        const int length = int (live[lengthId (lane)]);
        const float depth = p.unit == Unit::volts || p.kind != Kind::continuous ? 1 : norm;
        c.box (start, mid, span, 1, rule);
        for (int k = 0; k < 8; ++k)
        {
            const int px = start + 1 + k * 9;
            const uint32_t cv = cvId (lane * 8 + k);
            const int h = int (std::lround (live[cv] * depth * 12));
            const bool focus = id == cv || (p.unit == Unit::ahead && head (lane, true) == lane * 8 + k);
            const Ink ink = focus ? light : k >= length ? rule : bit (live[bitsId (lane)], k) ? accent : dim;
            c.box (px, mid - std::max (0, h), 7, std::abs (h) + 1, ink);
            if (focus) c.box (px, mid + 14, 7, 2, light);
        }
    }
}
} // namespace psychic
