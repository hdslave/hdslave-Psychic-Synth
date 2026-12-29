// The SP-16 edition's page (org.sixteen.screen/2 and /1), its remote-control pages and its timer, checked against the
// built .clap by a small host. Nothing here links the plug-in's code; the layout header is shared so that a touch lands
// where a player's finger would. Run under qemu-arm for the unit build (make sp16-test).
//   sp16 Psychic-sp16.clap OUT_FOLDER     (writes pictures of the page into OUT_FOLDER as PNG files)
#include "../src/params.h"
#include "png.h"
#include "ui/sp16_layout.h"

#include <clap/clap.h>
#include <sixteen/screen-v1.h>
#include <sixteen/screen.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unistd.h>
#include <vector>

namespace
{
using namespace psychic;
namespace L = psychic::sp16::layout;

int failures = 0, checks = 0;
#define CHECK(c) do { ++checks; if (! (c)) { ++failures; std::printf ("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

const clap_plugin_factory* factory = nullptr;
std::string folder;

// The host side. Every call the plug-in makes is counted; `offer` decides which extensions this host has.
struct HostLog
{
    int redraws = 0, marks = 0, rescans = 0, flushRequests = 0, processRequests = 0, callbacks = 0;
    std::vector<clap_id> suggested;
    std::map<clap_id, uint32_t> timers; // registered and not yet unregistered: id, period
    int badUnregister = 0;
    clap_id nextTimer = 70;
    struct Offer
    {
        bool screen = true, timer = true, remote = true, state = true, params = true;
    } offer;
};
HostLog hostLog;

// The page the plug-in last suggested, or none.
clap_id lastSuggested() { return hostLog.suggested.empty() ? CLAP_INVALID_ID : hostLog.suggested.back(); }

void resetLog (HostLog::Offer offer = {})
{
    hostLog = {};
    hostLog.offer = offer;
}

const void* hostExtension (const clap_host*, const char* id)
{
    static const clap_host_log log { [] (const clap_host*, clap_log_severity s, const char* m) { std::printf ("  [plug-in log %d] %s\n", (int) s, m); } };
    static const clap_host_params params { [] (const clap_host*, clap_param_rescan_flags f) { hostLog.rescans += (f & CLAP_PARAM_RESCAN_VALUES) != 0; },
                                           [] (const clap_host*, clap_id, clap_param_clear_flags) {},
                                           [] (const clap_host*) { ++hostLog.flushRequests; } };
    static const clap_host_state state { [] (const clap_host*) { ++hostLog.marks; } };
    static const clap_host_remote_controls remote { [] (const clap_host*) {}, [] (const clap_host*, clap_id page) { hostLog.suggested.push_back (page); } };
    static const sixteen_host_screen_t screen { sizeof (sixteen_host_screen_t), SIXTEEN_SCREEN_VERSION, [] (const void*) { ++hostLog.redraws; } };
    static const clap_host_timer_support timer {
        [] (const clap_host*, uint32_t period, clap_id* id) {
            *id = hostLog.nextTimer++;
            hostLog.timers[*id] = period;
            return true;
        },
        [] (const clap_host*, clap_id id) {
            if (! hostLog.timers.erase (id)) ++hostLog.badUnregister;
            return true;
        },
    };
    if (std::strcmp (id, CLAP_EXT_LOG) == 0) return &log;
    if (hostLog.offer.params && std::strcmp (id, CLAP_EXT_PARAMS) == 0) return &params;
    if (hostLog.offer.state && std::strcmp (id, CLAP_EXT_STATE) == 0) return &state;
    if (hostLog.offer.remote && std::strcmp (id, CLAP_EXT_REMOTE_CONTROLS) == 0) return &remote;
    if (hostLog.offer.screen && std::strcmp (id, SIXTEEN_EXT_SCREEN_HOST) == 0) return &screen;
    if (hostLog.offer.timer && std::strcmp (id, CLAP_EXT_TIMER_SUPPORT) == 0) return &timer;
    return nullptr;
}

const clap_host host {
    CLAP_VERSION, nullptr, "Psychic SP-16 test host", "tests", "", "1", hostExtension,
    [] (const clap_host*) {}, [] (const clap_host*) { ++hostLog.processRequests; }, [] (const clap_host*) { ++hostLog.callbacks; },
};

// What the plug-in tells the host: values, and gestures around them. A gesture begun twice, or ended without a begin,
// counts as unbalanced.
struct Out
{
    struct Event
    {
        uint16_t type;
        clap_id id;
        double value;
        bool inGesture;
    };
    std::vector<Event> list;
    std::set<clap_id> open;
    int unbalanced = 0;
    bool blockBegin = false;
    clap_output_events events { this, [] (const clap_output_events* o, const clap_event_header* h) {
        auto& self = *static_cast<Out*> (o->ctx);
        if (self.blockBegin && h->type == CLAP_EVENT_PARAM_GESTURE_BEGIN) return false;
        if (h->space_id != CLAP_CORE_EVENT_SPACE_ID) return true;
        if (h->type == CLAP_EVENT_PARAM_VALUE)
        {
            const auto* v = reinterpret_cast<const clap_event_param_value*> (h);
            self.list.push_back ({ h->type, v->param_id, v->value, self.open.count (v->param_id) != 0 });
        }
        else if (h->type == CLAP_EVENT_PARAM_GESTURE_BEGIN || h->type == CLAP_EVENT_PARAM_GESTURE_END)
        {
            const auto* g = reinterpret_cast<const clap_event_param_gesture*> (h);
            if (h->type == CLAP_EVENT_PARAM_GESTURE_BEGIN ? ! self.open.insert (g->param_id).second : ! self.open.erase (g->param_id))
                ++self.unbalanced;
            self.list.push_back ({ h->type, g->param_id, 0.0, false });
        }
        return true;
    } };
    int count (uint16_t type, clap_id id = CLAP_INVALID_ID) const
    {
        return (int) std::count_if (list.begin(), list.end(), [&] (const Event& e) { return e.type == type && (id == CLAP_INVALID_ID || e.id == id); });
    }
    int gestures() const { return count (CLAP_EVENT_PARAM_GESTURE_BEGIN) + count (CLAP_EVENT_PARAM_GESTURE_END); }
    // A finished edit of one parameter: begin, its values inside the gesture, end; and nothing else.
    bool oneGesture (clap_id id) const
    {
        if (list.size() < 3 || list.front().type != CLAP_EVENT_PARAM_GESTURE_BEGIN || list.back().type != CLAP_EVENT_PARAM_GESTURE_END)
            return false;
        for (const auto& e : list)
            if (e.id != id || (e.type == CLAP_EVENT_PARAM_VALUE && ! e.inGesture))
                return false;
        return count (CLAP_EVENT_PARAM_GESTURE_BEGIN) == 1 && count (CLAP_EVENT_PARAM_GESTURE_END) == 1 && open.empty() && ! unbalanced;
    }
};

struct Stream
{
    std::vector<uint8_t> bytes;
    size_t at = 0;
    clap_ostream out { this, [] (const clap_ostream* s, const void* b, uint64_t n) -> int64_t {
        auto& self = *static_cast<Stream*> (s->ctx);
        self.bytes.insert (self.bytes.end(), (const uint8_t*) b, (const uint8_t*) b + n);
        return (int64_t) n;
    } };
    clap_istream in { this, [] (const clap_istream* s, void* b, uint64_t n) -> int64_t {
        auto& self = *static_cast<Stream*> (s->ctx);
        const size_t take = std::min<size_t> ((size_t) n, self.bytes.size() - self.at);
        std::memcpy (b, self.bytes.data() + self.at, take);
        self.at += take;
        return (int64_t) take;
    } };
};

struct Surface
{
    static constexpr uint32_t canary = 0x12345678u;
    int w, h, stride;
    std::vector<uint32_t> px; // two rows of canary below the canvas, and the rest of each row up to stride
    explicit Surface (int w = L::width, int h = L::height, int pad = 7) : w (w), h (h), stride (w + pad), px ((size_t) stride * (size_t) (h + 2), canary) {}
    sixteen_screen_surface_t view (uint32_t now)
    {
        return { sizeof (sixteen_screen_surface_t), SIXTEEN_SCREEN_VERSION, px.data(), (uint16_t) w, (uint16_t) h, (uint16_t) stride, 0, now };
    }
    bool outsideIntact() const
    {
        for (int y = 0; y < h + 2; ++y)
            for (int x = y < h ? w : 0; x < stride; ++x)
                if (px[(size_t) (y * stride + x)] != canary) return false;
        return true;
    }
    bool untouched() const { return std::all_of (px.begin(), px.end(), [] (uint32_t p) { return p == canary; }); }
    bool opaque() const
    {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (px[(size_t) (y * stride + x)] >> 24 != 0xff) return false;
        return true;
    }
    bool sameCanvas (const Surface& o) const
    {
        for (int y = 0; y < h; ++y)
            if (! std::equal (px.begin() + y * stride, px.begin() + y * stride + w, o.px.begin() + y * o.stride)) return false;
        return true;
    }
};

// One instance of the plug-in, active, with the host above.
struct Inst
{
    const clap_plugin* p = nullptr;
    const clap_plugin_params* params = nullptr;
    const clap_plugin_state* state = nullptr;
    const sixteen_plugin_screen_t* screen = nullptr;
    const sixteen_plugin_screen_v1_t* v1 = nullptr;
    const clap_plugin_remote_controls* remote = nullptr;
    const clap_plugin_timer_support* timer = nullptr;
    Out out;
    double beats = 0.0;

    Inst()
    {
        p = factory->create_plugin (factory, &host, "com.hdslave.psychic");
        CHECK (p != nullptr && p->init (p));
        params = static_cast<const clap_plugin_params*> (p->get_extension (p, CLAP_EXT_PARAMS));
        state = static_cast<const clap_plugin_state*> (p->get_extension (p, CLAP_EXT_STATE));
        screen = static_cast<const sixteen_plugin_screen_t*> (p->get_extension (p, SIXTEEN_EXT_SCREEN));
        v1 = static_cast<const sixteen_plugin_screen_v1_t*> (p->get_extension (p, SIXTEEN_EXT_SCREEN_V1));
        remote = static_cast<const clap_plugin_remote_controls*> (p->get_extension (p, CLAP_EXT_REMOTE_CONTROLS));
        timer = static_cast<const clap_plugin_timer_support*> (p->get_extension (p, CLAP_EXT_TIMER_SUPPORT));
        CHECK (params && state && screen && v1 && remote && timer);
        CHECK (p->activate (p, 44100.0, 1, 256));
        CHECK (p->start_processing (p));
    }
    ~Inst()
    {
        p->stop_processing (p);
        p->deactivate (p);
        p->destroy (p);
    }
    Inst (const Inst&) = delete;
    Inst& operator= (const Inst&) = delete;

    void block (bool playing = false, uint32_t frames = 64)
    {
        float l[256] {}, r[256] {};
        float* channels[2] = { l, r };
        clap_audio_buffer output {};
        output.data32 = channels;
        output.channel_count = 2;
        clap_event_transport t {};
        t.header = { sizeof (t), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0 };
        t.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_HAS_TIME_SIGNATURE
                | (playing ? (uint32_t) CLAP_TRANSPORT_IS_PLAYING : 0u);
        t.tempo = 120.0;
        t.song_pos_beats = (clap_beattime) std::llround (beats * (double) CLAP_BEATTIME_FACTOR);
        t.tsig_num = t.tsig_denom = 4;
        const clap_input_events none { nullptr, [] (const clap_input_events*) { return 0u; },
                                       [] (const clap_input_events*, uint32_t) -> const clap_event_header* { return nullptr; } };
        clap_process run {};
        run.steady_time = -1;
        run.frames_count = frames;
        run.transport = &t;
        run.audio_outputs = &output;
        run.audio_outputs_count = 1;
        run.in_events = &none;
        run.out_events = &out.events;
        CHECK (p->process (p, &run) != CLAP_PROCESS_ERROR);
        if (playing) beats += frames / 44100.0 * 2.0;
    }
    // The host's flush with values of its own (none: the page's queued edits alone).
    void flush (std::vector<std::pair<clap_id, double>> sets = {})
    {
        std::vector<clap_event_param_value> events;
        for (auto [id, value] : sets)
        {
            clap_event_param_value v {};
            v.header = { sizeof (v), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
            v.param_id = id;
            v.note_id = v.port_index = v.channel = v.key = -1;
            v.value = value;
            events.push_back (v);
        }
        const clap_input_events in { &events, [] (const clap_input_events* e) { return (uint32_t) static_cast<std::vector<clap_event_param_value>*> (e->ctx)->size(); },
                                     [] (const clap_input_events* e, uint32_t i) -> const clap_event_header* {
                                         return &(*static_cast<std::vector<clap_event_param_value>*> (e->ctx))[i].header;
                                     } };
        params->flush (p, &in, &out.events);
    }
    double get (clap_id id)
    {
        double v = -99.0;
        CHECK (params->get_value (p, id, &v));
        return v;
    }
    std::vector<double> snapshot()
    {
        std::vector<double> all;
        for (uint32_t i = 0; i < paramCount; ++i) all.push_back (get (paramTable[i].id));
        return all;
    }
    bool touch (int phase, int x, int y) { return screen->touch (p, phase, x, y); }
    // A tap: the DOWN is used; its UP only when it finishes something (an edit), so its answer is not checked here.
    void tap (int x, int y)
    {
        CHECK (touch (SIXTEEN_TOUCH_DOWN, x, y));
        touch (SIXTEEN_TOUCH_UP, x, y);
    }
    void drag (int x, int y, int dx, int dy, int steps = 4)
    {
        CHECK (touch (SIXTEEN_TOUCH_DOWN, x, y));
        for (int s = 1; s <= steps; ++s) CHECK (touch (SIXTEEN_TOUCH_MOVE, x + dx * s / steps, y + dy * s / steps));
        CHECK (touch (SIXTEEN_TOUCH_UP, x + dx, y + dy));
    }
    void open (uint16_t w = L::width, uint16_t h = L::height) { screen->on_open (p, w, h); }
    void close() { screen->on_close (p); }
    void showTab (int t) { tap (L::tabX + t * L::tabPitch + L::tabW / 2, L::tabY + L::tabH / 2); }
    // Remote page `index` as a bank: VOICE has pages 0-4, SEQ pages 5-11.
    void showPage (uint32_t index)
    {
        const int t = index < 5 ? 1 : 2, bank = int (index < 5 ? index : index - 5), n = t == 1 ? 5 : 7, pitch = L::chipPitch (n);
        showTab (t);
        tap (L::chipX0 + bank * pitch + (pitch - L::chipGap) / 2, L::chipY + L::chipH / 2);
    }
    uint32_t render (Surface& s, bool force, std::vector<sixteen_screen_rect_t>& rects, uint32_t max = SIXTEEN_SCREEN_MAX_DIRTY, uint32_t now = 1000)
    {
        rects.assign (SIXTEEN_SCREEN_MAX_DIRTY, sixteen_screen_rect_t { -1, -1, 0, 0 });
        const auto view = s.view (now);
        const uint32_t n = screen->render (p, &view, force, rects.data(), max);
        rects.resize (std::min<uint32_t> (n, SIXTEEN_SCREEN_MAX_DIRTY));
        return n;
    }
    std::vector<uint8_t> save()
    {
        Stream s;
        CHECK (state->save (p, &s.out));
        return s.bytes;
    }
    void load (const std::vector<uint8_t>& bytes)
    {
        Stream s;
        s.bytes = bytes;
        CHECK (state->load (p, &s.in));
    }
};

const Param& param (clap_id id) { return paramTable[paramIndex (id)]; }
int cellX (int cell) { return L::column (cell % 8); }
int cellY (int cell) { return L::lane (cell / 8); }
clap_id cvOf (int cell) { return (cell < 8 ? ParamId::cv1First : ParamId::cv2First) + clap_id (cell % 8); }
clap_id bitsOf (int cell) { return cell < 8 ? ParamId::bits1 : ParamId::bits2; }
int buttonX (int i) { return L::buttonX0 + i * L::buttonPitch + L::buttonW / 2; }
constexpr int buttonY = L::buttonY + L::buttonH / 2;
constexpr clap_id buttonIds[L::buttonCount] = { ParamId::trigger, ParamId::advance, ParamId::reset, ParamId::bitFlip1, ParamId::bitShift1,
                                                ParamId::bitFlip2, ParamId::bitShift2, ParamId::save, ParamId::recall };

std::vector<clap_id> changedIds (const std::vector<double>& before, const std::vector<double>& after)
{
    std::vector<clap_id> ids;
    for (uint32_t i = 0; i < paramCount; ++i)
        if (before[i] != after[i]) ids.push_back (paramTable[i].id);
    return ids;
}

// The tests -----------------------------------------------------------------------------------------------------------

void testDescriptorAndExtensions()
{
    resetLog();
    CHECK (factory->get_plugin_count (factory) == 1);
    const auto* d = factory->get_plugin_descriptor (factory, 0);
    CHECK (d && std::strcmp (d->id, "com.hdslave.psychic") == 0);
    CHECK (d && std::strcmp (d->version, "0.3.5-sp16.2") == 0);
    Inst i;
    CHECK (i.screen->struct_size >= sizeof (sixteen_plugin_screen_t) && i.screen->version == SIXTEEN_SCREEN_VERSION);
    CHECK (i.p->get_extension (i.p, CLAP_EXT_REMOTE_CONTROLS_COMPAT) == i.remote);
    uint16_t w = 0, h = 0;
    CHECK (i.screen->preferred_size && i.screen->preferred_size (i.p, &w, &h) && w == 780 && h == 285);
    CHECK (i.v1->knobs && i.v1->render && i.v1->touch && i.v1->selector_turn && i.v1->selector_push);
}

// All 12 banks have six distinct labelled controls. Only clock, range and length have shortcuts.
void testRemotePages()
{
    resetLog();
    Inst i;
    const uint32_t n = i.remote->count (i.p);
    CHECK (n == 12);
    std::map<clap_id, int> seen;
    std::set<clap_id> pageIds;
    for (uint32_t k = 0; k < n; ++k)
    {
        clap_remote_controls_page page;
        std::memset (&page, 0x5a, sizeof (page));
        CHECK (i.remote->get (i.p, k, &page));
        CHECK (page.page_id != CLAP_INVALID_ID && pageIds.insert (page.page_id).second);
        CHECK (page.page_name[0] != 0 && std::strlen (page.page_name) < sizeof (page.page_name));
        CHECK (page.section_name[0] != 0 && std::strlen (page.section_name) < sizeof (page.section_name));
        CHECK (! page.is_for_preset);
        std::set<clap_id> inPage;
        int used = 0;
        for (int s = 0; s < CLAP_REMOTE_CONTROLS_COUNT; ++s)
        {
            const clap_id id = page.param_ids[s];
            if (s >= 6) CHECK (id == CLAP_INVALID_ID);
            if (id == CLAP_INVALID_ID) continue;
            ++used;
            CHECK (paramIndex (id) >= 0);
            if (paramIndex (id) < 0) continue;
            CHECK (param (id).kind != Kind::button);
            CHECK (inPage.insert (id).second);
            clap_param_info pi {};
            CHECK (i.params->get_info (i.p, uint32_t (paramIndex (id)), &pi));
            CHECK (pi.id == id && pi.name[0] && std::strcmp (pi.name, param (id).name) == 0);
            ++seen[id];
        }
        CHECK (used == 6);
        if (k == 6 || k == 7)
            CHECK (page.param_ids[5] == (k == 6 ? ParamId::clockDiv : ParamId::clock2));
        if (k >= 8)
        {
            CHECK (page.param_ids[4] == (k < 10 ? ParamId::cvRange1 : ParamId::cvRange2));
            CHECK (page.param_ids[5] == (k < 10 ? ParamId::length1 : ParamId::length2));
        }
    }
    clap_remote_controls_page page {};
    CHECK (! i.remote->get (i.p, n, &page));
    for (uint32_t k = 0; k < paramCount; ++k)
    {
        const auto& p = paramTable[k];
        if (p.kind == Kind::button) CHECK (seen.count (p.id) == 0);
        else
        {
            using namespace ParamId;
            const int expected = p.id == clockDiv || p.id == clock2 ? 2 :
                                 p.id == cvRange1 || p.id == cvRange2 || p.id == length1 || p.id == length2 ? 3 : 1;
            CHECK (seen[p.id] == expected);
        }
    }
}

// The banks show the remote pages, the encoders follow them (suggest_page and v1's knobs), and the selector moves.
void testNavigation()
{
    resetLog();
    Inst i;
    i.open();
    CHECK (lastSuggested() == 9); // the pattern's encoders: A 1-4
    for (uint32_t k = 0; k < 12; ++k)
    {
        clap_remote_controls_page page {};
        CHECK (i.remote->get (i.p, k, &page));
        i.showPage (k);
        CHECK (lastSuggested() == page.page_id);
        uint32_t ids[6];
        char tab[SIXTEEN_SCREEN_V1_TAB_NAME_SIZE];
        std::memset (tab, 'x', sizeof (tab));
        CHECK (i.v1->knobs (i.p, ids, tab));
        CHECK (std::equal (ids, ids + 6, page.param_ids));
        CHECK (std::memchr (tab, 0, sizeof (tab)) != nullptr && std::strstr (tab, page.page_name) != nullptr);
    }
    // Selector: on a bank tab it moves through the banks; push goes to the next tab.
    i.showPage (5);
    i.showPage (0);
    hostLog.suggested.clear();
    i.tap (L::chipX0 + 5, L::chipY + L::chipH / 2);
    CHECK (hostLog.suggested.size() == 1 && lastSuggested() == 1);
    hostLog.suggested.clear();
    CHECK (i.screen->selector_turn (i.p, 1));
    CHECK (lastSuggested() == 2);
    CHECK (i.screen->selector_turn (i.p, -2)); // wraps to EG/OUT
    CHECK (lastSuggested() == 5);
    CHECK (! i.screen->selector_turn (i.p, 0));
    CHECK (i.screen->selector_push (i.p)); // to SEQ, its first bank
    CHECK (lastSuggested() == 6);
    CHECK (i.screen->selector_push (i.p)); // to the pattern
    CHECK (lastSuggested() == 9);
    // On the pattern it moves the selected cell; the encoders follow its group of four.
    const size_t before = hostLog.suggested.size();
    for (int n = 0; n < 3; ++n) CHECK (i.screen->selector_turn (i.p, 1));
    CHECK (hostLog.suggested.size() == before); // still A 1-4: not suggested again
    CHECK (i.screen->selector_turn (i.p, 1));
    CHECK (lastSuggested() == 10);
    CHECK (i.screen->selector_turn (i.p, -5)); // cell 15: B 5-8
    CHECK (lastSuggested() == 12);
    CHECK (i.out.list.empty());
    // A touch outside every control is not used.
    CHECK (! i.touch (SIXTEEN_TOUCH_DOWN, 2, 2));
    CHECK (! i.touch (SIXTEEN_TOUCH_UP, 2, 2));
    i.close();
}

// A drag on each control strip of each bank changes that parameter alone, in one gesture; a tap on a stepped strip
// steps it; a tap on a bit toggles that bit. The host hears mark_dirty once the edit is finished, not before.
void testBankEdits()
{
    for (uint32_t k = 0; k < 12; ++k)
    {
        resetLog();
        Inst i;
        i.open();
        clap_remote_controls_page page {};
        CHECK (i.remote->get (i.p, k, &page));
        i.showPage (k);
        for (int s = 0; s < 6; ++s)
        {
            const clap_id id = page.param_ids[s];
            CHECK (id != CLAP_INVALID_ID);
            if (id == CLAP_INVALID_ID) continue;
            const Param& info = param (id);
            const int x = L::slotCentre (s), y = L::slotY0 + L::slotH / 2;
            if (info.unit == Unit::bits)
            {
                for (int b = 0; b < 8; ++b)
                {
                    const auto before = i.snapshot();
                    const int marks = hostLog.marks;
                    i.out.list.clear();
                    i.tap (L::bitX (s, b) + L::bitW / 2, L::bitY (b) + L::bitH / 2);
                    CHECK (hostLog.marks == marks + 1);
                    i.flush();
                    const auto after = i.snapshot();
                    CHECK (changedIds (before, after) == std::vector<clap_id> { id });
                    CHECK ((int) after[(size_t) paramIndex (id)] == ((int) before[(size_t) paramIndex (id)] ^ (1 << b)));
                    CHECK (i.out.oneGesture (id));
                }
                // A drag across the strip is no edit.
                const auto before = i.snapshot();
                i.out.list.clear();
                i.drag (x, L::slotY0 + 10, 0, 60);
                i.flush();
                CHECK (i.snapshot() == before && i.out.list.empty());
                continue;
            }
            const double was = i.get (id);
            const int dy = was >= info.max ? 40 : -40; // up raises
            const auto before = i.snapshot();
            const int marks = hostLog.marks, rescans = hostLog.rescans;
            i.out.list.clear();
            CHECK (i.touch (SIXTEEN_TOUCH_DOWN, x, y));
            for (int m = 1; m <= 4; ++m) CHECK (i.touch (SIXTEEN_TOUCH_MOVE, x + m, y + dy * m / 4));
            CHECK (hostLog.marks == marks); // not finished yet
            CHECK (hostLog.rescans > rescans); // the host's view of the value follows the finger
            CHECK (i.touch (SIXTEEN_TOUCH_UP, x + 4, y + dy));
            CHECK (hostLog.marks == marks + 1);
            CHECK (i.out.list.empty()); // nothing reaches the host before its next flush or block
            i.flush();
            const auto after = i.snapshot();
            CHECK (changedIds (before, after) == std::vector<clap_id> { id });
            const double now = after[(size_t) paramIndex (id)];
            CHECK (dy < 0 ? now > was : now < was);
            CHECK (i.out.oneGesture (id));
            if (! i.out.oneGesture (id) || changedIds (before, after) != std::vector<clap_id> { id })
                std::printf ("  page %u slot %d (%s): %zu events\n", k, s, info.name, i.out.list.size());
            if (info.kind != Kind::continuous)
            {
                // A tap steps a stepped strip, wrapping at its end.
                const double from = i.get (id);
                const auto before2 = i.snapshot();
                i.out.list.clear();
                i.tap (x, y);
                i.flush();
                CHECK (changedIds (before2, i.snapshot()) == std::vector<clap_id> { id });
                CHECK (i.get (id) == (from + 1.0 > info.max ? info.min : from + 1.0));
                CHECK (i.out.oneGesture (id));
            }
            else
            {
                // A tap on a continuous strip changes nothing.
                const auto before2 = i.snapshot();
                const int marks2 = hostLog.marks;
                i.out.list.clear();
                i.tap (x, y);
                i.flush();
                CHECK (i.snapshot() == before2 && i.out.list.empty() && hostLog.marks == marks2);
            }
        }
        i.close();
        CHECK (hostLog.timers.empty() && ! hostLog.badUnregister);
    }
}

// The pattern: each cell's voltage by a vertical drag, its gate by a tap on its pad, the selection by a tap
// on the graph or the selector, the gate of the selected cell by the selector's push, and the nine buttons.
void testPatternEdits()
{
    resetLog();
    Inst i;
    i.open();
    for (int cell = 0; cell < 16; ++cell)
    {
        const clap_id cv = cvOf (cell), bits = bitsOf (cell);
        const int x = cellX (cell), y = cellY (cell) + L::laneH / 2;
        // Voltage: up raises it, a sideways drag does nothing.
        auto before = i.snapshot();
        const double was = i.get (cv);
        int marks = hostLog.marks;
        i.out.list.clear();
        i.drag (x + 60, y, 0, was >= 1.0 ? 40 : -40);
        CHECK (hostLog.marks == marks + 1);
        CHECK (lastSuggested() == 9 + clap_id (cell / 4));
        i.flush();
        auto after = i.snapshot();
        CHECK (changedIds (before, after) == std::vector<clap_id> { cv });
        CHECK (was >= 1.0 ? i.get (cv) < was : i.get (cv) > was);
        CHECK (i.out.oneGesture (cv));
        before = after;
        i.out.list.clear();
        i.drag (x + 60, y, 50, 0);
        i.flush();
        CHECK (i.snapshot() == before && i.out.list.empty());
        // Gate: a tap on the pad.
        marks = hostLog.marks;
        i.tap (x + L::columnPitch / 2, cellY (cell) + L::gateY + L::gateH / 2);
        CHECK (hostLog.marks == marks + 1);
        i.flush();
        after = i.snapshot();
        CHECK (changedIds (before, after) == std::vector<clap_id> { bits });
        CHECK ((int) i.get (bits) == ((int) before[(size_t) paramIndex (bits)] ^ (1 << (cell % 8))));
        CHECK (i.out.oneGesture (bits));
    }
    // A tap on the graph selects its cell: no edit.
    for (int cell : { 13, 2, 7 })
    {
        const auto before = i.snapshot();
        const int marks = hostLog.marks;
        i.out.list.clear();
        i.tap (cellX (cell) + L::columnPitch / 2, cellY (cell) + L::zeroY);
        i.flush();
        CHECK (i.snapshot() == before && i.out.list.empty() && hostLog.marks == marks);
        CHECK (lastSuggested() == 9 + clap_id (cell / 4));
        // The selector's push flips the selected cell's gate.
        CHECK (i.screen->selector_push (i.p));
        i.flush();
        CHECK (changedIds (before, i.snapshot()) == std::vector<clap_id> { bitsOf (cell) });
        CHECK (i.out.oneGesture (bitsOf (cell)));
    }
    // The buttons are pressed, never dragged: the press reaches the audio side, which releases the button; no gesture.
    for (int b = 0; b < L::buttonCount; ++b)
    {
        i.out.list.clear();
        const int marks = hostLog.marks;
        i.tap (buttonX (b), buttonY);
        CHECK (hostLog.marks == marks + 1);
        i.flush(); // a press waits for a block
        CHECK (i.out.count (CLAP_EVENT_PARAM_VALUE, buttonIds[b]) == 0);
        i.block();
        CHECK (i.out.count (CLAP_EVENT_PARAM_VALUE, buttonIds[b]) == 1);
        CHECK (i.out.gestures() == 0 && i.out.open.empty());
    }
    // A press and a drag on a button do nothing more than the press.
    i.out.list.clear();
    CHECK (i.touch (SIXTEEN_TOUCH_DOWN, buttonX (0), buttonY));
    CHECK (! i.touch (SIXTEEN_TOUCH_MOVE, buttonX (0), buttonY - 60));
    CHECK (! i.touch (SIXTEEN_TOUCH_UP, buttonX (0), buttonY - 60));
    i.block();
    CHECK (i.out.count (CLAP_EVENT_PARAM_VALUE, ParamId::trigger) == 1 && i.out.gestures() == 0);
    i.close();
}

// Exercise the gestures through CLAP, including a complete lane between two touch samples.
void testPatternTools()
{
    resetLog();
    Inst i;
    i.open();
    const auto initial = i.snapshot();
    const auto state = i.save();
    constexpr int draw = L::readX + 3 * L::readW / 4, edit = L::readX + L::readW / 4;
    constexpr int mode = L::modeY + L::modeH / 2;
    constexpr int start = L::column (0) + L::columnPitch / 2, end = start + 7 * L::columnPitch;
    constexpr int top = L::lane (0) + L::zeroY - L::excursion, bottom = top + 2 * L::excursion;
    i.tap (draw, mode);
    CHECK (i.touch (SIXTEEN_TOUCH_DOWN, start, top));
    CHECK (i.touch (SIXTEEN_TOUCH_UP, end, bottom));
    i.flush();
    CHECK (lastSuggested() == 10);
    CHECK (i.out.gestures() == 16 && i.out.open.empty() && ! i.out.unbalanced);
    CHECK (changedIds (initial, i.snapshot()).size() == 8);
    for (int k = 0; k < 8; ++k)
    {
        CHECK (std::abs (i.get (cvOf (k)) - (1.0 - 2.0 * k / 7)) < 1e-6);
        CHECK (i.out.count (CLAP_EVENT_PARAM_VALUE, cvOf (k)) == 1);
    }
    for (const auto& e : i.out.list)
        if (e.type == CLAP_EVENT_PARAM_VALUE) CHECK (e.inGesture);

    // Reverse direction, leave both edges and cross the other lane: the stroke stays on B.
    i.out.list.clear();
    const auto ramp = i.snapshot();
    CHECK (i.touch (SIXTEEN_TOUCH_DOWN, end, bottom + L::lanePitch));
    CHECK (i.touch (SIXTEEN_TOUCH_MOVE, -20, top));
    CHECK (i.touch (SIXTEEN_TOUCH_UP, -20, top));
    i.flush();
    CHECK (lastSuggested() == 11 && i.out.gestures() == 16 && i.out.open.empty() && ! i.out.unbalanced);
    CHECK (changedIds (ramp, i.snapshot()).size() == 8);
    for (int k = 0; k < 8; ++k)
        CHECK (std::abs (i.get (cvOf (8 + k)) - i.get (cvOf (k))) < 1e-6);

    // In DRAW a gate stays a gate. A swipe starting there cannot paint or toggle it.
    const auto both = i.snapshot();
    i.drag (start, L::lane (0) + L::gateY + 8, 100, -70);
    i.flush();
    CHECK (i.snapshot() == both);
    i.tap (start, L::lane (0) + L::gateY + 8);
    i.flush();
    CHECK (changedIds (both, i.snapshot()) == std::vector<clap_id> { bitsOf (0) });

    // DRAW is armed but the finger is up. A load must protect the new pattern from the next tap.
    i.load (state);
    i.flush();
    i.out.list.clear();
    i.tap (start, top);
    i.flush();
    CHECK (i.snapshot() == initial && i.out.gestures() == 0);
    i.tap (edit, mode);
    i.tap (draw, mode);

    // Loading a project cancels drawing, including any edits still queued for the engine.
    CHECK (i.touch (SIXTEEN_TOUCH_DOWN, start, bottom));
    CHECK (i.touch (SIXTEEN_TOUCH_MOVE, end, top));
    i.load (state);
    CHECK (i.touch (SIXTEEN_TOUCH_MOVE, start, bottom));
    CHECK (i.touch (SIXTEEN_TOUCH_UP, end, bottom));
    i.flush();
    CHECK (i.snapshot() == initial && i.out.open.empty() && ! i.out.unbalanced);
    i.tap (start, top);
    i.flush();
    CHECK (i.snapshot() == initial);
    i.tap (draw, mode);
    i.tap (edit, mode);
    i.tap (start, top);
    i.flush();
    CHECK (i.snapshot() == initial);

    i.out.list.clear();
    i.tap (L::runX + 30, L::runY + 15);
    i.flush();
    CHECK (i.out.oneGesture (ParamId::run) && i.get (ParamId::run) == 0.0);
    // Drag the centre detent of a bipolar fader through one half-travel to reach maximum.
    i.showPage (0);
    i.out.list.clear();
    i.drag (L::slotCentre (1), L::faderY + L::faderTravel / 2, 0, -L::faderTravel / 2);
    i.flush();
    CHECK (i.out.oneGesture (ParamId::vcoEg1Amt) && i.get (ParamId::vcoEg1Amt) == 1.0);
    i.drag (L::slotCentre (1), L::slotY0 + 22, 0, 20);
    i.flush();
    CHECK (std::abs (i.get (ParamId::vcoEg1Amt) - 0.8) < 1e-6);
    i.tap (L::clockX + 10, 20);
    CHECK (lastSuggested() == 6);
    for (int lane = 0; lane < 2; ++lane)
    {
        i.showTab (0);
        i.tap (22, L::lane (lane) + 22);
        CHECK (lastSuggested() == clap_id (7 + lane));
    }
    i.close();
}

// A drag the page closes on, a touch whose release never came, a state loaded under a finger: each gesture the host
// heard begin, it hears end.
void testUnfinishedDrags()
{
    resetLog();
    {
        Inst i;
        i.open();
        i.showPage (0);
        const int x = L::slotCentre (0), y = L::slotY0 + 40;
        CHECK (i.touch (SIXTEEN_TOUCH_DOWN, x, y));
        CHECK (i.touch (SIXTEEN_TOUCH_MOVE, x, y - 30));
        const int marks = hostLog.marks;
        i.close();
        CHECK (hostLog.marks == marks + 1);
        CHECK (hostLog.timers.empty());
        CHECK (! i.touch (SIXTEEN_TOUCH_MOVE, x, y - 50)); // no input after on_close
        CHECK (! i.touch (SIXTEEN_TOUCH_UP, x, y - 50));
        i.flush();
        CHECK (i.out.oneGesture (ParamId::vcoFreq));
        // Opened again: the drag is gone.
        i.open();
        i.out.list.clear();
        CHECK (! i.touch (SIXTEEN_TOUCH_UP, x, y));
        i.flush();
        CHECK (i.out.list.empty());
        i.close();
    }
    {
        // A second DOWN ends the first stroke.
        Inst i;
        i.open();
        i.showPage (3);
        CHECK (i.touch (SIXTEEN_TOUCH_DOWN, L::slotCentre (0), L::slotY0 + 40));
        CHECK (i.touch (SIXTEEN_TOUCH_MOVE, L::slotCentre (0), L::slotY0 + 10));
        CHECK (i.touch (SIXTEEN_TOUCH_DOWN, L::slotCentre (1), L::slotY0 + 40));
        CHECK (i.touch (SIXTEEN_TOUCH_MOVE, L::slotCentre (1), L::slotY0 + 10));
        CHECK (i.touch (SIXTEEN_TOUCH_UP, L::slotCentre (1), L::slotY0 + 10));
        i.flush();
        CHECK (i.out.count (CLAP_EVENT_PARAM_GESTURE_BEGIN, ParamId::cutoff) == 1 && i.out.count (CLAP_EVENT_PARAM_GESTURE_END, ParamId::cutoff) == 1);
        CHECK (i.out.count (CLAP_EVENT_PARAM_GESTURE_BEGIN, ParamId::resonance) == 1 && i.out.count (CLAP_EVENT_PARAM_GESTURE_END, ParamId::resonance) == 1);
        CHECK (i.out.open.empty() && ! i.out.unbalanced);
        i.close();
    }
    {
        // A state loaded under the finger: the queued values go, the gesture still ends, and the loaded value stays
        // until the finger moves again.
        Inst other;
        other.flush ({ { ParamId::vcoFreq, 0.8 } });
        const auto saved = other.save();
        Inst i;
        i.open();
        i.showPage (0);
        const int x = L::slotCentre (0), y = L::slotY0 + 40;
        CHECK (i.touch (SIXTEEN_TOUCH_DOWN, x, y));
        CHECK (i.touch (SIXTEEN_TOUCH_MOVE, x, y - 30));
        i.load (saved);
        CHECK (i.touch (SIXTEEN_TOUCH_UP, x, y - 30));
        i.flush();
        CHECK (i.out.count (CLAP_EVENT_PARAM_GESTURE_BEGIN, ParamId::vcoFreq) == 1 && i.out.count (CLAP_EVENT_PARAM_GESTURE_END, ParamId::vcoFreq) == 1);
        CHECK (i.out.open.empty() && ! i.out.unbalanced);
        CHECK (std::fabs (i.get (ParamId::vcoFreq) - 0.8) < 1e-6);
        i.close();
    }
    {
        // Version 1 closes a drag too.
        Inst i;
        i.v1->on_open (i.p);
        CHECK (i.v1->touch (i.p, SIXTEEN_TOUCH_V1_DOWN, L::column (2) + 60, L::lane (1) + 16));
        CHECK (i.v1->touch (i.p, SIXTEEN_TOUCH_V1_MOVE, L::column (2) + 60, L::lane (1) - 20));
        i.v1->on_close (i.p);
        i.flush();
        CHECK (i.out.oneGesture (cvOf (10)));
    }
    CHECK (hostLog.timers.empty() && ! hostLog.badUnregister);
}

// State: everything the page edits, saved and loaded into another instance, which then shows the same page.
void testState()
{
    resetLog();
    Inst a;
    a.open();
    a.drag (cellX (3) + 60, cellY (3) + 16, 0, -60);
    a.tap (cellX (9) + L::columnPitch / 2, cellY (9) + L::gateY + L::gateH / 2);
    a.flush();
    a.tap (buttonX (7), buttonY); // SAVE
    a.block();
    {
        Surface lit; // the button lights at this render; it is out by the renders compared below
        std::vector<sixteen_screen_rect_t> rects;
        CHECK (a.render (lit, true, rects, 16, 1000) == 1);
    }
    a.drag (cellX (5) + 60, cellY (5) + 16, 0, 50);
    a.showPage (3);
    a.drag (L::slotCentre (0), L::slotY0 + 40, 0, -50);
    a.showPage (6);
    a.tap (L::slotCentre (2), L::slotY0 + 40); // Length 1 steps (wraps 8 to 1)
    a.flush();
    a.block();
    const auto bytes = a.save();
    Inst b;
    b.load (bytes);
    b.block();
    CHECK (a.snapshot() == b.snapshot());
    b.open();
    for (int view = 0; view < 3; ++view)
    {
        auto show = [&] (Inst& i) {
            if (view == 0) i.showTab (0), i.tap (cellX (5) + L::columnPitch / 2, cellY (5) + L::zeroY);
            if (view == 1) i.showPage (3);
            if (view == 2) i.showPage (6);
        };
        show (a), show (b);
        Surface sa, sb;
        std::vector<sixteen_screen_rect_t> rects;
        CHECK (a.render (sa, true, rects, 16, 5000) == 1);
        CHECK (b.render (sb, true, rects, 16, 5000) == 1);
        CHECK (sa.sameCanvas (sb));
        if (! sa.sameCanvas (sb))
        {
            int x0 = 9999, y0 = 9999, x1 = -1, y1 = -1, n = 0;
            for (int y = 0; y < sa.h; ++y)
                for (int x = 0; x < sa.w; ++x)
                    if (sa.px[(size_t) (y * sa.stride + x)] != sb.px[(size_t) (y * sb.stride + x)])
                        ++n, x0 = std::min (x0, x), y0 = std::min (y0, y), x1 = std::max (x1, x), y1 = std::max (y1, y);
            std::printf ("  view %d differs after a state round trip: %d pixels in %d,%d..%d,%d\n", view, n, x0, y0, x1, y1);
        }
    }
    a.close();
    b.close();
}

// Rendering: bad surfaces, no dirty list, forced, unchanged, and a run of changes where every changed pixel is inside
// a reported rectangle, nothing past the canvas is written, and the page painted bit by bit equals one painted whole.
void testRender()
{
    resetLog();
    Inst i;
    i.open();
    std::vector<sixteen_screen_rect_t> rects (SIXTEEN_SCREEN_MAX_DIRTY);
    {
        Surface s;
        auto v = s.view (0);
        v.struct_size = 8;
        CHECK (i.screen->render (i.p, &v, true, rects.data(), 16) == 0);
        v = s.view (0);
        v.version = 1;
        CHECK (i.screen->render (i.p, &v, true, rects.data(), 16) == 0);
        v = s.view (0);
        v.stride = (uint16_t) (v.width - 1);
        CHECK (i.screen->render (i.p, &v, true, rects.data(), 16) == 0);
        v = s.view (0);
        v.pixels = nullptr;
        CHECK (i.screen->render (i.p, &v, true, rects.data(), 16) == 0);
        v = s.view (0);
        CHECK (i.screen->render (i.p, &v, true, nullptr, 16) == 0);
        CHECK (i.screen->render (i.p, &v, true, rects.data(), 0) == 0);
        CHECK (s.untouched());
    }
    Surface s;
    CHECK (i.render (s, true, rects) == 1);
    CHECK (rects[0].x == 0 && rects[0].y == 0 && rects[0].width == L::width && rects[0].height == L::height);
    CHECK (s.opaque() && s.outsideIntact());
    {
        const auto copy = s.px;
        CHECK (i.render (s, false, rects) == 0);
        CHECK (s.px == copy);
    }
    uint32_t now = 1000;
    int step = 0, painted = 0;
    auto check = [&] (const char* what, uint32_t max = SIXTEEN_SCREEN_MAX_DIRTY) {
        ++step;
        const auto before = s.px;
        const uint32_t n = i.render (s, false, rects, max, now);
        CHECK (n <= max);
        CHECK (s.outsideIntact());
        bool inside = true, changed = false;
        for (const auto& r : rects)
            CHECK (r.x >= 0 && r.y >= 0 && r.width > 0 && r.height > 0 && r.x + r.width <= s.w && r.y + r.height <= s.h);
        for (int y = 0; y < s.h; ++y)
            for (int x = 0; x < s.w; ++x)
                if (s.px[(size_t) (y * s.stride + x)] != before[(size_t) (y * s.stride + x)])
                {
                    changed = true;
                    inside = inside && std::any_of (rects.begin(), rects.end(), [&] (const sixteen_screen_rect_t& r) {
                        return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
                    });
                }
        CHECK (inside);
        CHECK (n > 0 || ! changed);
        painted += changed;
        // The same page painted whole, now.
        Surface whole;
        std::vector<sixteen_screen_rect_t> one;
        CHECK (i.render (whole, true, one, SIXTEEN_SCREEN_MAX_DIRTY, now) == 1);
        CHECK (whole.sameCanvas (s));
        if (! inside || ! whole.sameCanvas (s)) std::printf ("  render step %d (%s): %s\n", step, what, inside ? "differs from a whole paint" : "a change outside its rectangles");
    };
    // The pattern.
    i.flush ({ { ParamId::vcoFreq, 0.9 } });
    check ("a parameter the pattern does not show");
    i.tap (cellX (5) + L::columnPitch / 2, cellY (5) + L::zeroY);
    check ("select a cell");
    CHECK (i.touch (SIXTEEN_TOUCH_DOWN, cellX (3) + 60, cellY (3) + 16));
    check ("hold a cell");
    CHECK (i.touch (SIXTEEN_TOUCH_MOVE, cellX (3) + 60, cellY (3) - 30));
    check ("drag its voltage");
    CHECK (i.touch (SIXTEEN_TOUCH_UP, cellX (3) + 60, cellY (3) - 30));
    i.flush();
    check ("let go");
    i.tap (cellX (12) + L::columnPitch / 2, cellY (12) + L::gateY + L::gateH / 2);
    i.flush();
    check ("toggle a gate");
    for (int n = 0; n < 40; ++n)
    {
        i.block (true, 256);
        now += 23;
        if (n % 4 == 0) check ("playing", n % 8 == 0 ? 2u : 16u);
    }
    i.tap (buttonX (7), buttonY);
    check ("press SAVE");
    i.block (true, 256);
    now += 30;
    check ("SAVE reaches the audio side");
    now += 300;
    check ("the button's light goes");
    i.flush ({ { ParamId::length1, 5.0 }, { ParamId::cv2First + 2, -0.9 } });
    check ("the host sets a length and a voltage");
    // Holding the saved pattern is visual only. Releasing restores the exact live pixels.
    const auto beforeCompare = i.snapshot();
    const Surface live = s;
    const int marks = hostLog.marks;
    i.out.list.clear();
    CHECK (i.touch (SIXTEEN_TOUCH_DOWN, L::readX + 34, L::compareY + 20));
    check ("saved pattern");
    CHECK (! live.sameCanvas (s));
    CHECK (i.touch (SIXTEEN_TOUCH_UP, 0, 0));
    check ("live pattern again");
    CHECK (live.sameCanvas (s) && i.out.list.empty() && hostLog.marks == marks && i.snapshot() == beforeCompare);
    i.tap (L::readX + 100, L::modeY + 16);
    check ("draw mode");
    i.drag (L::column (0) + 24, L::lane (0) + 12, L::columnPitch * 7, 34, 1);
    i.flush();
    check ("paint all eight steps", 2);
    // The banks.
    i.showTab (1);
    check ("VOICE", 2);
    i.showPage (3);
    check ("VCF");
    CHECK (i.touch (SIXTEEN_TOUCH_DOWN, L::slotCentre (4), L::slotY0 + 40));
    check ("hold a strip");
    CHECK (i.touch (SIXTEEN_TOUCH_MOVE, L::slotCentre (4), L::slotY0 + 10));
    check ("drag it");
    CHECK (i.touch (SIXTEEN_TOUCH_UP, L::slotCentre (4), L::slotY0 + 10));
    i.flush();
    check ("let go");
    i.showPage (6);
    check ("SEQ A");
    // CV changes affect the plots, but the Gates grid shows only the mask and length.
    i.flush ({ { ParamId::cv1First, 0.333 } });
    check ("edit a sequence voltage");
    for (const auto& r : rects)
        CHECK (L::slotCentre (4) < r.x || L::slotCentre (4) >= r.x + r.width ||
               L::bitY (2) < r.y || L::bitY (2) >= r.y + r.height);
    i.tap (L::bitX (4, 2) + 5, L::bitY (2) + 5);
    i.flush();
    check ("a bit");
    i.flush ({ { ParamId::chain, 1.0 }, { ParamId::run, 0.0 } });
    check ("the host sets Chain and Run");
    i.block (false);
    now += 40;
    check ("stopped");
    i.showTab (0);
    check ("back to the pattern", 3);
    CHECK (painted >= 15);
    i.close();

    // A smaller canvas: everything inside it, a whole paint equal to the bits.
    resetLog();
    Inst k;
    k.open (400, 200);
    Surface t (400, 200, 9);
    CHECK (k.render (t, true, rects) == 1);
    CHECK (rects[0].x == 0 && rects[0].y == 0 && rects[0].width == 400 && rects[0].height == 200);
    CHECK (t.outsideIntact() && t.opaque());
    k.showTab (1);
    k.drag (L::slotCentre (1), L::slotY0 + 40, 0, -30);
    k.flush();
    const auto before = t.px;
    const uint32_t n = k.render (t, false, rects);
    CHECK (n > 0 && t.outsideIntact());
    for (const auto& r : rects) CHECK (r.x >= 0 && r.y >= 0 && r.x + r.width <= 400 && r.y + r.height <= 200);
    Surface whole (400, 200, 3);
    std::vector<sixteen_screen_rect_t> one;
    CHECK (k.render (whole, true, one) == 1 && whole.sameCanvas (t) && whole.outsideIntact());
    CHECK (t.px != before);
    k.close();
    // Opened at full size again, the first render paints it all.
    k.open();
    Surface u;
    CHECK (k.render (u, false, rects) == 1 && rects[0].width == L::width && rects[0].height == L::height && u.opaque() && u.outsideIntact());
    k.close();
}

// Check the real plug-in's screen feed through the CLAP boundary. An off step changes
// the head, but neither editing an old cell nor crossing a rest can change the held CV.
void testFlow()
{
    using namespace ParamId;
    resetLog();
    Inst i;
    i.open();
    Surface s;
    std::vector<sixteen_screen_rect_t> rects;
    auto paint = [&] {
        CHECK (i.render (s, false, rects) > 0);
        Surface reference;
        CHECK (i.render (reference, true, rects) == 1 && s.sameCanvas (reference) && s.outsideIntact());
    };
    auto region = [&] (int x, int y, int w, int h) {
        std::vector<uint32_t> pixels;
        for (int j = y; j < y + h; ++j)
            pixels.insert (pixels.end(), s.px.begin() + j * s.stride + x, s.px.begin() + j * s.stride + x + w);
        return pixels;
    };
    auto held = [&] { return region (110, L::flowY + 31, 78, 24); };
    auto pitch = [&] { return region (L::flowPitchX, L::flowY + 23, 165, 26); };
    auto map = [&] { i.tap (L::flowX + 25, 20); };
    i.flush ({ { bits1, 5 }, { cv1First, .5 }, { cv1First + 1, -.5 }, { cv1First + 2, -.25 } });
    map();
    paint();
    const auto initial = held(), zero = pitch();
    CHECK (lastSuggested() == 9);
    CHECK (i.screen->selector_push (i.p)); // close FLOW without flipping the selected gate
    CHECK (i.get (bits1) == 5);
    auto advanceOnce = [&] {
        i.tap (buttonX (1), buttonY);
        i.block (false);
        map();
        paint();
    };
    advanceOnce();
    const auto first = held(), firstPitch = pitch();
    CHECK (first != initial && firstPitch != zero);
    i.flush ({ { cv1First, -.8 } });
    map();
    advanceOnce();
    CHECK (first == held() && firstPitch == pitch());
    i.flush ({ { cvRange1, .4 } });
    paint();
    CHECK (first == held() && firstPitch != pitch());
    i.flush ({ { vcoSeq1Amt, 0.0 } });
    paint();
    CHECK (pitch() != zero); // disconnected and connected at 0 st look different
    map();
    advanceOnce();
    CHECK (first != held());
    i.flush ({ { order, 1.0 }, { blend, .8 }, { drone, 1.0 }, { egTrigMix, 1.0 } });
    paint();
    const auto paths = region (L::flowFxX, L::flowAudio, 280, 68);
    i.flush ({ { order, 2.0 }, { volume, 0.0 } });
    paint();
    CHECK (paths != region (L::flowFxX, L::flowAudio, 280, 68));
    CHECK (i.render (s, false, rects) == 0);
    // Only the meter block updates as the envelopes decay. The timer must go quiet again.
    i.flush ({ { drone, 0.0 }, { eg1Decay, .45 }, { eg2Decay, .5 } });
    map();
    i.tap (buttonX (0), buttonY);
    i.block (false, 128);
    map();
    paint();
    const auto meterBar = region (L::flowEgX, L::flowY + 45, 212, 80);
    const clap_id timerId = hostLog.timers.begin()->first;
    hostLog.redraws = 0;
    i.block (false, 256);
    i.timer->on_timer (i.p, timerId);
    CHECK (hostLog.redraws == 1);
    CHECK (i.render (s, false, rects) == 1 && rects.front().x == L::flowEgX);
    CHECK (meterBar != region (L::flowEgX, L::flowY + 45, 212, 80));
    for (int j = 0; j < 90; ++j) i.block (false, 256);
    paint();
    hostLog.redraws = 0;
    i.timer->on_timer (i.p, timerId);
    CHECK (hostLog.redraws == 0);
    const auto state = i.snapshot();
    const int marks = hostLog.marks;
    i.out.list.clear();
    auto jump = [&] (int x, int y, clap_id pageId) {
        i.tap (x, y);
        CHECK (lastSuggested() == pageId);
        paint();
        map();
        paint();
        CHECK (lastSuggested() == pageId);
    };
    jump (40, 78, 7);
    jump (40, 151, 8);
    jump (270, 152, 1);
    jump (420, 78, 3);
    jump (420, 152, 4);
    jump (611, 120, 5);
    jump (60, 209, 2);
    jump (190, 209, 2); // right edge of the wider mixer
    jump (293, 197, 3);
    jump (293, 238, 4);
    jump (540, 238, 4); // share readout is part of the filter path
    jump (610, 207, 5);
    jump (700, 207, 5);
    map();
    paint();
    CHECK (i.snapshot() == state && i.out.list.empty() && hostLog.marks == marks);
    // EDIT previews the last active step even across the wrap point of a short, chained ring.
    // Changing a held source repaints the rest. Editing a disabled cell cannot move that line.
    i.showTab (0);
    i.flush ({ { bits1, 0 }, { bits2, 2 }, { length1, 3 }, { length2, 2 }, { chain, 1 },
               { cv1First, 0.0 }, { cv2First + 1, .6 } });
    paint();
    auto firstRest = [&] { return region (L::column (0) + 9, L::lane (0) + 8, 18, 46); };
    const auto high = firstRest();
    i.flush ({ { cv2First + 1, -.6 } });
    paint();
    CHECK (high != firstRest());
    const auto low = firstRest();
    i.flush ({ { cv1First, .9 } });
    paint();
    CHECK (low == firstRest());
    i.flush ({ { chain, 0 } });
    paint();
    CHECK (low != firstRest()); // all gates off on A
    i.close();
}

// Redraw requests: none while closed, one per change until the next render, none when nothing on the page moves; the
// timer while open only, asking only while something animates.
void testRedraws()
{
    resetLog();
    {
        Inst i;
        i.flush ({ { ParamId::length1, 4.0 } });
        i.block (true);
        CHECK (hostLog.redraws == 0);
        CHECK (hostLog.timers.empty());
        i.block (false);
        i.open();
        CHECK (hostLog.timers.size() == 1 && hostLog.timers.begin()->second == 40);
        const clap_id timerId = hostLog.timers.begin()->first;
        Surface s;
        std::vector<sixteen_screen_rect_t> rects;
        for (int n = 0; n < 4; ++n) i.block (false);
        CHECK (i.render (s, true, rects, 16, 5000) == 1);
        hostLog.redraws = 0;
        for (int n = 0; n < 10; ++n) i.block (false);
        i.timer->on_timer (i.p, timerId);
        CHECK (hostLog.redraws == 0); // nothing moves
        i.flush ({ { ParamId::length1, 6.0 } });
        CHECK (hostLog.redraws == 1);
        i.flush ({ { ParamId::length1, 7.0 } });
        CHECK (hostLog.redraws == 1); // one until the render
        CHECK (i.render (s, false, rects, 16, 5040) > 0);
        i.flush ({ { ParamId::bits2, 3.0 } });
        CHECK (hostLog.redraws == 2);
        CHECK (i.render (s, false, rects, 16, 5080) > 0);
        // Playing: the heads move and the eye turns; asked from the audio side, and between blocks by the timer.
        hostLog.redraws = 0;
        for (int n = 0; n < 20; ++n) i.block (true, 256);
        CHECK (hostLog.redraws == 1);
        CHECK (i.render (s, false, rects, 16, 5200) > 0);
        hostLog.redraws = 0;
        i.timer->on_timer (i.p, timerId + 1000); // not its timer
        CHECK (hostLog.redraws == 0);
        usleep (150 * 1000); // a twentieth of a turn at 120 BPM: two or more frames of the eye
        i.timer->on_timer (i.p, timerId);
        CHECK (hostLog.redraws == 1);
        i.timer->on_timer (i.p, timerId);
        CHECK (hostLog.redraws == 1);
        CHECK (i.render (s, false, rects, 16, 5350) > 0);
        // Stopped: the eye goes back to rest once, then nothing.
        i.block (false);
        CHECK (hostLog.redraws == 2);
        CHECK (i.render (s, false, rects, 16, 5400) > 0);
        for (int n = 0; n < 5; ++n) i.block (false);
        CHECK (i.render (s, false, rects, 16, 5800) == 0);
        hostLog.redraws = 0;
        usleep (100 * 1000);
        i.timer->on_timer (i.p, timerId);
        CHECK (hostLog.redraws == 0);
        i.close();
        CHECK (hostLog.timers.empty());
        i.flush ({ { ParamId::length1, 2.0 } });
        i.timer->on_timer (i.p, timerId);
        CHECK (hostLog.redraws == 0); // closed
        i.open();
        CHECK (hostLog.timers.size() == 1);
        // Destroyed with the page open (a host's mistake): the timer still goes.
    }
    CHECK (hostLog.timers.empty() && ! hostLog.badUnregister);

    // Without timers, and without the screen host: the page still opens, draws and edits.
    HostLog::Offer bare;
    bare.timer = false;
    bare.screen = false;
    resetLog (bare);
    {
        Inst i;
        i.open();
        Surface s;
        std::vector<sixteen_screen_rect_t> rects;
        CHECK (i.render (s, true, rects) == 1);
        i.drag (cellX (1) + 60, cellY (1) + 16, 0, -30);
        i.flush();
        CHECK (i.out.oneGesture (cvOf (1)));
        CHECK (i.render (s, false, rects) > 0);
        i.block (true);
        i.close();
    }
    CHECK (hostLog.redraws == 0 && hostLog.timers.empty());
}

// The smallest host a unit might be: log and params only (no state, remote controls, timer or screen host).
void testMinimalHost()
{
    HostLog::Offer bare;
    bare.timer = bare.screen = bare.remote = bare.state = false;
    resetLog (bare);
    {
        Inst i;
        i.open();
        Surface s;
        std::vector<sixteen_screen_rect_t> rects;
        CHECK (i.render (s, true, rects) == 1);
        i.showPage (2);
        i.drag (L::slotCentre (0), L::slotY0 + 40, 0, -30);
        i.tap (buttonX (3), buttonY);
        i.showTab (0);
        i.tap (buttonX (3), buttonY);
        i.flush();
        i.block (true);
        CHECK (i.render (s, false, rects) > 0);
        CHECK (i.screen->selector_turn (i.p, 3) && i.screen->selector_push (i.p));
        i.close();
    }
    CHECK (hostLog.marks == 0 && hostLog.suggested.empty() && hostLog.redraws == 0);
}

// Version 1: the fixed canvas, render answering whether anything changed, and knobs.
void testVersion1()
{
    resetLog();
    Inst i;
    i.v1->on_open (i.p);
    Surface s;
    sixteen_screen_surface_v1_t v { s.px.data(), L::width, L::height, (uint16_t) s.stride, 100 };
    CHECK (i.v1->render (i.p, &v, true));
    CHECK (s.opaque() && s.outsideIntact());
    CHECK (! i.v1->render (i.p, &v, false));
    CHECK (i.v1->touch (i.p, SIXTEEN_TOUCH_V1_DOWN, L::tabX + L::tabPitch + 10, L::tabY + 10));
    i.v1->touch (i.p, SIXTEEN_TOUCH_V1_UP, L::tabX + L::tabPitch + 10, L::tabY + 10);
    CHECK (i.v1->render (i.p, &v, false));
    CHECK (! i.v1->render (i.p, &v, false));
    uint32_t ids[6];
    char tab[SIXTEEN_SCREEN_V1_TAB_NAME_SIZE];
    CHECK (i.v1->knobs (i.p, ids, tab));
    CHECK (ids[0] == ParamId::vcoFreq && std::strcmp (tab, "PSYCHIC OSC") == 0);
    CHECK (i.v1->selector_turn (i.p, 1));
    CHECK (i.v1->knobs (i.p, ids, tab) && ids[0] == ParamId::fmAmt);
    Surface small (700, 285);
    sixteen_screen_surface_v1_t wrong { small.px.data(), 700, 285, (uint16_t) small.stride, 100 };
    CHECK (! i.v1->render (i.p, &wrong, true) && small.untouched());
    i.v1->on_close (i.p);
    CHECK (hostLog.timers.empty());
}

void testBugRegressions()
{
    // Bug 1.5: playing16 cleared on reset, stop_processing, and deactivate.
    {
        resetLog();
        Inst i;
        i.open();
        const clap_id timerId = hostLog.timers.begin()->first;
        Surface stoppedCanvas, s;
        std::vector<sixteen_screen_rect_t> rects;
        i.block (false, 64);
        CHECK (i.render (stoppedCanvas, true, rects, 16, 1000) == 1);
        CHECK (i.render (s, true, rects, 16, 1000) == 1);

        // reset()
        for (int n = 0; n < 20; ++n) i.block (true, 256);
        CHECK (i.render (s, false, rects, 16, 1100) > 0);
        hostLog.redraws = 0;
        i.p->reset (i.p);
        CHECK (hostLog.redraws == 1);
        i.render (s, false, rects, 16, 1500);
        CHECK (s.sameCanvas (stoppedCanvas));
        usleep (120 * 1000);
        hostLog.redraws = 0;
        i.timer->on_timer (i.p, timerId);
        CHECK (hostLog.redraws == 0);

        // stop_processing()
        for (int n = 0; n < 20; ++n) i.block (true, 256);
        CHECK (i.render (s, false, rects, 16, 1600) > 0);
        hostLog.redraws = 0;
        i.p->stop_processing (i.p);
        CHECK (hostLog.redraws == 1);
        usleep (120 * 1000);
        hostLog.redraws = 0;
        i.timer->on_timer (i.p, timerId);
        CHECK (hostLog.redraws == 0);
        CHECK (i.p->start_processing (i.p));

        // deactivate() while playing16 was true
        for (int n = 0; n < 20; ++n) i.block (true, 256);
        CHECK (i.render (s, false, rects, 16, 1800) > 0);
        hostLog.redraws = 0;
        i.p->deactivate (i.p);
        CHECK (hostLog.redraws == 1);
        usleep (120 * 1000);
        hostLog.redraws = 0;
        i.timer->on_timer (i.p, timerId);
        CHECK (hostLog.redraws == 0);
        CHECK (i.p->activate (i.p, 44100.0, 1, 256));
        CHECK (i.p->start_processing (i.p));
        i.close();
    }

    // Bug 1.6: selector turn/push during active touch drag ends drag cleanly.
    {
        resetLog();
        Inst i;
        i.open();
        i.showPage (0);
        const int sx = L::slotCentre (0), sy = L::slotY0 + 40;
        i.out.list.clear();
        CHECK (i.touch (SIXTEEN_TOUCH_DOWN, sx, sy));
        CHECK (i.touch (SIXTEEN_TOUCH_MOVE, sx, sy - 30));
        CHECK (i.screen->selector_turn (i.p, 1));
        i.flush();
        CHECK (i.out.oneGesture (ParamId::vcoFreq));
        CHECK (! i.touch (SIXTEEN_TOUCH_UP, sx, sy - 30));

        i.showPage (0);
        i.out.list.clear();
        CHECK (i.touch (SIXTEEN_TOUCH_DOWN, sx, sy));
        CHECK (i.touch (SIXTEEN_TOUCH_MOVE, sx, sy - 30));
        CHECK (i.screen->selector_push (i.p));
        i.flush();
        CHECK (i.out.oneGesture (ParamId::vcoFreq));
        CHECK (! i.touch (SIXTEEN_TOUCH_UP, sx, sy - 30));

        i.showTab (0);
        i.out.list.clear();
        const int cx = cellX (0) + 60, cy = cellY (0) + 16;
        CHECK (i.touch (SIXTEEN_TOUCH_DOWN, cx, cy));
        CHECK (i.touch (SIXTEEN_TOUCH_MOVE, cx, cy - 30));
        CHECK (i.screen->selector_push (i.p));
        i.flush();
        CHECK (i.out.count (CLAP_EVENT_PARAM_GESTURE_BEGIN, ParamId::cv1First) == 1);
        CHECK (i.out.count (CLAP_EVENT_PARAM_GESTURE_END, ParamId::cv1First) == 1);
        CHECK (i.out.count (CLAP_EVENT_PARAM_GESTURE_BEGIN, ParamId::bits1) == 1);
        CHECK (i.out.count (CLAP_EVENT_PARAM_GESTURE_END, ParamId::bits1) == 1);
        CHECK (i.out.open.empty() && ! i.out.unbalanced);
        CHECK (! i.touch (SIXTEEN_TOUCH_UP, cx, cy - 30));
        i.close();
    }

    // Bug 1.7: dragging off a Bits square (> 4 px) cancels the toggle on lift; <= 4 px still toggles.
    {
        resetLog();
        Inst i;
        i.open();
        i.showPage (6); // SEQ A, slot 4 is bits1
        const int bx = L::bitX (4, 2) + L::bitW / 2;
        const int by = L::bitY (2) + L::bitH / 2;
        const auto before = i.snapshot();
        i.out.list.clear();
        i.drag (bx, by, 0, -20);
        i.flush();
        CHECK (i.snapshot() == before && i.out.list.empty());

        i.drag (bx, by, 2, -2, 1);
        i.flush();
        CHECK (changedIds (before, i.snapshot()) == std::vector<clap_id> { ParamId::bits1 });
        CHECK (i.out.oneGesture (ParamId::bits1));
        i.close();
    }

    // Bug 1.8b, 1.8c, 1.8e: orphan TOUCH_DOWN redraws, animationDue ignores pattern-only flashes on bank tabs,
    // and bipolar bar at max has no 1 px right overhang.
    {
        resetLog();
        Inst i;
        i.open();
        const clap_id timerId = hostLog.timers.begin()->first;
        Surface s;
        std::vector<sixteen_screen_rect_t> rects;

        // 1.8b: orphan TOUCH_DOWN on empty space after touching a slot requests redraw and clears highlight.
        i.showPage (0);
        CHECK (i.render (s, true, rects, 16, 1000) == 1);
        CHECK (i.touch (SIXTEEN_TOUCH_DOWN, L::slotCentre (0), L::slotY0 + 40));
        CHECK (i.render (s, false, rects, 16, 1010) > 0);
        hostLog.redraws = 0;
        CHECK (! i.touch (SIXTEEN_TOUCH_DOWN, 2, 2));
        CHECK (hostLog.redraws == 1);
        CHECK (i.render (s, false, rects, 16, 1020) > 0);

        // 1.8c: button flash expiry on VOICE tab does not trigger animationDue().
        i.showTab (0);
        i.tap (buttonX (7), buttonY); // SAVE button flash
        i.showTab (1);
        i.render (s, true, rects, 16, 1030);
        usleep (200 * 1000);
        hostLog.redraws = 0;
        i.timer->on_timer (i.p, timerId);
        CHECK (hostLog.redraws == 0);

        // 1.8e: the bipolar fader at maximum stays inside its top stop, including the cap.
        i.showPage (0);
        i.flush ({ { ParamId::vcoEg1Amt, 1.0 } });
        CHECK (i.render (s, true, rects, 16, 1040) == 1);
        const int cx = L::slotCentre (1);
        CHECK (s.px[(size_t) (L::faderY * s.stride + cx)] == 0xfff7f7ff); // center mark
        CHECK (s.px[(size_t) (L::faderY * s.stride + cx - 2)] == 0xff0c0b1b);
        CHECK (s.px[(size_t) ((L::faderY - 4) * s.stride + cx)] == 0xffb5a4ff); // EG1 is lavender
        CHECK (s.px[(size_t) ((L::faderY - 9) * s.stride + cx)] == 0xff1c1c32);
        i.close();
    }

    // Deactivation keeps a completed fader change. A later host value wins even if BEGIN was refused.
    for (bool blocked : { false, true })
    {
        Inst i;
        i.open();
        i.showPage (0);
        const int x = L::slotCentre (0), y = L::slotY0 + 40;
        const double before = i.get (ParamId::vcoFreq);
        CHECK (i.touch (SIXTEEN_TOUCH_DOWN, x, y));
        CHECK (i.touch (SIXTEEN_TOUCH_MOVE, x, y - 30));
        CHECK (i.touch (SIXTEEN_TOUCH_UP, x, y - 30));
        const double edited = i.get (ParamId::vcoFreq);
        CHECK (edited != before);
        if (blocked)
        {
            i.out.blockBegin = true;
            i.flush ({ { ParamId::vcoFreq, 0.8 } });
            i.out.blockBegin = false;
        }
        else
        {
            const auto saved = i.save();
            i.p->stop_processing (i.p);
            i.p->deactivate (i.p);
            CHECK (i.save() == saved);
            CHECK (i.p->activate (i.p, 44100.0, 1, 256));
            CHECK (i.p->start_processing (i.p));
        }
        i.flush();
        CHECK (std::fabs (i.get (ParamId::vcoFreq) - (blocked ? 0.8 : edited)) < 1e-6);
        CHECK (i.out.open.empty() && ! i.out.unbalanced);
        i.close();
    }

    // Close an accepted gesture even if the device deactivates before the finger lifts.
    // A touch still inside the dead zone has no BEGIN, so it needs no END.
    for (const bool moved : { false, true })
    {
        resetLog();
        Inst i;
        i.open();
        i.showPage (0);
        const int sx = L::slotCentre (0), sy = L::slotY0 + 40;
        CHECK (i.touch (SIXTEEN_TOUCH_DOWN, sx, sy));
        if (moved) CHECK (i.touch (SIXTEEN_TOUCH_MOVE, sx, sy - 30));
        i.flush();
        CHECK (i.out.open.empty() == ! moved);
        i.p->stop_processing (i.p);
        i.p->deactivate (i.p);
        CHECK (i.p->activate (i.p, 44100.0, 1, 256));
        CHECK (i.p->start_processing (i.p));
        i.flush ({ { ParamId::vcoFreq, 0.2 } });
        CHECK (i.out.open.empty() && ! i.out.unbalanced);
        CHECK (i.out.count (CLAP_EVENT_PARAM_GESTURE_END, ParamId::vcoFreq) == (moved ? 1 : 0));
        i.touch (SIXTEEN_TOUCH_MOVE, sx, sy - 80);
        i.touch (SIXTEEN_TOUCH_UP, sx, sy - 80);
        i.flush();
        CHECK (std::fabs (i.get (ParamId::vcoFreq) - 0.2) < 1e-6);
        CHECK (i.out.open.empty() && ! i.out.unbalanced);
        i.close();
    }
    // 42 taps occupy 126 of 128 commands. A drag whose BEGIN could not fit cannot end on load.
    {
        resetLog();
        Inst i;
        i.open();
        const auto saved = i.save();
        for (int n = 0; n < 42; ++n)
            i.tap (L::runX + 30, L::runY + 15);
        i.showPage (0);
        const int sx = L::slotCentre (0), sy = L::slotY0 + 40;
        CHECK (i.touch (SIXTEEN_TOUCH_DOWN, sx, sy));
        CHECK (i.touch (SIXTEEN_TOUCH_MOVE, sx, sy - 30));
        i.load (saved);
        i.touch (SIXTEEN_TOUCH_UP, sx, sy - 30);
        i.flush();
        CHECK (i.out.gestures() == 84 && i.out.open.empty() && ! i.out.unbalanced);
        i.close();
    }
    // Bug 2.1: a state loaded mid-drag ends the drag; the next MOVE sends nothing over the loaded value.
    {
        Inst other;
        other.flush ({ { ParamId::vcoFreq, 0.8 } });
        const auto saved = other.save();
        resetLog();
        Inst i;
        i.open();
        i.showPage (0);
        const int sx = L::slotCentre (0), sy = L::slotY0 + 40;
        i.out.list.clear();
        CHECK (i.touch (SIXTEEN_TOUCH_DOWN, sx, sy));
        CHECK (i.touch (SIXTEEN_TOUCH_MOVE, sx, sy - 30));
        i.load (saved);
        CHECK (i.touch (SIXTEEN_TOUCH_UP, sx, sy - 30));
        i.flush();
        CHECK (i.out.count (CLAP_EVENT_PARAM_GESTURE_BEGIN, ParamId::vcoFreq) == 1 && i.out.count (CLAP_EVENT_PARAM_GESTURE_END, ParamId::vcoFreq) == 1);
        CHECK (i.out.open.empty() && ! i.out.unbalanced);
        CHECK (std::fabs (i.get (ParamId::vcoFreq) - 0.8) < 1e-6); // the load won, the drag sent nothing after it
        i.close();
    }
}

// Measure the painted pixels against the six host knob axes. The outer hit
// areas end at the display edge, so their midpoints are not the knob axes.
void testStripAlignment()
{
    resetLog();
    Inst i;
    i.open();
    Surface s;
    std::vector<sixteen_screen_rect_t> rects;
    for (int page = 0; page < 12; ++page)
    {
        i.showPage (page);
        CHECK (i.render (s, true, rects) == 1);
        int previousEdge = 0;
        for (int slot = 0; slot < 6; ++slot)
        {
            const int cx = L::slotCentre (slot), y = L::slotY0;
            CHECK (cx == 65 + 130 * slot);
            // Measure the panel itself between the title and plot. Its left
            // and right margins must match, including on the two end strips.
            int leftEdge = s.w, rightEdge = -1;
            for (int x = L::divider (slot); x < L::divider (slot + 1); ++x)
                if (s.px[size_t ((y + 26) * s.stride + x)] == 0xff1c1c32)
                    leftEdge = std::min (leftEdge, x), rightEdge = x + 1;
            CHECK (cx - leftEdge == rightEdge - cx && rightEdge - leftEdge == L::panelW);
            CHECK (rightEdge - leftEdge == 122);
            CHECK (leftEdge - previousEdge == (slot ? 8 : 4));
            if (slot == 5) CHECK (s.w - rightEdge == 4);
            previousEdge = rightEdge;
            // The dark plot is bounded by its well. Text, caps and gate pads
            // all have brighter pixels than the strip background.
            auto checkBand = [&] (const char* name, int top, int bottom, bool well = false) {
                int left = s.w, right = -1;
                for (int row = y + top; row < y + bottom; ++row)
                {
                    const int start = L::slotX (slot) + 2;
                    for (int x = start; x < start + L::slotW - 4; ++x)
                    {
                        const uint32_t px = s.px[size_t (row * s.stride + x)];
                        if (well ? px == 0xff111325 : ((px >> 8) & 255) >= 80)
                            left = std::min (left, x), right = std::max (right, x);
                    }
                }
                // Allow for glyph side bearings, antialiasing and odd widths.
                const double error = (left + right + 1) * .5 - cx;
                const bool aligned = right >= left && std::abs (error) <= (well ? .5 : 2.0);
                if (! aligned)
                    std::printf ("page %d strip %d %s offset %.1f px\n", page, slot + 1, name, error);
                CHECK (aligned);
            };
            checkBand ("title", 3, 25);
            checkBand ("hint", 174, 194);
            if ((page == 6 || page == 7) && slot == 4)
            {
                checkBand ("gates", 27, 170);
                continue;
            }
            checkBand ("plot", 27, 63, true);
            // A combined bounding box can be centered even with an off-center
            // cap between the tick marks. Check the actual ink on both sides.
            auto checkFader = [&] {
                bool symmetric = true;
                for (int row = L::faderY - 8; row <= L::faderY + L::faderTravel + 8; ++row)
                {
                    const auto* mid = s.px.data() + row * s.stride + cx;
                    for (int dx = 0; dx < cx - leftEdge; ++dx)
                        if (mid[-1 - dx] != mid[dx]) symmetric = false;
                }
                CHECK (symmetric);
            };
            checkBand ("fader", 67, 171);
            checkFader();
            CHECK (i.touch (SIXTEEN_TOUCH_DOWN, cx, y + 20));
            CHECK (i.render (s, false, rects) > 0);
            checkFader();
            checkBand ("held title", 3, 25);
            checkBand ("held value", 27, 63);
            checkBand ("held hint", 174, 194);
            CHECK (i.touch (SIXTEEN_TOUCH_UP, cx, y + 20));
            i.flush();
        }
    }
    i.close();
}

// Pictures of the page for the control guide.
void capture()
{
    resetLog();
    Inst i;
    i.open();
    // A pattern saved, then changed: four cells differ.
    i.drag (cellX (1) + 60, cellY (1) + 16, 0, -30);
    i.flush();
    i.tap (buttonX (7), buttonY);
    i.block();
    i.drag (cellX (2) + 60, cellY (2) + 16, 0, 40);
    i.drag (cellX (11) + 60, cellY (11) + 16, 0, -50);
    i.tap (cellX (4) + L::columnPitch / 2, cellY (4) + L::gateY + L::gateH / 2);
    i.tap (cellX (13) + L::columnPitch / 2, cellY (13) + L::gateY + L::gateH / 2);
    i.flush();
    for (int n = 0; n < 60; ++n) i.block (true, 256);
    i.tap (cellX (2) + L::columnPitch / 2, cellY (2) + L::zeroY);
    {
        Surface first; // SAVE's light comes and goes before the pictures
        std::vector<sixteen_screen_rect_t> rects;
        CHECK (i.render (first, true, rects, 16, 1000) == 1);
    }
    auto shot = [&] (const char* name, uint32_t now) {
        Surface s;
        std::vector<sixteen_screen_rect_t> rects;
        CHECK (i.render (s, true, rects, 16, now) == 1);
        const std::string path = folder + "/" + name;
        CHECK (writePng (path.c_str(), s.px.data(), s.w, s.h, s.stride));
    };
    shot ("psychic-sp16-pattern.png", 20000);
    CHECK (i.touch (SIXTEEN_TOUCH_DOWN, L::readX + 34, L::compareY + 20));
    shot ("psychic-sp16-saved.png", 20000);
    CHECK (i.touch (SIXTEEN_TOUCH_UP, L::readX + 34, L::compareY + 20));
    i.showPage (0);
    shot ("psychic-sp16-voice-osc.png", 20000);
    i.showPage (3);
    shot ("psychic-sp16-voice-vcf.png", 20000);
    i.showPage (5);
    shot ("psychic-sp16-seq-clock.png", 20000);
    i.showPage (6);
    shot ("psychic-sp16-seq-a.png", 20000);
    i.showPage (8);
    shot ("psychic-sp16-seq-steps.png", 20000);
    // A sounding example of a series patch, with a nonzero interval on each lane.
    i.block (false);
    using namespace ParamId;
    i.flush ({ { cv1First, .6 }, { cv2First, -.4 }, { vcwSeq1Amt, .75 }, { vcfSeq2Amt, .5 },
               { order, 1 }, { blend, .65 }, { eg2Decay, .65 } });
    i.beats = 0;
    for (int n = 0; n < 4; ++n) i.block (true, 128);
    i.tap (L::flowX + 30, 20);
    shot ("psychic-sp16-flow.png", 20100);
    i.close();
}
} // namespace

int main (int argc, char** argv)
{
    if (argc < 3)
    {
        std::printf ("usage: sp16 Psychic-sp16.clap OUT_FOLDER\n");
        return 2;
    }
    std::setvbuf (stdout, nullptr, _IOLBF, 0); // a crash keeps the lines before it
    folder = argv[2];
    void* library = dlopen (argv[1], RTLD_NOW | RTLD_LOCAL);
    if (! library)
    {
        std::printf ("cannot load %s: %s\n", argv[1], dlerror());
        return 1;
    }
    const auto* entry = static_cast<const clap_plugin_entry*> (dlsym (library, "clap_entry"));
    if (! entry || ! entry->init (argv[1]))
        return 1;
    factory = static_cast<const clap_plugin_factory*> (entry->get_factory (CLAP_PLUGIN_FACTORY_ID));
    if (! factory)
        return 1;
    const std::pair<const char*, void (*)()> tests[] = {
        { "descriptor and extensions", testDescriptorAndExtensions },
        { "remote-control pages", testRemotePages },
        { "navigation and the selector", testNavigation },
        { "bank edits", testBankEdits },
        { "pattern edits", testPatternEdits },
        { "pattern tools", testPatternTools },
        { "unfinished drags", testUnfinishedDrags },
        { "state", testState },
        { "render", testRender },
        { "live signal flow", testFlow },
        { "redraws and the timer", testRedraws },
        { "minimal host", testMinimalHost },
        { "version 1", testVersion1 },
        { "bug regressions", testBugRegressions },
        { "strip alignment", testStripAlignment },
        { "captures", capture },
    };
    for (const auto& [name, run] : tests)
    {
        const int before = failures;
        run();
        std::printf ("%-30s %s\n", name, failures == before ? "ok" : "FAILED");
    }
    entry->deinit();
    std::printf ("sp16: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
