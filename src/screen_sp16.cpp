// The SP-16 page. See screen_sp16.h. The art is the MPC page's (its inks, the masthead and the orbiting eye, the film
// prints and the punch card), laid out for the SP-16's 780 x 285 body and its touchscreen.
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
constexpr auto label = sp16::Label, control = sp16::Control, large = sp16::Value;
constexpr int capLabel = 9, capControl = 11; // capital heights of the baked sizes

// The MPC page's inks, and two of their own.
constexpr Ink ground = 0xff0c0b1b, film = 0xff101023, panel = 0xff26213c, rule = 0xff615986;
constexpr Ink paper = 0xffd9d7f2, light = 0xfff4f1ff, muted = 0xffbdb6d8, lime = 0xffd6fa51;
constexpr Ink carbon = 0xff211a35, berry = 0xffa20d65, pencil = 0xff9c96b7, blueInk = 0xff285f83;
constexpr Ink pink = 0xffff72bc, ice = 0xffa9c6ff, violet = 0xff7e71c4;
constexpr Ink panelLit = 0xff352e52, track = 0xff17142a;
constexpr Ink hitInk[] = { carbon, 0xff672d72, berry, 0xffc11c7e, 0xffde2087 };
constexpr Ink negative[] = { 0xff17152b, 0xff211b36, 0xff2d2548, 0xff3a315d, 0xff4d4275, 0xff625495,
                             0xff7569ab, 0xff8c7dc2, 0xffa595de, 0xffb8bafa, 0xffcadcff, 0xfff2f0ff };
constexpr Ink positive[] = { 0xff191628, 0xff28203b, 0xff402850, 0xff62315e, 0xff834370, 0xffa85c86,
                             0xffc27d94, 0xffb49d7b, 0xffb8c968, 0xffd1ec61, 0xffe4ff7e, 0xfff4ffd4 };

// The remote-controls pages, which are also the banks on the VOICE and SEQ tabs. Every parameter but the nine
// buttons (momentary, so not for an encoder: the page's own buttons press them) is on exactly one page.
constexpr uint32_t none = CLAP_INVALID_ID;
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
    { "SEQ A", "Sequencer", { corrupt1, cvRange1, length1, writeHead1, bits1, none } },
    { "SEQ B", "Sequencer", { corrupt2, cvRange2, length2, writeHead2, bits2, none } },
    { "A 1-4", "Steps", { cv1First, cv1First + 1, cv1First + 2, cv1First + 3, none, none } },
    { "A 5-8", "Steps", { cv1First + 4, cv1First + 5, cv1First + 6, cv1First + 7, none, none } },
    { "B 1-4", "Steps", { cv2First, cv2First + 1, cv2First + 2, cv2First + 3, none, none } },
    { "B 5-8", "Steps", { cv2First + 4, cv2First + 5, cv2First + 6, cv2First + 7, none, none } },
};
constexpr int sheetPage = 8; // the contact sheet's encoders: the four cells around the selected one

enum Tab { sheet, voice, sequencer };
constexpr const char* tabNames[L::tabCount] = { "SHEET", "VOICE", "SEQ" };
constexpr int firstPage[L::tabCount] = { sheetPage, 0, 5 }, bankCount[L::tabCount] = { 1, 5, 7 };

struct Button
{
    uint32_t id;
    const char* label;
    Ink accent;
};
constexpr Button buttons[L::buttonCount] = {
    { trigger, "TRIG", violet }, { advance, "ADV", violet },    { reset, "RESET", violet },
    { bitFlip1, "FLIP A", lime }, { bitShift1, "SHIFT A", lime }, { bitFlip2, "FLIP B", ice },
    { bitShift2, "SHIFT B", ice }, { save, "SAVE", pink },        { recall, "RECALL", pink },
};

// The regions a render repaints on their own. They tile the canvas, so a forced render paints every pixel.
enum SheetRegion { films = 2, readout, card, firstColumn, buttonRow = firstColumn + 8 };
enum BankRegion { chips = 2, firstSlot };
constexpr Clip headerArea { 0, 0, L::width, L::headerH };
constexpr Clip eyeArea { L::mastX + orbit::x, L::mastY + orbit::y, L::mastX + orbit::x + orbit::width, L::mastY + orbit::y + orbit::height };
constexpr Clip filmArea { 0, L::headerH, L::readX - 4, L::sheetY - 2 }, readArea { L::readX - 4, L::headerH, L::width, L::sheetY - 2 };
constexpr Clip cardArea { 0, L::sheetY - 2, L::width, L::buttonY - 5 }, buttonArea { 0, L::buttonY - 5, L::width, L::height };
constexpr Clip columnArea (int k) { return { L::column (k) - 2, L::lane (0) - 2, L::column (k) - 2 + L::columnPitch, L::lane (1) + L::laneH + 2 }; }
constexpr Clip chipArea { 0, L::headerH, L::width, L::slotY0 - 6 };
constexpr Clip slotArea (int s)
{
    const int c = s % 3, r = s / 3;
    return { c == 0 ? 0 : L::slotX (c) - 4, r == 0 ? L::slotY0 - 6 : L::slotY (3) - 4, c == 2 ? L::width : L::slotX (c + 1) - 4,
             r == 0 ? L::slotY (3) - 4 : L::height };
}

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

// A frame of the film print, as on the MPC page at twice its size: the band's centre is the step's voltage.
void exposure (const Canvas& c, int x, int y, float prev, float cv, float next, bool on, const Ink* inks)
{
    auto level = [] (float voltage) { return 7 - int (std::lround (voltage * 4)); };
    const int centre = level (cv);
    const int entry = level ((prev + cv) * .5f), exit = level ((next + cv) * .5f);
    constexpr int ridge[] = { 1, 2, 4, 7, 11, 6, 3, 8, 2, 1 };
    for (int dx = 0; dx < 16; ++dx)
    {
        const int point = dx < 8 ? ((8 - dx) * entry + dx * centre + 4) / 8 : ((15 - dx) * centre + (dx - 7) * exit + 4) / 8;
        for (int dy = 0; dy < 14; ++dy)
        {
            const int d = dy - point;
            int ink = d >= -4 && d <= 5 ? ridge[d + 4] : 0;
            if (! on) ink /= 2;
            if (! ink && (dx & 3) == 2 && (dy & 3) == 2) ink = 1;
            c.box (x + 2 * dx, y + 2 * dy, 2, 2, inks[ink]);
        }
    }
}

void punch (const Canvas& c, int x, int y, bool on, bool enabled)
{
    if (on)
    {
        const Ink ink = enabled ? carbon : pencil;
        c.box (x, y + 2, 16, 18, ink);
        c.box (x + 2, y, 12, 2, ink);
        c.box (x + 2, y + 20, 12, 2, light);
    }
    else
        c.frame (x, y, 16, 22, enabled ? pencil : 0xffbdb8ce, 2);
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

uint32_t ScreenSp16::page() const { return uint32_t (tab == sheet ? sheetPage + selection / 4 : firstPage[tab] + bank[tab]); }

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
    painted = false;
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

void ScreenSp16::move (int x, int y, bool, Sp16Edits& out)
{
    if (drag == Drag::none)
        return;
    if (cancelled)
        return; // cancelled by a load: the finger holds until it lifts, sending nothing over the load
    const int dx = x - originX, dy = originY - y;
    if (! axis && std::max (std::abs (dx), std::abs (dy)) > 4)
        axis = std::abs (dy) > std::abs (dx) ? 2 : 1;
    if (! axis || drag == Drag::bit)
        return;
    if (drag == Drag::cell)
    {
        // A cell's voltage: up and down only, the whole range over 160 pixels.
        if (axis == 2)
            sendValue (dragId, originValue + float (dy) * (2.0f / 160.0f), out);
        return;
    }
    const Param& p = parameter (dragId);
    const int distance = axis == 2 ? dy : dx;
    if (p.kind == Kind::continuous)
        sendValue (dragId, originValue + float (distance) * (p.max - p.min) / 200.0f, out);
    else
        sendValue (dragId, originValue + std::round (float (distance) / 16.0f), out);
}

bool ScreenSp16::touchSheet (int x, int y, Sp16Edits& out)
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
    if (y >= L::lane (0) && y < L::lane (1) + L::laneH && x >= L::column (0) && x < L::column (7) + L::columnW)
    {
        const int k = std::min (7, (x - L::columnX0) / L::columnPitch);
        const int lane = y < L::lane (0) + L::laneH + 2 ? 0 : 1;
        selection = lane * 8 + k;
        drag = Drag::cell;
        dragId = cvId (selection);
        originValue = current (dragId);
        originX = x;
        originY = y;
        axis = 0;
        onPunch = x - L::column (k) < L::punchX + L::punchW + 12;
        return true;
    }
    for (int side = 0; side < 2; ++side)
    {
        const int left = (side ? L::liveX : L::savedX) + L::frameX;
        if (x >= left && x < left + 8 * L::framePitch && y >= L::frameY0 && y < L::frameY0 + 2 * L::frameH)
        {
            selection = (y - L::frameY0) / L::frameH * 8 + (x - left) / L::framePitch;
            return true;
        }
    }
    return false;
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
        const int sx = L::slotX (s), sy = L::slotY (s);
        if (x < sx || x >= sx + L::slotW || y < sy || y >= sy + L::slotH)
            continue;
        const uint32_t id = pages[page()].ids[s];
        if (id == none)
            return false;
        drag = parameter (id).unit == Unit::bits ? Drag::bit : Drag::slot;
        slot = s;
        dragId = id;
        originValue = current (id);
        originX = x;
        originY = y;
        axis = 0;
        const int bx = x - sx - L::bitX, by = y - sy - L::bitY;
        bitIndex = drag == Drag::bit && bx >= 0 && bx < 8 * L::bitPitch && bx % L::bitPitch < L::bitSize && by >= 0 && by < L::bitSize
                       ? bx / L::bitPitch
                       : -1;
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
            for (int t = 0; t < L::tabCount; ++t)
                if (x >= L::tabX + t * L::tabPitch && x < L::tabX + t * L::tabPitch + L::tabW)
                {
                    tab = t;
                    return true;
                }
            return false;
        }
        return tab == sheet ? touchSheet (x, y, out) : touchBank (x, y);
    }
    if (drag == Drag::none || (phase != SIXTEEN_TOUCH_MOVE && phase != SIXTEEN_TOUCH_UP))
        return false;
    move (x, y, phase == SIXTEEN_TOUCH_UP, out);
    if (phase == SIXTEEN_TOUCH_UP)
    {
        if (! axis) // a tap
        {
            if (drag == Drag::cell && onPunch)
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
    if (tab == sheet)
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
    if (tab == sheet)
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
    if (tab == sheet)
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

    if (tab == sheet)
    {
        Hash prints;
        prints << haveMemory << memory << live[bits1] << live[bits2] << live[length1] << live[length2];
        for (int cell = 0; cell < 16; ++cell)
            prints << live[cvId (cell)];
        paint (films, filmArea, prints.h, [&] (const Canvas& c) { paintFilms (c); });

        Hash cell;
        cell << selection << live[bitsId (selection / 8)] << live[cvId (selection)] << haveMemory << memory;
        paint (readout, readArea, cell.h, [&] (const Canvas& c) { paintReadout (c); });

        if (paint (card, cardArea, 1, [&] (const Canvas& c) { paintCard (c); }))
            for (int k = 0; k < 8; ++k)
                shown[firstColumn + k].valid = false; // the card's paper covers its columns
        for (int k = 0; k < 8; ++k)
        {
            Hash column;
            for (int lane = 0; lane < 2; ++lane)
            {
                const int at = lane * 8 + k;
                column << live[bitsId (lane)] << live[lengthId (lane)] << live[cvId (at)] << cellChanged (at)
                       << (selection == at) << (selection == at && drag == Drag::cell);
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
            Hash card;
            card << page() << id << (drag != Drag::none && slot == s);
            if (id != none)
                card << live[id] << (id == bits1 ? live[length1] : id == bits2 ? live[length2] : 0.0f);
            paint (firstSlot + s, slotArea (s), card.h, [&] (const Canvas& c) { paintSlot (c, s); });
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

void ScreenSp16::paintHeader (const Canvas& c) const
{
    c.box (0, 0, L::width, L::headerH, ground);
    drawMasthead (c);
    if (ringFrame)
        orbitFrame (c, ringFrame);
    for (int t = 0; t < L::tabCount; ++t)
    {
        const int x = L::tabX + t * L::tabPitch;
        c.ticket (x, L::tabY, L::tabW, L::tabH, t == tab ? lime : panel, 5);
        c.center (x, L::tabY + (L::tabH - capControl) / 2, L::tabW, tabNames[t], t == tab ? carbon : light, control);
    }
    char text[48];
    std::snprintf (text, sizeof (text), "%s%s", live[chain] >= 0.5f ? "CHAIN  " : "", clockDivChoices[int (live[clockDiv])]);
    c.right (L::runX - 12, 11, text, light, control);
    c.right (L::runX - 12, 29, quantizeChoices[int (live[quantize])], muted);
    const bool running = live[run] >= 0.5f;
    c.ticket (L::runX, L::runY, L::runW, L::runH, running ? lime : panel, 5);
    c.center (L::runX, L::runY + (L::runH - capControl) / 2, L::runW, running ? "RUN" : "STOP", running ? carbon : muted, control);
    c.box (0, L::headerH - 1, L::width, 1, rule);
    c.box (0, L::headerH - 1, 60, 1, ice);
}

void ScreenSp16::paintFilms (const Canvas& c) const
{
    c.box (filmArea.x0, filmArea.y0, filmArea.x1 - filmArea.x0, filmArea.y1 - filmArea.y0, ground);
    int diff = 0;
    for (int cell = 0; cell < 16; ++cell)
        diff += cellChanged (cell);
    for (int side = 0; side < 2; ++side)
    {
        const int left = side ? L::liveX : L::savedX;
        const char* name = side ? "LIVE" : "SAVED";
        c.ticket (left, L::labelY, Canvas::measure (name, label) + 16, 16, side ? lime : ice, 4);
        c.text (left + 8, L::labelY + (16 - capLabel) / 2, name, carbon);
        char status[32];
        if (side && haveMemory)
            std::snprintf (status, sizeof (status), "%d CHANGED", diff);
        else if (side)
            std::snprintf (status, sizeof (status), "%d + %d STEPS", int (live[length1]), int (live[length2]));
        else
            std::snprintf (status, sizeof (status), "%s", haveMemory ? "NEGATIVE" : "EMPTY");
        c.right (left + L::filmW - 4, L::labelY + (16 - capLabel) / 2, status, side && diff ? pink : muted);
        c.box (left, L::filmY, L::filmW, L::filmH, film);
        for (int x = left + 8; x + 7 <= left + L::filmW - 4; x += 14)
        {
            c.box (x, L::filmY + 2, 7, 3, rule);
            c.box (x, L::filmY + L::filmH - 5, 7, 3, rule);
        }
        if (! side && ! haveMemory)
        {
            c.text (left + 24, L::filmY + 20, "No saved pattern", light, control);
            c.text (left + 24, L::filmY + 42, "Tap SAVE to print one", muted);
            continue;
        }
        for (int cell = 0; cell < 16; ++cell)
        {
            const int lane = cell / 8, k = cell % 8;
            const int x = left + L::frameX + L::framePitch * k, y = L::frameY0 + L::frameH * lane;
            auto at = [&] (int column) {
                const uint32_t id = cvId (lane * 8 + (column + 8) % 8);
                return side ? live[id] : saved (id);
            };
            const float mask = side ? live[bitsId (lane)] : saved (bitsId (lane));
            exposure (c, x, y, at (k - 1), at (k), at (k + 1), bit (mask, k), side ? positive : negative);
            if (side && cellChanged (cell))
                c.box (x, y + L::frameH - 3, L::frameW, 2, pink);
        }
    }
}

void ScreenSp16::paintReadout (const Canvas& c) const
{
    c.box (readArea.x0, readArea.y0, readArea.x1 - readArea.x0, readArea.y1 - readArea.y0, ground);
    c.ticket (L::readX, L::readY, L::readW, L::readH, panel, 5);
    const uint32_t cv = cvId (selection), bits = bitsId (selection / 8);
    char text[32];
    std::snprintf (text, sizeof (text), "%c%02d", selection < 8 ? 'A' : 'B', selection % 8 + 1);
    c.text (L::readX + 10, L::readY + 10, text, light, large);
    const bool on = bit (live[bits], selection % 8);
    c.right (L::readX + L::readW - 10, L::readY + 14, on ? "GATE ON" : "GATE OFF", on ? lime : muted);
    std::snprintf (text, sizeof (text), "%+.2f V", 5.0f * live[cv]);
    c.text (L::readX + 10, L::readY + 38, text, lime, large);
    if (haveMemory)
    {
        std::snprintf (text, sizeof (text), "SAVED %+.2f V", 5.0f * saved (cv));
        c.text (L::readX + 10, L::readY + 66, text, cellChanged (selection) ? pink : muted);
    }
    else
        c.text (L::readX + 10, L::readY + 66, "NO SAVED PRINT", muted);
}

void ScreenSp16::paintCard (const Canvas& c) const
{
    c.box (cardArea.x0, cardArea.y0, cardArea.x1 - cardArea.x0, cardArea.y1 - cardArea.y0, ground);
    c.ticket (L::sheetX, L::sheetY, L::sheetW, L::sheetH, paper, 6);
    c.box (L::sheetX + 6, L::sheetY + 4, L::sheetW - 12, 18, carbon);
    c.text (L::sheetX + 14, L::sheetY + 9, "BIT", lime);
    for (int k = 0; k < 8; ++k)
    {
        const char number[] = { char ('1' + k), 0 };
        c.center (L::column (k), L::sheetY + 9, L::columnW, number, light);
    }
    for (int lane = 0; lane < 2; ++lane)
    {
        c.ticket (L::sheetX + 8, L::lane (lane), 52, L::laneH, carbon, 4);
        c.center (L::sheetX + 8, L::lane (lane) + (L::laneH - capControl) / 2, 52, lane ? "B" : "A", lane ? ice : lime, control);
    }
    for (int y : { L::sheetY + 30, L::sheetY + 50, L::sheetY + 70, L::sheetY + 88 })
    {
        c.box (L::sheetX + 2, y, 3, 5, ground);
        c.box (L::sheetX + L::sheetW - 5, y, 3, 5, ground);
    }
}

void ScreenSp16::paintColumn (const Canvas& c, int k) const
{
    const Clip area = columnArea (k);
    c.box (area.x0, area.y0, area.x1 - area.x0, area.y1 - area.y0, paper);
    c.box (area.x0, area.y0, 1, area.y1 - area.y0, pencil);
    const int x = L::column (k);
    for (int lane = 0; lane < 2; ++lane)
    {
        const int at = lane * 8 + k, y = L::lane (lane);
        const bool enabled = k < int (live[lengthId (lane)]);
        punch (c, x + L::punchX, y + L::punchY, bit (live[bitsId (lane)], k), enabled);
        c.box (x + 34, y + 16, 40, 1, pencil);
        const int bar = int (std::lround (live[cvId (at)] * 11));
        c.box (x + 50, y + 16 - std::max (0, bar), 8, std::abs (bar) + 1, enabled ? blueInk : pencil);
        if (cellChanged (at))
            c.box (x + 74, y + 20, 5, 5, berry);
        if (selection == at)
            c.frame (x, y, L::columnW, L::laneH, berry, drag == Drag::cell ? 3 : 2);
        for (int s = 0; s < 2; ++s)
        {
            if (head (s, false) == at)
                c.box (x + 4 + s * 38, y + L::laneH - 5, 36, 3, hitInk[flash[s]]);
            if (head (s, true) == at)
                diamond (c, x + 38 + s * 32, y + 7, blueInk);
        }
    }
}

void ScreenSp16::paintButtons (const Canvas& c) const
{
    c.box (buttonArea.x0, buttonArea.y0, buttonArea.x1 - buttonArea.x0, buttonArea.y1 - buttonArea.y0, ground);
    for (int i = 0; i < L::buttonCount; ++i)
    {
        const int x = L::buttonX0 + i * L::buttonPitch;
        const bool lit = pressed == i && buttonLevel;
        c.ticket (x, L::buttonY, L::buttonW, L::buttonH, lit ? lime : panel, 5);
        c.box (x + 10, L::buttonY + L::buttonH - 6, L::buttonW - 20, 2, lit ? carbon : buttons[i].accent);
        const Ink ink = lit ? carbon : buttons[i].id == recall && ! haveMemory ? muted : light;
        c.center (x, L::buttonY + 10, L::buttonW, buttons[i].label, ink, control);
    }
}

void ScreenSp16::paintChips (const Canvas& c) const
{
    c.box (chipArea.x0, chipArea.y0, chipArea.x1 - chipArea.x0, chipArea.y1 - chipArea.y0, ground);
    const int n = bankCount[tab], pitch = L::chipPitch (n);
    for (int i = 0; i < n; ++i)
    {
        const int x = L::chipX0 + i * pitch, w = pitch - L::chipGap;
        const bool on = i == bank[tab];
        c.ticket (x, L::chipY, w, L::chipH, on ? lime : panel, 4);
        c.center (x, L::chipY + (L::chipH - capControl) / 2, w, pages[firstPage[tab] + i].name, on ? carbon : light, control);
    }
}

void ScreenSp16::paintSlot (const Canvas& c, int s) const
{
    const Clip area = slotArea (s);
    c.box (area.x0, area.y0, area.x1 - area.x0, area.y1 - area.y0, ground);
    const int x = L::slotX (s), y = L::slotY (s);
    const uint32_t id = pages[page()].ids[s];
    if (id == none)
    {
        c.frame (x, y, L::slotW, L::slotH, rule);
        return;
    }
    const Param& p = parameter (id);
    const bool held = drag != Drag::none && slot == s;
    const Ink accent = s < 3 ? lime : ice;
    c.ticket (x, y, L::slotW, L::slotH, held ? panelLit : panel, 6);
    c.ticket (x + 10, y + 10, 24, 20, accent, 4);
    const char number[] = { char ('1' + s), 0 };
    c.center (x + 10, y + 10 + (20 - capLabel) / 2, 24, number, carbon);
    c.text (x + 44, y + 15, p.name, light, control);
    const float v = live[id];
    if (p.unit == Unit::bits)
    {
        const int length = int (live[id == bits1 ? length1 : length2]);
        for (int j = 0; j < 8; ++j)
        {
            const int bx = x + L::bitX + j * L::bitPitch, by = y + L::bitY;
            if (bit (v, j))
                c.box (bx, by, L::bitSize, L::bitSize, j < length ? accent : pencil);
            else
                c.frame (bx, by, L::bitSize, L::bitSize, j < length ? muted : rule, 2);
            const char step[] = { char ('1' + j), 0 };
            c.center (bx, by + L::bitSize + 6, L::bitSize, step, j < length ? muted : rule);
        }
        return;
    }
    char text[48];
    formatParam (p, v, text, sizeof (text));
    c.text (x + 12, y + 42, text, held ? lime : light, large);
    const int bx = x + 12, bw = L::slotW - 24, by = y + 70;
    c.box (bx, by, bw, 4, track);
    const float norm = (v - p.min) / (p.max - p.min);
    const int end = bx + int (std::lround (norm * float (bw)));
    if (p.min < 0.0f)
    {
        const int centre = bx + bw / 2;
        c.box (std::min (centre, end), by, std::abs (end - centre), 4, accent);
        c.box (centre, by - 2, 1, 8, muted);
    }
    else
        c.box (bx, by, end - bx, 4, accent);
    if (p.kind != Kind::continuous && p.max - p.min <= 16.0f)
        for (int i = 0; i <= int (p.max - p.min); ++i)
            c.box (bx + int (std::lround (float (i) * float (bw - 1) / (p.max - p.min))), by + 7, 1, 3, rule);
}
} // namespace psychic
