/**
 * EOS M 2.0.2: access to Canon's "Gmt" movie mode block.
 * Shared by the eosm3x3 (feature) and eosm_dbg (test tools) modules.
 *
 * EXPERIMENTAL. Every address here comes from static analysis of the
 * EOS M 2.0.2 ROM, confirmed by logs from one camera. Other models and
 * firmware versions will differ.
 *
 * Background:
 *  - The "Gmt" object keeps the movie mode block in slot 2:
 *        gmt+0xF8 Frame index, gmt+0xFC S (sensor drive mode), gmt+0x100 R (movie size),
 *        gmt+0x108 RecMovie.
 *    S = 0 is "1_3_INTERLACE" (3x3), S = 1 is "1_5_INTERLACE" (3x5).
 *  - gmtSetFramerateDown (FF183318) keeps two sets in RAM:
 *        normal: what the movie menu asks for
 *        down:   forced to 1/5 for 30/25/24p, used by Canon in standby
 *    gmtStartFramerateDown (FF17B810) copies the down set into slot 2,
 *    gmtStopFramerateDown (FF17AD60) the normal set. Both only copy three words.
 *  - GMTState input 9 ("ModeChange", FF17ADE4) pushes the slot block to the EVF.
 *  - Canon's path selector picks the recording path (Rec_HD) for S=0, R=0, RecMovie=1.
 *    That is the only path seen to complete frames with the 1/3 sensor readout;
 *    the standby path (RecStandby_x1) fails every frame with a sensor FIFO error.
 *    Frames reach the H.264 encoder only after a real record start has armed it.
 *  - Half-shutter AF (PROP_LV_TVAF_MODE = 0xE8) sets Frame = 0 (60 fps) and leaves S alone
 *    (gmtAfCrop_StartModeChange, FF179F00). There is no 1/3 sensor set for 60 fps, so with
 *    S = 0 Canon asserts at SDrvControl.c:117. Canon skips this switch while recording.
 *    eosm_gmt_af_hook adds 1/3 -> 1/5 to the switch at AF start and 1/5 -> 1/3 at AF stop.
 */

#ifndef _eosm_gmt_h_
#define _eosm_gmt_h_

#include <dryos.h>
#include <property.h>
#include <state-object.h>
#include <patch.h>

#define GMT_PTR_A           0x3E14C     /* Gmt object pointer */
#define GMT_PTR_B           0x406A8     /* second copy of the same pointer */

#define GMT_TASKCLASS       0x04        /* event target for TryPostEvent */
#define GMT_STATEOBJ_MAIN   0x10        /* "GMTState" */
#define GMT_STATEOBJ_2      0x14        /* second state object; 0 in standby (inferred) */
#define GMT_SLOT2_MOVIE     0xF4
#define GMT_SLOT2_FRAME     0xF8
#define GMT_SLOT2_S         0xFC
#define GMT_SLOT2_R         0x100
#define GMT_SLOT2_ZOOM      0x104
#define GMT_SLOT2_RECMOVIE  0x108
#define GMT_SLOT2_DZ        0x10C
#define GMT_ACTIVE_SLOT     0x184       /* 2 in movie mode */
#define GMT_READY_57C       0x57C       /* must be 0x11, else Canon defers the mode change */
#define GMT_DEFERRED_BITS   0xBE0
#define GMT_BUSY_BE4        0xBE4       /* signed; > 0 makes Canon defer the mode change */

#define GMT_AFCROP_FRAME    0xD20       /* Frame index saved during 60 fps AF, otherwise 9 */
#define GMT_AFCROP_NONE     9

/* PROP_LV_TVAF_MODE handler, in the Gmt task: R0 = state of GMT_STATEOBJ_2, R4 = Gmt.
 * R0 != 0 (recording) skips the AF mode change. */
#define AF_HOOK_ADDR        0xFF17DE58
#define AF_HOOK_ORIG        0xE3500000  /* CMP R0, #0 */
#define AF_HOOK_STACK_MODE  (0x94 / 4)  /* low byte: the property value */
#define AF_MODE_START       0xE8
#define AF_MODE_STOP        0xE9

#define FRD_NORMAL_S        0x40658
#define FRD_NORMAL_FRAME    0x40660
#define FRD_NORMAL_R        0x40668
#define FRD_DOWN_S          0x40654
#define FRD_DOWN_FRAME      0x4065C
#define FRD_DOWN_R          0x40664

#define GMT_INPUT_MODECHANGE    9
#define GMT_STATE_IDLE          6       /* state in which input 9 runs "ModeChange" */

/* from stubs.S (RAM 0x2232C) */
extern int TryPostEvent(int taskclass, int obj, int event, int arg1, int arg2);

/* returns the Gmt object address, or 0 if it does not look right */
static uint32_t eosm_gmt_get()
{
    uint32_t a = MEM(GMT_PTR_A);
    uint32_t b = MEM(GMT_PTR_B);

    /* both copies must agree and point into RAM */
    if (a == 0 || a != b || (a & 3) || a >= 0x10000000)
    {
        return 0;
    }
    return a;
}

static uint32_t eosm_gmt_stateobj_state(uint32_t g, uint32_t offset)
{
    struct state_object * so = (struct state_object *) MEM(g + offset);
    if (!so) return 0xFFFFFFFF;
    return so->current_state;
}

/* Would Canon's ModeChange handler run right away?
 * Returns 0 if yes, otherwise a short text naming the first condition that fails. */
static const char * eosm_gmt_busy_reason(uint32_t g)
{
    if (!lv)                                    return "not in LiveView";
    if (!is_movie_mode())                       return "not in movie mode";
    if (!NOT_RECORDING)                         return "recording in progress";
    if (lv_dispsize != 1)                       return "LiveView zoom is active";
    if (MEM(g + GMT_ACTIVE_SLOT) != 2)          return "Gmt active slot is not 2 (movie)";
    if (MEM(g + GMT_SLOT2_DZ) != 0)             return "digital zoom is active";
    if (eosm_gmt_stateobj_state(g, GMT_STATEOBJ_MAIN) != GMT_STATE_IDLE)
                                                return "GMTState is not idle (6)";
    if (eosm_gmt_stateobj_state(g, GMT_STATEOBJ_2) != 0)
                                                return "second state object is not 0 (not plain standby)";
    if (MEM(g + GMT_READY_57C) != 0x11)         return "Gmt+0x57C is not 0x11 (mode change would be deferred)";
    /* Canon defers only when this is > 0 (signed); it reads -1 when idle on a real camera */
    if ((int32_t) MEM(g + GMT_BUSY_BE4) > 0)    return "Gmt+0xBE4 is > 0 (mode change would be deferred)";
    if (MEM(g + GMT_DEFERRED_BITS) != 0)        return "Gmt has deferred events pending";
    /* AF owns the mode until it stops */
    if (MEM(g + GMT_AFCROP_FRAME) != GMT_AFCROP_NONE)
                                                return "autofocus is running";
    return 0;
}

static int af_left_1_3 = 0;          /* AF is using 1/5, go back to 1/3 when it stops */
static uint32_t af_saved_r = 0;
static uint32_t af_saved_rec_movie = 0;

/* Runs right before Canon changes Frame and posts one ModeChange, so our changes share it. */
static void eosm_gmt_af_hook(uint32_t * regs, uint32_t * stack, uint32_t pc)
{
    uint32_t g = regs[4];
    uint32_t mode = stack[AF_HOOK_STACK_MODE] & 0xFF;

    if (regs[0] != 0 || MEM(g + GMT_ACTIVE_SLOT) != 2) return;

    if (mode == AF_MODE_STOP && af_left_1_3)
    {
        af_left_1_3 = 0;

        /* if Canon already ended the AF mode by itself, it will not post a ModeChange now */
        if (MEM(g + GMT_AFCROP_FRAME) == GMT_AFCROP_NONE) return;

        MEM(g + GMT_SLOT2_S)        = 0;
        MEM(g + GMT_SLOT2_R)        = af_saved_r;
        MEM(g + GMT_SLOT2_RECMOVIE) = af_saved_rec_movie;
        return;
    }

    if (MEM(g + GMT_SLOT2_S) != 0) return;

    if (mode != AF_MODE_START || !NOT_RECORDING || MEM(FRD_DOWN_S) != 1)
    {
        /* keep 1/3 (raw recording must not change mode): same path as during H.264 */
        regs[0] = 1;
        return;
    }

    af_left_1_3 = 1;
    af_saved_r         = MEM(g + GMT_SLOT2_R);
    af_saved_rec_movie = MEM(g + GMT_SLOT2_RECMOVIE);
    MEM(g + GMT_SLOT2_S)        = 1;
    MEM(g + GMT_SLOT2_R)        = MEM(FRD_DOWN_R);
    MEM(g + GMT_SLOT2_RECMOVIE) = 0;
}

/* Must be installed before S becomes 0 in standby. It does nothing in Canon's own modes, so it
 * stays until restart. Returns 1 on success, also if the other eosm module installed it. */
static int eosm_gmt_install_af_hook()
{
    if (read_value((uint8_t *) AF_HOOK_ADDR, 1) != AF_HOOK_ORIG) return 1;
    return patch_hook_function(AF_HOOK_ADDR, AF_HOOK_ORIG, eosm_gmt_af_hook,
                               "eosm3x3: AF in 1/5, then back to 1/3") == E_PATCH_OK;
}

/* Copy one of Canon's two sets into the movie block, set RecMovie, and ask Gmt
 * for a mode change.
 *   use_normal: 1 = the movie menu's set (1/3 for 1080p 30/25/24), 0 = Canon's standby set (1/5)
 *   rec_movie:  1 = select the recording path (Rec_HD), 0 = standby path
 * Returns 1 if the mode change was posted. Otherwise returns 0 and, if `why` is
 * given, stores a short text with the reason. */
static int eosm_gmt_apply(int use_normal, int rec_movie, const char ** why)
{
    const char * dummy;
    if (!why) why = &dummy;
    *why = 0;

    uint32_t g = eosm_gmt_get();
    if (!g)
    {
        *why = "Gmt pointer check failed";
        return 0;
    }

    const char * busy = eosm_gmt_busy_reason(g);
    if (busy)
    {
        *why = busy;
        return 0;
    }

    uint32_t s     = MEM(use_normal ? FRD_NORMAL_S     : FRD_DOWN_S);
    uint32_t frame = MEM(use_normal ? FRD_NORMAL_FRAME : FRD_DOWN_FRAME);
    uint32_t r     = MEM(use_normal ? FRD_NORMAL_R     : FRD_DOWN_R);

    /* sanity: only values the firmware itself uses in these sets */
    if (s > 1 || frame > 6 || r > 2)
    {
        *why = "unexpected values in Canon's framerate set";
        return 0;
    }

    if (rec_movie && (s != 0 || r != 0))
    {
        /* with RecMovie=1, only S=0 R=0 selects Rec_HD; other values pick Rec_720p / Rec_Vga */
        *why = "Rec_HD needs a 1080p 30/25/24 movie setting";
        return 0;
    }

    if (MEM(g + GMT_SLOT2_S) == s && MEM(g + GMT_SLOT2_FRAME) == frame && MEM(g + GMT_SLOT2_R) == r
        && MEM(g + GMT_SLOT2_RECMOVIE) == (uint32_t) rec_movie)
    {
        *why = "movie block already holds these values";
        return 0;
    }

    if (s == 0 && !eosm_gmt_install_af_hook())
    {
        *why = "AF hook failed";
        return 0;
    }

    /* same three writes as gmtStop/StartFramerateDown, done atomically
     * so the Gmt task never sees a half-updated block */
    uint32_t old = cli();
    MEM(g + GMT_SLOT2_S)        = s;
    MEM(g + GMT_SLOT2_FRAME)    = frame;
    MEM(g + GMT_SLOT2_R)        = r;
    /* Canon's gmtRecPreStart sets the same RecMovie field at record start */
    MEM(g + GMT_SLOT2_RECMOVIE) = rec_movie;
    sei(old);

    /* let the Gmt task push the block to the EVF in its own context */
    if (TryPostEvent(MEM(g + GMT_TASKCLASS), g, GMT_INPUT_MODECHANGE, 0, 0) != 0)
    {
        *why = "TryPostEvent failed";
        return 0;
    }
    return 1;
}

#endif // _eosm_gmt_h_
