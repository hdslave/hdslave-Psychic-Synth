// The SP-16 pattern editor and six-encoder banks. Only the masthead and eye are shared with the MPC page.
#include "screen_sp16.h"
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
constexpr Clip eyeArea { L::mastX + orbit::x, L::mastY + orbit::y, L::mastX + orbit::x + orbit::width, L::mastY + orbit::y + orbit::height };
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

void drawMasthead (const Canvas& c)
{
    for (int y = 0; y < masthead::height; ++y)
        for (int x = 0; x < masthead::width; ++x)
            c.dot (L::mastX + x, L::mastY + y, masthead::palette[masthead::pixels[y * masthead::width + x]]);
}

// The eye's frames replace runs of pixels in the masthead's still eye (frame 0).
void orbitFrame (const Canvas& c, int frame)
{
    const int ox = L::mastX + orbit::x, oy = L::mastY + orbit::y;
    const auto* run = orbit::spans + orbit::offsets[frame];
    const auto* end = orbit::spans + orbit::offsets[frame + 1];
    while (run < end)
    {
        int pixel = run[0] | (int (run[1]) << 8);
        const int length = run[2];
        run += 3;
        for (int n = 0; n < length; ++n, ++pixel)
            c.dot (ox + pixel % orbit::width, oy + pixel / orbit::width, masthead::palette[*run++]);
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

// Input -------------------------------------------------------------------------------------------------------------

void ScreenSp16::open (int w, int h)
{
    canvasW = w;
    canvasH = h;
    painted = drawMode = cancelled = false;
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

void ScreenSp16::cancelDrag (Sp16Edits& out)
{
    // End the gesture only and mark the drag cancelled: the finger may still be down, so the slot/origin
    // stay for the lift (its UP then finishes quietly), but MOVEs send nothing over the loaded values.
    // Clearing the drag here would orphan the UP and lose the end.
    if (gesture)
        out.add (Sp16Edit::end, dragId);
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

bool ScreenSp16::touchBank (int x, int y)
{
    if (y >= L::chipY && y < L::chipY + L::chipH)
    {
        const int pitch = L::chipPitch (bankCount[tab]), i = (x - L::chipX0) / pitch;
        if (x < L::chipX0 || i >= bankCount[tab])
            return false;
        bank[tab] = i;
        return true;
    }
    for (int s = 0; s < 6; ++s)
    {
        const int sx = L::slotX (s), sy = L::slotY0;
        if (x < sx || x >= sx + L::slotW (s) || y < sy || y >= sy + L::slotH)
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
            if (x >= L::clockX && x < L::runX)
            {
                tab = sequencer;
                bank[tab] = 0;
                drawMode = false;
                return true;
            }
            for (int t = 0; t < L::tabCount; ++t)
                if (x >= L::tabX + t * L::tabPitch && x < L::tabX + t * L::tabPitch + L::tabW)
                {
                    tab = t;
                    drawMode = false;
                    return true;
                }
            return false;
        }
        return tab == pattern ? touchPattern (x, y, out) : touchBank (x, y);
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

    const bool full = force || ! painted || w != canvasW || h != canvasH;
    for (int r = 0; r < regionMax; ++r)
        if (full || (tab != shownTab && r > eye))
            shown[r].valid = false;
    canvasW = w;
    canvasH = h;
    shownTab = tab;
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
    top << tab << live[clockDiv] << live[chain] << live[run] << live[quantize];
    if (paint (header, headerArea, top.h, [&] (const Canvas& c) { paintHeader (c); }))
        shown[eye] = { eyeSignature, true };
    paint (eye, eyeArea, eyeSignature, [&] (const Canvas& c) {
        drawMasthead (c);
        if (ringFrame)
            orbitFrame (c, ringFrame);
    });

    if (tab == pattern)
    {
        const bool compare = comparing();
        paint (lanes, laneArea, (Hash() << compare << plotted (length1) << plotted (length2)).h,
               [&] (const Canvas& c) { paintLanes (c); });
        Hash cell;
        cell << selection << live[bitsId (selection / 8)] << live[cvId (selection)] << haveMemory << memory << compare << drawMode;
        for (int i = 0; i < 16; ++i)
            cell << cellChanged (i);
        paint (readout, readArea, cell.h, [&] (const Canvas& c) { paintReadout (c); });

        for (int k = 0; k < 8; ++k)
        {
            Hash column;
            column << compare;
            for (int lane = 0; lane < 2; ++lane)
            {
                const int at = lane * 8 + k;
                column << bit (plotted (bitsId (lane)), k) << (k < int (plotted (lengthId (lane)))) << cellChanged (at)
                       << (selection == at) << (selection == at && (drag == Drag::cell || drag == Drag::draw));
                // Each tile owns both half-curves, including the join to its neighbours.
                for (int j = std::max (0, k - 1); j <= std::min (7, k + 1); ++j)
                    column << plotted (cvId (lane * 8 + j));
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
            if (lane >= 0)
            {
                strip << live[bitsId (lane)] << live[lengthId (lane)];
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

void tabIcon (const Canvas& c, int x, int y, int t, Ink colour)
{
    if (t == pattern)
        for (int i = 0; i < 4; ++i)
            c.box (x + i * 4, y + (i % 2) * 5, 3, 8, colour);
    else if (t == voice)
    {
        constexpr int heights[] = { 3, 9, 15, 7, 11, 5 };
        for (int i = 0; i < 6; ++i)
            c.box (x + 3 * i, y + 6 - heights[i] / 2, 2, heights[i], colour);
    }
    else
        for (int i = 0; i < 3; ++i)
        {
            c.box (x, y + 5 * i + 1, 16, 1, colour);
            c.box (x + (i == 1 ? 9 : 3), y + 5 * i, 4, 3, colour);
        }
}
} // namespace

void ScreenSp16::paintHeader (const Canvas& c) const
{
    clear (c);
    drawMasthead (c);
    if (ringFrame)
        orbitFrame (c, ringFrame);
    for (int t = 0; t < L::tabCount; ++t)
    {
        const int x = L::tabX + t * L::tabPitch;
        const bool active = t == tab;
        key (c, x, L::tabY, L::tabW, L::tabH, active ? lavender : panel, active ? lavender : rule);
        const int start = x + (L::tabW - Canvas::measure (tabNames[t], control) - 25) / 2;
        tabIcon (c, start, 16, t, active ? ground : lavender);
        c.text (start + 25, 17, tabNames[t], active ? ground : light, control);
    }
    char text[48];
    std::snprintf (text, sizeof (text), "%s%s", live[chain] >= 0.5f ? "CHAIN  " : "", clockDivChoices[int (live[clockDiv])]);
    c.center (L::clockX, 8, L::runX - L::clockX, text, light, control);
    c.center (L::clockX, 26, L::runX - L::clockX, quantizeChoices[int (live[quantize])], muted);
    const bool running = live[run] >= 0.5f;
    key (c, L::runX, L::runY, L::runW, L::runH, running ? mint : panel, running ? mint : rule);
    if (running)
        for (int i = 0; i < 10; ++i)
            c.box (L::runX + 14 + i, 16 + i * 2 / 3, 1, 14 - 2 * (i * 2 / 3), ground);
    else
        c.box (L::runX + 11, 18, 10, 10, pink);
    c.text (L::runX + 30, 17, running ? "RUN" : "STOP", running ? ground : light, control);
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
    c.text (x + 10, y + 35, text, light, large);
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
        c.center (x, sy + 18, w, "NO SNAPSHOT", muted);
        c.center (x, sy + 43, w, "Tap SAVE", pink, control);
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

        auto level = [&] (int step) {
            return float (y + L::zeroY) - plotted (cvId (lane * 8 + std::clamp (step, 0, 7))) * L::excursion;
        };
        const float prev = level (k - 1), value = level (k), next = level (k + 1);
        for (int i = 0; i < w; ++i)
            trace (c, x + i, y, gate - 2, (i + half) % w, w, i < half ? prev : value, i < half ? value : next, accent);
        const int cx = x + half, cy = int (std::lround (value));
        dot (c, cx, cy, selected ? 8 : 6, ground);
        dot (c, cx, cy, selected ? 6 : 4, selected ? light : accent);
        if (! on || selected)
            dot (c, cx, cy, selected ? 4 : 2, on ? colour : well);

        const Ink fill = on ? accent : panel;
        key (c, x + 2, gate, w - 4, L::gateH, fill, on ? accent : mix (panel, accent, 100));
        const char number[] = { '0', char ('1' + k), 0 };
        c.center (x, gate + 8, w, number, on ? ground : enabled ? muted : dim, control);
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
                diamond (c, x + 11 + 9 * s, gate + 14, on ? ground : laneInk[s]);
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
        key (c, x, L::buttonY, L::buttonW, L::buttonH, lit ? accent : mix (well, accent, 28),
             lit ? light : mix (well, accent, 84));
        c.center (x, L::buttonY + 13, L::buttonW, buttons[i].label, lit ? ground : accent, control);
    }
}

void ScreenSp16::paintChips (const Canvas& c) const
{
    clear (c);
    const int n = bankCount[tab], pitch = L::chipPitch (n);
    for (int i = 0; i < n; ++i)
    {
        const int x = L::chipX0 + i * pitch, w = pitch - L::chipGap;
        const bool on = i == bank[tab];
        const Ink colour = tab == voice || ! i ? lavender : laneInk[i == 2 || i >= 5];
        c.rounded (x, L::chipY, w, L::chipH, 4, on ? mix (panel, colour, 52) : panel);
        c.center (x, L::chipY + (L::chipH - capControl) / 2, w, pages[firstPage[tab] + i].name, on ? light : muted, control);
        if (on)
            c.box (x + 5, L::chipY + L::chipH - 3, w - 10, 3, colour);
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

void sketch (const Canvas& c, int x, int y, uint32_t id, float value, Ink ink)
{
    constexpr int w = 80;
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
            case quantize: case order:
                level = (float (int (t * (3 + value * 9))) / (3 + value * 9)) * 1.8f - .85f;
                break;
            case vcoFreq: case modFreq:
                level = .88f * std::sin (6.283185f * (1 + 3.5f * value) * t);
                break;
            case blend: case egTrigMix: case bias:
                level = .45f * std::sin (12.56637f * t) + .5f * amount;
                break;
            case fold: case fmAmt: case modCutoff: case modFold:
                level = .88f * std::sin (12.56637f * t + (id == fold || id == fmAmt ? value : amount) * 3 * std::sin (18.84956f * t));
                break;
            default:
                level = .9f * value * std::sin (12.56637f * t);
                break;
        }
        const float pos = y - 14 * level;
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
    c.rounded (cx - 9, y - 6, 18, travel + 13, 6, ground);
    c.rounded (cx - 4, y, 8, travel + 1, 4, rule);
    c.box (cx - 4, std::min (at, anchor), 8, std::abs (at - anchor) + 1, colour);
    const int intervals = p.kind == Kind::continuous ? 20 : int (p.max - p.min);
    for (int i = 0; i <= intervals; ++i)
    {
        const int row = y + (i * travel + intervals / 2) / intervals;
        const bool major = i % 5 == 0 || i == intervals || p.kind != Kind::continuous;
        const int len = major ? 14 : 6;
        const Ink tick = row == anchor ? light : major ? dim : rule;
        c.box (cx - 16 - len, row, len, 1, tick);
        c.box (cx + 16, row, len, 1, tick);
    }
    const Ink face = held ? light : colour;
    c.rounded (cx - 27, at - 8, 54, 19, 5, ground);
    c.rounded (cx - 25, at - 7, 50, 15, 4, mix (face, panel, 94));
    c.rounded (cx - 25, at - 7, 50, 12, 4, face);
    c.box (cx - 22, at - 6, 44, 1, mix (face, light, 145));
    c.box (cx - 19, at - 1, 38, 2, ground);
}
} // namespace

void ScreenSp16::paintSlot (const Canvas& c, int s) const
{
    clear (c);
    const int x = L::slotX (s), y = L::slotY0, w = L::slotW (s), cx = L::slotCentre (s);
    const uint32_t id = pages[page()].ids[s];
    const Param& p = parameter (id);
    const bool held = drag != Drag::none && slot == s;
    const Ink accent = page() < 6 ? (s < 3 ? mint : apricot) : laneInk[page() == 7 || page() >= 10];
    key (c, x, y, w, L::slotH, held ? mix (well, accent, 24) : panel, held ? accent : rule);
    const float v = live[id], norm = (v - p.min) / (p.max - p.min);
    const int lane = sourceLane (id), mid = y + 25;
    c.rounded (x + 4, y + 4, w - 8, 43, 4, well);
    c.box (cx - 40, mid, 80, 1, rule);
    if (lane < 0)
        sketch (c, cx - 40, mid, id, norm, accent);
    else
    {
        const int length = int (live[lengthId (lane)]);
        const float depth = p.unit == Unit::volts || p.unit == Unit::bits || p.kind != Kind::continuous ? 1 : norm;
        for (int k = 0; k < 8; ++k)
        {
            const int px = cx - 39 + k * 10;
            const uint32_t cv = cvId (lane * 8 + k);
            const int h = int (std::lround (live[cv] * depth * 14));
            const bool focus = id == cv || (p.unit == Unit::ahead && int (v) == k);
            const Ink ink = focus ? light : k >= length ? rule : bit (live[bitsId (lane)], k) ? accent : dim;
            c.box (px, mid - std::max (0, h), 8, std::abs (h) + 1, ink);
            if (focus)
                c.box (px, mid + 16, 8, 2, light);
        }
    }

    // The host supplies the parameter name directly under each strip.
    if (p.unit == Unit::bits)
    {
        for (int j = 0; j < 8; ++j)
        {
            const int bx = L::bitX (s, j), by = L::bitY (j);
            const char step[] = { '0', char ('1' + j), 0 };
            const Ink colour = j < int (live[lengthId (lane)]) ? accent : dim;
            key (c, bx, by, L::bitW, L::bitH, bit (v, j) ? colour : well, colour);
            c.center (bx, by + (L::bitH - capControl) / 2, L::bitW, step, bit (v, j) ? ground : muted, control);
        }
        return;
    }
    char text[48];
    formatParam (p, v, text, sizeof (text));
    const auto size = Canvas::measure (text, large) <= w - 12 ? large :
                      Canvas::measure (text, control) <= w - 12 ? control : sp16::Label;
    const int half = std::min (cx - x, x + w - cx);
    const int centre = Canvas::measure (text, size) <= 2 * half - 6 ? cx : x + w / 2;
    c.center (centre - 60, y + (size == large ? 55 : 58), 120, text, held ? accent : light, size);
    fader (c, cx, L::faderY, p, norm, accent, held);
}
} // namespace psychic
