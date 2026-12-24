/**
 * EOS M 2.0.2: Canon's own 1/3 (3x3) sensor readout in movie standby.
 *
 * EXPERIMENTAL.
 *
 * In movie standby the EOS M firmware replaces the menu's 1/3 readout with 1/5
 * ("framerate down") and only restores 1/3 when H.264 recording starts. That is
 * why raw video on this camera normally sees a 727-line, vertically squeezed frame.
 *
 * With the setting ON, this module keeps the camera in the state Canon itself uses
 * while recording: the menu's framerate set plus the RecMovie flag, which selects
 * Canon's recording path (Rec_HD). The H.264 encoder is not started. Raw video then
 * gets the full 1736x1160 3x3 frame, with Canon's own LiveView preview and AF.
 *
 * Works for 1080p at 30, 25 or 24 fps. src/raw.c needs the matching change that
 * stops assuming 727 lines when the movie block says 1/3.
 *
 * Not handled: x5 zoom while ON; a real H.264 record start while ON is untested.
 *
 * See eosm_gmt.h for the background and the addresses used.
 */

#include <module.h>
#include <dryos.h>
#include <property.h>
#include <bmp.h>
#include <menu.h>
#include <config.h>
#include <shoot.h>

#include "eosm_gmt.h"

/* ---- keeper: holds the Rec_HD standby state while the setting is ON ----
 *
 * Canon re-applies its 1/5 standby set whenever the movie setting is (re)delivered and
 * after every H.264 recording, and it clears RecMovie at record stop. The keeper polls
 * from shoot_task and puts the wanted state back once Canon's state machine is idle.
 * It only acts while not recording, and only undoes a state it created itself. */

static CONFIG_INT("eosm3x3.enabled", native_3x3_enabled, 0);

static int keeper_we_forced = 0;    /* we put the camera into Rec_HD standby */
static int keeper_stable = 0;       /* consecutive polls asking for the same action */
static int keeper_last_action = 0;  /* 1 force, 2 restore */
static int keeper_last_ms = 0;
static int keeper_fails = 0;

static unsigned int eosm3x3_keeper_cbr(unsigned int unused)
{
    uint32_t g = eosm_gmt_get();
    if (!g) return 0;

    if (!lv || !is_movie_mode())
    {
        keeper_stable = 0;
        return 0;
    }

    /* never touch anything while H.264 or raw video is being recorded */
    if (!NOT_RECORDING)
    {
        keeper_stable = 0;
        return 0;
    }

    uint32_t ns = MEM(FRD_NORMAL_S), nf = MEM(FRD_NORMAL_FRAME), nr = MEM(FRD_NORMAL_R);
    uint32_t rec_movie = MEM(g + GMT_SLOT2_RECMOVIE);

    /* Rec_HD is only selected for 1080p at 30/25/24 fps */
    int want = native_3x3_enabled && lv_dispsize == 1 &&
               ns == 0 && nr == 0 && nf >= 2 && nf <= 4 &&
               MEM(g + GMT_SLOT2_DZ) == 0;

    int have = MEM(g + GMT_SLOT2_S) == ns && MEM(g + GMT_SLOT2_FRAME) == nf &&
               MEM(g + GMT_SLOT2_R) == nr && rec_movie == 1;

    int action = 0;
    if (want)
    {
        if (have)
        {
            keeper_we_forced = 1;
            keeper_fails = 0;
        }
        else
        {
            action = 1;
        }
    }
    else if (keeper_we_forced && rec_movie == 1 && lv_dispsize == 1)
    {
        /* setting turned off, or the menu no longer asks for 1080p 30/25/24 */
        action = 2;
    }
    else if (keeper_we_forced && rec_movie == 0 && !af_left_1_3)
    {
        /* Canon already left the state by itself (e.g. after a recording) */
        keeper_we_forced = 0;
    }

    if (!action)
    {
        keeper_stable = 0;
        return 0;
    }

    /* the same request must hold for a few polls, and not more often than once a second */
    if (action != keeper_last_action)
    {
        keeper_last_action = action;
        keeper_stable = 0;
    }
    keeper_stable++;
    if (keeper_stable < 4) return 0;
    if (get_ms_clock() - keeper_last_ms < 1000) return 0;

    const char * why = 0;
    int ok = eosm_gmt_apply(action == 1, action == 1, &why);

    /* Canon is busy; try again on a later poll. Other refusals count as failures below. */
    if (!ok && (action == 2 || eosm_gmt_busy_reason(g))) return 0;

    keeper_last_ms = get_ms_clock();
    keeper_stable = 0;

    if (action == 2)
    {
        keeper_we_forced = 0;
    }
    else if (++keeper_fails > 5)
    {
        /* we keep asking and the state never sticks: stop instead of looping forever */
        native_3x3_enabled = 0;
        keeper_fails = 0;
        NotifyBox(5000, "EOSM 3x3 standby: gave up, turned OFF\n%s", why ? why : "");
    }
    return 0;
}

static struct menu_entry eosm3x3_movie_menu[] =
{
    {
        .name   = "EOSM native 3x3 standby",
        .priv   = &native_3x3_enabled,
        .max    = 1,
        .help   = "EXPERIMENTAL: Canon's 1/3 readout + recording path in standby (1080p 24/25/30).",
        .help2  = "Full-height raw video with Canon preview and AF. Avoid x5 zoom while ON.",
    },
};

static unsigned int eosm3x3_init()
{
    if (!is_camera("EOSM", "2.0.2"))
    {
        printf("eosm3x3: EOS M 2.0.2 only, not loading.\n");
        return 1;
    }

    menu_add("Movie", eosm3x3_movie_menu, COUNT(eosm3x3_movie_menu));
    return 0;
}

static unsigned int eosm3x3_deinit()
{
    return 0;
}

MODULE_INFO_START()
    MODULE_INIT(eosm3x3_init)
    MODULE_DEINIT(eosm3x3_deinit)
MODULE_INFO_END()

MODULE_CBRS_START()
    MODULE_CBR(CBR_SHOOT_TASK, eosm3x3_keeper_cbr, 0)
MODULE_CBRS_END()

MODULE_CONFIGS_START()
    MODULE_CONFIG(native_3x3_enabled)
MODULE_CONFIGS_END()
