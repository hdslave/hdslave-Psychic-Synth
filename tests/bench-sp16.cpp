// Psychic's cost on the SP-16: loads the unit .clap as a host does, renders a pattern at 44.1 kHz in 64-frame blocks
// with the transport playing at 120 BPM, and marks each process call with bench_begin / bench_end, which
// tools/bench-sp16.sh counts under qemu-arm as a Cortex-A9 (guest instructions per call).
//   bench-sp16 Psychic.clap [worst|typical|turning|stopped] [SECONDS]
#include <clap/clap.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <string>
#include <vector>

#include "../src/params.h"

extern "C" __attribute__ ((noinline)) void bench_begin() { asm volatile ("" ::: "memory"); }
extern "C" __attribute__ ((noinline)) void bench_end() { asm volatile ("" ::: "memory"); }

int main (int argc, char** argv)
{
    if (argc < 2)
    {
        std::printf ("usage: bench-sp16 Psychic.clap [worst|typical|turning|stopped] [SECONDS]\n");
        return 2;
    }
    const std::string mode = argc > 2 ? argv[2] : "worst";
    const double seconds = argc > 3 ? std::atof (argv[3]) : 4.0;
    constexpr double rate = 44100.0;
    constexpr uint32_t block = 64;

    void* library = dlopen (argv[1], RTLD_NOW | RTLD_LOCAL);
    if (! library)
    {
        std::printf ("cannot load %s: %s\n", argv[1], dlerror());
        return 1;
    }
    const auto* entry = static_cast<const clap_plugin_entry*> (dlsym (library, "clap_entry"));
    static const clap_host host { CLAP_VERSION, nullptr, "bench", "", "", "1", [] (const clap_host*, const char*) -> const void* { return nullptr; },
                                  [] (const clap_host*) {}, [] (const clap_host*) {}, [] (const clap_host*) {} };
    if (! entry || ! entry->init (argv[1]))
        return 1;
    const auto* factory = static_cast<const clap_plugin_factory*> (entry->get_factory (CLAP_PLUGIN_FACTORY_ID));
    const clap_plugin* plugin = factory->create_plugin (factory, &host, "com.hdslave.psychic");
    if (! plugin || ! plugin->init (plugin) || ! plugin->activate (plugin, rate, 1, block) || ! plugin->start_processing (plugin))
        return 1;

    // The patches of tests/bench.cpp: worst keeps every part busy (Drone, FM, ring, noise, the folder moved by EG1 and
    // the Mod VCO, resonance, both sequencers corrupting on their own grids); typical is the default patch at 1/16
    // with a little Corrupt; turning is typical with Cutoff and Fold moving every 16 frames; stopped has the
    // transport stopped and nothing sounding.
    std::vector<std::pair<uint32_t, double>> values;
    using namespace psychic::ParamId;
    if (mode == "worst")
        values = { { drone, 1 }, { fmAmt, 0.6 }, { ringLevel, 0.5 }, { modLevel, 0.4 }, { noiseLevel, 0.3 }, { fold, 0.5 }, { vcwEg1Amt, 0.4 },
                   { modFold, 0.3 }, { modCutoff, 0.3 }, { resonance, 0.8 }, { corrupt1, 0.7 }, { corrupt2, 0.6 }, { clockDiv, 5 }, { clock2, 5 },
                   { modEg1Amt, 0.3 } };
    else if (mode == "typical" || mode == "turning")
        values = { { clockDiv, 5 }, { corrupt1, 0.2 } };

    struct Events
    {
        std::vector<clap_event_param_value> list;
        clap_input_events in { this, [] (const clap_input_events* e) { return (uint32_t) static_cast<const Events*> (e->ctx)->list.size(); },
                               [] (const clap_input_events* e, uint32_t i) { return &static_cast<const Events*> (e->ctx)->list[i].header; } };
        void add (uint32_t time, uint32_t id, double v)
        {
            clap_event_param_value e {};
            e.header = { sizeof (e), time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
            e.param_id = id;
            e.note_id = e.port_index = e.channel = e.key = -1;
            e.value = v;
            list.push_back (e);
        }
    } first, none, turning;
    for (auto& [id, v] : values)
        first.add (0, id, v);
    turning.list.reserve (16);
    clap_output_events out { nullptr, [] (const clap_output_events*, const clap_event_header*) { return true; } };

    std::vector<float> left (block), right (block);
    float* outs[2] = { left.data(), right.data() };
    clap_audio_buffer buffer {};
    buffer.data32 = outs;
    buffer.channel_count = 2;
    const uint64_t blocks = (uint64_t) (seconds * rate / block);
    double sum = 0.0;
    for (uint64_t b = 0; b < blocks; ++b)
    {
        clap_event_transport t {};
        t.header = { sizeof (t), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0 };
        t.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | (mode != "stopped" ? CLAP_TRANSPORT_IS_PLAYING : 0);
        t.tempo = 120.0;
        t.song_pos_beats = (clap_beattime) std::llround ((double) (b * block) * 2.0 / rate * (double) CLAP_BEATTIME_FACTOR);
        clap_process p {};
        p.steady_time = (int64_t) (b * block);
        p.frames_count = block;
        p.transport = &t;
        p.audio_outputs = &buffer;
        p.audio_outputs_count = 1;
        p.in_events = b == 0 ? &first.in : &none.in;
        if (mode == "turning" && b > 0)
        {
            turning.list.clear();
            for (uint32_t at = 0; at < block; at += 16)
                for (uint32_t id : { cutoff, fold })
                    turning.add (at, id, 0.5 + 0.3 * std::sin ((double) (b * block + at) * (id == cutoff ? 1.0e-4 : 1.7e-4)));
            p.in_events = &turning.in;
        }
        p.out_events = &out;
        bench_begin();
        plugin->process (plugin, &p);
        bench_end();
        sum += left[0];
    }
    std::printf ("%s: %llu blocks (checksum %.6f)\n", mode.c_str(), (unsigned long long) blocks, sum);
    plugin->stop_processing (plugin);
    plugin->deactivate (plugin);
    plugin->destroy (plugin);
    entry->deinit();
    return 0;
}
