/* SPDX-License-Identifier: MIT
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 *
 * Sample screens: a plug-in draws its own page on the MPC Sample's screen, in a host that runs on the MPC Sample
 * (a mod OS such as Melodee). Reference: docs/screens.md.
 *
 * Plain C, fixed-width types, no CLAP or VST2 headers needed. A plug-in that offers a screen loads in any other host as
 * before (the stock MPC app, a desktop DAW): the calls below are never made there.
 *
 * The page is everything under the host's soft keys (B1-B3); in a track's FX chain an effect gets a strip under the
 * chain's slots. Each host has its own top row and chain, so the host says the area's size in every frame (`width`,
 * `height`), within the limits below; a plug-in lays out from those and nothing else. Melodee's page is 320 x 218 and
 * its strip 320 x 144. The host keeps B1-B3, its menus, notices and questions, drawn over the page. It draws nothing
 * over the plug-in's controls: each control is drawn once, by the plug-in, with its own pickup mark where a pot has
 * not reached its value yet (`pots`, `pots_live`).
 *
 * The panel shows 16-bit colour (RGB565): gradients look smoother dithered. Hosts send changed rectangles to the
 * panel, so a needle or a light costs little; a picture that changes all over tops out near 18 frames a second.
 *
 * Threads: draw(), input() and controls() come from a thread of the host's own, never the audio thread and never at
 * the same time as the plug-in's other non-audio calls (CLAP's main-thread calls, VST2's dispatcher calls other than
 * processing). Each should take under 2 ms. redraw() and keys() may be called from any thread.
 *
 * CLAP: the plug-in's get_extension(SAMPLE_SCREEN_CLAP) returns its sample_screen_t, `plugin` being its
 * clap_plugin_t*. The host's get_extension(SAMPLE_SCREEN_CLAP_HOST) returns a sample_screen_host_t, `host` being the
 * clap_host_t* the plug-in was given.
 *
 * VST2: the host first calls dispatcher(effect, effCanDo = 51, 0, 0, SAMPLE_SCREEN_VST2_CANDO, 0); a plug-in with a
 * screen answers 1. Only then does it call dispatcher(effect, effVendorSpecific = 50, SAMPLE_SCREEN_VST2, 0, NULL, 0),
 * and the plug-in returns its sample_screen_t as an intptr_t (0: none), `plugin` being its AEffect*. The plug-in finds
 * a host with screens by audioMaster(effect, audioMasterCanDo = 37, 0, 0, SAMPLE_SCREEN_VST2_CANDO, 0) returning 1,
 * and asks for a draw with audioMaster(effect, audioMasterVendorSpecific = 35, SAMPLE_SCREEN_VST2, flags, NULL, 0).
 * Once audioMasterCanDo(SAMPLE_SCREEN_VST2_KEYS_CANDO) returned 1, it says which printed buttons its page takes with
 * audioMaster(effect, 35, SAMPLE_SCREEN_VST2_KEYS, keys, NULL, 0).
 *
 * Printed buttons: by default MUTE and ERASE do the host's jobs on a plug-in's page. A plug-in can take their taps
 * while its page needs them (a list of its own with something to switch off or remove): it says which with keys(),
 * and gets them as SAMPLE_SCREEN_MUTE and SAMPLE_SCREEN_ERASE inputs. A host that does not hand them over leaves
 * keys NULL (CLAP) or answers 0 to SAMPLE_SCREEN_VST2_KEYS_CANDO (VST2).
 *
 * Pad lights (0.2.0): an instrument can light the 16 pads while its track is the one in view, with pads() (CLAP:
 * sample_screen_host_2_t, from get_extension(SAMPLE_SCREEN_CLAP_HOST_2); VST2: audioMaster(effect, 35,
 * SAMPLE_SCREEN_VST2_PADS, 0, colours, 0), once audioMasterCanDo(SAMPLE_SCREEN_VST2_PADS_CANDO) returned 1). The
 * colours are for the pads of the bank in view (`bank` in each frame): a plug-in with more than 16 pads sends the
 * bank's 16 again when `bank` changes. The host's own lights win on its own jobs (mute mode, pad effects and the
 * like) and a pad held or sounding still flares over the plug-in's colour. A host without them returns NULL for
 * SAMPLE_SCREEN_CLAP_HOST_2 (CLAP) or answers 0 to SAMPLE_SCREEN_VST2_PADS_CANDO (VST2), and sends `bank` 0.
 */
#ifndef SAMPLE_SCREEN_H
#define SAMPLE_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SAMPLE_SCREEN_CLAP "sample.screen/1"
#define SAMPLE_SCREEN_CLAP_HOST "sample.screen-host/1"
#define SAMPLE_SCREEN_VST2 0x53505343 /* 'SPSC' */
#define SAMPLE_SCREEN_VST2_CANDO "sampleScreen"
#define SAMPLE_SCREEN_VST2_KEYS 0x5350534B /* 'SPSK' */
#define SAMPLE_SCREEN_VST2_KEYS_CANDO "sampleScreenKeys"
#define SAMPLE_SCREEN_CLAP_HOST_2 "sample.screen-host/2" /* sample_screen_host_2_t: redraw(), keys() and pads() */
#define SAMPLE_SCREEN_VST2_PADS 0x53505350 /* 'SPSP' */
#define SAMPLE_SCREEN_VST2_PADS_CANDO "sampleScreenPads"

/* The area's size, as a host may give it (the MPC Sample's panel is 320 x 240). */
enum {
    SAMPLE_SCREEN_MAX_WIDTH = 320,
    SAMPLE_SCREEN_MAX_HEIGHT = 240,
    SAMPLE_SCREEN_MIN_WIDTH = 240,
    SAMPLE_SCREEN_MIN_PAGE_HEIGHT = 160,
    SAMPLE_SCREEN_MIN_STRIP_HEIGHT = 96,
};

/* sample_screen_frame_t.area */
enum {
    SAMPLE_SCREEN_PAGE = 0,  /* the page under B1-B3 */
    SAMPLE_SCREEN_STRIP = 1, /* an effect's strip under its chain's slots */
};

/* sample_screen_input_t.kind */
enum {
    SAMPLE_SCREEN_WHEEL = 0, /* the encoder turned: `value` detents, clockwise positive */
    SAMPLE_SCREEN_PUSH = 1,  /* the encoder pushed and let go (held, it opens the host's menu instead) */
    SAMPLE_SCREEN_STEP = 2,  /* Minus (`value` -1) or Plus (+1) */
    SAMPLE_SCREEN_MUTE = 3,  /* MUTE tapped (pressed and let go, no pad between), while keys() has SAMPLE_SCREEN_KEY_MUTE */
    SAMPLE_SCREEN_ERASE = 4, /* ERASE tapped on its own, while keys() has SAMPLE_SCREEN_KEY_ERASE */
};

/* keys() bits: the printed buttons a plug-in's page takes */
enum {
    SAMPLE_SCREEN_KEY_MUTE = 1,
    SAMPLE_SCREEN_KEY_ERASE = 2,
};

/* redraw() flags */
enum {
    SAMPLE_SCREEN_RUN = 1, /* also run the plug-in's next block although it is silent (an input its audio side takes) */
};

#define SAMPLE_SCREEN_NO_CONTROL 0xFFFFFFFFu

/* What the plug-in draws into. The pixels hold the picture it drew last time, so it may draw only what changed,
 * unless `redraw_all` says to draw all of it (it does when the size or area changed). */
typedef struct sample_screen_frame {
    uint32_t* pixels;     /* 0x00RRGGBB, `height` rows of `stride` pixels; the top byte is not used */
    uint32_t width;       /* SAMPLE_SCREEN_MIN_WIDTH .. SAMPLE_SCREEN_MAX_WIDTH, the host's */
    uint32_t height;      /* a page: SAMPLE_SCREEN_MIN_PAGE_HEIGHT .. _MAX_HEIGHT; a strip: _MIN_STRIP_HEIGHT .. _MAX_HEIGHT */
    uint32_t stride;
    uint32_t area;        /* SAMPLE_SCREEN_PAGE or SAMPLE_SCREEN_STRIP */
    uint32_t redraw_all;  /* 1: the pixels are not this plug-in's last picture: draw every one */
    uint32_t colour;      /* the track's colour, 0x00RRGGBB */
    uint64_t time_ms;     /* the host's clock, for animation */
    uint8_t playing;      /* 1 while the host plays */
    uint8_t shift;        /* 1 while SHIFT is held */
    uint8_t pots_live[3]; /* K1-K3: 1 the pot drives its value now, 0 it has yet to reach it */
    uint8_t bank;         /* the pad bank in view: 1 = A, 2 = B, ...; 0 the host does not say (before 0.2.0: 0) */
    int16_t pots[3];      /* K1-K3: where each pot sits, 0..127; -1 not known yet */
} sample_screen_frame_t;

typedef struct sample_screen_input {
    uint32_t kind;  /* SAMPLE_SCREEN_WHEEL, _PUSH, _STEP, _MUTE, _ERASE */
    int32_t value;
    uint32_t shift; /* 1 while SHIFT is held */
} sample_screen_input_t;

typedef struct sample_screen {
    /* Draws its picture into `frame`. Returns true if it drew anything new, false if nothing changed. */
    bool (*draw)(const void* plugin, const sample_screen_frame_t* frame);
    /* An input on its page. Returns true if it used it. */
    bool (*input)(const void* plugin, const sample_screen_input_t* input);
    /* The parameters K1-K3 turn now, in the format's own IDs (a CLAP param id, a VST2 parameter index);
     * SAMPLE_SCREEN_NO_CONTROL for a pot that turns nothing. Asked after each input and each draw. */
    void (*controls)(const void* plugin, uint32_t ids[3]);
} sample_screen_t;

typedef struct sample_screen_host {
    /* Its picture changed (a value, a meter, an animation's next frame): the host calls draw() soon. `flags`:
     * SAMPLE_SCREEN_RUN or 0. */
    void (*redraw)(const void* host, uint32_t flags);
    /* The printed buttons its page takes from now on: SAMPLE_SCREEN_KEY_ bits, 0 none (they do the host's jobs). Call
     * it when that changes. NULL: this host does not hand them over. */
    void (*keys)(const void* host, uint32_t keys);
} sample_screen_host_t;

/* Version 2 of the host's table (0.2.0): version 1's calls, in the same places, then pads(). */
typedef struct sample_screen_host_2 {
    void (*redraw)(const void* host, uint32_t flags); /* as in sample_screen_host_t */
    void (*keys)(const void* host, uint32_t keys);    /* as in sample_screen_host_t; NULL: not handed over */
    /* The 16 pads of the bank in view, pad 1 (bottom left) first: 0x00RRGGBB each, 0 dark, the top byte not used.
     * NULL: the host's own lights again. The host copies them before it returns. Call it when they change (a pad
     * that got or lost a sound, one that plays or waits, another bank in view), from any thread. */
    void (*pads)(const void* host, const uint32_t colours[16]);
} sample_screen_host_2_t;

#ifdef __cplusplus
}
#endif

#endif /* SAMPLE_SCREEN_H */
