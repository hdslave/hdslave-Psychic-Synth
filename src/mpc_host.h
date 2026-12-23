// What a host that runs on the MPC Sample offers a page beyond its picture (sample_screen.h, Sample Plugin SDK 0.2.0):
// the sixteen pads' lights while the plug-in's track is in view, and the printed MUTE and ERASE. A host without them
// gives no table, and nothing here does anything. All from the main thread (init, draw, input, on_main_thread) but
// PadLights::ask(), which any thread may call.
#pragma once
#include "sample_screen.h"
#include <atomic>
#include <clap/clap.h>
#include <cstdint>
#include <cstring>

// The host's table that starts with redraw(), under Melodee's ID or, on a host that knows only those, the SDK's.
inline const void* screenHostOf (const clap_host* host)
{
    const void* table = host->get_extension (host, "melodee.screen-host/1");
    return table ? table : host->get_extension (host, SAMPLE_SCREEN_CLAP_HOST);
}

struct PadLights
{
    const sample_screen_host_2_t* table = nullptr;
    uint32_t told[16] {};
    bool lit = false;
    std::atomic<bool> stale { false };

    void find (const clap_host* host)
    {
        table = static_cast<const sample_screen_host_2_t*> (host->get_extension (host, SAMPLE_SCREEN_CLAP_HOST_2));
        if (table && ! table->pads) table = nullptr;
    }
    // Tells the host only what changed.
    void show (const clap_host* host, const uint32_t (&colours)[16])
    {
        if (! table || (lit && std::memcmp (told, colours, sizeof told) == 0)) return;
        std::memcpy (told, colours, sizeof told);
        lit = true;
        table->pads (host, colours);
    }
    // The host's own lights again.
    void leave (const clap_host* host)
    {
        if (table && lit) lit = false, table->pads (host, nullptr);
    }
    // Something the lights show moved: on_main_thread, soon, finds take() true and shows them again.
    void ask (const clap_host* host)
    {
        if (table && ! stale.exchange (true, std::memory_order_acq_rel) && host->request_callback) host->request_callback (host);
    }
    bool take() { return table && stale.exchange (false, std::memory_order_acq_rel); }
    // `colour` (0x00RRGGBB) at `percent` of its light.
    static constexpr uint32_t dim (uint32_t colour, unsigned percent)
    {
        return ((colour >> 16 & 255) * percent / 100) << 16 | ((colour >> 8 & 255) * percent / 100) << 8 | (colour & 255) * percent / 100;
    }
};

// MUTE and ERASE as the page's own while it has a use for them; otherwise they do the host's jobs.
struct PageKeys
{
    void (*tell) (const void* host, uint32_t keys) = nullptr;
    uint32_t told = 0;

    void find (const clap_host* host)
    {
        const auto* two = static_cast<const sample_screen_host_2_t*> (host->get_extension (host, SAMPLE_SCREEN_CLAP_HOST_2));
        // hdslaveOS and Melodee before SDK 0.2.0: redraw() and keys(), and nothing after them.
        const auto* before = two ? nullptr : static_cast<const sample_screen_host_t*> (host->get_extension (host, "melodee.screen-host/2"));
        if (! two && ! before) before = static_cast<const sample_screen_host_t*> (host->get_extension (host, SAMPLE_SCREEN_CLAP_HOST));
        tell = two ? two->keys : before ? before->keys : nullptr;
    }
    // Whether an input of `kind` (MUTE or ERASE) is one of `keys`.
    static bool takes (uint32_t keys, uint32_t kind)
    {
        return (keys & (kind == SAMPLE_SCREEN_MUTE ? (uint32_t) SAMPLE_SCREEN_KEY_MUTE : (uint32_t) SAMPLE_SCREEN_KEY_ERASE)) != 0;
    }
    void offer (const clap_host* host, uint32_t keys)
    {
        if (tell && keys != told) told = keys, tell (host, keys);
    }
};
