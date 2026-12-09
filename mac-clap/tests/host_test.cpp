#include <clap/clap.h>
#include "state_rescan.h"

#include "../src/melodee_screen.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

extern "C"
{
typedef struct hdslave_desktop_debug_api
{
    uint32_t version;
    bool (*ui_open) (const clap_plugin_t* plugin);
    void (*ui_close) (const clap_plugin_t* plugin);
    const uint32_t* (*ui_render) (const clap_plugin_t* plugin, int w, int h, int scale, int* physW, int* physH);
    void (*ui_mouse) (const clap_plugin_t* plugin, int kind, float x, float y, int button, uint32_t mods, float delta, int clicks);
    int (*preset_count) (const clap_plugin_t* plugin);
    bool (*preset_load) (const clap_plugin_t* plugin, int index);
    double (*ms_per_full_render) (const clap_plugin_t* plugin, int w, int h, int scale);
} hdslave_desktop_debug_api_t;
}

namespace
{
constexpr uint64_t kHostCanary = 0x4844534C5544494Full;

struct StrictHostCtx
{
    uint64_t canary = kHostCanary;
    const clap_host_t* expectedHost = nullptr;
    int badHostCalls = 0;
    int paramRescans = 0;
    int flushRequests = 0;
    int presetLoadedCalls = 0;
    int stateDirtyCalls = 0;
    int callbackRequests = 0;
    clap_id openGesture = CLAP_INVALID_ID;
    uint32_t lastOutTime = 0;
    int bareParamValues = 0;
    int outParamValues = 0;
};

void checkHostPtr (const clap_host_t* h, const char* fn)
{
    if (!h || !h->host_data)
    {
        std::fprintf (stderr, "FAIL: %s called with null host/host_data!\n", fn);
        std::abort();
    }
    auto* ctx = static_cast<StrictHostCtx*> (h->host_data);
    if (ctx->canary != kHostCanary || h != ctx->expectedHost)
    {
        std::fprintf (stderr, "FAIL: %s called with WRONG clap_host pointer (proxy leak — causes FL Studio crash)!\n", fn);
        std::abort();
    }
}

void CLAP_ABI hParamsRescan (const clap_host_t* h, clap_param_rescan_flags)
{
    checkHostPtr (h, "host_params.rescan");
    ++static_cast<StrictHostCtx*> (h->host_data)->paramRescans;
}
void CLAP_ABI hParamsClear (const clap_host_t* h, clap_id, clap_param_clear_flags)
{
    checkHostPtr (h, "host_params.clear");
}
void CLAP_ABI hParamsFlush (const clap_host_t* h)
{
    checkHostPtr (h, "host_params.request_flush");
    ++static_cast<StrictHostCtx*> (h->host_data)->flushRequests;
}
const clap_host_params_t kHostParams { hParamsRescan, hParamsClear, hParamsFlush };

void CLAP_ABI hPresetError (const clap_host_t* h, uint32_t, const char* loc, const char* key, int32_t, const char*)
{
    checkHostPtr (h, "host_preset_load.on_error");
    if (!loc || !key)
    {
        std::fprintf (stderr, "FAIL: host_preset_load.on_error received NULL string!\n");
        std::abort();
    }
}
void CLAP_ABI hPresetLoaded (const clap_host_t* h, uint32_t, const char* loc, const char* key)
{
    checkHostPtr (h, "host_preset_load.loaded");
    if (!loc || !key)
    {
        std::fprintf (stderr, "FAIL: host_preset_load.loaded received NULL location/key (crashes FL Studio)!\n");
        std::abort();
    }
    ++static_cast<StrictHostCtx*> (h->host_data)->presetLoadedCalls;
}
const clap_host_preset_load_t kHostPresetLoad { hPresetError, hPresetLoaded };

void CLAP_ABI hStateDirty (const clap_host_t* h)
{
    checkHostPtr (h, "host_state.mark_dirty");
    ++static_cast<StrictHostCtx*> (h->host_data)->stateDirtyCalls;
}
const clap_host_state_t kHostState { hStateDirty };

const void* CLAP_ABI hostGetExtension (const clap_host_t* h, const char* id)
{
    checkHostPtr (h, "host.get_extension");
    if (!id) return nullptr;
    if (std::strcmp (id, CLAP_EXT_PARAMS) == 0) return &kHostParams;
    if (std::strcmp (id, CLAP_EXT_PRESET_LOAD) == 0 || std::strcmp (id, CLAP_EXT_PRESET_LOAD_COMPAT) == 0) return &kHostPresetLoad;
    if (std::strcmp (id, CLAP_EXT_STATE) == 0) return &kHostState;
    return nullptr;
}
void CLAP_ABI hostRequestRestart (const clap_host_t* h) { checkHostPtr (h, "host.request_restart"); }
void CLAP_ABI hostRequestProcess (const clap_host_t* h) { checkHostPtr (h, "host.request_process"); }
void CLAP_ABI hostRequestCallback (const clap_host_t* h)
{
    checkHostPtr (h, "host.request_callback");
    ++static_cast<StrictHostCtx*> (h->host_data)->callbackRequests;
}

uint32_t CLAP_ABI emptyInSize (const clap_input_events_t*) { return 0; }
const clap_event_header_t* CLAP_ABI emptyInGet (const clap_input_events_t*, uint32_t) { return nullptr; }
bool CLAP_ABI strictOutPush (const clap_output_events_t* list, const clap_event_header_t* h)
{
    auto* ctx = static_cast<StrictHostCtx*> (list->ctx);
    if (!ctx || !h) return false;
    if (h->time < ctx->lastOutTime)
    {
        std::fprintf (stderr, "FAIL: out_events non-monotonic time (%u < %u)!\n", h->time, ctx->lastOutTime);
        std::abort();
    }
    ctx->lastOutTime = h->time;
    if (h->space_id == CLAP_CORE_EVENT_SPACE_ID)
    {
        if (h->type == CLAP_EVENT_PARAM_GESTURE_BEGIN)
            ctx->openGesture = reinterpret_cast<const clap_event_param_gesture_t*> (h)->param_id;
        else if (h->type == CLAP_EVENT_PARAM_GESTURE_END)
            ctx->openGesture = CLAP_INVALID_ID;
        else if (h->type == CLAP_EVENT_PARAM_VALUE)
        {
            ++ctx->outParamValues;
            const auto* pv = reinterpret_cast<const clap_event_param_value_t*> (h);
            if (ctx->openGesture != pv->param_id)
            {
                ++ctx->bareParamValues;
                std::fprintf (stderr, "FAIL: bare CLAP_EVENT_PARAM_VALUE without gesture (id=%u)!\n", pv->param_id);
                std::abort();
            }
        }
    }
    return true;
}

struct MemStream
{
    std::vector<uint8_t> data;
    size_t readPos = 0;

    static int64_t CLAP_ABI write (const clap_ostream_t* s, const void* buf, uint64_t size)
    {
        auto* self = static_cast<MemStream*> (s->ctx);
        const auto* b = static_cast<const uint8_t*> (buf);
        self->data.insert (self->data.end(), b, b + size);
        return int64_t (size);
    }

    static int64_t CLAP_ABI read (const clap_istream_t* s, void* buf, uint64_t size)
    {
        auto* self = static_cast<MemStream*> (s->ctx);
        size_t avail = (self->readPos < self->data.size()) ? (self->data.size() - self->readPos) : 0;
        size_t n = avail < size ? avail : size_t (size);
        if (n > 0)
        {
            std::memcpy (buf, self->data.data() + self->readPos, n);
            self->readPos += n;
        }
        return int64_t (n);
    }
};

void writePpm (const std::string& path, const uint32_t* argb, int w, int h)
{
    FILE* f = std::fopen (path.c_str(), "wb");
    if (!f) return;
    std::fprintf (f, "P6\n%d %d\n255\n", w, h);
    std::vector<uint8_t> row (size_t (w) * 3);
    for (int y = 0; y < h; ++y)
    {
        const uint32_t* src = argb + size_t (y) * size_t (w);
        for (int x = 0; x < w; ++x)
        {
            const uint32_t p = src[x];
            row[size_t (x) * 3 + 0] = uint8_t ((p >> 16) & 0xFFu);
            row[size_t (x) * 3 + 1] = uint8_t ((p >> 8) & 0xFFu);
            row[size_t (x) * 3 + 2] = uint8_t (p & 0xFFu);
        }
        std::fwrite (row.data(), 1, row.size(), f);
    }
    std::fclose (f);
}

std::string resolveBinaryPath (const std::string& clapPath, std::string& baseOut)
{
    size_t slash = clapPath.find_last_of ("/\\");
    std::string base = (slash == std::string::npos) ? clapPath : clapPath.substr (slash + 1);
    if (base.size() > 5 && base.substr (base.size() - 5) == ".clap")
        base = base.substr (0, base.size() - 5);
    baseOut = base;
#ifdef __APPLE__
    return clapPath + "/Contents/MacOS/" + base;
#else
    return clapPath;
#endif
}

// Reports a host refuses (0.1.5) -------------------------------------------------------------------------------------
// The plug-in inside the bundle (src/psychic.cpp, exported as hdslave_inner_clap_entry), driven directly: a desktop
// host may refuse an output event when its queue is full, and may flush an instance that is not active. What the
// plug-in could not send is kept and sent later, asks for a block (or a flush, inactive), and a flush with no output
// queue asks for nothing from inside it.
namespace reports
{
int checks = 0, failures = 0;
#define RCHECK(c) do { ++reports::checks; if (! (c)) { ++reports::failures; std::fprintf (stderr, "FAIL: %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

int processRequests = 0, flushRequests = 0;
void CLAP_ABI rescan (const clap_host_t*, clap_param_rescan_flags) {}
void CLAP_ABI clear (const clap_host_t*, clap_id, clap_param_clear_flags) {}
void CLAP_ABI requestFlush (const clap_host_t*) { ++flushRequests; }
const clap_host_params_t hostParams { rescan, clear, requestFlush };
const void* CLAP_ABI extension (const clap_host_t*, const char* id) { return std::strcmp (id, CLAP_EXT_PARAMS) == 0 ? &hostParams : nullptr; }
void CLAP_ABI nothing (const clap_host_t*) {}
void CLAP_ABI requestProcess (const clap_host_t*) { ++processRequests; }
const clap_host_t host { CLAP_VERSION, nullptr, "report test", "hdslave", "", "1", extension, nothing, requestProcess, nothing };

struct In
{
    std::vector<clap_event_param_value_t> list;
    void param (uint32_t time, clap_id id, double value)
    {
        clap_event_param_value_t e {};
        e.header = { sizeof (e), time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
        e.param_id = id;
        e.note_id = e.port_index = e.channel = e.key = -1;
        e.value = value;
        list.push_back (e);
    }
    static uint32_t CLAP_ABI size (const clap_input_events_t* l) { return uint32_t (static_cast<const In*> (l->ctx)->list.size()); }
    static const clap_event_header_t* CLAP_ABI get (const clap_input_events_t* l, uint32_t i) { return &static_cast<const In*> (l->ctx)->list[i].header; }
    clap_input_events_t events { this, size, get };
};

// The host's output queue: `rejected` refuses one parameter's values (a full queue), which are then not recorded.
struct Out
{
    struct Value { clap_id id; double value; uint32_t time, flags; };
    std::vector<Value> values;
    clap_id rejected = CLAP_INVALID_ID;
    clap_id rejectedAtZero = CLAP_INVALID_ID; // refused at a call's first frame only
    clap_id rejectedOnce = CLAP_INVALID_ID;   // its next value refused, the later ones taken
    static bool CLAP_ABI push (const clap_output_events_t* l, const clap_event_header_t* h)
    {
        auto* self = static_cast<Out*> (l->ctx);
        if (h->space_id == CLAP_CORE_EVENT_SPACE_ID && h->type == CLAP_EVENT_PARAM_VALUE)
        {
            const auto* v = reinterpret_cast<const clap_event_param_value_t*> (h);
            if (v->param_id == self->rejected || (v->param_id == self->rejectedAtZero && h->time == 0)) return false;
            if (v->param_id == self->rejectedOnce)
            {
                self->rejectedOnce = CLAP_INVALID_ID;
                return false;
            }
            self->values.push_back ({ v->param_id, v->value, h->time, h->flags });
        }
        return true;
    }
    clap_output_events_t list { this, push };
    std::vector<double> of (clap_id id) const
    {
        std::vector<double> found;
        for (const auto& v : values) if (v.id == id) found.push_back (v.value);
        return found;
    }
    // How many times `id` was heard at `value`, each checked for `flags`.
    int heard (clap_id id, double value, uint32_t flags) const
    {
        int n = 0;
        for (const auto& v : values)
            if (v.id == id && v.value == value)
            {
                ++n;
                RCHECK (v.flags == flags);
            }
        return n;
    }
};

struct Inner
{
    const clap_plugin_t* plugin = nullptr;
    const clap_plugin_params_t* params = nullptr;
    const melodee_screen_t* screen = nullptr;
    std::map<std::string, clap_id> ids;
    bool active = false;
    explicit Inner (const clap_plugin_factory_t* f)
    {
        plugin = f->create_plugin (f, &host, f->get_plugin_descriptor (f, 0)->id);
        RCHECK (plugin && plugin->init (plugin));
        params = static_cast<const clap_plugin_params_t*> (plugin->get_extension (plugin, CLAP_EXT_PARAMS));
        screen = static_cast<const melodee_screen_t*> (plugin->get_extension (plugin, MELODEE_SCREEN_CLAP));
        for (uint32_t i = 0; i < params->count (plugin); ++i)
        {
            clap_param_info_t info {};
            params->get_info (plugin, i, &info);
            ids[info.name] = info.id;
        }
        activate();
    }
    ~Inner()
    {
        if (active) deactivate();
        plugin->destroy (plugin);
    }
    void activate()
    {
        RCHECK (plugin->activate (plugin, 48000.0, 1, 512) && plugin->start_processing (plugin));
        active = true;
    }
    void deactivate()
    {
        plugin->stop_processing (plugin);
        plugin->deactivate (plugin);
        active = false;
    }
    clap_id id (const char* name)
    {
        const auto it = ids.find (name);
        RCHECK (it != ids.end());
        return it == ids.end() ? CLAP_INVALID_ID : it->second;
    }
    double value (const char* name)
    {
        double v = -1.0;
        params->get_value (plugin, id (name), &v);
        return v;
    }
    // One 128-frame block, no transport (stopped).
    void block (In& in, Out& out)
    {
        float l[128] {}, r[128] {};
        float* outs[2] = { l, r };
        clap_audio_buffer_t buffer { outs, nullptr, 2, 0, 0 };
        clap_process_t p {};
        p.frames_count = 128;
        p.audio_outputs = &buffer;
        p.audio_outputs_count = 1;
        p.in_events = &in.events;
        p.out_events = &out.list;
        RCHECK (plugin->process (plugin, &p) != CLAP_PROCESS_ERROR);
    }
    void flush (In* in, Out* out) { params->flush (plugin, in ? &in->events : nullptr, out ? &out->list : nullptr); }
    bool input (uint32_t kind)
    {
        const melodee_screen_input_t e { kind, 1, 0 };
        return screen && screen->input (plugin, &e);
    }
};

// A button's release the host refuses is kept, asks for a block, and the next block or flush sends it once: 0, not for
// recording, as at first. Resending it never presses the button again.
void buttonReleaseRetry (const clap_plugin_factory_t* f)
{
    enum class First { process, flush, noOutput };
    for (const char* name : { "Bit Shift 1", "Bit Flip 1" })
        for (auto first : { First::process, First::flush, First::noOutput })
            for (bool inBlock : { false, true })
            {
                Inner a (f);
                In setup, press, none;
                Out ignored, out;
                setup.param (0, a.id ("Bits 1"), 1); // the write head on bit 1: a shift makes 2, a flip 0
                a.block (setup, ignored);
                const clap_id button = a.id (name);
                out.rejected = button;
                press.param (first == First::process ? 17 : 0, button, 1.0);
                const int before = processRequests;
                if (first == First::process) a.block (press, out);
                else a.flush (&press, first == First::noOutput ? nullptr : &out);
                RCHECK (processRequests > before);
                const double pressed = a.value ("Bits 1");
                RCHECK (pressed == (std::string (name) == "Bit Shift 1" ? 2 : 0));
                out.rejected = CLAP_INVALID_ID;
                out.values.clear();
                if (inBlock) a.block (none, out);
                else a.flush (&none, &out);
                RCHECK (out.heard (button, 0.0, CLAP_EVENT_DONT_RECORD) == 1);
                for (const auto& v : out.values)
                    if (v.id == button) RCHECK (v.time == 0); // the start of the block or flush, before its own events
                a.flush (&none, &out);
                a.block (none, out);
                RCHECK (out.heard (button, 0.0, CLAP_EVENT_DONT_RECORD) == 1);
                RCHECK (a.value (name) == 0 && a.value ("Bits 1") == pressed);
            }
}

// A button pressed through a flush while inactive acts there, as it always has, and reports itself released. Refused,
// the release asks for a flush (not a block) and the next flush sends it, once.
void inactiveButtonRelease (const clap_plugin_factory_t* f)
{
    for (bool refuse : { false, true })
    {
        Inner a (f);
        In setup, press, none;
        Out ignored, out;
        setup.param (0, a.id ("Bits 1"), 1);
        a.block (setup, ignored);
        const clap_id button = a.id ("Bit Shift 1");
        a.deactivate();
        if (refuse) out.rejected = button;
        press.param (0, button, 1.0);
        const int flushesBefore = flushRequests, processBefore = processRequests;
        a.flush (&press, &out);
        RCHECK (a.value ("Bits 1") == 2);
        RCHECK (refuse ? flushRequests > flushesBefore : flushRequests == flushesBefore);
        RCHECK (processRequests == processBefore);
        if (refuse)
        {
            out.rejected = CLAP_INVALID_ID;
            a.flush (&none, &out);
        }
        RCHECK (out.heard (button, 0.0, CLAP_EVENT_DONT_RECORD) == 1);
        a.activate();
        a.block (none, out);
        a.block (none, out);
        RCHECK (out.heard (button, 0.0, CLAP_EVENT_DONT_RECORD) == 1 && a.value ("Bits 1") == 2);
    }
}

// An inactive flush with no output queue keeps what it could not send for a later flush and asks for no flush from
// inside it (a host answering with another such flush would loop): a release refused in a block, a press made in that
// flush (it acts, as it always has), a page edit.
void nullFlushNoLoop (const clap_plugin_factory_t* f)
{
    Inner a (f);
    In setup, press, flip, none;
    Out ignored, out;
    setup.param (0, a.id ("Bits 1"), 1);
    a.block (setup, ignored);
    const clap_id shift = a.id ("Bit Shift 1"), flipped = a.id ("Bit Flip 2"), bits = a.id ("Bits 1");
    out.rejected = shift;
    press.param (0, shift, 1.0);
    a.block (press, out);
    a.deactivate();
    RCHECK (a.input (MELODEE_SCREEN_PUSH) && a.input (MELODEE_SCREEN_PUSH)); // the cell editor, then SEQ 1's bit 1
    RCHECK (a.value ("Bits 1") == 3);
    const double bits2 = a.value ("Bits 2");
    const int before = flushRequests;
    flip.param (0, flipped, 1.0);
    a.flush (&flip, nullptr);
    const double after = a.value ("Bits 2");
    RCHECK (after != bits2);
    a.flush (&none, nullptr);
    a.flush (nullptr, nullptr);
    RCHECK (flushRequests == before);
    out.rejected = CLAP_INVALID_ID;
    out.values.clear();
    a.flush (&none, &out);
    RCHECK (out.heard (shift, 0.0, CLAP_EVENT_DONT_RECORD) == 1 && out.heard (flipped, 0.0, CLAP_EVENT_DONT_RECORD) == 1);
    RCHECK (out.heard (bits, 3.0, 0) == 1 && a.value ("Bits 2") == after);
}

// A value the engine set itself (Bit Shift's Bits) that the host refuses is kept, asks to be run (or flushed,
// inactive), and goes in the next block or flush, not for recording, as at first. The latest wins: two refused
// shifts send the second alone, once. A value the host sets meanwhile is not echoed back.
void engineReportRetry (const clap_plugin_factory_t* f)
{
    for (bool active : { true, false })
    {
        Inner a (f);
        In setup;
        Out ignored, out;
        setup.param (0, a.id ("Bits 1"), 1);
        a.block (setup, ignored);
        const clap_id bits = a.id ("Bits 1"), shift = a.id ("Bit Shift 1");
        if (! active) a.deactivate();
        auto call = [&] (clap_id id, double value) {
            In in;
            if (id != CLAP_INVALID_ID) in.param (0, id, value);
            if (active) a.block (in, out);
            else a.flush (&in, &out);
        };
        out.rejected = bits;
        const int processBefore = processRequests, flushesBefore = flushRequests;
        call (shift, 1.0);
        call (shift, 1.0);
        RCHECK (a.value ("Bits 1") == 4);
        RCHECK (active ? processRequests > processBefore : flushRequests > flushesBefore);
        RCHECK (active ? flushRequests == flushesBefore : processRequests == processBefore);
        out.rejected = CLAP_INVALID_ID;
        call (CLAP_INVALID_ID, 0);
        RCHECK (out.of (bits) == std::vector<double> { 4 } && out.heard (bits, 4.0, CLAP_EVENT_DONT_RECORD) == 1);
        call (CLAP_INVALID_ID, 0);
        RCHECK (out.of (bits).size() == 1);
        out.rejected = bits;
        call (shift, 1.0);
        RCHECK (a.value ("Bits 1") == 8);
        out.rejected = CLAP_INVALID_ID;
        out.values.clear();
        call (bits, 5.0);
        call (CLAP_INVALID_ID, 0);
        RCHECK (out.of (bits).empty() && a.value ("Bits 1") == 5);
    }
}

// A value the page set that the host refuses was already kept for the next block or flush; it now also asks to be
// run (or flushed, inactive). Sent, it is recordable, as a hand's edit is.
void screenReportRetry (const clap_plugin_factory_t* f)
{
    for (bool active : { true, false })
    {
        Inner a (f);
        In none;
        Out ignored, out;
        a.block (none, ignored);
        if (! active) a.deactivate();
        RCHECK (a.input (MELODEE_SCREEN_PUSH) && a.input (MELODEE_SCREEN_PUSH)); // the cell editor, then SEQ 1's bit 1
        RCHECK (a.value ("Bits 1") == 108);
        const clap_id bits = a.id ("Bits 1");
        out.rejected = bits;
        const int processBefore = processRequests, flushesBefore = flushRequests;
        if (active) a.block (none, out);
        else a.flush (&none, &out);
        RCHECK (active ? processRequests > processBefore : flushRequests > flushesBefore);
        out.rejected = CLAP_INVALID_ID;
        if (active) a.block (none, out);
        else a.flush (&none, &out);
        RCHECK (out.heard (bits, 108.0, 0) == 1 && out.of (bits).size() == 1);
    }
}

// A page edit the host refused, then a value the host sets itself (its retry refused too): the host's value stands,
// and the kept page value is never sent after it. A page edit taken after the host's value is the latest, and is sent.
void screenReportSuperseded (const clap_plugin_factory_t* f)
{
    for (bool active : { true, false })
    {
        Inner a (f);
        In none;
        Out ignored, out;
        a.block (none, ignored);
        if (! active) a.deactivate();
        const clap_id bits = a.id ("Bits 1");
        auto call = [&] (clap_id id, double value) {
            In in;
            if (id != CLAP_INVALID_ID) in.param (0, id, value);
            if (active) a.block (in, out);
            else a.flush (&in, &out);
        };
        RCHECK (a.input (MELODEE_SCREEN_PUSH) && a.input (MELODEE_SCREEN_PUSH)); // the cell editor, then SEQ 1's bit 1
        RCHECK (a.value ("Bits 1") == 108);
        out.rejected = bits;
        call (CLAP_INVALID_ID, 0); // N: the page's 108 refused
        call (bits, 5.0);          // N+1: the host sets 5; the page's retry refused again
        out.rejected = CLAP_INVALID_ID;
        call (CLAP_INVALID_ID, 0); // N+2: room
        call (CLAP_INVALID_ID, 0);
        // What the host hears last for Bits 1: its own 5, unless the plug-in told it something after.
        const auto told = out.of (bits);
        const double last = told.empty() ? 5.0 : told.back();
        RCHECK (last == 5 && a.value ("Bits 1") == 5);
        // The page again, after the host's value: bit 1 of 5 off, refused once, then sent.
        RCHECK (a.input (MELODEE_SCREEN_PUSH) && a.value ("Bits 1") == 4);
        out.rejected = bits;
        call (CLAP_INVALID_ID, 0);
        out.rejected = CLAP_INVALID_ID;
        out.values.clear();
        call (CLAP_INVALID_ID, 0);
        call (CLAP_INVALID_ID, 0);
        RCHECK (out.of (bits) == std::vector<double> { 4 } && out.heard (bits, 4.0, 0) == 1 && a.value ("Bits 1") == 4);
    }
}

// A page edit the host refused, retried in the call that has room again and also brings the host's own value for it
// (a flush, or a block with it at frame 0 or later): the retry goes after the call's own events, so the host's value
// stands and the page's older one never follows it.
void pageRetryAfterHostValue (const clap_plugin_factory_t* f)
{
    struct Case { bool active; uint32_t at; };
    for (const Case c : { Case { true, 0 }, Case { true, 50 }, Case { false, 0 } })
    {
        Inner a (f);
        In none, own;
        Out ignored, out;
        a.block (none, ignored);
        if (! c.active) a.deactivate();
        const clap_id bits = a.id ("Bits 1");
        RCHECK (a.input (MELODEE_SCREEN_PUSH) && a.input (MELODEE_SCREEN_PUSH)); // the cell editor, then SEQ 1's bit 1
        RCHECK (a.value ("Bits 1") == 108);
        out.rejected = bits;
        if (c.active) a.block (none, out);
        else a.flush (&none, &out);
        out.rejected = CLAP_INVALID_ID;
        out.values.clear();
        own.param (c.at, bits, 5.0);
        if (c.active) a.block (own, out);
        else a.flush (&own, &out);
        // What the host hears last for Bits 1: its own 5 at frame `at`, unless the plug-in told it something at that
        // frame or after.
        double last = 5.0;
        for (const auto& v : out.values)
            if (v.id == bits && v.time >= c.at) last = v.value;
        RCHECK (last == 5 && a.value ("Bits 1") == 5);
        out.values.clear();
        if (c.active) a.block (none, out);
        else a.flush (&none, &out);
        RCHECK (out.of (bits).empty());
    }
}

// A page edit the host refused, then a newer value the engine set itself (Bit Shift) that the host takes before the
// page's retry has gone: the engine's value stands, and the page's older one never follows it. The host refusing
// Bits 1 only at a block's first frame (in a flush, once) stands in for the exchange being busy as the call began, so
// that the page's retry waits while the engine's report goes: a test cannot hold the exchange to the frame.
void engineSupersedesPageEdit (const clap_plugin_factory_t* f)
{
    for (bool active : { true, false })
    {
        Inner a (f);
        In none;
        Out ignored, out;
        a.block (none, ignored);
        if (! active) a.deactivate();
        const clap_id bits = a.id ("Bits 1"), shift = a.id ("Bit Shift 1");
        auto call = [&] (bool press) {
            In in;
            if (press) in.param (0, shift, 1.0);
            if (active) a.block (in, out);
            else a.flush (&in, &out);
        };
        RCHECK (a.input (MELODEE_SCREEN_PUSH) && a.input (MELODEE_SCREEN_PUSH)); // the cell editor, then SEQ 1's bit 1
        RCHECK (a.value ("Bits 1") == 108);
        out.rejected = bits;
        call (false); // the page's 108 refused
        out.rejected = CLAP_INVALID_ID;
        (active ? out.rejectedAtZero : out.rejectedOnce) = bits;
        call (true); // Bit Shift: the engine's newer Bits 1
        out.rejectedAtZero = out.rejectedOnce = CLAP_INVALID_ID;
        call (false);
        call (false);
        const auto told = out.of (bits);
        RCHECK (a.value ("Bits 1") != 108 && ! told.empty() && told.back() == a.value ("Bits 1"));
    }
}

// A release the host refused (and refused again) goes at the start of the next call with room, before that call's own
// events: a new press of the same button there then gets its own release, and the host hears both (0 at frame 0, 0
// at the press), never one release for two presses. Refused at that start too, the kept release is not cancelled by
// the new press's own: it goes at the start of the call after. Each press acts once.
void releaseBeforeNextPress (const clap_plugin_factory_t* f)
{
    for (bool active : { true, false })
    {
        Inner a (f);
        In setup;
        Out ignored, out;
        setup.param (0, a.id ("Bits 1"), 1);
        a.block (setup, ignored);
        if (! active) a.deactivate();
        const clap_id button = a.id ("Bit Shift 1");
        auto call = [&] (bool press) {
            In in;
            if (press) in.param (active ? 3 : 0, button, 1.0);
            if (active) a.block (in, out);
            else a.flush (&in, &out);
        };
        auto releases = [&] {
            std::vector<uint32_t> at;
            for (const auto& v : out.values)
                if (v.id == button)
                {
                    RCHECK (v.value == 0 && v.flags == CLAP_EVENT_DONT_RECORD);
                    at.push_back (v.time);
                }
            return at;
        };
        out.rejected = button;
        call (true);  // N: pressed, its release refused
        call (false); // the retry refused too
        RCHECK (a.value ("Bits 1") == 2);
        out.rejected = CLAP_INVALID_ID;
        out.values.clear();
        call (true); // N+1: room, and the button pressed again
        RCHECK ((releases() == (active ? std::vector<uint32_t> { 0, 3 } : std::vector<uint32_t> { 0, 0 })));
        RCHECK (a.value ("Bits 1") == 4);
        out.values.clear();
        call (false);
        RCHECK (out.of (button).empty() && a.value ("Bits 1") == 4);
        out.rejected = button;
        call (true);
        out.rejected = CLAP_INVALID_ID;
        (active ? out.rejectedAtZero : out.rejectedOnce) = button;
        out.values.clear();
        call (true);
        out.rejectedAtZero = out.rejectedOnce = CLAP_INVALID_ID;
        call (false);
        call (false);
        RCHECK ((releases() == (active ? std::vector<uint32_t> { 3, 0 } : std::vector<uint32_t> { 0, 0 })));
        RCHECK (a.value ("Bits 1") == 16);
    }
}

bool run (const clap_plugin_entry_t* inner)
{
    const auto* f = inner ? static_cast<const clap_plugin_factory_t*> (inner->get_factory (CLAP_PLUGIN_FACTORY_ID)) : nullptr;
    if (! f)
    {
        std::fprintf (stderr, "FAIL: no hdslave_inner_clap_entry in the bundle\n");
        return false;
    }
    buttonReleaseRetry (f);
    inactiveButtonRelease (f);
    nullFlushNoLoop (f);
    engineReportRetry (f);
    screenReportRetry (f);
    screenReportSuperseded (f);
    pageRetryAfterHostValue (f);
    engineSupersedesPageEdit (f);
    releaseBeforeNextPress (f);
    std::printf ("%s  refused reports: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures == 0;
}
} // namespace reports

bool testOnePlugin (const std::string& clapPath, const std::string& snapDir)
{
    std::string baseName;
    const std::string binPath = resolveBinaryPath (clapPath, baseName);

#ifdef _WIN32
    HMODULE lib = LoadLibraryA (binPath.c_str());
    if (!lib)
    {
        std::fprintf (stderr, "FAIL: LoadLibrary(%s) failed\n", binPath.c_str());
        return false;
    }
    const auto* entry = reinterpret_cast<const clap_plugin_entry_t*> (GetProcAddress (lib, "clap_entry"));
#else
    void* lib = dlopen (binPath.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!lib)
    {
        std::fprintf (stderr, "FAIL: dlopen(%s): %s\n", binPath.c_str(), dlerror());
        return false;
    }
    const auto* entry = reinterpret_cast<const clap_plugin_entry_t*> (dlsym (lib, "clap_entry"));
#endif

    if (!entry || !entry->init (clapPath.c_str()))
    {
        std::fprintf (stderr, "FAIL: entry missing or init failed for %s\n", binPath.c_str());
        return false;
    }

    const auto* factory = static_cast<const clap_plugin_factory_t*> (entry->get_factory (CLAP_PLUGIN_FACTORY_ID));
    if (!factory || factory->get_plugin_count (factory) == 0)
    {
        std::fprintf (stderr, "FAIL: no plugins in factory for %s\n", clapPath.c_str());
        return false;
    }

    const auto* desc = factory->get_plugin_descriptor (factory, 0);
    if (!staterescan::stateLoadRescanCheck (factory, desc->id))
    {
        std::fprintf (stderr, "FAIL: %s: the state-load checks above failed\n", desc->id);
        return false;
    }
    StrictHostCtx ctx {};
    clap_host_t host { CLAP_VERSION, &ctx, "hdslave-strict-host", "hdslave", "", "1.0.0",
                       hostGetExtension, hostRequestRestart, hostRequestProcess, hostRequestCallback };
    ctx.expectedHost = &host;

    const clap_plugin_t* plug = factory->create_plugin (factory, &host, desc->id);
    if (!plug || !plug->init (plug))
    {
        std::fprintf (stderr, "FAIL: create/init failed for %s\n", desc->id);
        return false;
    }

    // 1. Verify CLAP_EXT_GUI
    const auto* gui = static_cast<const clap_plugin_gui_t*> (plug->get_extension (plug, CLAP_EXT_GUI));
    const char* api = nullptr;
    bool floating = true;
    uint32_t gw = 0, gh = 0;
    if (!gui || !gui->get_preferred_api (plug, &api, &floating) || floating || !api || !gui->get_size (plug, &gw, &gh) || gw < 1000 || gh < 640)
    {
        std::fprintf (stderr, "FAIL: invalid GUI config for %s (%ux%u)\n", desc->id, gw, gh);
        return false;
    }

    // 2. Verify CLAP_EXT_PARAMS
    const auto* params = static_cast<const clap_plugin_params_t*> (plug->get_extension (plug, CLAP_EXT_PARAMS));
    if (!params) return false;
    const uint32_t pCount = params->count (plug);
    std::set<std::string> modules;
    for (uint32_t i = 0; i < pCount; ++i)
    {
        clap_param_info_t info {};
        if (params->get_info (plug, i, &info))
            modules.insert (info.module);
    }

    // 3. Verify CLAP_EXT_STATE round-trip
    const auto* state = static_cast<const clap_plugin_state_t*> (plug->get_extension (plug, CLAP_EXT_STATE));
    MemStream ms;
    clap_ostream_t os { &ms, MemStream::write };
    if (!state || !state->save (plug, &os) || ms.data.size() < 12 || std::memcmp (ms.data.data(), "HDSD", 4) != 0)
    {
        std::fprintf (stderr, "FAIL: state save envelope invalid for %s\n", desc->id);
        return false;
    }
    clap_istream_t is { &ms, MemStream::read };
    if (!state->load (plug, &is))
    {
        std::fprintf (stderr, "FAIL: state load failed for %s\n", desc->id);
        return false;
    }

    // 4. Audio processing
    if (!plug->activate (plug, 48000.0, 32, 512) || !plug->start_processing (plug))
        return false;

    float inL[256] {}, inR[256] {}, outL[256] {}, outR[256] {};
    float* inPtrs[2] = { inL, inR };
    float* outPtrs[2] = { outL, outR };
    clap_audio_buffer_t inBuf { inPtrs, nullptr, 2, 0, 0 };
    clap_audio_buffer_t outBuf { outPtrs, nullptr, 2, 0, 0 };
    clap_input_events_t inEv { nullptr, emptyInSize, emptyInGet };
    clap_output_events_t outEv { &ctx, strictOutPush };

    for (int blk = 0; blk < 4; ++blk)
    {
        ctx.lastOutTime = 0;
        clap_process_t proc {};
        proc.steady_time = blk * 256;
        proc.frames_count = 256;
        proc.audio_inputs = &inBuf;
        proc.audio_inputs_count = 1;
        proc.audio_outputs = &outBuf;
        proc.audio_outputs_count = 1;
        proc.in_events = &inEv;
        proc.out_events = &outEv;
        plug->process (plug, &proc);
        for (int i = 0; i < 256; ++i)
        {
            if (!std::isfinite (outL[i]) || !std::isfinite (outR[i]))
                return false;
        }
    }

    // 5. Strict Preset Load stress test (exercises proxy host trampolines + deferred on_main_thread!) + UI render
    const auto* dbg = static_cast<const hdslave_desktop_debug_api_t*> (plug->get_extension (plug, "com.hdslave.desktop.debug/1"));
    int pPresets = 0;
    double renderMs = 0.0;
    if (dbg)
    {
        if (!dbg->ui_open (plug)) return false;
        pPresets = dbg->preset_count (plug);
        clap_event_note_t testNote {};
        testNote.header = { sizeof (testNote), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_ON, 0 };
        testNote.note_id = -1;
        testNote.port_index = 0;
        testNote.channel = 0;
        testNote.key = 48;
        testNote.velocity = 0.85;
        auto oneNoteSize = [] (const clap_input_events_t*) -> uint32_t { return 1; };
        auto oneNoteGet = [] (const clap_input_events_t* l, uint32_t) -> const clap_event_header_t* {
            return static_cast<const clap_event_header_t*> (l->ctx);
        };
        clap_input_events_t noteIn { &testNote.header, oneNoteSize, oneNoteGet };

        for (int pi = 0; pi < pPresets; ++pi)
        {
            if (!dbg->preset_load (plug, pi))
            {
                std::fprintf (stderr, "FAIL: preset_load(%d) failed for %s\n", pi, desc->id);
                return false;
            }
            if (plug->on_main_thread) plug->on_main_thread (plug);

            // Render 6 blocks with a note-on + subtle audio input to catch any NaN/Inf in every single preset!
            for (int blk = 0; blk < 6; ++blk)
            {
                for (int i = 0; i < 256; ++i) inL[i] = inR[i] = 0.1f * std::sin (float (i) * 0.05f);
                ctx.lastOutTime = 0;
                clap_process_t proc {};
                proc.steady_time = (pi * 6 + blk) * 256;
                proc.frames_count = 256;
                proc.audio_inputs = &inBuf;
                proc.audio_inputs_count = 1;
                proc.audio_outputs = &outBuf;
                proc.audio_outputs_count = 1;
                proc.in_events = (blk == 0) ? &noteIn : &inEv;
                proc.out_events = &outEv;
                plug->process (plug, &proc);
                for (int i = 0; i < 256; ++i)
                {
                    if (!std::isfinite (outL[i]) || !std::isfinite (outR[i]))
                    {
                        std::fprintf (stderr, "FAIL: non-finite audio on preset %d in %s\n", pi, desc->id);
                        return false;
                    }
                }
            }
        }
        if (pPresets > 0)
        {
            dbg->preset_load (plug, 0);
            if (plug->on_main_thread) plug->on_main_thread (plug);
        }

        // Exercise live screen click/drag + process block to prove SafeOutputEvents brackets every tellHost push
        dbg->ui_mouse (plug, 0, 200, 200, 0, 0, 0, 1);
        dbg->ui_mouse (plug, 1, 260, 200, 0, 0, 0, 1);
        dbg->ui_mouse (plug, 2, 260, 200, 0, 0, 0, 1);
        dbg->ui_mouse (plug, 0, 200, 200, 0, 0, 0, 1);
        dbg->ui_mouse (plug, 2, 200, 200, 0, 0, 0, 1);
        ctx.lastOutTime = 0;
        clap_process_t proc {};
        proc.steady_time = 1024;
        proc.frames_count = 256;
        proc.audio_inputs = &inBuf;
        proc.audio_inputs_count = 1;
        proc.audio_outputs = &outBuf;
        proc.audio_outputs_count = 1;
        proc.in_events = &inEv;
        proc.out_events = &outEv;
        plug->process (plug, &proc);
        if (plug->on_main_thread) plug->on_main_thread (plug);

        int pw = 0, ph = 0;
        const uint32_t* px = dbg->ui_render (plug, int (gw), int (gh), 1, &pw, &ph);
        if (!px || pw != int (gw) || ph != int (gh))
        {
            std::fprintf (stderr, "FAIL: ui_render failed for %s\n", desc->id);
            return false;
        }
        renderMs = dbg->ms_per_full_render (plug, int (gw), int (gh), 1);

        if (!snapDir.empty())
            writePpm (snapDir + "/" + baseName + ".ppm", px, pw, ph);

        dbg->ui_close (plug);
    }

    std::printf ("PASS  %-22s  gui=%s (%ux%u)  params=%3u  mods=%2zu  presets=%2d  render=%.1fms  rescans=%d\n",
                 desc->name, api, gw, gh, pCount, modules.size(), pPresets, renderMs, ctx.paramRescans);

    plug->stop_processing (plug);
    plug->deactivate (plug);
    plug->destroy (plug);

#ifdef _WIN32
    const auto* inner = reinterpret_cast<const clap_plugin_entry_t*> (GetProcAddress (lib, "hdslave_inner_clap_entry"));
#else
    const auto* inner = reinterpret_cast<const clap_plugin_entry_t*> (dlsym (lib, "hdslave_inner_clap_entry"));
#endif
    const bool reported = reports::run (inner); // the bundle's entry has initialised it
    entry->deinit();

#ifdef _WIN32
    FreeLibrary (lib);
#else
    dlclose (lib);
#endif
    return reported;
}
} // namespace

int main (int argc, char** argv)
{
    std::string snapDir;
    std::vector<std::string> plugins;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp (argv[i], "--snap") == 0 && i + 1 < argc)
            snapDir = argv[++i];
        else
            plugins.push_back (argv[i]);
    }
    if (plugins.empty())
    {
        std::fprintf (stderr, "Usage: %s [--snap <dir>] <plugin1.clap> ...\n", argv[0]);
        return 1;
    }
    int failures = 0;
    for (const auto& p : plugins)
    {
        if (!testOnePlugin (p, snapDir))
            ++failures;
    }
    if (failures > 0)
    {
        std::fprintf (stderr, "%d plugin(s) failed.\n", failures);
        return 1;
    }
    std::printf ("All %zu plugins passed strict host, preset & UI tests!\n", plugins.size());
    return 0;
}
