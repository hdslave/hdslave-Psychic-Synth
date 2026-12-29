// The SP-16 edition's page (org.sixteen.screen/2, and /1 for older hosts): the pattern editor at 780 x 285, with the
// voice and sequencer controls in banks that match the remote-controls pages the six encoders follow. Built only with
// PSYCHIC_SP16. Everything here runs on the host's main thread; the page reads the parameters and the sequencers'
// heads through the same atomics as the MPC page (ScreenFeed).
#pragma once

#include "params.h"
#include "screen.h"

#include <clap/clap.h>
#include <sixteen/screen.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace psychic
{
namespace sp16
{
struct Canvas;
}

// What an input asks of the plug-in, in order: a drag's gesture and values, or a button's press.
struct Sp16Edit
{
    enum Kind : uint8_t { begin, change, end, press };
    Kind kind;
    uint32_t id;
    float value;
};
struct Sp16Edits
{
    static constexpr int capacity = 8 * 3; // a fast stroke can cross all eight CVs in one event
    Sp16Edit list[capacity] {};
    int count = 0;
    void add (Sp16Edit::Kind kind, uint32_t id, float value = 0.0f)
    {
        if (count < capacity) list[count++] = { kind, id, value };
    }
};

class ScreenSp16
{
  public:
    static constexpr int width = SIXTEEN_SCREEN_DEFAULT_WIDTH, height = SIXTEEN_SCREEN_DEFAULT_HEIGHT;
    static constexpr uint32_t pageCount = 12;
    // The remote-controls pages: every parameter but the buttons, six to a page, in slots 1 to 6.
    static bool remotePage (uint32_t index, clap_remote_controls_page_t* page);
    static constexpr clap_id pageId (uint32_t index) { return index + 1; }

    ScreenSp16 (const std::atomic<float>* values, const ScreenFeed& feed, const std::atomic<bool>& playing)
        : values (values), feed (feed), playing (playing) {}

    void open (int w, int h);
    void close (Sp16Edits& out); // a drag still open ends here
    // A state or preset loaded under a still-moving finger: end the drag (its gesture goes out through
    // `out`) so the next MOVE cannot recompute from the pre-load origin over the loaded values.
    void cancelDrag (Sp16Edits& out);
    bool touch (int phase, int x, int y, Sp16Edits& out);
    bool turn (int delta, Sp16Edits& out);
    bool push (Sp16Edits& out);
    bool dragging() const { return drag != Drag::none; }
    // Paints what changed since the last render (everything when forced) and lists it in rects.
    uint32_t render (uint32_t* pixels, int w, int h, int stride, uint32_t nowMs, bool force, sixteen_screen_rect_t* rects,
                     uint32_t maxRects);
    // For the timer: whether a render now would move the orbit, a hit's flash or a button's flash.
    bool animationDue () const;
    uint32_t page () const; // the remote-controls page the encoders should follow
    void knobs (uint32_t ids[6], char* tab, size_t size) const;
    void setMemory (const std::array<float, seqStateCount>& saved, bool full);

  private:
    enum Region { header, eye, regionMax = 16 };
    enum class Drag : uint8_t { none, slot, cell, bit, draw, compare };
    struct Shown
    {
        uint64_t signature = 0;
        bool valid = false;
    };

    const std::atomic<float>* values;
    const ScreenFeed& feed;
    const std::atomic<bool>& playing;

    // Where the player is.
    int tab = 0, bank[3] {}, selection = 0;
    // The touch: what it holds, where it went down, which way it moves, and whether the host has heard its gesture.
    Drag drag = Drag::none;
    int slot = -1, bitIndex = -1, originX = 0, originY = 0, axis = 0;
    uint32_t dragId = CLAP_INVALID_ID;
    float originValue = 0.0f, lastSent = 0.0f;
    bool flow = false, drawMode = false, onGate = false, gesture = false, cancelled = false;
    int pressed = -1;
    bool pressPending = false;
    uint32_t pressedAt = 0;

    // What the last render showed.
    std::array<float, ParamId::count> live {};
    std::array<float, seqStateCount> memory {};
    bool haveMemory = false, painted = false;
    int canvasW = width, canvasH = height, shownTab = -1;
    uint32_t heads = 0, hits[2] {}, hitAt[2] {}, shownNow = 0, shownSteady = 0;
    float heldCv[2] {}, shift[2] {};
    int meters[2] {};
    int flash[2] {}, ringFrame = 0, buttonLevel = 0;
    bool spinning = false;
    uint64_t lastOrbitClock = 0;
    uint32_t orbitAnchor = 0;
    Shown shown[regionMax];

    float current (uint32_t id) const;
    int head (int s, bool write) const { return int ((heads >> (10 * s + (write ? 5 : 0))) & 31); }
    float saved (uint32_t id) const { return memory[(size_t) seqStateIndex (id)]; }
    bool comparing() const { return drag == Drag::compare && haveMemory && ! cancelled; }
    float plotted (uint32_t id) const { return comparing() ? saved (id) : live[id]; }
    bool cellChanged (int cell) const;
    int loopSource (int cell) const;
    int orbitAt (uint32_t now, uint64_t clock, bool moving) const;
    int flashAt (int s, uint32_t now, uint32_t serial) const;
    int buttonAt (uint32_t now) const;
    void finish (Sp16Edits& out);
    void drawTo (int x, int y, Sp16Edits& out);
    void move (int x, int y, Sp16Edits& out);
    void sendValue (uint32_t id, float value, Sp16Edits& out);
    void standalone (uint32_t id, float value, Sp16Edits& out);
    bool touchPattern (int x, int y, Sp16Edits& out);
    bool touchBank (int x, int y);
    bool touchFlow (int x, int y);
    int meter (int s) const;
    void paintFlowLane (const sp16::Canvas& c, int s) const;
    void paintFlowEg (const sp16::Canvas& c) const;
    void paintFlowAudio (const sp16::Canvas& c) const;
    void paintHeader (const sp16::Canvas& c) const;
    void paintLanes (const sp16::Canvas& c) const;
    void paintReadout (const sp16::Canvas& c) const;
    void paintColumn (const sp16::Canvas& c, int k) const;
    void paintButtons (const sp16::Canvas& c) const;
    void paintChips (const sp16::Canvas& c) const;
    void paintSlot (const sp16::Canvas& c, int s) const;
};
} // namespace psychic
