/* SPDX-License-Identifier: MPL-2.0 */
/* RMX: a remix effect on the MASTER output (firmware 1.19).
 *
 * Four built-in sounds (KICK SNARE CLAP HI HAT), a roll that repeats the selected sound at a note value of the music's
 * tempo, OVERDUB (a one-bar loop the sounds are written into, rx3_rmx_layers.h), HOLD, a pitch (KEY) and a second page
 * for the tempo (TAP, AUTO, by hand) and QUANTIZE. Everything is mixed into the master bus before the master BEAT FX,
 * so the effect hears it. The tempo is the MASTER deck's BPM; without one it comes from the music (rx3_rmx_onset.h),
 * which also gives the place of the beats.
 *
 * It is played from
 *   - the touch screen: the BEAT FX tab is RMX (core/rx3_screen.c); one row: KEY, OVERDUB over HOLD, the four sounds
 *     (two over two), BPM, the X-PAD;
 *   - the pads, while the RMX window is up, in BEAT LOOP mode (configurable): deck 1 pads 1..7 roll at
 *     1/16 1/8 1/4 1/2 1 2 4 beats, pad 8 HOLD; deck 2 pads 1..4 the sounds, 5 OVERDUB, 6 DELETE (held), 8 HOLD;
 *   - the AUX selector and knob (mode aux, the default): PORTABLE arms the RMX and the AUX knob is its level (taken from
 *     the player while armed, handed back after); LINE or OFF mutes it. The BEAT FX itself is never touched.
 * Pads and screen share one state machine (rx3_rmx_state.h) behind one spin lock.
 *
 * Threads: keys and pads on the input thread, the row on the touch thread, painting on the render thread, the mix
 * on the audio thread (which reads atomics only).
 *
 * Settings (environment, all optional): RX3_RMX_MODE aux|always|off, RX3_RMX_PORTABLE_RAW (the AUX selector's
 * PORTABLE value, 2), RX3_RMX_PADS beat-loop|beat-loop-2|slip-loop|off, RX3_RMX_PAD_LIGHTS 1|0, RX3_RMX_PANEL 1|0,
 * RX3_RMX_LENGTH (0..9, the first roll length, 5 = one beat), RX3_RMX_BPM (when no tempo is known, 120),
 * RX3_RMX_TEMPO auto|deck, RX3_RMX_TEMPO_ENGINE rmx|ours, RX3_RMX_DECK_TEMPO 1|0, RX3_RMX_CAPTURE after|before,
 * RX3_RMX_IN_MS, RX3_RMX_OUT_MS (fades, 3 and 8), RX3_RMX_MASTER_FX 1|0 (mix before the master BEAT FX),
 * RX3_RMX_SOUNDS (the folder of kick.wav snare.wav clap.wav hat.wav, /root/pdj/rmx).
 *
 * Derived from the RMX-1000 Roll module of the XDJ-RX3 Toolkit 1.42 (MPL-2.0).
 */
#include "../core/rx3_core.h"
#include "rx3_rmx_roll.h"
#include "rx3_rmx_tempo.h"
#include "rx3_rmx_onset.h"
#include "rx3_rmx_state.h"
#include "rx3_rmx_layers.h"

#define RMX_KEY_AUX_SWITCH 0x4409u
#define RMX_KEY_AUX_LEVEL 0x440au
#define RMX_KEY_MODE_FIRST 0x4113u       /* the pad-mode keys: HOT CUE .. BEAT JUMP */
#define RMX_KEY_MODE_LAST 0x4116u
#define RMX_PAD_FIRST 0x4117u
#define RMX_PAD_LAST 0x411eu
#define RMX_OP_PRESS 0u
#define RMX_OP_RELEASE 2u
#define RMX_OP_VALUE 5u
#define RMX_KNOB_MAX 1023u
#define RMX_RATE 44100u
#define RMX_CLOCK_US rx3_now_us
#define RMX_PLAY_BPM ((unsigned long)0x000fd1fcu)
#define RMX_PAD_HOLD 7u                  /* pad 8 */
#define RMX_PAGE_UNKNOWN 0xffu
#define RMX_SQUARE_MAX 600u              /* the slider's own units, as the sampler's ROLL squares */
#define RMX_DEFAULT_PORTABLE_RAW 2u      /* the AUX selector reports OFF 0, LINE 1, PORTABLE 2 (sampler) */

enum rmx_mode { RMX_MODE_OFF, RMX_MODE_AUX, RMX_MODE_ALWAYS };
/* Where the length pads live: a pad mode and its SHIFT page, or none. */
enum rmx_pads { RMX_PADS_OFF, RMX_PADS_BEAT_LOOP, RMX_PADS_BEAT_LOOP_2, RMX_PADS_SLIP_LOOP };

/* UiGetPlayBpm(deck): a deck's BPM x 100. */
static const uint8_t rmx_play_bpm_guard[8] = {0x08, 0x40, 0x2d, 0xe9, 0x00, 0x10, 0xa0, 0xe1};
typedef int (*rmx_bpm_fn)(unsigned int deck);
/* Whether a deck is the MASTER (a firmware function of 1.19 with this prologue). */
#define RMX_MASTER_ON ((unsigned long)0x0018579cu)
static const uint8_t rmx_master_on_guard[8] = {0x64, 0x35, 0x03, 0xe3, 0x25, 0x33, 0x40, 0xe3};
typedef unsigned int (*rmx_master_on_fn)(unsigned int deck);

struct rmx_settings {
    unsigned int mode, capture_before, in_ms, out_ms, start_length, fallback_bpm, tempo_auto, tempo_rmx, deck_tempo;
    unsigned int portable_raw, pads, pad_lights, panel;
};

/* Pad n (0..6) is ROLL at this length index; pad 7 is HOLD. */
static const unsigned char rmx_pad_length[RMX_PAD_HOLD] = {0u, 1u, 2u, 3u, 5u, 6u, 7u};
/* The squares and the log say 1/16 1/8 1/4 1/2 3/4 1 2 4 8 16. */
static const char *const rmx_length_name[RMXS_LENGTHS] __attribute__((unused)) =
    {"1/16", "1/8", "1/4", "1/2", "3/4", "1", "2", "4", "8", "16"};

static struct rmx_settings rmx_set;
static rmx_bpm_fn rmx_bpm;
static rmx_master_on_fn rmx_master_on;
static unsigned int rmx_panel_registered;

/* Everything below up to "Published" is guarded by rmx_lock. */
static volatile unsigned int rmx_lock;
static struct rmxs rmx_s;
static unsigned int rmx_armed_now;
static volatile unsigned int rmx_panel_shown;
static unsigned int rmx_switch_known, rmx_switch_raw;
static unsigned int rmx_aux_known, rmx_aux_raw;
static float rmx_aux_value;
static unsigned int rmx_pad_down;        /* deck 2: bit 16 + pad of each held function pad */
static unsigned int rmx_roll_pad;        /* 1 + deck * 8 + pad of the pad that holds the roll, 0 none */
static unsigned int rmx_injecting;
static unsigned char rmx_deck_page[2];   /* pad page last pressed on each deck (RMX_PAGE_UNKNOWN) */
static unsigned int rmx_raw_logged, rmx_lines;
static unsigned int rmx_aux_seen, rmx_aux_low, rmx_aux_high, rmx_aux_lines;   /* the knob's travel, for the log */
static unsigned int rmx_aux_moved;                  /* the AUX knob has moved since Roll mode began: until then the level is 0 */
static volatile unsigned int rmx_sound_level_milli;   /* 0..1000: the AUX knob, 0 = muted (the switch is not PORTABLE, or the knob is untouched) */
/* Published to the audio thread and to the lights, the screen and the log. */
static volatile unsigned int rmx_armed, rmx_hold, rmx_loop_frames, rmx_gain_milli;
static volatile unsigned int rmx_pub_roll, rmx_pub_hold, rmx_pub_length, rmx_pub_touch;
/* With a loop recorded the zones 1 1/2 1/4 1/8 1/16 set its speed: the finer the division, the faster the whole line. */
/* KEY: the pitch of the sounds, -12 .. +12 semitones (a drag on the KEY cell; a tap puts it back to 0). */
static volatile int rmx_key_semi;
static volatile unsigned int rmx_native_valid;     /* the firmware's ROLL label place is known */
static volatile uint16_t rmx_native_box[4];
/* Audio thread only. */
static struct rmxt_state rmx_tempo_state;     /* the tempo the roll uses (published by either engine), the player's BPM and TAP; see rx3_rmx_tempo.h */
static struct rmxn_state rmx_onset_state;     /* the second engine (engine=rmx, the default); it fills rmx_tempo_state; see rx3_rmx_onset.h */
/* The sounds and the layers: commands go in through the lock, the audio thread takes them off a ring. */
static struct rmxy rmx_y;
static struct rmxy_sound rmx_sounds[RMXY_SOUNDS];
static volatile unsigned int rmx_muted, rmx_bar_frames, rmx_pub_layers, rmx_pub_gen, rmx_pub_lit;
static volatile unsigned int rmx_pub_overdub, rmx_pub_sounds;
static volatile unsigned int rmx_selected = 1u;      /* the sound the roll repeats: KICK 0 SNARE 1 CLAP 2 H.HAT 3 */
static unsigned int rmx_delete_used;
static unsigned int rmx_touch_zone = 0xffu;  /* sound cell under the finger, 0xff none */
static volatile unsigned long rmx_stale_blocks;                      /* blocks OVERDUB ran on the deck's tempo, the grid lagging */
static unsigned long rmx_prefx_blocks;            /* audio blocks where the RMX went in before the master BEAT FX (for the log) */
/* The second page of the window (BPM and QUANTIZE). rmx_page: 0 the RMX page, 1 the settings page. rmx_manual_bpm100: the tempo
   chosen by hand, x 100 (0 = AUTO, the tempo heard / the deck's). rmx_quant: RMXY_Q_AUTO (QUANTIZE on) or RMXY_Q_OFF. Written under the
   lock, read by the painter and by the audio thread. */
static volatile unsigned int rmx_page, rmx_manual_bpm100, rmx_quant;
static unsigned int rmx_last_manual;         /* audio thread: the tempo by hand the running roll was last timed with */
#define RMX_BPM_MIN 4000u
#define RMX_BPM_MAX 30000u

/* The controls work while Roll mode is on OR the RMX window is open (the window is entered by touch). */
static unsigned int rmx_engaged(void) { return rmx_armed_now || __atomic_load_n(&rmx_panel_shown, __ATOMIC_SEQ_CST); }

static unsigned int rmx_aux_mode(void) { return rmx_set.mode == RMX_MODE_AUX; }

static void rmx_lock_take(void)
{
    while (__atomic_exchange_n(&rmx_lock, 1u, __ATOMIC_ACQUIRE)) usleep(50);   /* a real-time thread must let the holder run */
}
static void rmx_lock_drop(void) { __atomic_store_n(&rmx_lock, 0u, __ATOMIC_RELEASE); }

static unsigned int rmx_number(const char *text, unsigned int fallback, unsigned int limit)
{
    if (!text || text[0] < '0' || text[0] > '9') return fallback;
    unsigned int value = 0;
    for (const char *c = text; *c; c++) {
        if (*c < '0' || *c > '9') return fallback;
        value = value * 10u + (unsigned int)(*c - '0');
        if (value > limit) return fallback;
    }
    return value;
}

static void rmx_load_settings(struct rmx_settings *set)
{
    const char *mode = getenv("RX3_RMX_MODE");
    set->mode = !mode ? RMX_MODE_AUX : mode[0] == 'a' && mode[1] == 'l' ? RMX_MODE_ALWAYS
              : mode[0] == 'o' ? RMX_MODE_OFF : RMX_MODE_AUX;
    const char *capture = getenv("RX3_RMX_CAPTURE");
    set->capture_before = capture && capture[0] == 'b';
    set->in_ms = rmx_number(getenv("RX3_RMX_IN_MS"), 3u, 200u);
    set->out_ms = rmx_number(getenv("RX3_RMX_OUT_MS"), 8u, 2000u);
    set->start_length = rmx_number(getenv("RX3_RMX_LENGTH"), RMXS_DEFAULT_LENGTH, RMXS_LENGTHS - 1u);
    const char *tempo = getenv("RX3_RMX_TEMPO");
    set->tempo_auto = !(tempo && tempo[0] == 'd');                   /* auto (heard in the music) or deck */
    const char *engine = getenv("RX3_RMX_TEMPO_ENGINE");
    set->tempo_rmx = !(engine && engine[0] == 'o');                  /* rmx (rx3_rmx_onset.h) or ours (rx3_rmx_tempo.h) */
    /* The MASTER deck's BPM helps the tempo heard in the music; 0: the music alone. */
    const char *deck = getenv("RX3_RMX_DECK_TEMPO");
    set->deck_tempo = !(deck && deck[0] == '0');
    set->fallback_bpm = rmx_number(getenv("RX3_RMX_BPM"), 120u, 300u);
    if (set->fallback_bpm < 40u) set->fallback_bpm = 120u;
    set->portable_raw = rmx_number(getenv("RX3_RMX_PORTABLE_RAW"), RMX_DEFAULT_PORTABLE_RAW, RMX_KNOB_MAX);
    const char *pads = getenv("RX3_RMX_PADS");
    unsigned int pads_end = 0;
    while (pads && pads[pads_end]) pads_end++;
    set->pads = !pads ? RMX_PADS_BEAT_LOOP : pads[0] == 'o' ? RMX_PADS_OFF : pads[0] == 's' ? RMX_PADS_SLIP_LOOP
              : pads[0] == 'b' && pads_end > 1u && pads[pads_end - 1u] == '2' ? RMX_PADS_BEAT_LOOP_2
              : RMX_PADS_BEAT_LOOP;
    set->pad_lights = rmx_number(getenv("RX3_RMX_PAD_LIGHTS"), 1u, 1u);
    set->panel = rmx_number(getenv("RX3_RMX_PANEL"), 1u, 1u);
}

static unsigned int rmx_pad_mode(void)
{
    return rmx_set.pads == RMX_PADS_SLIP_LOOP ? RX3_PAD_SLIP_LOOP : RX3_PAD_BEAT_LOOP;
}
static unsigned int rmx_pad_page(void) { return rmx_set.pads == RMX_PADS_BEAT_LOOP_2 ? 1u : 0u; }
static unsigned int rmx_page_id(unsigned int mode, unsigned int page) { return mode * 2u + (page ? 1u : 0u); }

/* The MASTER deck: 0 or 1, -1 when neither or both are. */
static int rmx_master_deck(void)
{
    if (!rmx_master_on) return -1;
    unsigned int left = rmx_master_on(0) != 0, right = rmx_master_on(1) != 0;
    return left == right ? -1 : left ? 0 : 1;
}

/* The MASTER deck's BPM x 100 (0 = none). The other deck's is never read: a track loaded there would pull the tempo. */
static unsigned int rmx_deck_tempo(void)
{
    unsigned int deck_bpm100 = 0u;
    if (!rmx_set.deck_tempo || !rmx_bpm) return 0u;
    int master = rmx_master_deck();
    if (master >= 0) {
        int bpm = rmx_bpm((unsigned int)master);
        if (bpm >= 4000 && bpm <= 30000) deck_bpm100 = (unsigned int)bpm;
    }
    return deck_bpm100;
}

/* Beats per minute x 100, and where it came from (*from_player: 2 heard in the music, 1 the MASTER deck's BPM, 3 by
   hand or TAP, 0 the configured tempo). */
static unsigned int rmx_tempo(unsigned int *from_player)
{
    unsigned int deck_bpm100 = rmx_deck_tempo();
    unsigned int manual = __atomic_load_n(&rmx_manual_bpm100, __ATOMIC_SEQ_CST);
    *from_player = 0u;
    if (manual) { rmxt_hint(&rmx_tempo_state, deck_bpm100); *from_player = 3u; return manual; }   /* chosen by hand on the BPM page */
    if (rmx_set.tempo_auto) {
        unsigned int source = RMXT_NONE;
        rmxt_hint(&rmx_tempo_state, deck_bpm100);
        unsigned int bpm100 = rmxt_pick(&rmx_tempo_state, deck_bpm100, &source);
        if (source != RMXT_NONE) {
            *from_player = source == RMXT_AUTO ? 2u : source == RMXT_DECK ? 1u : 3u;
            return bpm100;
        }
    } else if (deck_bpm100) { *from_player = 1u; return deck_bpm100; }
    return rmx_set.fallback_bpm * 100u;
}

/* The tempo the window shows, x 100: the one chosen by hand, else the grid's, else the deck's, else the last one heard, else the
   configured one. Reads published values only (any thread). */
static unsigned int rmx_shown_bpm100(void)
{
    unsigned int v = __atomic_load_n(&rmx_manual_bpm100, __ATOMIC_SEQ_CST);
    if (v) return v;
    v = rmx_tempo_state.pub_grid_bpm100;                 /* the grid's tempo: the MASTER deck's when it has one */
    if (v >= RMX_BPM_MIN && v <= RMX_BPM_MAX) return v;
    v = rmx_tempo_state.hint_bpm100;
    if (v >= RMX_BPM_MIN && v <= RMX_BPM_MAX) return rmxt_fold(v);
    v = rmx_tempo_state.pub_bpm100;                      /* held when the lock is gone */
    if (v >= RMX_BPM_MIN && v <= RMX_BPM_MAX) return rmxt_fold(v);
    return rmx_set.fallback_bpm * 100u;
}

/* The tempo blinks, as on the original hardware, while it cannot be measured: AUTO, no tempo from the deck, and the music
   gives none now. 1 in the half second in which it is not drawn. */
static unsigned int rmx_tempo_hidden(void)
{
    if (__atomic_load_n(&rmx_manual_bpm100, __ATOMIC_SEQ_CST) || !rmx_set.tempo_auto || rmx_tempo_state.hint_bpm100) return 0u;
    if (rmx_tempo_state.pub_locked && !rmx_tempo_state.pub_weak) return 0u;
    return (unsigned int)(RMX_CLOCK_US() >> 19) & 1u;
}

/* The level of the sounds and of the roll is the AUX knob over its whole travel, and the AUX selector is
   the mute switch: anything but PORTABLE (OFF, LINE) is silence; PORTABLE starts at 0 and the level
   follows the knob from its first move. Without a switch to read (mode always) the level starts low. Lock held. */
static void rmx_update_level(void)
{
    unsigned int level = 0u;
    if (rmx_armed_now) {
        if (!rmx_aux_mode()) level = 220u;
        else if (rmx_aux_moved) level = rmxy_knob_level_milli(rmx_aux_raw, RMX_KNOB_MAX);
    }
    __atomic_store_n(&rmx_sound_level_milli, level, __ATOMIC_SEQ_CST);
}

/* (Re)start the roll at the state's length: the instant of this call is the loop's start. */
static unsigned int rmx_diag_seq, rmx_diag_lines, rmx_text_count;
static void rmx_diag(void);
static void rmx_trigger(void)
{
    unsigned int from_player = 0;
    rmx_diag();                                   /* the roll before this one, if nobody wrote it yet */
    unsigned int bpm100 = rmx_tempo(&from_player);
    unsigned int length = rmx_s.length;
    unsigned int frames = rmxr_loop_frames(bpm100, rmxr_sixteenths[length], RMX_RATE);
    __atomic_store_n(&rmx_loop_frames, frames, __ATOMIC_SEQ_CST);
    __atomic_store_n(&rmx_hold, 1u, __ATOMIC_SEQ_CST);
    if (frames) (void)rmxy_post(&rmx_y, RMXY_C_ROLL_ON, (__atomic_load_n(&rmx_selected, __ATOMIC_SEQ_CST) << 24) | frames);
    if (rmx_lines < 200u) {
        rmx_lines++;
        rx3_log_number("roll, tempo x 100 (1 from the player) = ",
                              bpm100 * 10u + from_player);
        rx3_log_number("length index = ", length);
        rx3_log_number("loop frames = ", frames);
        /* What the touch found: the knob and the level it gives, what the audio has heard so far. */
        rx3_log_number("AUX knob raw = ", rmx_aux_raw);
        rx3_log_number("AUX knob value x 1000 = ", (unsigned long)(rmx_aux_value * 1000.0f + 0.5f));
        rx3_log_number("AUX level x 1000 = ", __atomic_load_n(&rmx_sound_level_milli, __ATOMIC_SEQ_CST));
        rx3_log_number("audio tempo x 100 (0 = not locked) = ", rmx_tempo_state.pub_locked ? rmx_tempo_state.pub_bpm100 : 0u);
        rx3_log_number("attacks heard = ", rmx_onset_state.events_total);
        rx3_log_number("grid tempo x 100 (0 = no grid) = ", rmx_tempo_state.pub_grid_bpm100);
        rx3_log_number("music level x 1000000 (loudness the engine hears) = ", (unsigned long)(rmx_onset_state.level * 1000000.0f));
        rx3_log_number("blocks mixed before the master BEAT FX = ", rmx_prefx_blocks);
        rx3_log_number("OVERDUB blocks on the deck tempo (grid lagging) = ", rmx_stale_blocks);
    }
}

/* How the audio thread started the last roll: written once per roll, by the next thing that is not the audio thread
   (the release, the next touch, the watcher's report). */
static void rmx_diag(void)
{
    unsigned int seq = __atomic_load_n(&rmx_y.dbg_seq, __ATOMIC_SEQ_CST), seen = __atomic_load_n(&rmx_diag_seq, __ATOMIC_SEQ_CST);
    if (seq == seen || rmx_diag_lines >= 200u) return;
    if (!__atomic_compare_exchange_n(&rmx_diag_seq, &seen, seq, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) return;
    rmx_diag_lines++;
    rx3_log_number("roll start, beat frames (0 = no grid) = ", rmx_y.dbg_beat);
    rx3_log_number("roll start, frames after the beat = ", rmx_y.dbg_rem);
    rx3_log_number("roll start, step frames = ", rmx_y.dbg_q);
    rx3_log_number("roll start, wait frames = ", rmx_y.dbg_wait);
}

/* The roll lengths of the five zones: 2, 1, 1/2, 1/4, 1/8 beat (the row draws them the other way round). */
static const unsigned char rmx_zone_length[RMXS_ZONES] = {6u, 5u, 3u, 2u, 1u};
static const char *const rmx_sound_name[RMXY_SOUNDS] = {"KICK", "SNARE", "CLAP", "HI HAT"};

/* Frames of one bar (four beats) at the MASTER tempo, for a new overdub loop. */
static unsigned int rmx_bar(void)
{
    unsigned int from_player = 0;
    unsigned int frames = rmxr_loop_frames(rmx_tempo(&from_player), 64u, RMX_RATE);
    return frames ? frames : 2u * RMX_RATE;
}

/* Drain what the state machine queued for the engine, and publish the view. Lock held. */
static void rmx_apply(void)
{
    struct rmxs_event e;
    while (rmxs_take(&rmx_s, &e)) {
        switch (e.kind) {
        case RMXS_E_ROLL_ON: case RMXS_E_ROLL_ZONE: case RMXS_E_ROLL_LENGTH:
            if (rmx_engaged()) rmx_trigger();
            break;
        case RMXS_E_ROLL_OFF:
            __atomic_store_n(&rmx_hold, 0u, __ATOMIC_SEQ_CST);
            (void)rmxy_post(&rmx_y, RMXY_C_ROLL_OFF, 0u);
            rmx_diag();
            break;
        case RMXS_E_SOUND_ON:
            /* OVERDUB on: the hit plays and is written. OVERDUB off: the touch only SELECTS the sound
               (the roll repeats it); nothing sounds. */
            if (e.arg < RMXY_SOUNDS) {
                __atomic_store_n(&rmx_selected, (unsigned int)e.arg, __ATOMIC_SEQ_CST);
                if (rmx_engaged() && rmx_s.overdub) (void)rmxy_post(&rmx_y, RMXY_C_TRIGGER, e.arg);
                /* A roll is going (kept by HOLD, or under a finger): it changes to the new sound NOW, the new sound hits at the
                   touch (no waiting for the next strike) and the roll goes on from there. With OVERDUB the hit was posted above. */
                if (rmx_engaged() && rmx_s.roll_on)
                    (void)rmxy_post(&rmx_y, RMXY_C_ROLL_SOUND, (unsigned int)e.arg | (rmx_s.overdub ? 0x100u : 0u));
            }
            break;
        case RMXS_E_OVERDUB:
            if (rmx_lines < 400u) { rmx_lines++; rx3_log_number("OVERDUB = ", e.arg ? 1u : 0u); }
            if (e.arg) __atomic_store_n(&rmx_bar_frames, rmx_bar(), __ATOMIC_SEQ_CST);
            (void)rmxy_post(&rmx_y, RMXY_C_OVERDUB, e.arg);
            /* The loop lasts as long as OVERDUB does: turning it off clears every layer. */
            if (!e.arg) (void)rmxy_post(&rmx_y, RMXY_C_DELETE_ALL, 0u);
            break;
        case RMXS_E_DELETE_PAD:
            if (e.arg < RMXY_SOUNDS) { rmx_delete_used = 1u; (void)rmxy_post(&rmx_y, RMXY_C_DELETE, e.arg); }
            break;
        case RMXS_E_HOLD:
            if (rmx_lines < 400u) { rmx_lines++; rx3_log_number("H (hold) = ", e.arg ? 1u : 0u); }
            break;
        case RMXS_E_MUTE_PAD:
            break;
        default: break;
        }
    }
    __atomic_store_n(&rmx_muted, rmx_s.muted & 15u, __ATOMIC_SEQ_CST);
    __atomic_store_n(&rmx_pub_roll, rmx_s.roll_on, __ATOMIC_SEQ_CST);
    __atomic_store_n(&rmx_pub_hold, rmx_s.hold, __ATOMIC_SEQ_CST);
    __atomic_store_n(&rmx_pub_length, rmx_s.length, __ATOMIC_SEQ_CST);
    __atomic_store_n(&rmx_pub_touch, rmx_s.owner[RMXS_ROLL] == RMXS_TOUCH, __ATOMIC_SEQ_CST);
    __atomic_store_n(&rmx_pub_overdub, rmx_s.overdub, __ATOMIC_SEQ_CST);
    __atomic_store_n(&rmx_pub_lit, rmxs_view_of(&rmx_s).lit, __ATOMIC_SEQ_CST);
    __atomic_store_n(&rmx_pub_gen, rmx_s.generation, __ATOMIC_SEQ_CST);
}

/* DELETE held or latched ends: if no sound was deleted meanwhile, every layer goes. Lock held. */
static void rmx_delete_ended(void)
{
    if (!rmx_delete_used) (void)rmxy_post(&rmx_y, RMXY_C_DELETE_ALL, 0u);
    rmx_delete_used = 0u;
}
static void rmx_delete_begun(void) { rmx_delete_used = 0u; }

/* Straight to the player's sendKey (rmx_key does not see it). */
static void rmx_send(unsigned int key, unsigned int operation, unsigned int raw, float value)
{
    rmx_injecting = 1u;
    (void)rx3_send_key(key, operation, 0u, raw, value);
    rmx_injecting = 0u;
}

static void rmx_set_gain(unsigned int raw)
{
    if (raw > RMX_KNOB_MAX) raw = RMX_KNOB_MAX;
    __atomic_store_n(&rmx_gain_milli, raw * 1000u / RMX_KNOB_MAX, __ATOMIC_SEQ_CST);
}


/* Roll mode begins. Lock held. */
static void rmx_enter(void)
{
    rmx_armed_now = 1u;
    __atomic_store_n(&rmx_armed, 1u, __ATOMIC_SEQ_CST);
    rmx_aux_moved = 0u;                 /* always starts muted: the knob has to be moved */
    rmx_update_level();
    if (rmx_aux_mode()) rmx_set_gain(0u);
}

/* Roll mode ends: every source lets go, HOLD is dropped, the player gets back what the
   hardware shows. Lock held. */
static void rmx_leave(void)
{
    rmx_armed_now = 0u;
    for (unsigned int source = 0; source < RMXS_SOURCES; source++) rmxs_source_lost(&rmx_s, source);
    if (rmx_s.hold) (void)rmxs_press(&rmx_s, RMXS_KEY, RMXS_HOLD, 0u);
    rmx_apply();
    __atomic_store_n(&rmx_armed, 0u, __ATOMIC_SEQ_CST);
    __atomic_store_n(&rmx_hold, 0u, __ATOMIC_SEQ_CST);
    rmx_pad_down = 0u;
    rmx_roll_pad = 0u;
    if (rmx_aux_mode() && rmx_aux_known)
        rmx_send(RMX_KEY_AUX_LEVEL, RMX_OP_VALUE, rmx_aux_raw, rmx_aux_value);
    rmx_aux_moved = 0u;
    rmx_update_level();                 /* muted; the window, if open, stays */
}

static unsigned int rmx_wanted(void)
{
    switch (rmx_set.mode) {
    case RMX_MODE_ALWAYS: return 1u;
    case RMX_MODE_AUX: return rmx_switch_known && rmx_switch_raw == rmx_set.portable_raw;
    default: return 0u;
    }
}

static void rmx_update(void)
{
    unsigned int wanted = rmx_wanted();
    if (wanted && !rmx_armed_now) rmx_enter();
    else if (!wanted && rmx_armed_now) rmx_leave();
}

/* KEY one semitone up (+1) or down (-1), held between -12 and +12. Lock held. */
static void rmx_key_step(int delta)
{
    int semi = __atomic_load_n(&rmx_key_semi, __ATOMIC_SEQ_CST) + delta;
    if (semi < -12) semi = -12;
    if (semi > 12) semi = 12;
    if (semi == __atomic_load_n(&rmx_key_semi, __ATOMIC_SEQ_CST)) return;
    __atomic_store_n(&rmx_key_semi, semi, __ATOMIC_SEQ_CST);
    if (rmx_lines < 400u) { rmx_lines++; rx3_log_number("KEY semitones (12 = none, 0 .. 24 = -12 .. +12) = ", (unsigned int)(semi + 12)); }
    rmx_s.generation++;
    rmx_apply();
}

static int rmx_key(const struct rx3_key_event *event)
{
    if (rmx_injecting) return 0;
    if (event->key >= RMX_KEY_MODE_FIRST && event->key <= RMX_KEY_MODE_LAST) {
        /* A pad-mode key was pressed: which page the pads show is unknown until the next pad press. */
        if (event->operation == RMX_OP_PRESS && event->channel >= 1u && event->channel <= 2u)
            rmx_deck_page[event->channel - 1u] = RMX_PAGE_UNKNOWN;
        return 0;
    }
    if (event->key != RMX_KEY_AUX_SWITCH && event->key != RMX_KEY_AUX_LEVEL) {
        /* "Always" starts on the first event the panel sends; nothing else is read or taken. */
        if (rmx_set.mode == RMX_MODE_ALWAYS && !rmx_armed_now) {
            rmx_lock_take();
            if (!rmx_armed_now) rmx_enter();
            rmx_lock_drop();
        }
        return 0;
    }
    if (event->channel != 0u || event->operation != RMX_OP_VALUE) return 0;
    int taken = 0;
    rmx_lock_take();
    if (event->key == RMX_KEY_AUX_SWITCH) {
        /* Read, never taken: the native LINE/PORTABLE attenuator keeps working. */
        if (!rmx_raw_logged || rmx_switch_raw != event->raw) {
            rmx_raw_logged = 1u;
            rx3_log_number("AUX selector raw (PORTABLE is the configured one) = ", event->raw);
        }
        rmx_switch_known = 1u;
        rmx_switch_raw = event->raw;
        rmx_update();
    } else {
        rmx_aux_known = 1u;
        rmx_aux_raw = event->raw;
        rmx_aux_value = event->value;
        /* What the knob really sends over its travel (never measured on a console): each new lowest and highest raw value,
           16 apart at least, 100 lines at most. */
        if (rmx_armed_now && rmx_aux_lines < 100u) {
            if (!rmx_aux_seen || event->raw + 16u <= rmx_aux_low) {
                rmx_aux_low = event->raw; rmx_aux_lines++;
                rx3_log_number("AUX knob raw, new lowest = ", event->raw);
            }
            if (!rmx_aux_seen || event->raw >= rmx_aux_high + 16u) {
                rmx_aux_high = event->raw; rmx_aux_lines++;
                rx3_log_number("AUX knob raw, new highest = ", event->raw);
            }
            rmx_aux_seen = 1u;
        }
        if (rmx_armed_now && rmx_aux_mode()) {
            rmx_aux_moved = 1u;
            rmx_set_gain(event->raw);
            rmx_update_level();
            taken = 1;
        }
    }
    rmx_lock_drop();
    return taken;
}

/* Deck 2's pads: 0..3 the sounds, then OVERDUB, DELETE (held), (unused), HOLD. */
static const unsigned char rmx_func_control[8] = {
    0u, 1u, 2u, 3u, RMXS_OVERDUB, RMXS_DELETE, 0xffu, RMXS_HOLD   /* pad 7: unused (no MUTE) */
};

static unsigned int rmx_pad_deck_is_functions(unsigned int deck) { return deck == 1u; }

/* The physical pads: on the configured page in Roll mode AND only while the RMX window is on the screen, deck 1 is ROLL
   (lengths and HOLD), deck 2 is the sounds and the functions. With the window closed the pads stay the player's (BEAT
   LOOP keeps working), even with AUX on PORTABLE. */
static int rmx_pad(const struct rx3_pad_event *event)
{
    if (event->code < RMX_PAD_FIRST || event->code > RMX_PAD_LAST) return 0;
    unsigned int pad = event->code - RMX_PAD_FIRST;
    unsigned int deck = event->deck < 2u ? event->deck : 0u;
    unsigned int page = rmx_page_id(event->pad_mode, event->pad_page);
    int taken = 0;
    rmx_lock_take();
    if (event->deck < 2u && event->operation == RMX_OP_PRESS) rmx_deck_page[event->deck] = (unsigned char)page;
    if (rmx_armed_now && rmx_set.pads != RMX_PADS_OFF && __atomic_load_n(&rmx_panel_shown, __ATOMIC_SEQ_CST) &&
        event->pad_mode == rmx_pad_mode() && event->pad_page == rmx_pad_page()) {
        unsigned int id = 1u + deck * 8u + pad;
        if (rmx_pad_deck_is_functions(deck)) {
            unsigned int control = rmx_func_control[pad];
            if (control == 0xffu) { rmx_lock_drop(); return 0; }   /* the pad stays the player's */
            if (event->operation == RMX_OP_PRESS) {
                taken = 1;
                if (control == RMXS_DELETE) rmx_delete_begun();
                if (rmxs_press(&rmx_s, RMXS_PAD, control, 0u) == RMXS_TAKEN &&
                    control != RMXS_HOLD && control != RMXS_OVERDUB) rmx_pad_down |= 1u << (16u + pad);
                rmx_apply();
            } else if ((event->operation & ~1u) == RMX_OP_RELEASE) {
                taken = 1;
                if (rmx_pad_down & (1u << (16u + pad))) {
                    rmx_pad_down &= ~(1u << (16u + pad));
                    (void)rmxs_release(&rmx_s, RMXS_PAD, control);
                    if (control == RMXS_DELETE) rmx_delete_ended();
                    rmx_apply();
                }
            }
        } else if (event->operation == RMX_OP_PRESS) {
            taken = 1;
            if (pad == RMX_PAD_HOLD) (void)rmxs_press(&rmx_s, RMXS_PAD, RMXS_HOLD, 0u);
            else if (rmxs_press_roll(&rmx_s, RMXS_PAD, rmx_pad_length[pad]) == RMXS_TAKEN) rmx_roll_pad = id;
            rmx_apply();
        } else if ((event->operation & ~1u) == RMX_OP_RELEASE) {
            taken = 1;
            if (pad != RMX_PAD_HOLD && rmx_roll_pad == id) {
                rmx_roll_pad = 0u;
                (void)rmxs_release(&rmx_s, RMXS_PAD, RMXS_ROLL);
                rmx_apply();
            }
        }
    }
    rmx_lock_drop();
    return taken;
}

/* Pad lights, from the unit-wide refresh. Deck 1: the length pad of the rolling length is lit, the
   others dim, HOLD lit while on. Deck 2: each function as the screen shows it. Only in Roll mode with the RMX window
   open (as the pads themselves), only for a deck whose last pad press was on the configured page, never for SHIFT. Input thread;
   reads atomics only. */
static void rmx_light(unsigned int deck, unsigned int control, struct rx3_light *light)
{
    if (!__atomic_load_n(&rmx_armed, __ATOMIC_SEQ_CST) || !__atomic_load_n(&rmx_panel_shown, __ATOMIC_SEQ_CST) ||
        rmx_set.pads == RMX_PADS_OFF || deck >= 2u ||
        control > RMX_PAD_HOLD ||
        rmx_deck_page[deck] != rmx_page_id(rmx_pad_mode(), rmx_pad_page()))
        return;
    if (rmx_pad_deck_is_functions(deck)) {
        static const uint32_t colour[8] = {0xe5484du, 0xf5a524u, 0xa37cf0u, 0x35c2e8u,
                                           0xff4d9au, 0xd5dadfu, 0x8d96a0u, 0x2e9bffu};
        unsigned int lit = __atomic_load_n(&rmx_pub_lit, __ATOMIC_SEQ_CST);
        unsigned int c = rmx_func_control[control];
        if (c == 0xffu) return;
        int on = (lit >> c) & 1u;
        if (control < RMXY_SOUNDS && ((__atomic_load_n(&rmx_pub_layers, __ATOMIC_SEQ_CST) >> control) & 1u)) on = 1;
        if (control < RMXY_SOUNDS && ((__atomic_load_n(&rmx_muted, __ATOMIC_SEQ_CST) >> control) & 1u))
            on = 0;
        if (control < RMXY_SOUNDS && __atomic_load_n(&rmx_selected, __ATOMIC_SEQ_CST) == control) on = 1;
        light->state = on ? RX3_LIGHT_ON : RX3_LIGHT_DIM;
        light->rgb = colour[control];
        return;
    }
    if (control == RMX_PAD_HOLD) {
        light->state = __atomic_load_n(&rmx_pub_hold, __ATOMIC_SEQ_CST) ? RX3_LIGHT_ON : RX3_LIGHT_DIM;
        light->rgb = 0x2e9bffu;
        return;
    }
    int rolling = __atomic_load_n(&rmx_pub_roll, __ATOMIC_SEQ_CST) &&
                  __atomic_load_n(&rmx_pub_length, __ATOMIC_SEQ_CST) == rmx_pad_length[control];
    light->state = rolling ? RX3_LIGHT_ON : RX3_LIGHT_DIM;
    light->rgb = 0xff7a00u;
}

/* ---- the screen: one row across the strip ---------------------------------------------------
 * Five cells, all painted here with the core's brush; the core reports each as a slider (0..1000 across it):
 *   0 KEY       drag up or down for the pitch, a tap puts it back to 0
 *   1 OVERDUB   above, HOLD below: both latch; turning OVERDUB off clears the loop
 *   2 SOUNDS    KICK SNARE above, CLAP H.HAT below: a touch selects the sound the roll repeats (and plays and writes
 *               it with OVERDUB)
 *   3 BPM       the tempo; a tap opens the second page
 *   4 X-PAD     1/16 1/8 1/4 1/2 1 beat, left to right: a finger rolls at that length, slides change it, the lift stops it
 * Everything reads and writes the shared state (rx3_rmx_state.h) under rmx_lock. */
enum { RMX_W_KEY, RMX_W_TOG, RMX_W_SOUNDS, RMX_W_BPM, RMX_W_XPAD, RMX_W_COUNT };
#define RMX_SLIDER_MAX RX3_PAD_SLIDER_MAX
#define RMX_ORANGE 0xf87020u          /* the player's own orange: what is on */
#define RMX_FACE 0x161716u
#define RMX_LINE 0x8c8e8cu
#define RMX_WHITE 0xebebebu
#define RMX_SEAM_X 640
/* KEY by touch: a finger landed on KEY (rmx_key_drag), has moved past the slop (rmx_key_dragged: then the lift does not
   reset the pitch), and the semitones it has applied so far (touch thread, under rmx_lock). */
#define RMX_KEY_DRAG_PX 12
#define RMX_KEY_DRAG_SLOP 10
static volatile unsigned int rmx_key_drag, rmx_key_dragged;
static int rmx_key_drag_steps;
static unsigned char rmx_down[RMX_W_COUNT];   /* a finger is down on this cell (landing already seen) */
/* Where the cells are on the screen, per page. The X-PAD starts past the seam between the screen's halves (x 640), so no
   lettering is cut. The second page: AUTO | TAP, nothing, QUANTIZE, back, the tempo selector. */
static const struct rx3_pad_cell rmx_page_cells[2][RMX_W_COUNT] = {
    {{16, 115}, {138, 261}, {284, 500}, {523, 622}, {645, 1263}},
    {{16, 261}, {0, -1}, {284, 500}, {523, 622}, {645, 1263}},
};
static struct rx3_pad_cell rmx_cells[RMX_W_COUNT] = {{16, 115}, {138, 261}, {284, 500}, {523, 622}, {645, 1263}};
/* The tempo selector: /2 | - | the tempo | + | x2, as each one's right edge out of RMX_SEL_SUM. */
#define RMX_SEL_SUM 619u
#define RMX_SEL_CELLS 5u
enum { RMX_SEL_HALF, RMX_SEL_DOWN, RMX_SEL_TEMPO, RMX_SEL_UP, RMX_SEL_DOUBLE };
static const unsigned short rmx_sel_end[RMX_SEL_CELLS] = {112u, 224u, 395u, 507u, 619u};
static const char *const rmx_sel_name[RMX_SEL_CELLS] = {"/2", "-", "", "+", "x2"};

/* + and - of the tempo held: the button (2 or 4 of the tempo cells, 0 none), when it landed and when it last stepped. */
static volatile unsigned int rmx_repeat_cell;
static uint64_t rmx_repeat_since_us, rmx_repeat_last_us;
#define RMX_REPEAT_DELAY_US 400000u
#define RMX_REPEAT_EVERY_US 100000u

/* Lock held. The page shown, with its cells. */
static void rmx_set_page(unsigned int page)
{
    for (unsigned int w = 0; w < RMX_W_COUNT; w++) rmx_cells[w] = rmx_page_cells[page ? 1 : 0][w];
    __atomic_store_n(&rmx_page, page ? 1u : 0u, __ATOMIC_SEQ_CST);
    __atomic_store_n(&rmx_repeat_cell, 0u, __ATOMIC_SEQ_CST);
    rmx_s.generation++;
}

static unsigned int rmx_sel_of_value(unsigned int value)
{
    unsigned int at = value * RMX_SEL_SUM / (RMX_SLIDER_MAX + 1u), c = 0;
    while (c + 1u < RMX_SEL_CELLS && at >= rmx_sel_end[c]) c++;
    return c;
}

static unsigned int rmx_chip_of_length(unsigned int length)
{
    for (unsigned int z = 0; z < RMXS_ZONES; z++) if (rmx_zone_length[z] == length) return z;
    return 0xffu;
}

/* Lock held. */
static void rmx_touch_up(unsigned int widget)
{
    if (widget == RMX_W_XPAD) {
        __atomic_store_n(&rmx_repeat_cell, 0u, __ATOMIC_SEQ_CST);     /* + or - of the second page let go */
        (void)rmxs_release(&rmx_s, RMXS_TOUCH, RMXS_ROLL);
    } else if (widget == RMX_W_SOUNDS && rmx_touch_zone < RMXY_SOUNDS) {
        (void)rmxs_release(&rmx_s, RMXS_TOUCH, rmx_touch_zone);
        rmx_touch_zone = 0xffu;
    }
}

/* ---- the second page: BPM and QUANTIZE ------------------------------------------------------
 * The same row while rmx_page is 1:
 *   cell 0  AUTO | TAP: AUTO = the tempo heard (the deck's exact number); four steady taps on TAP give the tempo (it
 *           becomes the tempo chosen by hand)
 *   cell 2  QUANTIZE, a tap turns it on or off. On (the default): a roll's first strike waits for the next step of its own
 *           length on the music's beat grid, the strikes after it stay on that grid, and OVERDUB hits are snapped to it.
 *           Off: the roll starts at the touch and an OVERDUB hit is written where it was struck.
 *   cell 3  back to the first page
 *   cell 4  /2 | - | the tempo | + | x2: - and + move it by 1 BPM, and held they repeat (after 0.4 s, ten steps a
 *           second); /2 and x2 halve and double it; a tap on the number takes the MASTER deck's exact tempo
 * A tempo chosen by hand is used as it is for the roll, for the OVERDUB bar and for the beat grid (whose phase still comes
 * from the attacks of the music); it stays until AUTO is touched. */

/* Lock held. The tempo chosen by hand becomes `bpm100` (0 = AUTO), kept in 40 .. 300 BPM. */
static void rmx_set_manual(unsigned int bpm100)
{
    if (bpm100 && bpm100 < RMX_BPM_MIN) bpm100 = RMX_BPM_MIN;
    if (bpm100 > RMX_BPM_MAX) bpm100 = RMX_BPM_MAX;
    __atomic_store_n(&rmx_manual_bpm100, bpm100, __ATOMIC_SEQ_CST);
    if (rmx_s.overdub || rmx_y.bar) {                    /* a loop that is being recorded or played takes the new bar */
        unsigned int f = rmxr_loop_frames(bpm100 ? bpm100 : rmx_shown_bpm100(), 64u, RMX_RATE);
        if (f) __atomic_store_n(&rmx_bar_frames, f, __ATOMIC_SEQ_CST);
    }
    if (rmx_lines < 400u) { rmx_lines++; rx3_log_number("tempo by hand x 100 (0 = AUTO) = ", bpm100); }
    rmx_s.generation++;
}

/* Lock held. The tempo chosen by hand, from it (or, from AUTO, from the tempo shown, whole): a step of 1 BPM up or down. */
static unsigned int rmx_tempo_base(void)
{
    unsigned int manual = __atomic_load_n(&rmx_manual_bpm100, __ATOMIC_SEQ_CST);
    return manual ? manual : (rmx_shown_bpm100() + 50u) / 100u * 100u;
}
static void rmx_tempo_step(int up)
{
    unsigned int base = rmx_tempo_base();
    if (up) rmx_set_manual(base + 100u);
    else rmx_set_manual(base > RMX_BPM_MIN + 100u ? base - 100u : RMX_BPM_MIN);
}

/* Watcher thread (every 50 ms): + or - held keeps stepping. */
static void rmx_repeat_tick(void)
{
    unsigned int cell = __atomic_load_n(&rmx_repeat_cell, __ATOMIC_SEQ_CST);
    if (!cell) return;
    uint64_t now = RMX_CLOCK_US();
    if (now - rmx_repeat_since_us < RMX_REPEAT_DELAY_US || now - rmx_repeat_last_us < RMX_REPEAT_EVERY_US) return;
    rmx_lock_take();
    if (__atomic_load_n(&rmx_repeat_cell, __ATOMIC_SEQ_CST) == cell) {
        rmx_repeat_last_us = now;
        rmx_tempo_step(cell == RMX_SEL_UP);
    }
    rmx_lock_drop();
}

/* Lock held. A landing on the second page: cell and position 0..1000 inside it. */
static void rmx_page2_touch(unsigned int widget, unsigned int value)
{
    unsigned int base = rmx_tempo_base();
    switch (widget) {
    case RMX_W_KEY: {                                    /* AUTO | TAP */
        if (value <= RMX_SLIDER_MAX / 2u) { rmx_set_manual(0u); break; }
        /* A millisecond clock for the taps, made of 32-bit differences of the microsecond clock (no 64-bit division: the
           module imports nothing for it). The remainder under a millisecond is carried. */
        static unsigned int tap_last_us, tap_ms, tap_rem;
        unsigned int now_us = (unsigned int)RMX_CLOCK_US(), delta = now_us - tap_last_us + tap_rem;
        tap_last_us = now_us;
        tap_ms += delta / 1000u; tap_rem = delta % 1000u;
        rmxt_tap(&rmx_tempo_state, tap_ms);
        if (rmx_tempo_state.taps >= 4u && rmx_tempo_state.tap_bpm100 >= RMX_BPM_MIN && rmx_tempo_state.tap_bpm100 <= RMX_BPM_MAX)
            rmx_set_manual((rmx_tempo_state.tap_bpm100 + 5u) / 10u * 10u);
        rmx_s.generation++;
        break;
    }
    case RMX_W_XPAD: {                                   /* the tempo selector */
        unsigned int cell = rmx_sel_of_value(value);
        switch (cell) {
        case RMX_SEL_HALF: if (base / 2u >= RMX_BPM_MIN) rmx_set_manual(base / 2u); break;
        case RMX_SEL_DOWN: case RMX_SEL_UP:
            rmx_tempo_step(cell == RMX_SEL_UP);
            rmx_repeat_since_us = rmx_repeat_last_us = RMX_CLOCK_US();
            __atomic_store_n(&rmx_repeat_cell, cell, __ATOMIC_SEQ_CST);
            break;
        case RMX_SEL_TEMPO: { unsigned int deck = rmx_deck_tempo(); if (deck) rmx_set_manual(deck); break; }
        default: if (base * 2u <= RMX_BPM_MAX) rmx_set_manual(base * 2u); break;
        }
        break;
    }
    case RMX_W_SOUNDS: {
        unsigned int q = __atomic_load_n(&rmx_quant, __ATOMIC_SEQ_CST) == RMXY_Q_OFF ? RMXY_Q_AUTO : RMXY_Q_OFF;
        __atomic_store_n(&rmx_quant, q, __ATOMIC_SEQ_CST);
        if (rmx_lines < 400u) { rmx_lines++; rx3_log_number("QUANTIZE (0 on, 1 off) = ", q); }
        rmx_s.generation++;
        break;
    }
    case RMX_W_BPM: rmx_set_page(0u); break;
    default: break;
    }
}

/* The core calls this on the finger's landing, on every move (committed 0) and on the lift (committed 1). */
static void rmx_slider_set(unsigned int widget, unsigned int value, unsigned int lower, unsigned int committed)
{
    if (widget >= RMX_W_COUNT) return;
    rmx_lock_take();
    unsigned int landing = !rmx_down[widget];
    if (committed) {
        rmx_down[widget] = 0u;
        if (widget == RMX_W_KEY && __atomic_load_n(&rmx_key_drag, __ATOMIC_SEQ_CST)) {
            if (!__atomic_load_n(&rmx_key_dragged, __ATOMIC_SEQ_CST) && __atomic_load_n(&rmx_key_semi, __ATOMIC_SEQ_CST)) {
                /* A tap without a drag puts the pitch back to 0. */
                __atomic_store_n(&rmx_key_semi, 0, __ATOMIC_SEQ_CST);
                if (rmx_lines < 400u) { rmx_lines++; rx3_log_number("KEY semitones (12 = none, 0 .. 24 = -12 .. +12) = ", 12u); }
            }
            __atomic_store_n(&rmx_key_drag, 0u, __ATOMIC_SEQ_CST);
            __atomic_store_n(&rmx_key_dragged, 0u, __ATOMIC_SEQ_CST);
            rmx_s.generation++;
        }
        rmx_touch_up(widget);
    } else if (__atomic_load_n(&rmx_page, __ATOMIC_SEQ_CST)) {
        rmx_down[widget] = 1u;
        if (landing) rmx_page2_touch(widget, value);
        else if (widget == RMX_W_XPAD && rmx_sel_of_value(value) != __atomic_load_n(&rmx_repeat_cell, __ATOMIC_SEQ_CST))
            __atomic_store_n(&rmx_repeat_cell, 0u, __ATOMIC_SEQ_CST);      /* slid off + or -: the repeat stops */
    } else if (rmx_engaged()) {
        rmx_down[widget] = 1u;
        switch (widget) {
        case RMX_W_XPAD: {
            /* While OVERDUB is on the X-PAD is off: recording is done with the pads. */
            if (rmx_s.overdub) break;
            /* 1/8 on the left to 2/1 on the right: the zones count from the other end. */
            unsigned int x = (RMX_SLIDER_MAX - value) * 255u / RMX_SLIDER_MAX;
            unsigned int zone = rmxs_zone_of(x);
            if (landing) {
                (void)rmxs_press_roll(&rmx_s, RMXS_TOUCH, rmx_zone_length[zone]);
            } else if (rmx_s.owner[RMXS_ROLL] == RMXS_TOUCH && rmx_s.length != rmx_zone_length[zone]) {
                (void)rmxs_press_roll(&rmx_s, RMXS_TOUCH, rmx_zone_length[zone]);
            }
            rmx_s.x = (unsigned short)x;
            rmx_s.generation++;
            break;
        }
        case RMX_W_SOUNDS: {
            unsigned int zone = (value > RMX_SLIDER_MAX / 2u ? 1u : 0u) + (lower ? 2u : 0u);
            if (landing || rmx_touch_zone != zone) {
                if (rmx_touch_zone < RMXY_SOUNDS) (void)rmxs_release(&rmx_s, RMXS_TOUCH, rmx_touch_zone);
                rmx_touch_zone = rmxs_press(&rmx_s, RMXS_TOUCH, zone, 0u) == RMXS_TAKEN &&
                                 rmx_s.owner[zone] == RMXS_TOUCH ? zone : 0xffu;
            }
            break;
        }
        case RMX_W_KEY:
            /* A drag up / down changes the pitch (rmx_vertical); a tap without a drag resets it to 0 on lift. */
            if (landing) {
                __atomic_store_n(&rmx_key_drag, 1u, __ATOMIC_SEQ_CST);
                __atomic_store_n(&rmx_key_dragged, 0u, __ATOMIC_SEQ_CST);
                rmx_key_drag_steps = 0;
            }
            break;
        case RMX_W_TOG:
            if (landing) (void)rmxs_press(&rmx_s, RMXS_TOUCH, lower ? RMXS_HOLD : RMXS_OVERDUB, 0u);
            break;
        case RMX_W_BPM:
            /* The second page. Nothing is held by this finger, and a roll kept by HOLD goes on. */
            if (landing) rmx_set_page(1u);
            break;
        default: break;
        }
    } else if (widget == RMX_W_BPM) {
        rmx_down[widget] = 1u;
        if (landing) rmx_set_page(1u);
    }
    rmx_apply();
    rmx_lock_drop();
}

static void rmx_vertical(unsigned int widget, int offset)
{
    /* 0 also comes with the lift, before slider_set's commit: it must not undo the drag. */
    if (widget != RMX_W_KEY || !offset || !__atomic_load_n(&rmx_key_drag, __ATOMIC_SEQ_CST)) return;
    /* KEY held: a semitone for every RMX_KEY_DRAG_PX the finger is above (up) or below (down) where it landed. */
    rmx_lock_take();
    if (offset <= -RMX_KEY_DRAG_SLOP || offset >= RMX_KEY_DRAG_SLOP) __atomic_store_n(&rmx_key_dragged, 1u, __ATOMIC_SEQ_CST);
    int steps = -offset / RMX_KEY_DRAG_PX;
    while (rmx_key_drag_steps != steps) {
        int d = steps > rmx_key_drag_steps ? 1 : -1;
        rmx_key_step(d);
        rmx_key_drag_steps += d;
    }
    rmx_s.generation++;
    rmx_apply();
    rmx_lock_drop();
}

/* Leaving the tab with a finger still down (on the screen or on a pad: the pads are the player's again) must not leave a
   roll or a sound held; a held roll goes on. */
static void rmx_panel_activate(unsigned int active)
{
    __atomic_store_n(&rmx_panel_shown, active ? 1u : 0u, __ATOMIC_SEQ_CST);
    if (active) return;
    rmx_lock_take();
    for (unsigned int w = 0; w < RMX_W_COUNT; w++) rmx_down[w] = 0u;
    __atomic_store_n(&rmx_key_drag, 0u, __ATOMIC_SEQ_CST);
    __atomic_store_n(&rmx_key_dragged, 0u, __ATOMIC_SEQ_CST);
    rmx_touch_zone = 0xffu;
    rmx_set_page(0u);                                        /* the window opens on its first page */
    rmxs_source_lost(&rmx_s, RMXS_TOUCH);
    rmxs_source_lost(&rmx_s, RMXS_PAD);       /* the HOLD latch is not owned: it stays */
    rmx_pad_down = 0u;
    rmx_roll_pad = 0u;
    rmx_apply();
    rmx_lock_drop();
}

/* Watcher thread, while the row is up: repaint when the shared state moved. */
static int rmx_panel_needs_refresh(void)
{
    rmx_repeat_tick();
    static unsigned int seen_a = 0xffffffffu, seen_b = 0xffffffffu, seen_hidden;
    unsigned int hidden = rmx_tempo_hidden();
    unsigned int a = __atomic_load_n(&rmx_pub_gen, __ATOMIC_SEQ_CST);
    unsigned int b = __atomic_load_n(&rmx_pub_layers, __ATOMIC_SEQ_CST) |
        __atomic_load_n(&rmx_gain_milli, __ATOMIC_SEQ_CST) << 4u;
    /* the tempo shown (to a tenth), the page and QUANTIZE: the BPM button and the second page follow them */
    b ^= (rmx_shown_bpm100() / 10u) << 14u ^ __atomic_load_n(&rmx_page, __ATOMIC_SEQ_CST) << 30u ^
         __atomic_load_n(&rmx_quant, __ATOMIC_SEQ_CST) << 27u;
    int changed = seen_a != a || seen_b != b || seen_hidden != hidden;
    seen_hidden = hidden;
    seen_a = a;
    seen_b = b;
    return changed;
}


/* A control: a grey line round a dark face, orange when on. `ink` follows the face. */
static void rmx_face(const struct rx3_pad_brush *b, int x1, int y1, int x2, int y2, int lit)
{
    b->box(x1, y1, x2, y2, lit ? RMX_ORANGE : RMX_LINE);
    b->box(x1 + 1, y1 + 1, x2 - 1, y2 - 1, lit ? RMX_ORANGE : RMX_FACE);
}

static void rmx_button(const struct rx3_pad_brush *b, int x1, int y1, int x2, int y2, int lit, const char *word)
{
    rmx_face(b, x1, y1, x2, y2, lit);
    b->text(x1, x2, (y1 + y2) / 2, word, lit ? 2u : 0u);
}

#define RMX_TOP RX3_PAD_BRUSH_TOP
#define RMX_BOTTOM RX3_PAD_BRUSH_BOTTOM
#define RMX_UPPER_END (RMX_TOP + 30)        /* two stacked controls: 31 px each, 3 apart */
#define RMX_LOWER_START (RMX_BOTTOM - 30)

/* KEY: the figure of a key (a ring for the head, a shaft, two teeth), drawn with boxes; while dragged, the semitones. */
static const char *rmx_key_word(void);
static void rmx_paint_key(const struct rx3_pad_brush *b, int x1, int x2)
{
    int lit = __atomic_load_n(&rmx_key_semi, __ATOMIC_SEQ_CST) != 0;
    int cx = (x1 + x2) / 2, cy = (RMX_TOP + RMX_BOTTOM) / 2;
    rmx_face(b, x1, RMX_TOP, x2, RMX_BOTTOM, lit);
    if (__atomic_load_n(&rmx_key_dragged, __ATOMIC_SEQ_CST)) {
        b->text(x1, x2, cy, rmx_key_word(), lit ? 2u : 0u);
        return;
    }
    uint32_t face = lit ? RMX_ORANGE : RMX_FACE;
    b->box(cx - 26, cy - 11, cx - 9, cy + 11, RMX_WHITE);            /* the ring: corners cut, a hole */
    b->box(cx - 30, cy - 7, cx - 5, cy + 7, RMX_WHITE);
    b->box(cx - 23, cy - 5, cx - 13, cy + 5, face);
    b->box(cx - 5, cy - 2, cx + 30, cy + 2, RMX_WHITE);             /* the shaft */
    b->box(cx + 15, cy + 3, cx + 20, cy + 12, RMX_WHITE);           /* two teeth */
    b->box(cx + 25, cy + 3, cx + 30, cy + 9, RMX_WHITE);
}

/* The KEY pitch as a word: +3, -5, 0. Render thread only (one static buffer). */
static const char *rmx_key_word(void)
{
    static char text[4];
    int semi = __atomic_load_n(&rmx_key_semi, __ATOMIC_SEQ_CST);
    unsigned int n = (unsigned int)(semi < 0 ? -semi : semi), at = 0;
    if (n > 12u) n = 12u;
    if (semi) text[at++] = semi < 0 ? '-' : '+';
    if (n >= 10u) { text[at++] = '1'; n -= 10u; }
    text[at++] = (char)('0' + n);
    text[at] = 0;
    return text;
}

/* The tempo as a word: "128" (whole) or "128.0" (to a tenth). Render thread only; `text` holds 8 characters. */
static const char *rmx_bpm_word(char *text, unsigned int bpm100, int tenths)
{
    unsigned int v = (bpm100 + (tenths ? 5u : 50u)) / (tenths ? 10u : 100u), whole = tenths ? v / 10u : v, at = 0;
    if (whole > 999u) whole = 999u;
    if (whole >= 100u) text[at++] = (char)('0' + whole / 100u);
    if (whole >= 10u) text[at++] = (char)('0' + whole / 10u % 10u);
    text[at++] = (char)('0' + whole % 10u);
    if (tenths) { text[at++] = '.'; text[at++] = (char)('0' + v % 10u); }
    text[at] = 0;
    return text;
}

/* Joined cells: one line round them all and between them, orange under the lit one. */
static void rmx_segment(const struct rx3_pad_brush *b, int x1, int x2, int lit, const char *word)
{
    rmx_button(b, x1, RMX_TOP, x2, RMX_BOTTOM, lit, word);
}

static void rmx_paint_bpm(const struct rx3_pad_brush *b, int x1, int x2, int second)
{
    char text[8];
    rmx_face(b, x1, RMX_TOP, x2, RMX_BOTTOM, 0);
    if (second) b->text(x1, x2, (RMX_TOP + RMX_BOTTOM) / 2, "< RMX", 0u);
    else {
        if (!rmx_tempo_hidden()) b->text(x1, x2, RMX_TOP + 20, rmx_bpm_word(text, rmx_shown_bpm100(), 0), 0u);
        b->text(x1, x2, RMX_BOTTOM - 18, "BPM >", 0u);
    }
}

/* The second page (see rmx_page2_touch). */
static void rmx_paint_page2(unsigned int widget, int x1, int x2, const struct rx3_pad_brush *b)
{
    unsigned int manual = __atomic_load_n(&rmx_manual_bpm100, __ATOMIC_SEQ_CST);
    char text[8];
    switch (widget) {
    case RMX_W_KEY: {
        int mid = (x1 + x2) / 2;
        rmx_segment(b, x1, mid, !manual, "AUTO");
        rmx_segment(b, mid, x2, manual != 0u, "TAP");
        break;
    }
    case RMX_W_SOUNDS:
        rmx_button(b, x1, RMX_TOP, x2, RMX_BOTTOM, __atomic_load_n(&rmx_quant, __ATOMIC_SEQ_CST) != RMXY_Q_OFF, "QUANTIZE");
        break;
    case RMX_W_BPM: rmx_paint_bpm(b, x1, x2, 1); break;
    case RMX_W_XPAD: {
        int a = x1;
        for (unsigned int k = 0; k < RMX_SEL_CELLS; k++) {
            int e = x1 + (int)rmx_sel_end[k] - 1;
            if (e > x2) e = x2;
            if (k == RMX_SEL_TEMPO && rmx_tempo_hidden()) rmx_face(b, a, RMX_TOP, e, RMX_BOTTOM, 0);
            else rmx_segment(b, a, e, 0, k == RMX_SEL_TEMPO ? rmx_bpm_word(text, rmx_shown_bpm100(), 1) : rmx_sel_name[k]);
            a = e;
        }
        break;
    }
    default: break;
    }
}

static void rmx_paint(unsigned int widget, int x1, int x2, const struct rx3_pad_brush *b)
{
    if (__atomic_load_n(&rmx_page, __ATOMIC_SEQ_CST)) { rmx_paint_page2(widget, x1, x2, b); return; }
    unsigned int lit = __atomic_load_n(&rmx_pub_lit, __ATOMIC_SEQ_CST);
    switch (widget) {
    case RMX_W_KEY: rmx_paint_key(b, x1, x2); break;
    case RMX_W_TOG:
        rmx_button(b, x1, RMX_TOP, x2, RMX_UPPER_END, (lit >> RMXS_OVERDUB) & 1u, "OVERDUB");
        rmx_button(b, x1, RMX_LOWER_START, x2, RMX_BOTTOM, (lit >> RMXS_HOLD) & 1u, "HOLD");
        break;
    case RMX_W_SOUNDS: {
        unsigned int layers = __atomic_load_n(&rmx_pub_layers, __ATOMIC_SEQ_CST);
        unsigned int muted = __atomic_load_n(&rmx_muted, __ATOMIC_SEQ_CST);
        unsigned int selected = __atomic_load_n(&rmx_selected, __ATOMIC_SEQ_CST);
        int half = (x2 - x1 - 4) / 2;
        for (unsigned int k = 0; k < RMXY_SOUNDS; k++) {
            int a = k & 1u ? x2 - half : x1, y = k < 2u ? RMX_TOP : RMX_LOWER_START;
            int on = ((lit >> k) & 1u) || k == selected;
            rmx_button(b, a, y, a + half, y + 30, on, rmx_sound_name[k]);
            /* a bar under a sound that is recorded in the loop, faded while muted */
            if (((layers | muted) >> k) & 1u)
                b->box(a + 6, y + 26, a + half - 6, y + 28, (muted >> k) & 1u ? 0x57280bu : on ? RMX_WHITE : RMX_ORANGE);
        }
        break;
    }
    case RMX_W_BPM: rmx_paint_bpm(b, x1, x2, 0); break;
    case RMX_W_XPAD: {
        static const char *const name[RMXS_ZONES] = {"1/8", "1/4", "1/2", "1/1", "2/1"};
        unsigned int chip = ((lit >> RMXS_ROLL) & 1u)
                                ? rmx_chip_of_length(__atomic_load_n(&rmx_pub_length, __ATOMIC_SEQ_CST)) : 0xffu;
        int width = x2 - x1 + 1;
        for (unsigned int k = 0; k < RMXS_ZONES; k++) {
            int a = x1 + width * (int)k / (int)RMXS_ZONES, e = x1 + width * (int)(k + 1u) / (int)RMXS_ZONES;
            rmx_segment(b, a, e > x2 ? x2 : e, chip == RMXS_ZONES - 1u - k, name[k]);
        }
        break;
    }
    default: break;
    }
}


static const struct rx3_pad_row rmx_row = {
    .count = RMX_W_COUNT, .cells = rmx_cells, .slider_set = rmx_slider_set, .vertical = rmx_vertical,
    .needs_refresh = rmx_panel_needs_refresh, .activate = rmx_panel_activate, .paint = rmx_paint
};

#define RMX_BLOCK 1024u
static float rmx_scratch[RMX_BLOCK * 2u];

/* 2^x without libm: a polynomial for the fraction, the whole part by repeated multiplication. */
static double rmx_exp2(double x)
{
    int whole = (int)(x >= 0.0 ? x + 0.5 : x - 0.5);
    double f = x - (double)whole;
    double p = 1.0 + f * (0.6931471805599453 + f * (0.2402265069591007 + f * (0.0555041086648216 +
               f * (0.0096181291076285 + f * (0.0013333558146428 + f * (0.0001540353039338 +
               f * 0.0000152527338040))))));
    double scale = 1.0;
    if (whole >= 0) for (int i = 0; i < whole; i++) scale *= 2.0;
    else for (int i = 0; i > whole; i--) scale *= 0.5;
    return p * scale;
}

/* The KEY pitch as a playback ratio, glided block by block so a change never clicks. Audio thread only. */
static double rmx_key_now = 1.0;
static float rmx_key_next(int semitones)
{
    double target = rmx_exp2((double)semitones * (1.0 / 12.0));
    rmx_key_now += (target - rmx_key_now) * 0.35;
    if (rmx_key_now > target * 0.998 && rmx_key_now < target * 1.002) rmx_key_now = target;
    return (float)rmx_key_now;
}

/* Cost of the master callback. Written only by the audio thread, and only for blocks with work (armed, the window
   open, a loop or a roll); idle blocks read no clock. The report reads these, never the audio thread. */
static volatile unsigned long rmx_us_last, rmx_us_max, rmx_us_budget, rmx_us_over, rmx_us_blocks;

/* Audio thread: one measured block. No I/O. */
static void rmx_cpu_measure(uint64_t entered_us, unsigned int frames)
{
    unsigned long spent = (unsigned long)(RMX_CLOCK_US() - entered_us);
    unsigned long budget = (unsigned long)frames * 1000000u / RMX_RATE;
    rmx_us_last = spent;
    rmx_us_budget = budget;
    if (spent > rmx_us_max) rmx_us_max = spent;
    if (spent > budget) rmx_us_over++;
    rmx_us_blocks++;
}

/* Audio thread: the beat grid of the music now, one beat in frames (0 = none), and its tempo x 100. With the "rmx" engine the
   grid has the deck's exact tempo as soon as three attacks gave its phase; with the other engine it needs the lock. */
static unsigned int rmx_grid_now(unsigned int *bpm100)
{
    *bpm100 = 0u;
    if (!rmx_set.tempo_auto) return 0u;
    unsigned int beat = rmx_tempo_state.pub_period_frames;
    if (beat < 4096u) return 0u;
    if (rmx_set.tempo_rmx) { *bpm100 = rmx_tempo_state.pub_grid_bpm100; return *bpm100 ? beat : 0u; }
    if (!rmx_tempo_state.pub_locked) return 0u;
    unsigned int source = RMXT_NONE, v = rmxt_pick(&rmx_tempo_state, rmx_tempo_state.hint_bpm100, &source);
    if (source == RMXT_DECK && !rmxt_agrees(rmxt_fold(rmx_tempo_state.pub_bpm100), v)) return 0u;   /* its beats are of another tempo */
    *bpm100 = v;
    return beat;
}

/* Audio thread: the RMX into the master bus. */
static unsigned int rmx_hint_last, rmx_hint_age = 0xffffffffu;   /* audio thread: the MASTER deck's tempo and frames since it moved */
static void rmx_master(struct rx3_stereo *output, unsigned int frames)
{
    unsigned int armed = __atomic_load_n(&rmx_armed, __ATOMIC_SEQ_CST);
    int busy = armed || __atomic_load_n(&rmx_panel_shown, __ATOMIC_SEQ_CST) || rmx_y.bar || rmx_y.roll_on;
    uint64_t entered_us = busy ? RMX_CLOCK_US() : 0;
    if (rmx_set.tempo_auto) {   /* before the roll: it hears the music, not the loop */
        if (rmx_set.tempo_rmx) {
            rmxn_force(&rmx_onset_state, __atomic_load_n(&rmx_manual_bpm100, __ATOMIC_SEQ_CST));
            rmxn_assist(&rmx_onset_state, rmx_tempo_state.hint_bpm100);
            rmxn_process(&rmx_onset_state, &rmx_tempo_state, (const float *)output, frames);
        }
        else rmxt_process(&rmx_tempo_state, (const float *)output, frames);
    }
    /* The beat grid of the music (rmx_grid_now): one beat in frames and its exact tempo. */
    unsigned int grid_bpm100 = 0u, grid_beat = rmx_grid_now(&grid_bpm100);
    /* HOLD does not freeze the tempo: a roll that is going follows the grid's tempo, block after block, so another song under
       a held roll puts the strikes on its beat (the interval was taken once, at the touch). The octave of the touch is kept. */
    unsigned int manual_bpm100 = __atomic_load_n(&rmx_manual_bpm100, __ATOMIC_SEQ_CST);
    rmx_y.quant = __atomic_load_n(&rmx_quant, __ATOMIC_SEQ_CST);
    /* The tempo AUTO gives now, without the grid too (the MASTER deck's number, else the tempo heard): for the switch back
       from a tempo by hand. Published values only. */
    unsigned int auto_bpm100 = grid_beat ? grid_bpm100 :
        rmx_tempo_state.hint_bpm100 >= 4000u ? rmxt_fold(rmx_tempo_state.hint_bpm100) :
        rmx_tempo_state.pub_bpm100 >= 4000u ? rmxt_fold(rmx_tempo_state.pub_bpm100) : 0u;
    if ((grid_beat || manual_bpm100 || (manual_bpm100 != rmx_last_manual && auto_bpm100)) && rmx_y.roll_on) {
        unsigned int length = __atomic_load_n(&rmx_pub_length, __ATOMIC_SEQ_CST);
        if (length < RMXR_LENGTHS) {
            /* A tempo chosen by hand is taken as it is (its octave too: /2 and x2 are heard at once), grid or no grid. */
            unsigned int f = rmxr_loop_frames(manual_bpm100 ? manual_bpm100 : auto_bpm100, rmxr_sixteenths[length], RMX_RATE);
            /* The octave of the touch is kept, except right after the tempo by hand changed (to a number, or back to AUTO):
               then the roll takes the new tempo exactly, so /2 then AUTO gives the full tempo back at once. */
            int exact = manual_bpm100 != rmx_last_manual;
            while (!manual_bpm100 && !exact && f >= 128u && f / 3u * 2u > rmx_y.roll_interval) f >>= 1;
            while (!manual_bpm100 && !exact && f && f < 0x1000000u && f * 3u / 2u < rmx_y.roll_interval) f <<= 1;
            if (exact && f) { (void)rmxy_roll_retime(&rmx_y, f); rmx_last_manual = manual_bpm100; }
            unsigned int d = f > rmx_y.roll_interval ? f - rmx_y.roll_interval : rmx_y.roll_interval - f;
            if (f && d * 500u >= rmx_y.roll_interval) (void)rmxy_roll_retime(&rmx_y, f);   /* a change under 0.2 % is not worth a jump */
        }
    }
    /* For the roll's strikes: where the last beat was when this block began (pub_since is the position at its end). */
    rmx_y.grid_unit = grid_beat;
    if (grid_beat) {
        unsigned int back = frames % grid_beat, end = rmx_tempo_state.pub_since % grid_beat;
        rmx_y.grid_rem = end >= back ? end - back : end + grid_beat - back;
    }
    rmx_y.level_target = (float)__atomic_load_n(&rmx_sound_level_milli, __ATOMIC_SEQ_CST) * 0.001f;
    /* The four sounds, the roll and the layers run while the RMX is armed, its window is open, or a loop or a roll
       exists (a loop never stops because a switch moved). They are made in a scratch block at the KEY pitch, added to
       the music, then the limiter. */
    if (busy) {
        rmx_y.rate = 1.0f;
        unsigned int muted = __atomic_load_n(&rmx_muted, __ATOMIC_SEQ_CST), bar = __atomic_load_n(&rmx_bar_frames, __ATOMIC_SEQ_CST);
        unsigned int stale = 0u;
        /* A loop is on and the tracker has locked on the audio of the master: the bar follows it, so another song
           (or a tempo reading that settled after the first hits) stretches the loop onto the new beat grid. */
        if (!rmx_y.roll_on && manual_bpm100 != rmx_last_manual && (manual_bpm100 || grid_beat)) rmx_last_manual = manual_bpm100;
        if (manual_bpm100 && rmx_y.bar) {
            unsigned int f = rmxr_loop_frames(manual_bpm100, 64u, RMX_RATE);
            if (f) bar = f;
        } else if (grid_beat && rmx_y.bar) {
            bar = grid_beat * 4u;                             /* OVERDUB: the loop is one bar of the music's own beat grid */
            /* The MASTER deck's tempo moved (pitch, another song) and the grid has not caught up yet: the loop takes the new tempo
               at once, like the original hardware, and runs free until the grid has it too (then it lands on the nearest beat again). */
            unsigned int deck = rmx_tempo_state.hint_bpm100 >= 4000u ? rmxt_fold(rmx_tempo_state.hint_bpm100) : 0u;
            unsigned int gfold = grid_bpm100 >= 4000u ? rmxt_fold(grid_bpm100) : 0u;
            /* Only right after the deck's tempo moved (3 s): a deck number that never matches the grid exactly must not keep the
               loop off the music's grid (it would never be quantized again). */
            unsigned int hd = deck > rmx_hint_last ? deck - rmx_hint_last : rmx_hint_last - deck;
            if (hd * 1000u > rmx_hint_last) { rmx_hint_last = deck; rmx_hint_age = 0u; }
            else if (rmx_hint_age < 3u * RMX_RATE) rmx_hint_age += frames;
            if (deck && gfold && rmx_hint_age < 3u * RMX_RATE) {
                unsigned int d = deck > gfold ? deck - gfold : gfold - deck;
                if (d * 200u > gfold) {
                    unsigned int f = rmxr_loop_frames(deck, 64u, RMX_RATE);
                    if (f) { bar = f; stale = 1u; rmx_stale_blocks++; }
                }
            }
        } else if (rmx_set.tempo_auto && rmx_y.bar) {
            unsigned int source = RMXT_NONE;
            unsigned int bpm100 = rmxt_pick(&rmx_tempo_state, rmx_tempo_state.hint_bpm100, &source);
            if (source == RMXT_AUTO) { unsigned int f = rmxr_loop_frames(bpm100, 64u, RMX_RATE); if (f) bar = f; }
        }
        rmx_y.grid_stale = stale;
        float *io = (float *)output;
        unsigned int done = 0;
        while (done < frames) {
            unsigned int n = frames - done > RMX_BLOCK ? RMX_BLOCK : frames - done;
            for (unsigned int i = 0; i < n * 2u; i++) rmx_scratch[i] = 0.0f;
            rmx_y.pitch = rmx_key_next(__atomic_load_n(&rmx_key_semi, __ATOMIC_SEQ_CST));
            rmxy_process(&rmx_y, rmx_sounds, muted, bar, rmx_scratch, n);
            for (unsigned int i = 0; i < n * 2u; i++) io[done * 2u + i] += rmx_scratch[i];
            done += n;
        }
        __atomic_store_n(&rmx_pub_layers, rmxy_layers(&rmx_y), __ATOMIC_SEQ_CST);
        rmxr_limit(io, frames);                            /* nothing leaves the soft limiter */
    }
    if (busy) rmx_cpu_measure(entered_us, frames);
}

/* ---- the RMX under the master BEAT FX ------------------------------------------------------------------------------
 * The core's master stage (before the talkover attenuator) comes after the master BEAT FX, so what is added there is never
 * in the effect. MasterOutChannel::update (0x59490) first hands the channels' sum to
 * BpmWaveDataProvider::copyDataForBpmWaveDetect (0x859d8, called at 0x5951c), then, with BFX CH = MASTER, runs the effect
 * on that same buffer. So the RMX is added right after that copy (the player's BPM detection still hears the music
 * alone), only when called from MasterOutChannel::update: with the effect on MASTER the RMX goes through it, reverb tail
 * and all. The master stage then does nothing in that cycle. RX3_RMX_MASTER_FX=0 keeps the RMX after the effect. */
#define RMX_BPMCOPY ((unsigned long)0x000859d8u)
#define RMX_BPMCOPY_RET ((unsigned long)0x00059520u)
static const uint8_t rmx_bpmcopy_guard[8] = {0x00, 0xc0, 0xa0, 0xe1, 0x08, 0x00, 0x90, 0xe5};
static struct rx3_hook rmx_bpmcopy_hook;
typedef unsigned long (*rmx_bpmcopy_fn)(void *, const struct rx3_stereo *, int, unsigned long);
static rmx_bpmcopy_fn rmx_bpmcopy_original;
static volatile unsigned int rmx_prefx_ran;      /* the RMX was mixed before the effect in this audio cycle */

static unsigned long rmx_bpmcopy_hooked(void *self, const struct rx3_stereo *mix, int frames, unsigned long extra)
{
    unsigned long result = rmx_bpmcopy_original(self, mix, frames, extra);
    if ((unsigned long)__builtin_return_address(0) == RMX_BPMCOPY_RET && mix && frames > 0) {
        rmx_master((struct rx3_stereo *)mix, (unsigned int)frames);
        __atomic_store_n(&rmx_prefx_ran, 1u, __ATOMIC_SEQ_CST);
        rmx_prefx_blocks++;
    }
    return result;
}

/* The master stage: only when the RMX was not already mixed under the effect in this cycle. */
static void rmx_master_after(struct rx3_stereo *output, unsigned int frames)
{
    if (__atomic_exchange_n(&rmx_prefx_ran, 0u, __ATOMIC_SEQ_CST)) return;
    rmx_master(output, frames);
}

/* ---- the sounds: kick.wav snare.wav clap.wav hat.wav (16-bit stereo 44.1 kHz) in RX3_RMX_SOUNDS, else /root/pdj/rmx.
   A missing file is a silent sound. Read once at start-up, before any pad or touch can reach the audio. */
static const char *const rmx_sound_file[RMXY_SOUNDS] = {"kick.wav", "snare.wav", "clap.wav", "hat.wav"};
#define RMX_SOUND_MAX_BYTES (8u * 44100u * 4u + 4096u)

static int rmx_load_one(unsigned int i, const char *path)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    off_t length = lseek(fd, 0, SEEK_END);
    if (length < 44 || (unsigned long)length > RMX_SOUND_MAX_BYTES) { close(fd); return 0; }
    void *wave = mmap(0, (size_t)length, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (wave == MAP_FAILED) return 0;
    unsigned int bytes;
    const uint8_t *audio = rmxy_wave_data((const uint8_t *)wave, (unsigned long)length, &bytes);
    void *block = audio ? mmap(0, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) : MAP_FAILED;
    if (block != MAP_FAILED) memcpy(block, audio, bytes);
    munmap(wave, (size_t)length);
    if (block == MAP_FAILED) return 0;
    rmx_sounds[i].length = bytes / 4u;
    __atomic_store_n(&rmx_sounds[i].frames, (const int16_t *)block, __ATOMIC_SEQ_CST);
    return 1;
}

static void rmx_load_sounds(void)
{
    const char *folder = getenv("RX3_RMX_SOUNDS");
    char name[256];
    unsigned int length = folder && folder[0] ? strlen(folder) : 0u, loaded = 0;
    if (!length || length + 16u > sizeof(name)) { folder = "/root/pdj/rmx"; length = strlen(folder); }
    memcpy(name, folder, length);
    if (name[length - 1u] != '/') name[length++] = '/';
    for (unsigned int i = 0; i < RMXY_SOUNDS; i++) {
        memcpy(name + length, rmx_sound_file[i], strlen(rmx_sound_file[i]) + 1u);
        if (rmx_load_one(i, name)) loaded |= 1u << i;
    }
    __atomic_store_n(&rmx_pub_sounds, loaded, __ATOMIC_SEQ_CST);
    rx3_log_number("sounds loaded (1 kick, 2 snare, 4 clap, 8 hat) = ", loaded);
}

static void rmx_reset_state(void)
{
    rmxs_reset(&rmx_s);
    rmx_s.length = (unsigned char)rmx_set.start_length;
    rmx_deck_page[0] = rmx_deck_page[1] = RMX_PAGE_UNKNOWN;
    rmx_touch_zone = 0xffu;
    __atomic_store_n(&rmx_selected, 1u, __ATOMIC_SEQ_CST);
    rmxy_reset(&rmx_y);
    rmx_y.level = rmx_y.level_target = 0.0f;       /* starts muted */
    __atomic_store_n(&rmx_quant, RMXY_Q_AUTO, __ATOMIC_SEQ_CST);
    __atomic_store_n(&rmx_bar_frames, 2u * RMX_RATE, __ATOMIC_SEQ_CST);
    rmx_apply();
}

/* Called by the core's constructor. The keys and the master bus are needed; the pads, their lights, the screen and
   the mix under the BEAT FX are extras whose refusal costs only that piece. */
int rmx_start(void)
{
    rmx_load_settings(&rmx_set);
    if (rmx_set.mode == RMX_MODE_OFF) { rx3_log_line("RX3_RMX_MODE=off: nothing changed"); return 0; }
    rmxt_reset(&rmx_tempo_state, RMX_RATE);
    rmxn_reset(&rmx_onset_state, RMX_RATE);
    rmx_reset_state();
    if (!memcmp((const void *)RMX_PLAY_BPM, rmx_play_bpm_guard, 8)) rmx_bpm = (rmx_bpm_fn)RMX_PLAY_BPM;
    if (!memcmp((const void *)RMX_MASTER_ON, rmx_master_on_guard, 8)) rmx_master_on = (rmx_master_on_fn)RMX_MASTER_ON;
    if (!rmx_bpm || !rmx_master_on) rx3_log_line("deck tempo unreadable: the tempo comes from the music alone");
    rmx_load_sounds();
    if (!rx3_input_keys(rmx_key) || !rx3_audio_master(rmx_master_after)) {
        rx3_log_line("firmware differs (keys or master bus): RMX off");
        rx3_input_stop();
        rx3_audio_stop();
        return 0;
    }
    const char *fx = getenv("RX3_RMX_MASTER_FX");
    if (!(fx && fx[0] == '0')) {
        rmx_bpmcopy_original = (rmx_bpmcopy_fn)rx3_hook_install(&rmx_bpmcopy_hook, RMX_BPMCOPY, rmx_bpmcopy_guard,
                                                                (void *)rmx_bpmcopy_hooked);
        rx3_log_line(rmx_bpmcopy_original ? "RMX mixed before the master BEAT FX" : "RMX mixed after the master BEAT FX");
    }
    if (rmx_set.pads != RMX_PADS_OFF) {
        if (!rx3_input_pads(rmx_pad)) rx3_log_line("pads unavailable: no RMX on the pads");
        else if (rmx_set.pad_lights && !rx3_input_lights(rmx_light)) rx3_log_line("pad lights unavailable");
    }
    if (rmx_set.panel) { rx3_screen_row(&rmx_row); rmx_panel_registered = 1u; }
    rx3_log_number("mode (1 AUX selector, 2 always) = ", rmx_set.mode);
    rx3_log_number("pads (0 off, 1 BEAT LOOP, 2 BEAT LOOP 2, 3 SLIP LOOP) = ", rmx_set.pads);
    return 1;
}

/* ---- the native ROLL on the BEAT FX screen ---------------------------------------------------------------------
 * While the player's own BEAT FX panel is up, a tap on its ROLL label opens the RMX window instead (the tap is taken, so
 * the native ROLL does not start). The label's place is learnt from the text the renderer draws ("ROLL", its box in
 * screen pixels); until it has been seen, after another text was drawn over it, or with the window already up, nothing
 * is taken. */
#define RMX_NATIVE_MARGIN 14

void rmx_text_observed(const struct rx3_text_observation *t)
{
    /* The screen draws texts all the time while a deck plays: every sixteenth one reads the decks' tempo (the player's own
       UI-side reader, a plain read) for the audio thread, so the grid has the tempo BEFORE the roll is touched and follows a
       change of song or of the pitch fader under a held roll. Only in Roll mode. */
    if (rmx_set.tempo_auto && __atomic_load_n(&rmx_armed, __ATOMIC_SEQ_CST) && (++rmx_text_count & 15u) == 0u)
        rmxt_hint(&rmx_tempo_state, rmx_deck_tempo());
    if (!t || !t->text) return;
    if (__atomic_load_n(&rmx_panel_shown, __ATOMIC_SEQ_CST)) { __atomic_store_n(&rmx_native_valid, 0u, __ATOMIC_SEQ_CST); return; }
    const uint16_t *c = t->text;
    if (t->length == 4u && (c[0] | 0x20u) == 'r' && (c[1] | 0x20u) == 'o' && (c[2] | 0x20u) == 'l' && (c[3] | 0x20u) == 'l') {
        if (t->box[2] <= t->box[0] || t->box[3] <= t->box[1] || t->box[2] > 1280u || t->box[3] > 800u) return;
        __atomic_store_n(&rmx_native_valid, 0u, __ATOMIC_SEQ_CST);
        for (unsigned int i = 0; i < 4u; i++) rmx_native_box[i] = t->box[i];
        __atomic_store_n(&rmx_native_valid, 1u, __ATOMIC_SEQ_CST);
        return;
    }
    if (__atomic_load_n(&rmx_native_valid, __ATOMIC_SEQ_CST)) {
        /* Another text over the label's centre: the label is gone. */
        unsigned int cx = ((unsigned int)rmx_native_box[0] + rmx_native_box[2]) / 2u, cy = ((unsigned int)rmx_native_box[1] + rmx_native_box[3]) / 2u;
        if (cx >= t->box[0] && cx <= t->box[2] && cy >= t->box[1] && cy <= t->box[3])
            __atomic_store_n(&rmx_native_valid, 0u, __ATOMIC_SEQ_CST);
    }
}

int rmx_native_touch(int x, int y)
{
    if (__atomic_load_n(&rmx_panel_shown, __ATOMIC_SEQ_CST) || !__atomic_load_n(&rmx_native_valid, __ATOMIC_SEQ_CST) ||
        !rmx_panel_registered)
        return 0;
    if (x < (int)rmx_native_box[0] - RMX_NATIVE_MARGIN || x > (int)rmx_native_box[2] + RMX_NATIVE_MARGIN ||
        y < (int)rmx_native_box[1] - RMX_NATIVE_MARGIN || y > (int)rmx_native_box[3] + RMX_NATIVE_MARGIN)
        return 0;
    rx3_log_line("native ROLL touched: RMX window opened");
    rx3_screen_open();
    return 1;
}

/* The core's watcher calls this every 5 s, never the audio thread. At most one set of five lines every
   5 s of clock, at most 60 sets, and none while the callback has measured nothing new. */
#define RMX_REPORT_PERIOD_US 5000000u
#define RMX_REPORT_MAX 60u
static unsigned int rmx_reports;
static unsigned long rmx_report_blocks;
static uint64_t rmx_report_us;

void rmx_report(void)
{
    rmx_diag();
    if (rmx_reports >= RMX_REPORT_MAX) return;
    unsigned long blocks = rmx_us_blocks;
    if (!blocks || blocks == rmx_report_blocks) return;
    uint64_t now = RMX_CLOCK_US();
    if (rmx_reports && now >= rmx_report_us && now - rmx_report_us < RMX_REPORT_PERIOD_US) return;
    rmx_report_us = now;
    rmx_report_blocks = blocks;
    rmx_reports++;
    rx3_log_number("cpu us last = ", rmx_us_last);
    rx3_log_number("cpu us max = ", rmx_us_max);
    rx3_log_number("cpu block us budget = ", rmx_us_budget);
    rx3_log_number("cpu over budget = ", rmx_us_over);
    rx3_log_number("cpu blocks = ", rmx_us_blocks);
}
