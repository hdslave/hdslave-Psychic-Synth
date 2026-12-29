// Psychic: a generative analog-style synthesizer as a CLAP plug-in, made for the Akai MPC Sample.
// This file is the CLAP side: the factory, ports, parameters, state, presets and the process call, which cuts the
// block at each event so every change lands on its frame. The sound and the sequencers are in engine.h.
#include "engine.h"
#include "params.h"
#include "presets.h"
#include "screen.h"
#ifdef PSYCHIC_SP16
#include "screen_sp16.h"
#include <sixteen/screen-v1.h>
#endif

#include <clap/clap.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>
#include <sched.h>

namespace psychic
{
namespace
{
// Stereo: its one output is a stereo port (the same signal both sides).
const char* const features[] = { CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SYNTHESIZER, CLAP_PLUGIN_FEATURE_STEREO, nullptr };

const clap_plugin_descriptor descriptor {
    CLAP_VERSION, "com.hdslave.psychic", "hdslave Psychic", "hdslave", "", "", "", PSYCHIC_VERSION,
    "A sine VCO and a triangle Mod VCO with through-zero FM, a wavefolder and a state-variable filter, played by two "
    "corruptible 8-bit sequencers in time with the host",
    features,
};

// The pads as Melodee reads them from a plug-in's library (0.3.0): with this, a plug-in track on Psychic plays its pads
// as drums, notes 36-51 (pads A01-A16) whatever the track's octave, key or scale, its Keys page names them, and - / +
// move the bank (16 keys) instead of the octave: with Run on, Engine::note reads every bank as the same 16 step pads,
// an octave a bank apart (with Run off every key is its own note). Kept in the binary by padsJson(), called from
// pluginInit.
[[gnu::used]] const char padMapJson[] =
    "{\"pad_layout\":\"drums\",\"name\":\"hdslave Psychic\",\"levels\":{"
    "\"s1b1\":{\"name\":\"S1 Bit 1\",\"note\":36},\"s1b2\":{\"name\":\"S1 Bit 2\",\"note\":37},"
    "\"s1b3\":{\"name\":\"S1 Bit 3\",\"note\":38},\"s1b4\":{\"name\":\"S1 Bit 4\",\"note\":39},"
    "\"s1b5\":{\"name\":\"S1 Bit 5\",\"note\":40},\"s1b6\":{\"name\":\"S1 Bit 6\",\"note\":41},"
    "\"s1b7\":{\"name\":\"S1 Bit 7\",\"note\":42},\"s1b8\":{\"name\":\"S1 Bit 8\",\"note\":43},"
    "\"s2b1\":{\"name\":\"S2 Bit 1\",\"note\":44},\"s2b2\":{\"name\":\"S2 Bit 2\",\"note\":45},"
    "\"s2b3\":{\"name\":\"S2 Bit 3\",\"note\":46},\"s2b4\":{\"name\":\"S2 Bit 4\",\"note\":47},"
    "\"s2b5\":{\"name\":\"S2 Bit 5\",\"note\":48},\"s2b6\":{\"name\":\"S2 Bit 6\",\"note\":49},"
    "\"s2b7\":{\"name\":\"S2 Bit 7\",\"note\":50},\"s2b8\":{\"name\":\"S2 Bit 8\",\"note\":51}}}";
const char* padsJson()
{
    const char* volatile json = padMapJson;
    return json;
}

struct Plugin
{
    clap_plugin clap {};
    const clap_host* host = nullptr;
    // Every parameter's value. The audio thread writes it from events and from the engine's own changes; the main
    // thread reads it, and writes all of them when a state or a preset is loaded. The engine takes those at the
    // next block.
    std::atomic<float> values[paramCount];
    std::atomic<bool> mainChanged { false }; // the main thread loaded values: give them to the engine
    // The buffer (Save and Recall), mirrored for the state: written by the audio thread when Save is pressed, by the
    // main thread when a state is loaded.
    std::atomic<float> buffer[seqStateCount];
    std::atomic<bool> bufferFull { false };
    std::atomic<bool> bufferLoaded { false }; // the main thread loaded a buffer: give it to the engine
    // Who is writing several of these at once. The main thread waits for it (loading, saving); the audio thread only
    // tries, and if the main thread has it, what it would write waits for a later block. `loads` counts the main
    // thread's loads: a load that lands while a block plays wins over what the engine changed in that block.
    std::atomic<bool> exchange { false };
    std::atomic<uint32_t> loads { 0 };
    const melodee_screen_host_t* hostScreen = nullptr;
    PageKeys keys;
    const clap_host_params* hostParams = nullptr;
    const clap_host_tail* hostTail = nullptr;
    std::atomic<bool> tailPending { false }; // Drone or EG2 Decay moved: tell the host from the next block
    std::atomic<uint32_t> bufferRevision { 0 };
    uint32_t paintedRevision = 0;
    ScreenFeed feed;
    Screen screen { values, feed };
#ifdef PSYCHIC_SP16
    // The SP-16 page (org.sixteen.screen/2 and /1) and the host extensions it uses. open16 and redraw16 let any thread
    // ask for a render once (askRedraw16); playing16 is the transport, for the orbiting eye.
    const sixteen_host_screen_t* hostScreen16 = nullptr;
    const clap_host_remote_controls* hostRemote = nullptr;
    const clap_host_timer_support* hostTimer = nullptr;
    const clap_host_state* hostState = nullptr;
    std::atomic<bool> open16 { false }, redraw16 { false }, playing16 { false };
    ScreenSp16 screen16 { values, feed, playing16 };
    clap_id timer16 = CLAP_INVALID_ID, suggested16 = CLAP_INVALID_ID;
    uint32_t paintedRevision16 = 0;
    // The gesture the page has queued for the host: begun, not yet ended (main thread, under the exchange).
    bool gesture16 = false;
    uint32_t gestureId16 = CLAP_INVALID_ID;
#endif
    int64_t lastHit[2] { -1, -1 };
    bool audioValuesMoved = false;

    // Preserve the order of Save, Recall and individual edits even if several arrive in one block.
    // The exchange protects this queue. The audio side never waits on the main thread.
#ifdef PSYCHIC_SP16
    // The SP-16 page also queues a drag's gesture: 1 its begin, 2 its end (the edit names the parameter). They go to the
    // host in order with the values between them.
    struct Command
    {
        Screen::Edit edit;
        uint64_t frame;
        uint8_t gesture;
        unsigned generation = 0;
        Command() = default;
        Command (const Screen::Edit& e, uint64_t f, uint8_t g = 0) : edit (e), frame (f), gesture (g) {}
    };
#else
    struct Command { Screen::Edit edit; uint64_t frame; };
#endif
    static constexpr unsigned pageCapacity = 128;
    Command commands[pageCapacity] {};
    unsigned written = 0, taken = 0;
    struct PageValue { unsigned queued = 0; float tellValue = 0; bool tell = false; };
    PageValue edits[paramCount] {};
    std::atomic<bool> pageWaiting { false };
    // Reports the host refused (its queue full, or none in a flush), kept per parameter; only process and flush touch
    // them, and never both at once. A button's release goes again at the start of the next block or flush, before its
    // events (a new press there then has a release of its own), always 0. A value the engine set goes again at the end
    // of the next one, as its parameter's value then, so a value the host sends there wins. Both not for recording,
    // as at first.
    bool resend[paramCount] {};
    bool releasesWaiting = false, valuesWaiting = false;
    // Parameters the host set itself since the kept page values were last retried: a page value still kept for one is
    // older than the host's, and retryPageValues drops it. The kept page values (edits) are the exchange's, which
    // handle does not hold and the audio side never waits for, so handle only marks them here; this, like resend, is
    // the audio side's.
    bool hostSet[paramCount] {};
    Engine engine;
    bool active = false;
    // Frames rendered since creation (the audio side counts them; a page press is stamped with the count, so its
    // age is in rendered frames and a sleeping host, which renders none, cannot expire it). The rate, for the
    // press's 500 ms in frames and the reported tail.
    std::atomic<uint64_t> audioFrames { 0 };
    std::atomic<double> sampleRate { 48000.0 };
#ifdef PSYCHIC_SP16
    // A delayed BEGIN must not let an old touch overtake subsequent automation.
    std::atomic<unsigned> hostGeneration[paramCount] {};
#endif
};

Plugin& of (const clap_plugin* p) { return *static_cast<Plugin*> (p->plugin_data); }

void lockMain (Plugin& p)
{
    for (bool free = false; ! p.exchange.compare_exchange_weak (free, true, std::memory_order_acquire); free = false)
        sched_yield();
}
bool tryLockAudio (Plugin& p)
{
    bool free = false;
    return p.exchange.compare_exchange_strong (free, true, std::memory_order_acquire);
}
void unlock (Plugin& p) { p.exchange.store (false, std::memory_order_release); }

#ifdef PSYCHIC_SP16
// Any thread, after the change is stored: one request until the next render clears it. The fences make sure that
// either the render reads the change, or the change sees the flag cleared and asks again.
void askRedraw16 (Plugin& p)
{
    std::atomic_thread_fence (std::memory_order_seq_cst);
    if (p.hostScreen16 && p.open16.load (std::memory_order_relaxed) && ! p.redraw16.exchange (true, std::memory_order_relaxed))
        p.hostScreen16->request_redraw (p.host);
}
void clearRedraw16 (Plugin& p)
{
    p.redraw16.store (false, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_seq_cst);
}
#endif

void requestPaint (Plugin& p, uint32_t flags = 0)
{
    if (p.hostScreen && p.hostScreen->redraw) p.hostScreen->redraw (p.host, flags);
#ifdef PSYCHIC_SP16
    askRedraw16 (p);
#endif
}

// Drone and EG2 Decay are what tailGet reads: a caching host re-reads the tail only when told it changed.
// That notice is an audio-thread call, so a change from any thread (an event, a page edit, a state or preset
// load) only sets this; process sends it.
void markTail (Plugin& p, uint32_t id, float before, float after)
{
    if ((id == ParamId::eg2Decay || id == ParamId::drone) && before != after)
        p.tailPending.store (true, std::memory_order_release);
}
void sendTail (Plugin& p) // the audio thread (process)
{
    if (p.tailPending.exchange (false, std::memory_order_acquire) && p.hostTail && p.hostTail->changed)
        p.hostTail->changed (p.host);
}

// Publish clock positions and actual hits once per audio block. The page never reads the engine.
void publishScreen (Plugin& p)
{
#ifndef PSYCHIC_SP16
    if (!p.hostScreen) return;
#endif
    uint32_t heads = 0;
    bool moved = p.audioValuesMoved;
    p.audioValuesMoved = false;
    for (int s = 0; s < 2; ++s)
    {
        heads |= (uint32_t) p.engine.screenCell (s,false) << (s*10);
        heads |= (uint32_t) p.engine.screenCell (s,true) << (s*10+5);
        const auto hit = p.engine.screenHitFrame (s);
        if (hit >= 0 && hit != p.lastHit[s])
        {
            p.feed.hits[s].fetch_add (1, std::memory_order_release);
            moved = true;
        }
        p.lastHit[s] = hit;
#ifdef PSYCHIC_SP16
        const float held = p.engine.screenHeld (s), shift = p.engine.screenShift (s);
        if (held != p.feed.held[s].load (std::memory_order_relaxed) || shift != p.feed.shift[s].load (std::memory_order_relaxed))
        {
            p.feed.held[s].store (held, std::memory_order_relaxed);
            p.feed.shift[s].store (shift, std::memory_order_relaxed);
            moved = true;
        }
        // Only FLOW polls these on the screen timer. A decay never requests paints at audio-block rate.
        p.feed.envelope[s].store (p.engine.screenMeter (s), std::memory_order_relaxed);
#endif
    }
    if (heads != p.feed.heads.load (std::memory_order_relaxed))
    {
        p.feed.heads.store (heads, std::memory_order_release);
        moved = true;
    }
    if (moved) requestPaint (p);
}

// Parameters --------------------------------------------------------------------------------------------------

uint32_t paramsCount (const clap_plugin*) { return paramCount; }

bool paramsInfo (const clap_plugin*, uint32_t index, clap_param_info* info)
{
    if (index >= paramCount)
        return false;
    const auto& p = paramTable[index];
    *info = {};
    info->id = p.id;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE | (p.kind != Kind::continuous ? (uint32_t) CLAP_PARAM_IS_STEPPED : 0u)
                | (p.kind == Kind::choice || p.kind == Kind::button ? (uint32_t) CLAP_PARAM_IS_ENUM : 0u);
    std::snprintf (info->name, sizeof (info->name), "%s", p.name);
    std::snprintf (info->module, sizeof (info->module), "%s", p.module);
    info->min_value = p.min;
    info->max_value = p.max;
    info->default_value = p.def;
    return true;
}

bool paramsValue (const clap_plugin* plugin, clap_id id, double* value)
{
    const int index = paramIndex (id);
    if (index < 0 || value == nullptr)
        return false;
    const auto& p = of (plugin);
    *value = p.feed.value (p.values, index);
    return true;
}

bool paramsToText (const clap_plugin*, clap_id id, double value, char* text, uint32_t size)
{
    const int index = paramIndex (id);
    if (index < 0 || size == 0 || text == nullptr)
        return false;
    formatParam (paramTable[index], (float) value, text, size);
    return true;
}

bool paramsFromText (const clap_plugin*, clap_id id, const char* text, double* value)
{
    const int index = paramIndex (id);
    if (index < 0 || text == nullptr || value == nullptr)
        return false;
    float v = 0.0f;
    if (! parseParam (paramTable[index], text, v))
        return false;
    *value = v;
    return true;
}

// A value the plug-in set itself (a button's release, the engine's own change): the host hears it, and does not
// record it as automation (which would then play the dice back over the sequence).
bool pushValue (const clap_output_events* out, uint32_t time, clap_id id, double value, uint32_t flags = CLAP_EVENT_DONT_RECORD)
{
    if (out == nullptr)
        return false;
    clap_event_param_value back {};
    back.header = { sizeof (back), time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, flags };
    back.param_id = id;
    back.note_id = back.port_index = back.channel = back.key = -1;
    back.value = value;
    return out->try_push (out, &back.header);
}

// A report the host refused waits for its next callback, so ask for one: a block while active (a host may not run a
// sleeping instrument), a flush while not. An inactive flush with no output queue asks for nothing: a host that
// answered with another such flush would loop. The next flush with a queue, or the next block, sends it.
void askToReport (Plugin& p, const clap_output_events* out)
{
    if (p.active)
    {
        if (p.host->request_process) p.host->request_process (p.host);
    }
    else if (out && p.hostParams && p.hostParams->request_flush)
        p.hostParams->request_flush (p.host);
}

// A value the plug-in set itself, for the host (pushValue); one the host refuses is kept for resendReports. A value
// heard is the latest, and an older one kept for its parameter is done with; a release heard leaves an older kept
// release to go (each press is released).
void report (Plugin& p, const clap_output_events* out, uint32_t time, int index, double value)
{
    const bool refused = ! pushValue (out, time, paramTable[index].id, value);
    if (paramTable[index].kind == Kind::button)
    {
        p.resend[index] |= refused;
        p.releasesWaiting |= refused;
    }
    else
    {
        p.resend[index] = refused;
        p.valuesWaiting |= refused;
    }
}

// The reports the host refused, again at `time`: the buttons' releases (`releases`: at a call's start, always 0, and
// resent a release never presses again), or the values the engine set (at a call's end: each parameter's value now,
// so the latest wins). True if any is refused again.
bool resendReports (Plugin& p, const clap_output_events* out, uint32_t time, bool releases)
{
    bool& waiting = releases ? p.releasesWaiting : p.valuesWaiting;
    if (! waiting)
        return false;
    bool refused = false;
    for (uint32_t i = 0; i < paramCount; ++i)
        if (p.resend[i] && (paramTable[i].kind == Kind::button) == releases)
        {
            const double value = releases ? 0.0 : (double) p.values[i].load (std::memory_order_relaxed);
            p.resend[i] = ! pushValue (out, time, paramTable[i].id, value);
            refused |= p.resend[i];
        }
    waiting = refused;
    return refused;
}

// A block's or flush's end: the engine's values the host refused before go again, after the call's own events; if
// anything still waits (a release goes at the next call's start), ask for that call.
void finishReports (Plugin& p, const clap_output_events* out, uint32_t time)
{
    resendReports (p, out, time, false);
    if (p.releasesWaiting || p.valuesWaiting)
        askToReport (p, out);
}

// One event: parameter values go to the engine at once; notes are pads (Engine::note: steps with Run on, the keyboard with Run off). What it sends
// back goes at the event's time, or the block's last frame for an event stamped past the block.
void handle (Plugin& p, const clap_event_header* e, const clap_output_events* out, uint32_t lastFrame)
{
    if (e->space_id != CLAP_CORE_EVENT_SPACE_ID)
        return;
    switch (e->type)
    {
        case CLAP_EVENT_PARAM_VALUE:
        {
            const auto* v = reinterpret_cast<const clap_event_param_value*> (e);
            const int index = paramIndex (v->param_id);
            if (index < 0)
                break;
            const auto& info = paramTable[index];
            const float value = clampParam (info, (float) v->value);
            // The host's own value: an engine value it refused before is done with, and so is a page value kept for
            // it (dropped by retryPageValues, which holds the exchange that guards it). A release kept for a button
            // still goes: each press is released.
            if (info.kind != Kind::button) p.resend[index] = false;
            p.hostSet[index] = true;
#ifdef PSYCHIC_SP16
            p.hostGeneration[index].fetch_add (1, std::memory_order_relaxed);
#endif
            if (info.kind == Kind::button)
            {
                // A press acts once; the button then reports itself released (kept if the host refuses it).
                if (value >= 0.5f)
                {
                    p.engine.press (info.id);
                    report (p, out, std::min (e->time, lastFrame), index, 0.0);
                }
                p.values[index].store (0.0f, std::memory_order_relaxed);
                break;
            }
            p.audioValuesMoved = true;
            markTail (p, info.id, p.values[index].load (std::memory_order_relaxed), value);
            p.values[index].store (value, std::memory_order_relaxed);
            p.engine.set (info.id, value);
            break;
        }
#ifdef PSYCHIC_SP16
        case CLAP_EVENT_NOTE_ON:
        case CLAP_EVENT_NOTE_OFF:
        case CLAP_EVENT_NOTE_CHOKE:
        {
            if (e->size < sizeof (clap_event_note)) break;
            const auto& n = *reinterpret_cast<const clap_event_note*> (e);
            if (n.port_index < -1 || n.port_index > 0 || n.channel < -1 || n.channel > 15 || n.key < -1 || n.key > 127 || n.note_id < -1) break;
            if (e->type == CLAP_EVENT_NOTE_ON)
            {
                if (n.port_index == 0 && n.channel >= 0 && n.key >= 0 && n.velocity >= 0.0 && n.velocity <= 1.0)
                    p.engine.note (n.key, (float) n.velocity, n.note_id, n.channel);
            }
            else p.engine.noteOff (n.key, n.note_id, n.channel, e->type == CLAP_EVENT_NOTE_CHOKE);
            break;
        }
        case CLAP_EVENT_MIDI:
        {
            if (e->size < sizeof (clap_event_midi)) break;
            const auto& m = *reinterpret_cast<const clap_event_midi*> (e);
            if (m.port_index != 0) break;
            const int type = m.data[0] & 0xf0, channel = m.data[0] & 15, key = m.data[1] & 127, value = m.data[2] & 127;
            if (type == 0x90 && value) p.engine.note (key, value / 127.0f, -1, channel);
            else if (type == 0x80 || type == 0x90) p.engine.noteOff (key, -1, channel);
            else if (type == 0xb0 && value == 0 && (key == 120 || key == 123))
                p.engine.noteOff (-1, -1, -1, key == 120);
            break;
        }
#else
        case CLAP_EVENT_NOTE_ON:
        {
            const auto* n = reinterpret_cast<const clap_event_note*> (e);
            if (n->velocity > 0.0 && n->key >= 0 && n->key < 128)
                p.engine.note (n->key, (float) n->velocity, n->note_id);
            break;
        }
        case CLAP_EVENT_NOTE_OFF:
        {
            // A hit rings out: the engine only marks the key as let go (Engine::noteOff).
            const auto* n = reinterpret_cast<const clap_event_note*> (e);
            p.engine.noteOff (n->key, n->note_id);
            break;
        }
        case CLAP_EVENT_NOTE_CHOKE:
        {
            // The host silencing (its CC 120, a choke group): the one voice stops, Drone included, whatever key
            // the choke names (the sequencers' steps played no key). A note off is not this: a hit rings out.
            const auto* n = reinterpret_cast<const clap_event_note*> (e);
            p.engine.noteOff (n->key, n->note_id);
            p.engine.silence();
            break;
        }
        case CLAP_EVENT_MIDI:
        {
            const auto* m = reinterpret_cast<const clap_event_midi*> (e);
            if ((m->data[0] & 0xf0) == 0x90 && m->data[2] > 0)
                p.engine.note (m->data[1] & 0x7f, (float) (m->data[2] & 0x7f) / 127.0f);
            else if ((m->data[0] & 0xf0) == 0x80 || (m->data[0] & 0xf0) == 0x90)
                p.engine.noteOff (m->data[1] & 0x7f);
            else if ((m->data[0] & 0xf0) == 0xb0 && (m->data[2] & 0x7f) == 0
                     && ((m->data[1] & 0x7f) == 120 || (m->data[1] & 0x7f) == 123))
            {
                // All Sound Off / All Notes Off at 0, on any channel: channel mode, never a parameter change
                // (no CC is mapped here; CC 121 has no pedal or controller of MIDI's to reset, so it does nothing).
                p.engine.noteOff (-1);
                p.engine.silence();
            }
            break;
        }
#endif
        default: break;
    }
}

// Whether the host sets parameter `id` itself in this call, after the page's commands now taken (`settingsIn`: those at
// frame 0 are already in, so only a later one counts).
bool hostSetsLater (const clap_input_events* in, clap_id id, bool settingsIn)
{
    const uint32_t count = in != nullptr ? in->size (in) : 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        const auto* e = in->get (in, i);
        if (e->space_id == CLAP_CORE_EVENT_SPACE_ID && e->type == CLAP_EVENT_PARAM_VALUE && (! settingsIn || e->time != 0)
            && reinterpret_cast<const clap_event_param_value*> (e)->param_id == id)
            return true;
    }
    return false;
}

// Flush can deliver values even while stopped. A press waits for process and its transport,
// and later edits wait behind it. A value the host's output queue refuses is kept for retryPageValues, which sends it
// after the call's own events. One the host sets itself later in the same call is not told: the host's is the last
// the engine takes, and telling the page's older one would leave the host showing it.
#ifdef PSYCHIC_SP16
// Called under the exchange lock. Keep bracket events even when their value is obsolete.
void discardSuperseded (Plugin& p)
{
    unsigned kept = p.taken;
    for (unsigned n = p.taken; n != p.written; ++n)
    {
        const auto& cmd = p.commands[n % Plugin::pageCapacity];
        if (! cmd.edit.press && ! cmd.gesture)
        {
            const int i = paramIndex (cmd.edit.id);
            if (cmd.generation != p.hostGeneration[i].load (std::memory_order_relaxed))
            {
                if (! --p.edits[i].queued) p.feed.preview[i].store (ScreenFeed::noEdit, std::memory_order_release);
                continue;
            }
        }
        if (kept != n) p.commands[kept % Plugin::pageCapacity] = cmd;
        ++kept;
    }
    p.written = kept;
}
#endif

void takePageCommands (Plugin& p, const clap_input_events* in, const clap_output_events* out, bool allowPress)
{
    if (!p.pageWaiting.load (std::memory_order_acquire) || !tryLockAudio (p)) return;
#ifdef PSYCHIC_SP16
    if (! allowPress) discardSuperseded (p);
#endif
    bool refused = false;
    while (p.taken != p.written)
    {
        const auto& command = p.commands[p.taken % Plugin::pageCapacity];
        const auto& edit = command.edit;
#ifdef PSYCHIC_SP16
        if (command.gesture)
        {
            // A value the host refused goes again at this call's end (retryPageValues): its gesture's end then waits
            // for the next call, so the host hears begin, value, end in that order.
            const int gestureIndex = paramIndex (edit.id);
            if (command.gesture == 2 && (refused || (gestureIndex >= 0 && p.edits[gestureIndex].tell))) break;
            clap_event_param_gesture gesture {};
            gesture.header = { sizeof (gesture), 0, CLAP_CORE_EVENT_SPACE_ID,
                               (uint16_t) (command.gesture == 1 ? CLAP_EVENT_PARAM_GESTURE_BEGIN : CLAP_EVENT_PARAM_GESTURE_END), 0 };
            gesture.param_id = edit.id;
            if (out == nullptr || ! out->try_push (out, &gesture.header))
            {
                refused = true;
                break;
            }
            ++p.taken;
            continue;
        }
#endif
        if (edit.press)
        {
            if (!allowPress) break;
            // A press half a second of rendered audio old is stale; one queued while the host slept (no audio
            // ran, so its age is nothing) still fires on waking.
            const uint64_t grace = (uint64_t) (p.sampleRate.load (std::memory_order_relaxed) * 0.5);
            if (p.audioFrames.load (std::memory_order_relaxed) - command.frame <= grace)
            {
                clap_event_param_value press {};
                press.header = {sizeof (press), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
                press.param_id = edit.id;
                press.value = 1;
                handle (p, &press.header, out, 0);
            }
        }
        else
        {
            const int i = paramIndex (edit.id);
            auto& pending = p.edits[i];
            markTail (p, edit.id, p.values[i].load (std::memory_order_relaxed), edit.value);
            p.engine.set (edit.id, edit.value);
            p.values[i].store (edit.value, std::memory_order_relaxed);
            if (--pending.queued == 0) p.feed.preview[i].store (ScreenFeed::noEdit, std::memory_order_release);
            pending.tellValue = edit.value;
            pending.tell = !hostSetsLater (in, edit.id, allowPress) && !pushValue (out, 0, edit.id, edit.value, 0);
            refused |= pending.tell;
            p.resend[i] = false; // the page's value is the latest: an engine report kept for it is done with
            p.hostSet[i] = false; // ...and the host's own value before it too
        }
        ++p.taken;
    }
    unlock (p); // pageWaiting stays: retryPageValues settles it at the call's end
    if (refused)
        askToReport (p, out);
}

// The page values the host refused before, again at `time`, after the call's own events (a block's last frame, or a
// flush's end). One the host set itself in this call or since (hostSet) keeps the host's value, and the page's older
// one is dropped (as publish drops one the engine changed since). If the main thread has the exchange, they wait.
void retryPageValues (Plugin& p, const clap_output_events* out, uint32_t time)
{
    if (!p.pageWaiting.load (std::memory_order_acquire) || !tryLockAudio (p)) return;
#ifdef PSYCHIC_SP16
    discardSuperseded (p);
#endif
    bool refused = false;
    for (uint32_t i = 0; i < paramCount; ++i)
    {
        auto& pending = p.edits[i];
        if (p.hostSet[i])
        {
            p.hostSet[i] = false;
            pending.tell = false;
        }
        if (pending.tell) pending.tell = !pushValue (out, time, paramTable[i].id, pending.tellValue, 0);
        refused |= pending.tell;
    }
    const bool more = p.taken != p.written && ! p.commands[p.taken % Plugin::pageCapacity].edit.press;
    p.pageWaiting.store (p.taken != p.written || refused, std::memory_order_release);
    unlock (p);
    if (refused || more)
        askToReport (p, out);
}

void syncMainLoad (Plugin& p, uint32_t& since)
{
    if (! tryLockAudio (p))
    {
        since = p.loads.load (std::memory_order_acquire);
        return;
    }
    since = p.loads.load (std::memory_order_relaxed);
    const bool applyValues = p.mainChanged.exchange (false, std::memory_order_relaxed);
    const bool applyBuffer = p.bufferLoaded.exchange (false, std::memory_order_relaxed);
    float values[paramCount];
    float buffer[seqStateCount];
    bool full = false;
    if (applyValues)
        for (uint32_t i = 0; i < paramCount; ++i)
            values[i] = p.values[i].load (std::memory_order_relaxed);
    if (applyBuffer)
    {
        for (uint32_t i = 0; i < seqStateCount; ++i)
            buffer[i] = p.buffer[i].load (std::memory_order_relaxed);
        full = p.bufferFull.load (std::memory_order_relaxed);
    }
    unlock (p);
    if (applyValues)
    {
        for (uint32_t i = 0; i < paramCount; ++i)
            if (paramTable[i].kind != Kind::button)
                p.engine.set (paramTable[i].id, values[i]);
        p.engine.settle();
    }
    if (applyBuffer)
        p.engine.setBuffer (full, buffer);
}

// What the engine changed itself (Bit Flip, Bit Shift, Corrupt, Recall), as the parameters' values the host hears at
// `time` (one it refuses is kept: report), and a buffer Save wrote. If the main thread has the exchange, they wait for
// a later block (the engine keeps them). If it loaded values since `since` (the loads count when the block began),
// or a load has not yet been applied to the engine, those stand: the engine's changes are dropped, and the next block
// gives the engine the loaded values again.
void publish (Plugin& p, const clap_output_events* out, uint32_t time, uint32_t since)
{
    if (! tryLockAudio (p))
        return;
    const bool loaded = p.loads.load (std::memory_order_relaxed) != since || p.mainChanged.load (std::memory_order_relaxed);
    uint32_t id = 0;
    float value = 0.0f;
    while (p.engine.takeChange (id, value))
        if (! loaded)
        {
            p.audioValuesMoved = true;
            const int index = paramIndex (id);
            p.values[index].store (value, std::memory_order_relaxed);
            p.edits[index].tell = false; // newer than a page value kept for it (this holds the exchange that guards it)
            report (p, out, time, index, value);
        }
    if (loaded)
        p.mainChanged.store (true, std::memory_order_release);
    if (p.engine.takeBufferSaved() && ! p.bufferLoaded.load (std::memory_order_acquire))
    {
        const float* saved = p.engine.bufferValues();
        for (uint32_t i = 0; i < seqStateCount; ++i)
            p.buffer[i].store (saved[i], std::memory_order_relaxed);
        p.bufferFull.store (true, std::memory_order_relaxed);
        p.bufferRevision.fetch_add (1, std::memory_order_release);
        p.audioValuesMoved = true;
    }
    unlock (p);
}

// Outside process (never at the same time as it): on the audio thread while active, on the main thread while not, when
// the engine is not running either. Events act as they do in process, buttons too, all at once. Releases the host
// refused before go first; values it refused (the page's, the engine's) after the events.
void paramsFlush (const clap_plugin* plugin, const clap_input_events* in, const clap_output_events* out)
{
    auto& p = of (plugin);
    uint32_t since = 0;
    syncMainLoad (p, since);
    resendReports (p, out, 0, true);
    takePageCommands (p, in, out, false);
    const uint32_t count = in ? in->size (in) : 0;
    for (uint32_t i = 0; i < count; ++i)
        handle (p, in->get (in, i), out, 0);
    publish (p, out, 0, since);
    retryPageValues (p, out, 0);
    finishReports (p, out, 0);
    publishScreen (p);
}

const clap_plugin_params paramsExtension { paramsCount, paramsInfo, paramsValue, paramsToText, paramsFromText, paramsFlush };

// State: "PSYC", a version, the number of values, then (id, value) pairs; unknown ids are skipped, missing ones keep
// their defaults, so a state saved by another version still loads. Then the buffer: "BUFR", whether it holds
// anything, its count and its (id, value) pairs (a state without it loads with the buffer empty).
constexpr char stateTag[4] = { 'P', 'S', 'Y', 'C' };
constexpr char bufferTag[4] = { 'B', 'U', 'F', 'R' };
constexpr uint32_t stateVersion = 1;

bool writeAll (const clap_ostream* s, const void* data, uint64_t size)
{
    const auto* at = static_cast<const uint8_t*> (data);
    while (size > 0)
    {
        const int64_t n = s->write (s, at, size);
        if (n <= 0)
            return false;
        at += n;
        size -= (uint64_t) n;
    }
    return true;
}

bool readAll (const clap_istream* s, void* data, uint64_t size)
{
    auto* at = static_cast<uint8_t*> (data);
    while (size > 0)
    {
        const int64_t n = s->read (s, at, size);
        if (n <= 0)
            return false;
        at += n;
        size -= (uint64_t) n;
    }
    return true;
}

// Under the main-thread exchange. Discard values and presses but keep the gesture brackets
// already promised to the host. Only an accepted BEGIN reserves room for an END.
#ifdef PSYCHIC_SP16
void cancelPageEdits (Plugin& p, bool keepValues = false)
#else
void cancelPageEdits (Plugin& p)
#endif
{
#ifdef PSYCHIC_SP16
    p.screen16.cancelDrag();
    unsigned kept = p.taken;
    for (unsigned n = p.taken; n != p.written; ++n)
        if (p.commands[n % Plugin::pageCapacity].gesture || (keepValues && ! p.commands[n % Plugin::pageCapacity].edit.press))
            p.commands[kept++ % Plugin::pageCapacity] = p.commands[n % Plugin::pageCapacity];
    p.written = kept;
    if (p.gesture16)
    {
        p.commands[p.written++ % Plugin::pageCapacity] = Plugin::Command ({ p.gestureId16, 0.0f, false }, 0, 2);
        p.gesture16 = false;
    }
    if (keepValues)
    {
        if (p.taken != p.written) p.pageWaiting.store (true, std::memory_order_release);
        return;
    }
#else
    p.taken = p.written;
#endif
    for (uint32_t i = 0; i < paramCount; ++i)
    {
        p.edits[i] = {};
        p.feed.preview[i].store (ScreenFeed::noEdit, std::memory_order_release);
    }
    p.pageWaiting.store (p.taken != p.written, std::memory_order_release);
}

// Every value at once, and the buffer if `buffer` is given, from the main thread (a state or a preset loaded). Not
// processing, the engine takes them now; otherwise at the next block, which it asks the host for: a host that let the
// plug-in sleep (hdslaveOS, silent and no key held) would otherwise run it only at the next note, knob or Play, and a
// drone preset would stay silent until then.
void loadAll (Plugin& p, const float* values, const float* buffer = nullptr, bool full = false)
{
    markTail (p, ParamId::eg2Decay, p.values[paramIndex (ParamId::eg2Decay)].load (std::memory_order_relaxed),
              values[paramIndex (ParamId::eg2Decay)]);
    markTail (p, ParamId::drone, p.values[paramIndex (ParamId::drone)].load (std::memory_order_relaxed),
              values[paramIndex (ParamId::drone)]);
    lockMain (p);
    for (uint32_t i = 0; i < paramCount; ++i)
        p.values[i].store (values[i], std::memory_order_relaxed);
    cancelPageEdits (p);
    if (buffer != nullptr)
    {
        for (uint32_t i = 0; i < seqStateCount; ++i)
            p.buffer[i].store (buffer[i], std::memory_order_relaxed);
        p.bufferFull.store (full, std::memory_order_relaxed);
        p.bufferRevision.fetch_add (1, std::memory_order_release);
        p.bufferLoaded.store (p.active, std::memory_order_release);
    }
    p.loads.fetch_add (1, std::memory_order_release);
    p.mainChanged.store (p.active, std::memory_order_release);
    unlock (p);
    if (p.active && p.host->request_process != nullptr)
        p.host->request_process (p.host);
    if (! p.active)
    {
        for (uint32_t i = 0; i < paramCount; ++i)
            if (paramTable[i].kind != Kind::button)
                p.engine.set (paramTable[i].id, values[i]);
        p.engine.noteOff (-1); // not active, no key is held
        p.engine.settle();
        if (buffer != nullptr)
            p.engine.setBuffer (full, buffer);
        publishScreen (p);
    }
    if (p.hostParams && p.hostParams->rescan)
        p.hostParams->rescan (p.host, CLAP_PARAM_RESCAN_VALUES);
    requestPaint (p);
}

bool stateSave (const clap_plugin* plugin, const clap_ostream* stream)
{
    auto& p = of (plugin);
    struct Pair { uint32_t id; float value; };
    // Copied holding the exchange, so a change the engine makes to several values at once (a Bit Shift) is saved
    // whole or not at all.
    Pair values[paramCount], buffer[seqStateCount];
    lockMain (p);
    for (uint32_t i = 0; i < paramCount; ++i)
        values[i] = { paramTable[i].id, p.feed.value (p.values, i) };
    for (uint32_t i = 0; i < seqStateCount; ++i)
        buffer[i] = { seqStateIds[i], p.buffer[i].load (std::memory_order_relaxed) };
    const uint32_t buffered[2] = { p.bufferFull.load (std::memory_order_relaxed) ? 1u : 0u, seqStateCount };
    unlock (p);
    const uint32_t header[2] = { stateVersion, paramCount };
    return writeAll (stream, stateTag, 4) && writeAll (stream, header, sizeof (header)) && writeAll (stream, values, sizeof (values))
        && writeAll (stream, bufferTag, 4) && writeAll (stream, buffered, sizeof (buffered)) && writeAll (stream, buffer, sizeof (buffer));
}

bool stateLoad (const clap_plugin* plugin, const clap_istream* stream)
{
    auto& p = of (plugin);
    struct Pair { uint32_t id; float value; };
    char tag[4] = {};
    uint32_t header[2] = {};
    if (! readAll (stream, tag, 4) || std::memcmp (tag, stateTag, 4) != 0 || ! readAll (stream, header, sizeof (header))
        || header[0] == 0 || header[0] > stateVersion || header[1] > 4096)
        return false;
    float loaded[paramCount];
    for (uint32_t i = 0; i < paramCount; ++i)
        loaded[i] = paramTable[i].def;
    for (uint32_t i = 0; i < header[1]; ++i)
    {
        Pair pair {};
        if (! readAll (stream, &pair, sizeof (pair)))
            return false;
        const int index = paramIndex (pair.id);
        if (index >= 0 && paramTable[index].kind != Kind::button)
            loaded[index] = clampParam (paramTable[index], pair.value);
    }
    // The buffer, if the state has one: its values start as the loaded sequence's, so an id it lacks is that.
    float buffered[seqStateCount];
    for (uint32_t i = 0; i < seqStateCount; ++i)
        buffered[i] = loaded[paramIndex (seqStateIds[i])];
    bool full = false;
    uint32_t bufferHeader[2] = {};
    // Clean EOF here is a legacy values-only patch. Once the trailer starts, require all of it
    // before applying anything, including when the host delivers one byte per read.
    const int64_t first = stream->read (stream, tag, 1);
    if (first != 0)
    {
        if (first != 1 || ! readAll (stream, tag + 1, 3) || std::memcmp (tag, bufferTag, 4) != 0
            || ! readAll (stream, bufferHeader, sizeof (bufferHeader)) || bufferHeader[1] > 4096)
            return false;
        full = bufferHeader[0] != 0;
        for (uint32_t i = 0; i < bufferHeader[1]; ++i)
        {
            Pair pair {};
            if (! readAll (stream, &pair, sizeof (pair)))
                return false;
            const int at = seqStateIndex (pair.id);
            if (at >= 0)
                buffered[at] = clampParam (paramTable[paramIndex (pair.id)], pair.value);
        }
    }
    loadAll (p, loaded, buffered, full);
    return true;
}

const clap_plugin_state stateExtension { stateSave, stateLoad };

// Presets (presets.h): inside the plug-in, listed by the preset-discovery factory below and loaded by their key.
// A preset sets every value, as a state does; then the host is told the values moved.
bool presetFromLocation (const clap_plugin* plugin, uint32_t kind, const char*, const char* key)
{
    auto& p = of (plugin);
    const Preset* preset = kind == CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN ? findPreset (key) : nullptr;
    const auto* hostPresets = static_cast<const clap_host_preset_load*> (p.host->get_extension (p.host, CLAP_EXT_PRESET_LOAD));
    if (preset == nullptr)
    {
        if (hostPresets != nullptr && hostPresets->on_error != nullptr)
            hostPresets->on_error (p.host, kind, nullptr, key, 0, "no such preset");
        return false;
    }
    float values[paramCount];
    presetValuesOf (*preset, values);
    loadAll (p, values);
    if (hostPresets != nullptr && hostPresets->loaded != nullptr)
        hostPresets->loaded (p.host, kind, nullptr, key);
    return true;
}

const clap_plugin_preset_load presetExtension { presetFromLocation };

// Ports: no audio in, one stereo out (the same signal both sides: Melodee plays a mono port on the left only), one
// note input for transposing and playing by hand.
uint32_t audioCount (const clap_plugin*, bool input) { return input ? 0 : 1; }
bool audioGet (const clap_plugin*, uint32_t index, bool input, clap_audio_port_info* info)
{
    if (input || index != 0)
        return false;
    *info = {};
    info->id = 0;
    std::snprintf (info->name, sizeof (info->name), "Out");
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = 2;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = CLAP_INVALID_ID;
    return true;
}
const clap_plugin_audio_ports audioExtension { audioCount, audioGet };

uint32_t noteCount (const clap_plugin*, bool input) { return input ? 1 : 0; }
bool noteGet (const clap_plugin*, uint32_t index, bool input, clap_note_port_info* info)
{
    if (! input || index != 0)
        return false;
    *info = {};
    info->id = 0;
    info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
    info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
    std::snprintf (info->name, sizeof (info->name), "Notes");
    return true;
}
const clap_plugin_note_ports noteExtension { noteCount, noteGet };

// The plug-in -------------------------------------------------------------------------------------------------

bool pluginInit (const clap_plugin* plugin)
{
    auto& p = of (plugin);
    p.hostScreen = static_cast<const melodee_screen_host_t*> (screenHostOf (p.host));
    p.keys.find (p.host);
    p.hostParams = static_cast<const clap_host_params*> (p.host->get_extension (p.host, CLAP_EXT_PARAMS));
    p.hostTail = static_cast<const clap_host_tail*> (p.host->get_extension (p.host, CLAP_EXT_TAIL)); // may be absent
#ifdef PSYCHIC_SP16
    auto ext = [&] (const char* id) { return p.host->get_extension (p.host, id); };
    const auto* screenHost = static_cast<const sixteen_host_screen_t*> (ext (SIXTEEN_EXT_SCREEN_HOST));
    if (screenHost && screenHost->struct_size >= sizeof (*screenHost) && screenHost->version >= SIXTEEN_SCREEN_VERSION && screenHost->request_redraw)
        p.hostScreen16 = screenHost;
    p.hostRemote = static_cast<const clap_host_remote_controls*> (ext (CLAP_EXT_REMOTE_CONTROLS));
    if (! p.hostRemote) p.hostRemote = static_cast<const clap_host_remote_controls*> (ext (CLAP_EXT_REMOTE_CONTROLS_COMPAT));
    p.hostTimer = static_cast<const clap_host_timer_support*> (ext (CLAP_EXT_TIMER_SUPPORT));
    p.hostState = static_cast<const clap_host_state*> (ext (CLAP_EXT_STATE));
#endif
    (void) padsJson();
    for (uint32_t i = 0; i < paramCount; ++i)
    {
        p.feed.preview[i].store (ScreenFeed::noEdit, std::memory_order_relaxed);
        p.values[i].store (paramTable[i].def, std::memory_order_relaxed);
        p.engine.set (paramTable[i].id, paramTable[i].def);
    }
    for (uint32_t i = 0; i < seqStateCount; ++i)
        p.buffer[i].store (paramTable[paramIndex (seqStateIds[i])].def, std::memory_order_relaxed);
    return true;
}

void pluginDestroy (const clap_plugin* plugin)
{
    auto* p = &of (plugin);
#ifdef PSYCHIC_SP16
    if (p->timer16 != CLAP_INVALID_ID && p->hostTimer && p->hostTimer->unregister_timer) // a host that never closed the page
        p->hostTimer->unregister_timer (p->host, p->timer16);
#endif
    p->~Plugin();
    ::operator delete (p, std::align_val_t (64));
}

bool pluginActivate (const clap_plugin* plugin, double rate, uint32_t, uint32_t)
{
    auto& p = of (plugin);
    if (! (rate > 0.0) || ! std::isfinite (rate)) // the engine divides by it
        return false;
    p.sampleRate.store (rate, std::memory_order_relaxed);
    p.engine.prepare (rate);
    p.active = true;
    return true;
}

#ifdef PSYCHIC_SP16
void clearPlaying16 (Plugin& p)
{
    if (p.playing16.exchange (false, std::memory_order_relaxed)) askRedraw16 (p);
}
#endif

void pluginDeactivate (const clap_plugin* plugin)
{
    auto& p = of (plugin);
    // A press from the old activation must not fire over the next host values.
    lockMain (p);
#ifdef PSYCHIC_SP16
    cancelPageEdits (p, true); // preserve the fader values a state save already sees
#else
    cancelPageEdits (p);
#endif
    unlock (p);
#ifdef PSYCHIC_SP16
    clearPlaying16 (p);
#endif
    p.active = false;
}
bool pluginStart (const clap_plugin*) { return true; }
void pluginStop (const clap_plugin* plugin)
{
#ifdef PSYCHIC_SP16
    clearPlaying16 (of (plugin));
#else
    (void) plugin;
#endif
}
void pluginReset (const clap_plugin* plugin)
{
    auto& p = of (plugin);
    p.engine.reset();
#ifdef PSYCHIC_SP16
    clearPlaying16 (p);
#endif
    publishScreen (p);
}

// Denormals: flush them to zero for the block (the filter and envelopes decay into them), as the FPU had it after.
struct FlushDenormals
{
#if defined(__aarch64__)
    uint64_t saved;
    FlushDenormals() { asm volatile ("mrs %0, fpcr" : "=r"(saved) :: "memory"); asm volatile ("msr fpcr, %0" :: "r"(saved | (1ull << 24)) : "memory"); }
    ~FlushDenormals() { asm volatile ("msr fpcr, %0" :: "r"(saved) : "memory"); }
#elif defined(__arm__)
    uint32_t saved; // FPSCR.FZ (bit 24): the VFP's scalar operations; NEON always flushes
    FlushDenormals() { asm volatile ("vmrs %0, fpscr" : "=r"(saved) :: "memory"); asm volatile ("vmsr fpscr, %0" :: "r"(saved | (1u << 24)) : "memory"); }
    ~FlushDenormals() { asm volatile ("vmsr fpscr, %0" :: "r"(saved) : "memory"); }
#elif defined(__SSE__)
    unsigned saved;
    FlushDenormals() { saved = __builtin_ia32_stmxcsr(); __builtin_ia32_ldmxcsr (saved | 0x8040); }
    ~FlushDenormals() { __builtin_ia32_ldmxcsr (saved); }
#endif
};

clap_process_status pluginProcess (const clap_plugin* plugin, const clap_process* process)
{
    auto& p = of (plugin);
    FlushDenormals flush;
    if (process == nullptr || process->audio_outputs_count < 1 || process->audio_outputs == nullptr
        || process->audio_outputs[0].channel_count < 1 || process->audio_outputs[0].data32 == nullptr
        || process->audio_outputs[0].data32[0] == nullptr)
        return CLAP_PROCESS_ERROR;
    const uint32_t frames = process->frames_count;
    process->audio_outputs[0].constant_mask = 0;
    float* left = process->audio_outputs[0].data32[0];
    float* right = process->audio_outputs[0].channel_count > 1 ? process->audio_outputs[0].data32[1] : nullptr;

    // What the main thread loaded (a state or a preset, while playing): the engine takes each value it does not
    // have, and the glides settle on them at once (a load is not a hand turning a knob).
    uint32_t since = 0;
    syncMainLoad (p, since);

    // Releases the host refused before go at frame 0, before the block's own events (a press there has its own). Here
    // and at the block's end, each is called only when something waits: a block where nothing does pays a test each.
    if (p.releasesWaiting) resendReports (p, process->out_events, 0, true);
    takePageCommands (p, process->in_events, process->out_events, false);

    // Settings at the block's first frame come first, the transport after them: a setting the host sends with Play
    // is in place for what Play does. Buttons and notes at that frame come after the transport: they act on where
    // the sequences are once it moved (a Reset with Play sticks; a pad with Play sounds after Play placed the heads).
    const auto* in = process->in_events;
    const uint32_t count = in != nullptr ? in->size (in) : 0;
    const uint32_t last = frames > 0 ? frames - 1 : 0;
    auto setting = [] (const clap_event_header* e) {
        if (e->space_id != CLAP_CORE_EVENT_SPACE_ID || e->type != CLAP_EVENT_PARAM_VALUE)
            return false;
        const int index = paramIndex (reinterpret_cast<const clap_event_param_value*> (e)->param_id);
        return index >= 0 && paramTable[index].kind != Kind::button;
    };
    for (uint32_t i = 0; i < count && in->get (in, i)->time == 0; ++i)
        if (setting (in->get (in, i)))
            handle (p, in->get (in, i), process->out_events, last);

#ifdef PSYCHIC_SP16
    // Whether the song plays, for the SP-16 page's eye (it stops turning with the transport).
    const bool rolling = process->transport && (process->transport->flags & CLAP_TRANSPORT_IS_PLAYING);
    if (p.playing16.exchange (rolling, std::memory_order_relaxed) != rolling) askRedraw16 (p);
#endif

    // The host's transport. Without a song position (Melodee always sends one), the sequences count their own from
    // Play, so the first step is the one Play lands on. A tempo past 1000 BPM is taken as 1000 (a step must still be
    // at least a frame or so long).
    if (const auto* t = process->transport)
    {
        const bool playing = (t->flags & CLAP_TRANSPORT_IS_PLAYING) != 0;
        const bool placed = (t->flags & CLAP_TRANSPORT_HAS_BEATS_TIMELINE) != 0;
        const double bpm = (t->flags & CLAP_TRANSPORT_HAS_TEMPO) && t->tempo > 0.0 ? std::min (std::max (t->tempo, 1.0), 1000.0) : 120.0;
        const double beats = placed ? (double) t->song_pos_beats / (double) CLAP_BEATTIME_FACTOR : p.engine.ownPosition();
#ifdef PSYCHIC_SP16
#if defined(__arm__)
        if (playing && (p.open16.load (std::memory_order_relaxed) || p.hostScreen))
            p.feed.setTransport (beats, bpm); // either page's eye
#else
        p.feed.setTransport (beats, bpm); // either page's eye
#endif
#else
        if (p.hostScreen) p.feed.setTransport (beats, bpm);
#endif
        p.engine.transport (playing, beats, bpm, frames);
    }
    else
        p.engine.transport (false, 0.0, 120.0, frames);

    takePageCommands (p, process->in_events, process->out_events, true);
    uint32_t next = 0, done = 0;
    while (done < frames)
    {
        // Every event due by now (but the first frame's settings, already in), then sound up to the next one.
        while (next < count)
        {
            const auto* e = in->get (in, next);
            if (e->time > done)
                break;
            if (e->time != 0 || ! setting (e))
                handle (p, e, process->out_events, last);
            ++next;
        }
        uint32_t until = frames;
        if (next < count)
            until = std::min<uint32_t> (frames, std::max<uint32_t> (in->get (in, next)->time, done + 1));
        p.engine.render (left + done, right ? right + done : nullptr, until - done);
        done = until;
    }
    for (; next < count; ++next) // events stamped past the block (a host's mistake): applied at its end
        if (in->get (in, next)->time != 0 || ! setting (in->get (in, next)))
            handle (p, in->get (in, next), process->out_events, last);

    // What the engine changed itself, heard by the host at the block's end, and the values it refused before.
    publish (p, process->out_events, last, since);
    if (p.pageWaiting.load (std::memory_order_relaxed)) retryPageValues (p, process->out_events, last);
    if (p.releasesWaiting || p.valuesWaiting) finishReports (p, process->out_events, last);
    publishScreen (p);
    sendTail (p);
    p.audioFrames.fetch_add (frames, std::memory_order_relaxed);
    // Never "sleep": the sequencers must hear the next Play, which is no event. (Melodee puts an idle instrument to
    // sleep itself, and the engine skips its own work while the VCAs are closed.)
    return CLAP_PROCESS_CONTINUE;
}

bool screenDraw (const void* plugin, const melodee_screen_frame_t* c)
{
    if (!plugin || !c || !c->pixels || c->area != MELODEE_SCREEN_PAGE || c->width != hdui::width || c->height != hdui::height || c->stride < c->width) return false;
    auto& p = of (static_cast<const clap_plugin*> (plugin));
    if (p.paintedRevision != p.bufferRevision.load (std::memory_order_acquire))
    {
        std::array<float, seqStateCount> saved;
        lockMain (p);
        for (uint32_t i = 0; i < seqStateCount; ++i) saved[i] = p.buffer[i].load (std::memory_order_relaxed);
        const bool full = p.bufferFull.load (std::memory_order_relaxed);
        p.paintedRevision = p.bufferRevision.load (std::memory_order_relaxed);
        unlock (p);
        p.screen.setMemory (saved, full);
    }
    const bool drew = p.screen.paint (*c);
    p.keys.offer (p.host, p.screen.takes());
    if (p.screen.animating()) requestPaint (p);
    return drew;
}

bool screenInput (const void* plugin, const melodee_screen_input_t* input)
{
    if (!plugin || !input || input->kind > SAMPLE_SCREEN_ERASE) return false;
    auto& p = of (static_cast<const clap_plugin*> (plugin));
    if (input->kind > SAMPLE_SCREEN_STEP && !p.keys.takes (p.screen.takes(), input->kind)) return false;
    Screen::Edit edit;
    if (!p.screen.input (*input, edit)) return false;
    p.keys.offer (p.host, p.screen.takes());
    if (edit.id != CLAP_INVALID_ID)
    {
        lockMain (p);
        const bool two = edit.also != MELODEE_SCREEN_NO_CONTROL;
        if (p.written - p.taken > Plugin::pageCapacity - (two ? 2 : 1))
        {
            unlock (p);
            return false;
        }
        const auto queue = [&] (const Screen::Edit& e) {
            p.commands[p.written++ % Plugin::pageCapacity] = {e, e.press ? p.audioFrames.load (std::memory_order_relaxed) : 0};
            if (e.press) return;
            const int i = paramIndex (e.id);
#ifdef PSYCHIC_SP16
            p.commands[(p.written - 1) % Plugin::pageCapacity].generation = p.hostGeneration[i].load (std::memory_order_relaxed);
#endif
            p.feed.preview[i].store (e.value, std::memory_order_release);
            ++p.edits[i].queued;
        };
        queue (edit);
        if (two) queue ({edit.also, 0.0f, false});
        p.pageWaiting.store (true, std::memory_order_release);
        unlock (p);
        if (!edit.press)
        {
            if (p.hostParams && p.hostParams->rescan) p.hostParams->rescan (p.host, CLAP_PARAM_RESCAN_VALUES);
            if (p.hostParams && p.hostParams->request_flush) p.hostParams->request_flush (p.host);
        }
        if (p.host->request_process) p.host->request_process (p.host);
    }
    requestPaint (p, edit.id != CLAP_INVALID_ID ? MELODEE_SCREEN_RUN : 0);
    return true;
}

void screenControls (const void* plugin, uint32_t ids[3])
{
    if (!plugin || !ids) return;
    of (static_cast<const clap_plugin*> (plugin)).screen.knobs (ids);
}
const melodee_screen_t screenExtension { screenDraw, screenInput, screenControls };

// Latency: the decimator's 47-tap half-band FIR at twice the host's rate, measured by impulse (its centre tap
// sits 11 host frames back; an odd inner sample's energy centres half a frame later). The same at every rate,
// in frames. (The Mod VCO's triangle runs one inner sample behind, inside that rounding.)
uint32_t latencyGet (const clap_plugin*) { return 11; }
const clap_plugin_latency latencyExtension { latencyGet };

// Tail: EG2 ringing from a full trigger to exact zero (the envelope is zeroed at 1.6e-5, so 1.5986 times its
// knob's -60 dB time, plus the 1 ms attack, 1 ms more and the decimator's 11 frames; host tests measure the
// last nonzero frame against it). With Drone the VCAs never close: no end. When Drone or EG2 Decay moves, the
// host is told (markTail/sendTail), for hosts that cache this value.
uint32_t tailGet (const clap_plugin* plugin)
{
    const auto& p = of (plugin);
    if (p.values[paramIndex (ParamId::drone)].load (std::memory_order_relaxed) >= 0.5f)
        return 0xffffffffu; // at least INT32_MAX: infinite
    const float knob = p.values[paramIndex (ParamId::eg2Decay)].load (std::memory_order_relaxed);
    const double seconds = (double) decaySeconds (knob) * 1.5986 + (double) attackSeconds + 0.001;
    return (uint32_t) std::ceil (seconds * p.sampleRate.load (std::memory_order_relaxed)) + 11;
}
const clap_plugin_tail tailExtension { tailGet };

#ifdef PSYCHIC_SP16
// The SP-16 page ------------------------------------------------------------------------------------------------
// Every call below is on the host's main thread. The page's edits become commands for the next block or flush, as the
// MPC page's do; a drag's gesture goes with them, and the host is told the state changed when an edit is finished.

Plugin& of16 (const void* plugin) { return of (static_cast<const clap_plugin*> (plugin)); }

void apply16 (Plugin& p, const Sp16Edits& edits)
{
    if (edits.count == 0) return;
    bool values = false, finished = false;
    lockMain (p);
    auto put = [&] (const Screen::Edit& edit, uint8_t gesture) {
        p.commands[p.written++ % Plugin::pageCapacity] = Plugin::Command (edit, edit.press ? p.audioFrames.load (std::memory_order_relaxed) : 0, gesture);
        if (! gesture && ! edit.press)
        {
            const int i = paramIndex (edit.id);
            p.commands[(p.written - 1) % Plugin::pageCapacity].generation = p.hostGeneration[i].load (std::memory_order_relaxed);
            p.feed.preview[i].store (edit.value, std::memory_order_release);
            ++p.edits[i].queued;
        }
    };
    for (int n = 0; n < edits.count; ++n)
    {
        const auto& e = edits.list[n];
        // Room is kept for a gesture's end, so a full queue drops values but never leaves a gesture open.
        const unsigned room = Plugin::pageCapacity - (p.written - p.taken);
        switch (e.kind)
        {
            case Sp16Edit::begin:
                if (! p.gesture16 && room >= 3)
                {
                    put ({ e.id, 0.0f, false }, 1);
                    p.gesture16 = true;
                    p.gestureId16 = e.id;
                }
                break;
            case Sp16Edit::change:
                if (p.gesture16 && p.gestureId16 == e.id && room >= 2)
                {
                    put ({ e.id, e.value, false }, 0);
                    values = true;
                }
                break;
            case Sp16Edit::end:
                if (p.gesture16 && p.gestureId16 == e.id)
                {
                    put ({ e.id, 0.0f, false }, 2);
                    p.gesture16 = false;
                    finished = true;
                }
                break;
            case Sp16Edit::press:
                if (room >= (p.gesture16 ? 2u : 1u))
                {
                    put ({ e.id, 0.0f, true }, 0);
                    finished = true;
                }
                break;
        }
    }
    p.pageWaiting.store (true, std::memory_order_release);
    unlock (p);
    if (values && p.hostParams && p.hostParams->rescan) p.hostParams->rescan (p.host, CLAP_PARAM_RESCAN_VALUES);
    if (p.hostParams && p.hostParams->request_flush) p.hostParams->request_flush (p.host);
    if (p.host->request_process) p.host->request_process (p.host);
    if (finished && p.hostState && p.hostState->mark_dirty) p.hostState->mark_dirty (p.host);
}

// The encoders follow the page the screen shows.
void suggest16 (Plugin& p, bool always = false)
{
    const clap_id id = ScreenSp16::pageId (p.screen16.page());
    if ((always || id != p.suggested16) && p.hostRemote && p.hostRemote->suggest_page) p.hostRemote->suggest_page (p.host, id);
    p.suggested16 = id;
}

void close16 (const void* plugin)
{
    auto& p = of16 (plugin);
    Sp16Edits edits;
    p.screen16.close (edits);
    apply16 (p, edits);
    if (p.timer16 != CLAP_INVALID_ID && p.hostTimer && p.hostTimer->unregister_timer) p.hostTimer->unregister_timer (p.host, p.timer16);
    p.timer16 = CLAP_INVALID_ID;
    p.open16.store (false, std::memory_order_relaxed);
}

void open16 (const void* plugin, uint16_t width, uint16_t height)
{
    auto& p = of16 (plugin);
    if (p.open16.load (std::memory_order_relaxed)) close16 (plugin);
    p.screen16.open (width, height);
    p.paintedRevision16 = p.bufferRevision.load (std::memory_order_acquire) - 1; // the saved print, read at the first render
    p.redraw16.store (false, std::memory_order_relaxed);
    p.open16.store (true, std::memory_order_relaxed);
    // The eye and the flashes animate between the audio side's requests: a timer while the page is open, which asks
    // for a render only when one of them would move.
    if (p.hostScreen16 && p.hostTimer && p.hostTimer->register_timer && p.hostTimer->unregister_timer
        && ! p.hostTimer->register_timer (p.host, 40, &p.timer16))
        p.timer16 = CLAP_INVALID_ID;
    suggest16 (p, true);
}

uint32_t render16 (const void* plugin, const sixteen_screen_surface_t* surface, bool force, sixteen_screen_rect_t* rects, uint32_t maxRects)
{
    if (! plugin || ! surface || surface->struct_size < sizeof (*surface) || surface->version < SIXTEEN_SCREEN_VERSION || ! surface->pixels
        || surface->stride < surface->width)
        return 0;
    auto& p = of16 (plugin);
    clearRedraw16 (p);
    if (p.paintedRevision16 != p.bufferRevision.load (std::memory_order_acquire))
    {
        std::array<float, seqStateCount> saved;
        lockMain (p);
        for (uint32_t i = 0; i < seqStateCount; ++i) saved[i] = p.buffer[i].load (std::memory_order_relaxed);
        const bool full = p.bufferFull.load (std::memory_order_relaxed);
        p.paintedRevision16 = p.bufferRevision.load (std::memory_order_relaxed);
        unlock (p);
        p.screen16.setMemory (saved, full);
    }
    return p.screen16.render (surface->pixels, surface->width, surface->height, surface->stride, surface->now_ms, force, rects, maxRects);
}

bool touch16 (const void* plugin, int32_t phase, int32_t x, int32_t y)
{
    auto& p = of16 (plugin);
    if (! p.open16.load (std::memory_order_relaxed)) return false;
    Sp16Edits edits;
    const bool wasDragging = p.screen16.dragging();
    const bool used = p.screen16.touch (phase, x, y, edits);
    apply16 (p, edits);
    suggest16 (p, edits.selectedPage);
    if (! used && wasDragging && ! p.screen16.dragging()) askRedraw16 (p);
    return used;
}

bool turn16 (const void* plugin, int32_t delta)
{
    auto& p = of16 (plugin);
    if (! p.open16.load (std::memory_order_relaxed)) return false;
    Sp16Edits edits;
    const bool wasDragging = p.screen16.dragging();
    const bool used = p.screen16.turn (delta, edits);
    apply16 (p, edits);
    suggest16 (p);
    if (! used && wasDragging && ! p.screen16.dragging()) askRedraw16 (p);
    return used;
}

bool push16 (const void* plugin)
{
    auto& p = of16 (plugin);
    if (! p.open16.load (std::memory_order_relaxed)) return false;
    Sp16Edits edits;
    const bool used = p.screen16.push (edits);
    apply16 (p, edits);
    suggest16 (p);
    return used;
}

const sixteen_plugin_screen_t screen16Extension {
    sizeof (sixteen_plugin_screen_t), SIXTEEN_SCREEN_VERSION,
    [] (const void*, uint16_t* w, uint16_t* h) {
        if (! w || ! h) return false;
        *w = ScreenSp16::width;
        *h = ScreenSp16::height;
        return true;
    },
    open16, close16, render16, touch16, turn16, push16
};

// Version 1: a fixed 780 x 285 canvas rendered at the host's frame rate, and the knobs named by the page itself.
const sixteen_plugin_screen_v1_t screen16V1Extension {
    [] (const void* plugin) { open16 (plugin, ScreenSp16::width, ScreenSp16::height); },
    close16,
    [] (const void* plugin, const sixteen_screen_surface_v1_t* s, bool force) {
        if (! s || s->width != ScreenSp16::width || s->height != ScreenSp16::height) return false;
        const sixteen_screen_surface_t surface { sizeof (surface), SIXTEEN_SCREEN_VERSION, s->pixels, s->width, s->height, s->stride, 0, s->now_ms };
        sixteen_screen_rect_t rect {};
        return render16 (plugin, &surface, force, &rect, 1) > 0;
    },
    touch16, turn16, push16,
    [] (const void* plugin, uint32_t* ids, char* tab) {
        if (! plugin || ! ids || ! tab) return false;
        of16 (plugin).screen16.knobs (ids, tab, SIXTEEN_SCREEN_V1_TAB_NAME_SIZE);
        return true;
    }
};

const clap_plugin_remote_controls remoteControls16 {
    [] (const clap_plugin*) -> uint32_t { return ScreenSp16::pageCount; },
    [] (const clap_plugin*, uint32_t index, clap_remote_controls_page_t* page) { return ScreenSp16::remotePage (index, page); }
};

const clap_plugin_timer_support timer16Extension {
    [] (const clap_plugin* plugin, clap_id id) {
        auto& p = of (plugin);
        if (id == p.timer16 && p.open16.load (std::memory_order_relaxed) && p.screen16.animationDue()) askRedraw16 (p);
    }
};
#endif

const void* pluginExtension (const clap_plugin*, const char* id)
{
#ifdef PSYCHIC_SP16
    if (std::strcmp (id, SIXTEEN_EXT_SCREEN) == 0) return &screen16Extension;
    if (std::strcmp (id, SIXTEEN_EXT_SCREEN_V1) == 0) return &screen16V1Extension;
    if (std::strcmp (id, CLAP_EXT_REMOTE_CONTROLS) == 0 || std::strcmp (id, CLAP_EXT_REMOTE_CONTROLS_COMPAT) == 0) return &remoteControls16;
    if (std::strcmp (id, CLAP_EXT_TIMER_SUPPORT) == 0) return &timer16Extension;
#endif
    // The Sample Plugin SDK's ID for the same table, for a host that knows only that one.
    if (std::strcmp (id, MELODEE_SCREEN_CLAP) == 0 || std::strcmp (id, SAMPLE_SCREEN_CLAP) == 0) return &screenExtension;
    if (std::strcmp (id, CLAP_EXT_PARAMS) == 0) return &paramsExtension;
    if (std::strcmp (id, CLAP_EXT_STATE) == 0) return &stateExtension;
    if (std::strcmp (id, CLAP_EXT_AUDIO_PORTS) == 0) return &audioExtension;
    if (std::strcmp (id, CLAP_EXT_NOTE_PORTS) == 0) return &noteExtension;
    if (std::strcmp (id, CLAP_EXT_PRESET_LOAD) == 0 || std::strcmp (id, CLAP_EXT_PRESET_LOAD_COMPAT) == 0) return &presetExtension;
    if (std::strcmp (id, CLAP_EXT_LATENCY) == 0) return &latencyExtension;
    if (std::strcmp (id, CLAP_EXT_TAIL) == 0) return &tailExtension;
    return nullptr;
}

void pluginMainThread (const clap_plugin*) {}

// Factory -----------------------------------------------------------------------------------------------------

uint32_t factoryCount (const clap_plugin_factory*) { return 1; }
const clap_plugin_descriptor* factoryDescriptor (const clap_plugin_factory*, uint32_t index) { return index == 0 ? &descriptor : nullptr; }

const clap_plugin* factoryCreate (const clap_plugin_factory*, const clap_host* host, const char* id)
{
    if (! clap_version_is_compatible (host->clap_version) || std::strcmp (id, descriptor.id) != 0)
        return nullptr;
    void* memory = ::operator new (sizeof (Plugin), std::align_val_t (64), std::nothrow);
    if (memory == nullptr)
        return nullptr;
    auto* p = new (memory) Plugin();
    p->host = host;
    p->clap = { &descriptor, p, pluginInit, pluginDestroy, pluginActivate, pluginDeactivate, pluginStart, pluginStop,
                pluginReset, pluginProcess, pluginExtension, pluginMainThread };
    return &p->clap;
}

const clap_plugin_factory factory { factoryCount, factoryDescriptor, factoryCreate };

// Preset discovery: one provider, one location inside the plug-in, the presets of presets.h.
const clap_preset_discovery_provider_descriptor presetProviderDescriptor { CLAP_VERSION, "com.hdslave.psychic.presets",
                                                                           "hdslave Psychic presets", "hdslave" };

bool providerInit (const clap_preset_discovery_provider* provider)
{
    const auto* indexer = static_cast<const clap_preset_discovery_indexer*> (provider->provider_data);
    const clap_preset_discovery_location location { CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT, "Factory",
                                                    CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN, nullptr };
    return indexer->declare_location (indexer, &location);
}

void providerDestroy (const clap_preset_discovery_provider* provider) { delete provider; }

bool providerMetadata (const clap_preset_discovery_provider*, uint32_t kind, const char*, const clap_preset_discovery_metadata_receiver* r)
{
    if (kind != CLAP_PRESET_DISCOVERY_LOCATION_PLUGIN)
        return false;
    const clap_universal_plugin_id plugin { "clap", descriptor.id };
    for (const auto& preset : presetTable)
    {
        if (! r->begin_preset (r, preset.name, preset.key))
            break;
        r->add_plugin_id (r, &plugin);
        r->set_flags (r, CLAP_PRESET_DISCOVERY_IS_FACTORY_CONTENT);
        r->add_creator (r, "hdslave");
    }
    return true;
}

const void* providerExtension (const clap_preset_discovery_provider*, const char*) { return nullptr; }

uint32_t presetFactoryCount (const clap_preset_discovery_factory*) { return 1; }
const clap_preset_discovery_provider_descriptor* presetFactoryDescriptor (const clap_preset_discovery_factory*, uint32_t index)
{
    return index == 0 ? &presetProviderDescriptor : nullptr;
}
const clap_preset_discovery_provider* presetFactoryCreate (const clap_preset_discovery_factory*, const clap_preset_discovery_indexer* indexer,
                                                           const char* id)
{
    if (indexer == nullptr || id == nullptr || std::strcmp (id, presetProviderDescriptor.id) != 0)
        return nullptr;
    // provider_data holds the indexer, which init() declares the location to.
    return new (std::nothrow) clap_preset_discovery_provider { &presetProviderDescriptor, const_cast<clap_preset_discovery_indexer*> (indexer),
                                                               providerInit, providerDestroy, providerMetadata, providerExtension };
}

const clap_preset_discovery_factory presetFactory { presetFactoryCount, presetFactoryDescriptor, presetFactoryCreate };

bool entryInit (const char*) { return true; }
void entryDeinit() {}
const void* entryFactory (const char* id)
{
    if (std::strcmp (id, CLAP_PLUGIN_FACTORY_ID) == 0) return &factory;
    if (std::strcmp (id, CLAP_PRESET_DISCOVERY_FACTORY_ID) == 0 || std::strcmp (id, CLAP_PRESET_DISCOVERY_FACTORY_ID_COMPAT) == 0)
        return &presetFactory;
    return nullptr;
}
} // namespace
} // namespace psychic

extern "C" CLAP_EXPORT const clap_plugin_entry clap_entry { CLAP_VERSION, psychic::entryInit, psychic::entryDeinit, psychic::entryFactory };
