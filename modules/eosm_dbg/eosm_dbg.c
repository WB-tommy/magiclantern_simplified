/**
 * EOS M 2.0.2: test tools for Canon's sensor drive mode in movie standby.
 *
 * EXPERIMENTAL. Not needed for shooting; load only when investigating.
 * The feature itself (keeping the camera in 3x3 standby) is in the eosm3x3 module.
 *
 * Items under Debug -> EOSM 1/3 standby test:
 *  - Show state: Canon's movie block, framerate sets, path registers, display state
 *  - Force / Restore: switch between Canon's standby set and the menu's set by hand
 *  - Dump sensor registers
 *  - Canon log: capture Canon's own debug messages around an event
 *
 * Turn "EOSM native 3x3 standby" OFF in the Movie menu before using the Force and
 * Restore items, otherwise the eosm3x3 module will put its own state back.
 *
 * See ../eosm3x3/eosm_gmt.h for the background and the addresses used.
 */

#include <module.h>
#include <dryos.h>
#include <property.h>
#include <bmp.h>
#include <menu.h>
#include <console.h>
#include <config.h>
#include <shoot.h>
#include <state-object.h>

#include "../eosm3x3/eosm_gmt.h"

#define LOG_FILE "EOSM3X3.LOG"

/* EDMAC write channel Magic Lantern uses to capture LiveView raw (core, edmac-memcpy.c) */
extern uint32_t raw_write_chan;

static FILE * log_file = 0;

/* incremented once per LiveView frame (CBR_VSYNC) */
static volatile int vsync_count = 0;

static unsigned int eosm_dbg_vsync_cbr(unsigned int unused)
{
    vsync_count++;
    return 0;
}

#define LOG(fmt, ...) do { \
        printf(fmt, ## __VA_ARGS__); \
        if (log_file) my_fprintf(log_file, fmt, ## __VA_ARGS__); \
    } while (0)

static void log_open()
{
    char path[32];
    snprintf(path, sizeof(path), "%s%s", get_config_dir(), LOG_FILE);
    log_file = FIO_CreateFileOrAppend(path);
    console_show();

    /* camera clock, so log entries can be matched to MLV files by time */
    struct tm now;
    LoadCalendarFromRTC(&now);
    LOG("[%04d-%02d-%02d %02d:%02d:%02d]\n",
        now.tm_year + 1900, now.tm_mon + 1, now.tm_mday, now.tm_hour, now.tm_min, now.tm_sec);
}

static void log_time(const char * what)
{
    struct tm now;
    LoadCalendarFromRTC(&now);
    LOG("[%02d:%02d:%02d] %s\n", now.tm_hour, now.tm_min, now.tm_sec, what);
}

static void log_close()
{
    if (log_file)
    {
        FIO_CloseFile(log_file);
        log_file = 0;
    }
}

/* returns the Gmt object address, or 0 (and logs it) if it does not look right */
static uint32_t get_gmt()
{
    uint32_t g = eosm_gmt_get();
    if (!g)
    {
        LOG("Gmt pointer check failed: %x / %x\n", MEM(GMT_PTR_A), MEM(GMT_PTR_B));
    }
    return g;
}

#define stateobj_state eosm_gmt_stateobj_state

static void dump_state(const char * title)
{
    LOG("--- %s ---\n", title);

    uint32_t g = get_gmt();
    if (!g) return;

    LOG("lv=%d movie=%d rec=%d zoom=%d\n",
        lv, is_movie_mode(), !NOT_RECORDING, lv_dispsize);
    LOG("Gmt=%x slot=%d GMTState=%d state2=%d\n",
        g, MEM(g + GMT_ACTIVE_SLOT),
        stateobj_state(g, GMT_STATEOBJ_MAIN), stateobj_state(g, GMT_STATEOBJ_2));
    LOG("slot2: S=%d Frame=%d R=%d movie=%d zoom=%x RecMovie=%d DZ=%d\n",
        MEM(g + GMT_SLOT2_S), MEM(g + GMT_SLOT2_FRAME), MEM(g + GMT_SLOT2_R),
        MEM(g + GMT_SLOT2_MOVIE), MEM(g + GMT_SLOT2_ZOOM),
        MEM(g + GMT_SLOT2_RECMOVIE), MEM(g + GMT_SLOT2_DZ));
    LOG("normal: S=%d Frame=%d R=%d\n",
        MEM(FRD_NORMAL_S), MEM(FRD_NORMAL_FRAME), MEM(FRD_NORMAL_R));
    LOG("down:   S=%d Frame=%d R=%d\n",
        MEM(FRD_DOWN_S), MEM(FRD_DOWN_FRAME), MEM(FRD_DOWN_R));
    LOG("57C=%x deferred=%x BE4=%x\n",
        MEM(g + GMT_READY_57C), MEM(g + GMT_DEFERRED_BITS), MEM(g + GMT_BUSY_BE4));
    LOG("raw_write_chan=%x hdmi(gmt+194)=%x\n", raw_write_chan, MEM(g + 0x194));
    LOG("C0F06800=%x C0F06804=%x timerA=%x timerB=%x\n",
        shamem_read(0xC0F06800), shamem_read(0xC0F06804),
        shamem_read(0xC0F06008), shamem_read(0xC0F06014));

    /* registers that differ between Canon's path modules:
     * C0F11B9C / C0F1A00C: 047F06BF = 1728x1152 (RecStandby_x1, Rec_HD), 02B106BF = 1728x690 (60fps paths)
     * C0F11BCC: 5/9 packed in RecStandby_x1, 64/69 in the 60fps paths */
    LOG("path regs: 11B9C=%x 1A00C=%x 11BDC=%x 11B8C=%x 11BCC=%x 11A9C=%x\n",
        shamem_read(0xC0F11B9C), shamem_read(0xC0F1A00C), shamem_read(0xC0F11BDC),
        shamem_read(0xC0F11B8C), shamem_read(0xC0F11BCC), shamem_read(0xC0F11A9C));

    /* Canon's LiveView graphic controller (decides whether each frame reaches the LCD):
     * +0x10 display enabled, +0x14 set at mode change / cleared by each display attempt,
     * +0x18 set by ModeChange / cleared at "ModeChange Complete",
     * +0x30 mute count, +0x34 mute state, +0x44 last displayed vram address */
    uint32_t ctrl = MEM(0x40C88);
    if (ctrl && !(ctrl & 3) && ctrl < 0x10000000 && ctrl == MEM(g + 0x74))
    {
        uint32_t vram_a = MEM(ctrl + 0x44);
        msleep(200);
        uint32_t vram_b = MEM(ctrl + 0x44);
        msleep(200);
        uint32_t vram_c = MEM(ctrl + 0x44);
        LOG("grpctr=%x en=%x f14=%x f18=%x mutecnt=%x mute=%x\n",
            ctrl, MEM(ctrl + 0x10), MEM(ctrl + 0x14), MEM(ctrl + 0x18),
            MEM(ctrl + 0x30), MEM(ctrl + 0x34));
        LOG("disp vram: %x %x %x\n", vram_a, vram_b, vram_c);
    }
    else
    {
        LOG("graphic controller pointer check failed: %x / %x\n", ctrl, MEM(g + 0x74));
    }
    LOG("gmt: 194=%x BEC=%x BF0=%x 580=%x\n",
        MEM(g + 0x194), MEM(g + 0xBEC), MEM(g + 0xBF0), MEM(g + 0x580));

    /* is LiveView still producing frames? */
    struct state_object * evf = *(struct state_object **) 0x404E4;
    int v0 = vsync_count;
    msleep(1000);
    int v1 = vsync_count;
    LOG("EVF state=%d, LiveView frames in 1s: %d\n", evf ? (int) evf->current_state : -1, v1 - v0);
}

/* copy one of Canon's two sets into the movie block and ask Gmt for a mode change (logged) */
static int apply_set(int use_normal, int rec_movie)
{
    const char * why = 0;
    int ok = eosm_gmt_apply(use_normal, rec_movie, &why);
    uint32_t g = eosm_gmt_get();

    if (ok && g)
    {
        LOG("Posted ModeChange (S=%d Frame=%d R=%d RecMovie=%d), ret=0\n",
            MEM(g + GMT_SLOT2_S), MEM(g + GMT_SLOT2_FRAME), MEM(g + GMT_SLOT2_R), MEM(g + GMT_SLOT2_RECMOVIE));
    }
    else
    {
        LOG("Refused: %s\n", why ? why : "unknown");
    }
    return ok;
}

/* ---- Canon's own debug log, using Canon's own storage and dump ----
 *
 * Canon keeps recent DebugMsg lines in an internal ring buffer (3120 entries per
 * partition) and "dumpf" writes it to the card. On the EOS M, Magic Lantern itself
 * replaces the first instruction of DryosDebugMsg with a branch to its own stub
 * (CONFIG_LVAPP_HACK_DEBUGMSG in gui-common.c, for the bottom bar hack), so nothing
 * is stored after ML starts. That is also why hooking that address froze the camera.
 *
 * For the duration of a capture we put Canon's original first instruction back,
 * lower the store level of the LiveView classes, then restore ML's branch and dump.
 * The store levels stay lowered until the camera is restarted. */

extern void dm_set_store_level(uint32_t class, uint32_t level);

#define DEBUGMSG_ORIG_INSTR 0xE92D000F      /* STMFD SP!, {R0-R3}; first word of DryosDebugMsg in the 2.0.2 ROM */

static int dm_all_classes = 0;      /* menu toggle */
static uint32_t dm_ml_branch = 0;   /* ML's branch instruction, saved while Canon's code is restored */

static void dm_enable_classes()
{
    if (dm_all_classes)
    {
        dm_set_store_level(255, 0);     /* everything... */
        dm_set_store_level(21, 3);      /* ...but keep engio at Canon's default */
    }
    else
    {
        /* 0x98 LV, 0x9A LVGMT, 0x9B LVEPP (deliver), 0xA9 LVEVF, 0xAB LVCOM (graphic controller), 0xAD LVPTH */
        dm_set_store_level(0x98, 0);
        dm_set_store_level(0x9A, 0);
        dm_set_store_level(0x9B, 0);
        dm_set_store_level(0xA9, 0);
        dm_set_store_level(0xAB, 0);
        dm_set_store_level(0xAD, 0);
    }
}

/* returns 1 if Canon's DebugMsg is storing again */
static int dm_canon_on()
{
    volatile uint32_t * p = (volatile uint32_t *) &DryosDebugMsg;
    uint32_t cur = *p;

    if (cur == DEBUGMSG_ORIG_INSTR)
    {
        /* ML's hack is not installed in this build; nothing to undo */
        dm_ml_branch = 0;
        return 1;
    }
    if ((cur >> 24) != 0xEA)
    {
        LOG("Canon log: unexpected instruction %x at DryosDebugMsg, not touching it\n", cur);
        return 0;
    }

    uint32_t old = cli();
    dm_ml_branch = cur;
    *p = DEBUGMSG_ORIG_INSTR;
    sync_caches();
    sei(old);
    return 1;
}

/* put ML's branch back */
static void dm_canon_off()
{
    if (!dm_ml_branch) return;
    volatile uint32_t * p = (volatile uint32_t *) &DryosDebugMsg;
    uint32_t old = cli();
    *p = dm_ml_branch;
    sync_caches();
    sei(old);
    dm_ml_branch = 0;
}

/* Save Canon's whole log object (ring buffers included) as a binary file, without
 * relying on dumpf. Call only after dm_canon_off(), so nothing is being stored.
 * Layout from the ROM: dm = MEM(0x3EB5C), log object pointer at dm+0x10,
 * size 0x80000, signature 'KUWA', two rings of 3120 entries x 0x54 bytes. */
static void dm_save_raw(const char * title)
{
    uint32_t dm = MEM(0x3EB5C);
    if (!dm || (dm & 3) || dm >= 0x10000000)
    {
        LOG("Canon log: manager pointer looks wrong (%x), raw save skipped\n", dm);
        return;
    }
    uint32_t obj = MEM(dm + 0x10);
    if (!obj || (obj & 3) || obj >= 0x10000000)
    {
        LOG("Canon log: log object pointer looks wrong (%x), raw save skipped\n", obj);
        return;
    }

    /* first unused EOSM3Dnn.BIN */
    char path[40];
    for (int i = 0; i < 100; i++)
    {
        snprintf(path, sizeof(path), "%sEOSM3D%02d.BIN", get_config_dir(), i);
        if (!is_file(path)) break;
    }

    FILE * f = FIO_CreateFile(path);
    if (!f)
    {
        LOG("Canon log: could not create %s\n", path);
        return;
    }
    int written = FIO_WriteFile(f, (void *) obj, 0x80000);
    FIO_CloseFile(f);
    LOG("Canon log: raw buffer %x (sig %x) -> %s, %d bytes [%s]\n", obj, MEM(obj), path, written, title);
}

static void canon_log_current_task()
{
    log_open();
    if (dm_canon_on())
    {
        dm_enable_classes();
        DryosDebugMsg(0, 30, "===== eosm3x3: current state, start =====");
        msleep(500);
        DryosDebugMsg(0, 30, "===== eosm3x3: current state, end =====");
        dm_canon_off();
        dm_save_raw("current state");
        call("dumpf");
        msleep(1500);
        LOG("Canon log dumped (current state, %s classes)\n", dm_all_classes ? "all" : "LiveView");
    }
    dump_state("state (after Canon log)");
    log_close();
}

/* Canon's ring keeps only about the last 0.6 s of LiveView messages at full detail,
 * so the capture is stopped a selectable time after the event of interest. */
static int dm_stop_after = 1;   /* menu: index into dm_stop_after_ms */
static const int dm_stop_after_ms[] = { 300, 600, 1200, 1800, 2400 };

static void canon_log_force_task()
{
    int ms = dm_stop_after_ms[dm_stop_after];
    log_open();
    dump_state("before: force 1/3 with Canon log");
    if (dm_canon_on())
    {
        dm_enable_classes();
        DryosDebugMsg(0, 30, "===== eosm3x3: posting ModeChange now =====");
        apply_set(1, 0);
        msleep(ms);
        DryosDebugMsg(0, 30, "===== eosm3x3: end =====");
        dm_canon_off();
        dm_save_raw("force 1/3");
        call("dumpf");
        msleep(1500);
        LOG("Canon log dumped (force 1/3, stopped after %d ms, %s classes)\n", ms, dm_all_classes ? "all" : "LiveView");
    }
    dump_state("after: force 1/3 with Canon log");
    log_close();
}

/* reference: what Canon itself does when H.264 recording starts from stock standby */
static void canon_log_rec_start_task()
{
    int ms = dm_stop_after_ms[dm_stop_after];
    log_open();

    uint32_t g = get_gmt();
    if (!g || !lv || !is_movie_mode() || !NOT_RECORDING || lv_dispsize != 1)
    {
        LOG("Refused: needs movie mode LiveView at x1, not recording\n");
        log_close();
        return;
    }

    dump_state("before: Canon REC start with Canon log");
    if (dm_canon_on())
    {
        dm_enable_classes();
        DryosDebugMsg(0, 30, "===== eosm3x3: movie_start now =====");
        movie_start();
        msleep(ms);
        DryosDebugMsg(0, 30, "===== eosm3x3: end =====");
        dm_canon_off();     /* nothing more is stored from here, so the buffer keeps this window */
        LOG("Canon log window closed %d ms after movie_start\n", ms);
    }
    msleep(1500);
    dump_state("while recording H.264");
    movie_end();
    msleep(3000);

    /* write the files only after recording has stopped; dumping during recording produced no file */
    dm_save_raw("Canon REC start");
    call("dumpf");
    msleep(1500);
    LOG("Canon log dumped (REC start, stopped after %d ms, %s classes)\n", ms, dm_all_classes ? "all" : "LiveView");
    dump_state("after: recording stopped");
    log_close();
}

/* ---- dump the sensor timing / HEAD timer registers (shadow copies), for offline comparison ----
 * Run in three states: stock standby, forced 1/3, and while Canon records H.264 (true 1/3). */

#define REG_LOG_FILE "EOSM3REG.LOG"

static void reg_dump_task()
{
    log_open();

    uint32_t g = get_gmt();
    char path[32];
    snprintf(path, sizeof(path), "%s%s", get_config_dir(), REG_LOG_FILE);
    FILE * f = FIO_CreateFileOrAppend(path);
    if (f && g)
    {
        my_fprintf(f, "\n##### S=%d Frame=%d R=%d RecMovie=%d rec=%d zoom=%d #####\n",
            MEM(g + GMT_SLOT2_S), MEM(g + GMT_SLOT2_FRAME), MEM(g + GMT_SLOT2_R),
            MEM(g + GMT_SLOT2_RECMOVIE), !NOT_RECORDING, lv_dispsize);

        int n = 0;
        for (uint32_t reg = 0xC0F06000; reg < 0xC0F08000; reg += 4)
        {
            uint32_t val = shamem_read(reg);
            if (val)
            {
                my_fprintf(f, "%08x %08x\n", reg, val);
                n++;
            }
        }
        LOG("Register dump: %d non-zero registers written to %s\n", n, REG_LOG_FILE);
    }
    if (f) FIO_CloseFile(f);

    dump_state("state (register dump)");
    log_close();
}

/* Canon's recording path (Rec_HD) in standby: the only path seen to complete frames with the 1/3 sensor */
static void force_rec_hd_task()
{
    log_open();
    dump_state("before: force Rec_HD path");
    apply_set(1, 1);
    msleep(2000);
    dump_state("after: force Rec_HD path");
    msleep(3000);
    dump_state("5 s later: force Rec_HD path");
    log_close();
}

static void canon_log_force_rec_hd_task()
{
    int ms = dm_stop_after_ms[dm_stop_after];
    log_open();
    dump_state("before: force Rec_HD path with Canon log");
    if (dm_canon_on())
    {
        dm_enable_classes();
        DryosDebugMsg(0, 30, "===== eosm3x3: posting ModeChange (Rec_HD) now =====");
        apply_set(1, 1);
        msleep(ms);
        DryosDebugMsg(0, 30, "===== eosm3x3: end =====");
        dm_canon_off();
        dm_save_raw("force Rec_HD");
        call("dumpf");
        msleep(1500);
        LOG("Canon log dumped (force Rec_HD, stopped after %d ms, %s classes)\n", ms, dm_all_classes ? "all" : "LiveView");
    }
    dump_state("after: force Rec_HD path with Canon log");
    log_close();
}

/* ---- long capture of Canon errors only, e.g. across a whole raw recording ----
 * Stores only messages of level 5 and above (Canon's "ERROR" lines), so the ring
 * lasts for a long time. Start it, record, stop recording, then stop and save. */
static int dm_long_active = 0;

static void canon_log_long_start_task()
{
    log_open();
    if (dm_long_active)
    {
        LOG("Canon error log is already running\n");
    }
    else if (dm_canon_on())
    {
        dm_set_store_level(255, 5);
        DryosDebugMsg(0, 30, "===== eosm3x3: error log start =====");
        dm_long_active = 1;
        log_time("Canon error log ON");
        NotifyBox(2000, "Canon error log: ON");
        LOG("Canon error log started (raw_write_chan=%x). Record now, then run 'stop and save'.\n", raw_write_chan);
    }
    log_close();
}

static void canon_log_long_stop_task()
{
    log_open();
    if (!dm_long_active)
    {
        LOG("Canon error log is not running\n");
    }
    else
    {
        DryosDebugMsg(0, 30, "===== eosm3x3: error log end =====");
        dm_canon_off();
        dm_long_active = 0;
        log_time("Canon error log OFF");
        NotifyBox(2000, "Canon error log: OFF, saving");
        dm_set_store_level(255, 3);     /* Canon's boot default */
        dm_save_raw("error log");
        call("dumpf");
        msleep(1500);
        LOG("Canon error log saved\n");
    }
    dump_state("state (after error log)");
    log_close();
}

static void show_state_task()
{
    log_open();
    dump_state("state");
    log_close();
}

static void force_1_3_task()
{
    log_open();
    dump_state("before: force 1/3");
    apply_set(1, 0);
    msleep(2000);
    dump_state("after: force 1/3");
    msleep(3000);
    dump_state("5 s later: force 1/3");
    log_close();
}

static void restore_1_5_task()
{
    log_open();
    dump_state("before: restore 1/5");
    apply_set(0, 0);
    msleep(2000);
    dump_state("after: restore 1/5");
    log_close();
}

static struct menu_entry eosm_dbg_menu[] =
{
    {
        .name   = "EOSM 1/3 standby test",
        .select = menu_open_submenu,
        .help   = "EXPERIMENTAL: Canon's own 3x3 readout in movie standby (EOS M 2.0.2).",
        .children = (struct menu_entry[]) {
            {
                .name   = "Show state",
                .select = run_in_separate_task,
                .priv   = show_state_task,
                .help   = "Print the Gmt movie block, both framerate sets and sensor registers.",
                .help2  = "Changes nothing. Output: console and EOSM3X3.LOG.",
            },
            {
                .name   = "Force 1/3, standby path (freezes LCD)",
                .select = run_in_separate_task,
                .priv   = force_1_3_task,
                .help   = "Copy the menu's normal set into the movie block and post ModeChange.",
                .help2  = "Movie mode, x1, not recording. Undone by a movie setting change.",
            },
            {
                .name   = "Force Rec_HD path (3x3)",
                .select = run_in_separate_task,
                .priv   = force_rec_hd_task,
                .help   = "1/3 readout with Canon's recording path, without starting the encoder.",
                .help2  = "Run 'Restore 1/5' before recording H.264 or changing the movie setting.",
            },
            {
                .name   = "Restore 1/5 (3x5) standby",
                .select = run_in_separate_task,
                .priv   = restore_1_5_task,
                .help   = "Copy Canon's standby (framerate down) set back and post ModeChange.",
            },
            {
                .name   = "Dump sensor registers",
                .select = run_in_separate_task,
                .priv   = reg_dump_task,
                .help   = "Write sensor timing registers (C0F06000-C0F07FFF) to EOSM3REG.LOG.",
                .help2  = "Run in stock standby, in forced 1/3, and while recording H.264.",
            },
            {
                .name   = "Canon errors: start logging",
                .select = run_in_separate_task,
                .priv   = canon_log_long_start_task,
                .help   = "Let Canon store its ERROR messages from now on. Then record a raw clip.",
                .help2  = "Use after a fresh camera start. Stop with the next item.",
            },
            {
                .name   = "Canon errors: stop and save",
                .select = run_in_separate_task,
                .priv   = canon_log_long_stop_task,
                .help   = "Stop the error log and save it (EOSM3Dnn.BIN and Canon's log file).",
            },
            {
                .name   = "Canon log: current state",
                .select = run_in_separate_task,
                .priv   = canon_log_current_task,
                .help   = "Let Canon store 0.5 s of its debug messages, then dump them (dumpf).",
                .help2  = "Run once in stock standby and once while 1/3 is forced.",
            },
            {
                .name   = "Canon log: during Force 1/3",
                .select = run_in_separate_task,
                .priv   = canon_log_force_task,
                .help   = "Dump Canon's debug messages from across the switch to 1/3.",
            },
            {
                .name   = "Canon log: during Force Rec_HD",
                .select = run_in_separate_task,
                .priv   = canon_log_force_rec_hd_task,
                .help   = "Dump Canon's debug messages from across the switch to the Rec_HD path.",
            },
            {
                .name   = "Canon log: Canon REC start",
                .select = run_in_separate_task,
                .priv   = canon_log_rec_start_task,
                .help   = "Start H.264 recording, dump Canon's messages from the start, stop recording.",
                .help2  = "Reference for what Canon does when it switches to 1/3 itself.",
            },
            {
                .name   = "Canon log: stop after",
                .priv   = &dm_stop_after,
                .max    = 4,
                .choices = CHOICES("0.3 s", "0.6 s", "1.2 s", "1.8 s", "2.4 s"),
                .help   = "The dump holds about the last 0.6 s before this point.",
            },
            {
                .name   = "Canon log: all classes",
                .priv   = &dm_all_classes,
                .max    = 1,
                .help   = "OFF: only the LiveView message groups. ON: everything.",
            },
            MENU_EOL,
        },
    },
};

static unsigned int eosm_dbg_init()
{
    if (!is_camera("EOSM", "2.0.2"))
    {
        printf("eosm_dbg: EOS M 2.0.2 only, not loading.\n");
        return 1;
    }

    menu_add("Debug", eosm_dbg_menu, COUNT(eosm_dbg_menu));
    return 0;
}

static unsigned int eosm_dbg_deinit()
{
    return 0;
}

MODULE_INFO_START()
    MODULE_INIT(eosm_dbg_init)
    MODULE_DEINIT(eosm_dbg_deinit)
MODULE_INFO_END()

MODULE_CBRS_START()
    MODULE_CBR(CBR_VSYNC, eosm_dbg_vsync_cbr, 0)
MODULE_CBRS_END()

