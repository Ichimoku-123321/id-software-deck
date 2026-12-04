/*
 * floor6_business.c — Этаж 6 [6.1–6.4]: ЕДИНЫЙ 2D-ПЛАТФОРМЕР (BROFORCE / HOLLOW KNIGHT / MARIO)!
 *   - Zone 1 [6.1] (x:    0..1950): White Void + Fourier Wave + 12 physical rolling Carmack discs ([E] carry)
 *   - Zone 2 [6.2] (x: 1950..3350): Downhill slide -> Tombstone "R.I.P. INDIE id" + $105M rain + CPI Inflation (ON, [I])
 *   - Zone 3 [6.3] (x: 3350..4620): [E] Pack carried discs with arc animation into "id BOX" -> [E] Kick into TRUE ABYSS!
 *                                   (Box despawns after 2s offscreen, restored by [Z] Rewind!) -> Cash Avalanche -> Black Void -> 3D $8.1B Case!
 *   - Zone 4 [6.4] (x: 4620..∞)   : Hollow Knight / Mario platformer across Microsoft Acquisition Towers!
 *                                   Stomp Floor-2 DOOM Shotgun Demons patrolling tower roofs (restored by [Z] Rewind)!
 *   - TIME POWERS: [Z] 15s Ring-Buffer Rewind, [T] Time Freeze, [C] Zero-lag Blend Filters!
 */

#include "id_common.h"

#define F6_DISC_CNT    12
#define F6_BILL_CNT   140
#define F6_SCARF_CNT   10
#define F6_DEMON_CNT    7
#define F6_REWIND_CAP 900 /* 15 seconds at 60 FPS */

/* 7 Microsoft Acquisition Towers in Zone 4 (matching JS F6_MSFT_DEALS!) */
static const float g_tower_x[F6_DEMON_CNT] = { 4850.0f, 5145.0f, 5440.0f, 5735.0f, 6030.0f, 6325.0f, 6620.0f };
static const float g_tower_w[F6_DEMON_CNT] = {   72.0f,  140.0f,  140.0f,  140.0f,  140.0f,  140.0f,  160.0f };
static const float g_tower_h[F6_DEMON_CNT] = {   48.0f,  110.0f,  175.0f,  180.0f,  245.0f,  290.0f,  375.0f };

typedef struct {
    float px, py, vx, vy, cam_x;
    float dark_bg, av_cov, case_open, tomb_y, tomb_vy, tomb_landed;
    float box_x, box_y, box_vx, box_vy, box_rot, box_off_t, box_lid;
    int   box_state, box_gone, discs_in_box, held_discs;
    float av_timer;
    float disc_x[F6_DISC_CNT], disc_y[F6_DISC_CNT], disc_vx[F6_DISC_CNT], disc_vy[F6_DISC_CNT], disc_rot[F6_DISC_CNT];
    uint8_t disc_state[F6_DISC_CNT]; /* 0=free, 1=held_by_hero, 2=flying_into_box, 3=packed_in_box */
    float   disc_arc_t[F6_DISC_CNT];
    float   dem_x[F6_DEMON_CNT], dem_dir[F6_DEMON_CNT];
    uint8_t dem_alive[F6_DEMON_CNT];
    int     dem_stomped;
} F6Snapshot;

typedef struct {
    int   slide;
    int   inflation_on;
    int   log_scale;
    int   time_frozen;
    int   rewinding;
    int   filter_mode;
    float freeze_wave;
    float time;
    float dark_bg, av_cov, av_timer, case_open;
    float tomb_y, tomb_vy, tomb_landed, shake;

    /* Hero */
    float px, py, vx, vy, cam_x;
    int   on_ground, jumps_left, facing;

    /* 10-node Verlet crimson scarf */
    float sx[F6_SCARF_CNT], sy[F6_SCARF_CNT];

    /* 12 physical rolling discs */
    float   disc_x[F6_DISC_CNT], disc_y[F6_DISC_CNT], disc_vx[F6_DISC_CNT], disc_vy[F6_DISC_CNT], disc_rot[F6_DISC_CNT];
    float   disc_arc_t[F6_DISC_CNT], disc_sx[F6_DISC_CNT], disc_sy[F6_DISC_CNT];
    uint8_t disc_state[F6_DISC_CNT]; /* 0=free, 1=held_by_hero, 2=flying_into_box, 3=packed */

    /* id Software crate -> packed with discs -> kicked into TRUE ABYSS -> despawns after 2s offscreen! */
    float box_x, box_y, box_vx, box_vy, box_rot, box_off_t, box_lid;
    int   box_state; /* 0=waiting_at_edge, 1=kicked_to_abyss, 2=avalanche, 3=msft_case_open */
    int   box_gone;
    int   discs_in_box, held_discs;

    /* 7 DOOM Shotgun Demons patrolling MSFT Acquisition Tower roofs! */
    float   dem_x[F6_DEMON_CNT], dem_y[F6_DEMON_CNT], dem_dir[F6_DEMON_CNT];
    uint8_t dem_alive[F6_DEMON_CNT];
    int     dem_stomped;

    /* Dollar bills rain */
    float bx[F6_BILL_CNT], by[F6_BILL_CNT], bvx[F6_BILL_CNT], bvy[F6_BILL_CNT], brot[F6_BILL_CNT];

    /* 15-second Ring Buffer for Time Rewind */
    F6Snapshot ring[F6_REWIND_CAP];
    int        ring_head, ring_count;
} Floor6State;

static Floor6State g_f6;

static float g_f6_state[32]             __attribute__((aligned(16)));
static float g_f6_discs[F6_DISC_CNT*5]  __attribute__((aligned(16))); /* x, y, rot, state, vx */
static float g_f6_scarf[F6_SCARF_CNT*2] __attribute__((aligned(16)));
static float g_f6_bills[F6_BILL_CNT*3]  __attribute__((aligned(16)));
static float g_f6_demons[F6_DEMON_CNT*4]__attribute__((aligned(16))); /* x, y, dir, alive */

static uint32_t g_f6_rng = 0x1D50F7u;
static inline float f6_rand01(void) {
    g_f6_rng ^= g_f6_rng << 13; g_f6_rng ^= g_f6_rng >> 17; g_f6_rng ^= g_f6_rng << 5;
    return (float)(g_f6_rng & 0xFFFFu) / 65535.0f;
}

static inline float smooth01(float x) {
    if (x <= 0.0f) return 0.0f;
    if (x >= 1.0f) return 1.0f;
    return x * x * (3.0f - 2.0f * x);
}

/* Returns 1 if x is over the TRUE BOTTOMLESS ABYSS (x in [3740..3980])! */
static inline int f6_is_abyss(float x) {
    return (x > 3740.0f && x < 3980.0f);
}

static float f6_ground_y(float x) {
    if (f6_is_abyss(x)) return -900.0f; /* TRUE BOTTOMLESS ABYSS — NO FLOOR! */
    float t = g_f6.time;
    float z1 = 185.0f + 26.0f * sinf(x * 0.0080f + t * 0.7f) + 11.0f * sinf(x * 0.0190f - t * 1.1f);
    if (x > 1650.0f && x < 2150.0f) {
        float u = smooth01((x - 1650.0f) / 450.0f);
        z1 = z1 * (1.0f - u) + 108.0f * u;
    }
    float u2 = fminf(fmaxf((x - 2300.0f) / 980.0f, 0.0f), 1.0f);
    float infl = g_f6.inflation_on ? 1.50f : 1.00f;
    float z2 = 108.0f + (u2 * u2 * 140.0f + u2 * 45.0f) * infl + 9.0f * sinf(x * 0.015f);
    float z3 = (x >= 4000.0f && x <= 4540.0f) ? 195.0f : (180.0f + 10.0f * sinf(x * 0.012f));
    float z4 = 120.0f + (g_f6.log_scale ? 14.0f * sinf(x * 0.006f) : 22.0f * sinf(x * 0.006f));

    float w12 = smooth01((x - 1950.0f) / 180.0f);
    float w23 = smooth01((x - 3320.0f) / 180.0f);
    float w34 = smooth01((x - 4560.0f) / 180.0f);
    float y12 = z1 * (1.0f - w12) + z2 * w12;
    float y23 = y12 * (1.0f - w23) + z3 * w23;
    return y23 * (1.0f - w34) + z4 * w34;
}

static void record_snapshot(void) {
    F6Snapshot *s = &g_f6.ring[g_f6.ring_head];
    s->px = g_f6.px; s->py = g_f6.py; s->vx = g_f6.vx; s->vy = g_f6.vy; s->cam_x = g_f6.cam_x;
    s->dark_bg = g_f6.dark_bg; s->av_cov = g_f6.av_cov; s->case_open = g_f6.case_open;
    s->tomb_y = g_f6.tomb_y; s->tomb_vy = g_f6.tomb_vy; s->tomb_landed = g_f6.tomb_landed;
    s->box_x = g_f6.box_x; s->box_y = g_f6.box_y; s->box_vx = g_f6.box_vx; s->box_vy = g_f6.box_vy;
    s->box_rot = g_f6.box_rot; s->box_off_t = g_f6.box_off_t; s->box_lid = g_f6.box_lid;
    s->box_state = g_f6.box_state; s->box_gone = g_f6.box_gone;
    s->discs_in_box = g_f6.discs_in_box; s->held_discs = g_f6.held_discs; s->av_timer = g_f6.av_timer;
    for (int i = 0; i < F6_DISC_CNT; ++i) {
        s->disc_x[i] = g_f6.disc_x[i]; s->disc_y[i] = g_f6.disc_y[i];
        s->disc_vx[i] = g_f6.disc_vx[i]; s->disc_vy[i] = g_f6.disc_vy[i];
        s->disc_rot[i] = g_f6.disc_rot[i]; s->disc_state[i] = g_f6.disc_state[i];
        s->disc_arc_t[i] = g_f6.disc_arc_t[i];
    }
    for (int i = 0; i < F6_DEMON_CNT; ++i) {
        s->dem_x[i] = g_f6.dem_x[i]; s->dem_dir[i] = g_f6.dem_dir[i]; s->dem_alive[i] = g_f6.dem_alive[i];
    }
    s->dem_stomped = g_f6.dem_stomped;
    g_f6.ring_head = (g_f6.ring_head + 1) % F6_REWIND_CAP;
    if (g_f6.ring_count < F6_REWIND_CAP) g_f6.ring_count++;
}

static void pop_snapshot(void) {
    if (g_f6.ring_count <= 1) return;
    g_f6.ring_head = (g_f6.ring_head - 1 + F6_REWIND_CAP) % F6_REWIND_CAP;
    g_f6.ring_count--;
    const F6Snapshot *s = &g_f6.ring[g_f6.ring_head];
    g_f6.px = s->px; g_f6.py = s->py; g_f6.vx = s->vx; g_f6.vy = s->vy; g_f6.cam_x = s->cam_x;
    g_f6.dark_bg = s->dark_bg; g_f6.av_cov = s->av_cov; g_f6.case_open = s->case_open;
    g_f6.tomb_y = s->tomb_y; g_f6.tomb_vy = s->tomb_vy; g_f6.tomb_landed = s->tomb_landed;
    g_f6.box_x = s->box_x; g_f6.box_y = s->box_y; g_f6.box_vx = s->box_vx; g_f6.box_vy = s->box_vy;
    g_f6.box_rot = s->box_rot; g_f6.box_off_t = s->box_off_t; g_f6.box_lid = s->box_lid;
    g_f6.box_state = s->box_state; g_f6.box_gone = s->box_gone;
    g_f6.discs_in_box = s->discs_in_box; g_f6.held_discs = s->held_discs; g_f6.av_timer = s->av_timer;
    for (int i = 0; i < F6_DISC_CNT; ++i) {
        g_f6.disc_x[i] = s->disc_x[i]; g_f6.disc_y[i] = s->disc_y[i];
        g_f6.disc_vx[i] = s->disc_vx[i]; g_f6.disc_vy[i] = s->disc_vy[i];
        g_f6.disc_rot[i] = s->disc_rot[i]; g_f6.disc_state[i] = s->disc_state[i];
        g_f6.disc_arc_t[i] = s->disc_arc_t[i];
    }
    for (int i = 0; i < F6_DEMON_CNT; ++i) {
        g_f6.dem_x[i] = s->dem_x[i]; g_f6.dem_dir[i] = s->dem_dir[i]; g_f6.dem_alive[i] = s->dem_alive[i];
    }
    g_f6.dem_stomped = s->dem_stomped;
}

static void reset_discs(void) {
    for (int i = 0; i < F6_DISC_CNT; ++i) {
        g_f6.disc_x[i] = 220.0f + (float)i * 115.0f;
        g_f6.disc_y[i] = 540.0f + (float)i * 42.0f;
        g_f6.disc_vx[i] = 0.0f; g_f6.disc_vy[i] = -60.0f;
        g_f6.disc_rot[i] = (f6_rand01() - 0.5f) * 1.5f;
        g_f6.disc_state[i] = 0u;
        g_f6.disc_arc_t[i] = 0.0f;
    }
    g_f6.held_discs = 0;
    g_f6.discs_in_box = 0;
}

static void reset_demons(void) {
    for (int i = 0; i < F6_DEMON_CNT; ++i) {
        g_f6.dem_x[i] = g_tower_x[i];
        g_f6.dem_y[i] = f6_ground_y(g_tower_x[i]) + g_tower_h[i];
        g_f6.dem_dir[i] = (i & 1) ? -1.0f : 1.0f;
        g_f6.dem_alive[i] = 1u;
    }
    g_f6.dem_stomped = 0;
}

static void reset_bills(void) {
    for (int i = 0; i < F6_BILL_CNT; ++i) {
        g_f6.bx[i] = 2000.0f + f6_rand01() * 2600.0f;
        g_f6.by[i] = 620.0f + f6_rand01() * 500.0f;
        g_f6.bvx[i] = (f6_rand01() - 0.5f) * 60.0f;
        g_f6.bvy[i] = -140.0f - f6_rand01() * 140.0f;
        g_f6.brot[i] = f6_rand01() * 6.283f;
    }
}

static void reset_scarf(void) {
    for (int i = 0; i < F6_SCARF_CNT; ++i) {
        g_f6.sx[i] = g_f6.px - (float)i * 6.0f;
        g_f6.sy[i] = g_f6.py + 22.0f;
    }
}

static void pack_f6_exports(void) {
    g_f6_state[0]  = (float)g_f6.slide;
    g_f6_state[1]  = g_f6.time;
    g_f6_state[2]  = (float)g_f6.box_state;
    g_f6_state[3]  = g_f6.dark_bg;
    g_f6_state[4]  = g_f6.av_cov;
    g_f6_state[5]  = g_f6.case_open;
    g_f6_state[6]  = g_f6.px;
    g_f6_state[7]  = g_f6.py;
    g_f6_state[8]  = g_f6.vx;
    g_f6_state[9]  = g_f6.vy;
    g_f6_state[10] = (float)g_f6.facing;
    g_f6_state[11] = (float)g_f6.held_discs;
    g_f6_state[12] = g_f6.cam_x;
    g_f6_state[13] = (float)g_f6.discs_in_box;
    g_f6_state[14] = g_f6.tomb_y;
    g_f6_state[15] = g_f6.tomb_landed;
    g_f6_state[16] = (float)g_f6.inflation_on;
    g_f6_state[17] = (float)g_f6.log_scale;
    g_f6_state[18] = g_f6.shake;
    g_f6_state[19] = (float)g_f6.dem_stomped;
    g_f6_state[20] = g_f6.box_x;
    g_f6_state[21] = g_f6.box_y;
    g_f6_state[22] = g_f6.box_rot;
    g_f6_state[23] = (float)g_f6.time_frozen;
    g_f6_state[24] = (float)g_f6.rewinding;
    g_f6_state[25] = (float)g_f6.filter_mode;
    g_f6_state[26] = g_f6.freeze_wave;
    g_f6_state[27] = (float)g_f6.ring_count / (float)F6_REWIND_CAP;
    g_f6_state[28] = g_f6.box_lid;
    g_f6_state[29] = (float)g_f6.box_gone;

    for (int i = 0; i < F6_DISC_CNT; ++i) {
        g_f6_discs[i*5+0] = g_f6.disc_x[i];
        g_f6_discs[i*5+1] = g_f6.disc_y[i];
        g_f6_discs[i*5+2] = g_f6.disc_rot[i];
        g_f6_discs[i*5+3] = (float)g_f6.disc_state[i];
        g_f6_discs[i*5+4] = g_f6.disc_vx[i];
    }
    for (int i = 0; i < F6_SCARF_CNT; ++i) {
        g_f6_scarf[i*2+0] = g_f6.sx[i];
        g_f6_scarf[i*2+1] = g_f6.sy[i];
    }
    for (int i = 0; i < F6_BILL_CNT; ++i) {
        g_f6_bills[i*3+0] = g_f6.bx[i];
        g_f6_bills[i*3+1] = g_f6.by[i];
        g_f6_bills[i*3+2] = g_f6.brot[i];
    }
    for (int i = 0; i < F6_DEMON_CNT; ++i) {
        g_f6_demons[i*4+0] = g_f6.dem_x[i];
        g_f6_demons[i*4+1] = g_f6.dem_y[i];
        g_f6_demons[i*4+2] = g_f6.dem_dir[i];
        g_f6_demons[i*4+3] = (float)g_f6.dem_alive[i];
    }
}

void floor6_init(void) {
    memset(&g_f6, 0, sizeof(g_f6));
    g_f6.inflation_on = 1;
    g_f6.facing = 1;
    g_f6.jumps_left = 2;
    g_f6.px = 95.0f; g_f6.py = 240.0f;
    g_f6.tomb_y = 760.0f;
    g_f6.box_x = 3620.0f; g_f6.box_y = 210.0f;
    reset_discs();
    reset_demons();
    reset_bills();
    reset_scarf();
    pack_f6_exports();
}

void floor6_set_slide(int slide) {
    if (slide < 0) slide = 0;
    if (slide > 3) slide = 3;
    g_f6.slide = slide;
    g_f6.time_frozen = 0; g_f6.rewinding = 0;
    if (slide == 0) {
        g_f6.px = 95.0f; g_f6.dark_bg = 0.0f; g_f6.av_cov = 0.0f;
        g_f6.box_state = 0; g_f6.box_gone = 0; g_f6.box_x = 3620.0f; g_f6.box_y = 210.0f; g_f6.case_open = 0.0f;
        reset_discs();
    } else if (slide == 1) {
        g_f6.px = 2120.0f; g_f6.dark_bg = 0.0f; g_f6.av_cov = 0.0f;
        g_f6.tomb_y = 720.0f; g_f6.tomb_vy = 0.0f; g_f6.tomb_landed = 0.0f;
    } else if (slide == 2) {
        g_f6.px = 3480.0f; g_f6.dark_bg = 0.0f; g_f6.av_cov = 0.0f;
        g_f6.box_state = 0; g_f6.box_gone = 0; g_f6.box_off_t = 0.0f; g_f6.box_lid = 0.0f;
        g_f6.box_x = 3620.0f; g_f6.box_y = 210.0f; g_f6.box_rot = 0.0f;
        g_f6.case_open = 0.0f; g_f6.av_timer = 0.0f;
    } else {
        g_f6.px = 4680.0f; g_f6.dark_bg = 1.0f; g_f6.av_cov = 0.0f;
        g_f6.box_state = 3; g_f6.case_open = 1.0f;
        reset_demons();
    }
    g_f6.py = f6_ground_y(g_f6.px) + 32.0f;
    g_f6.vx = 0.0f; g_f6.vy = 0.0f;
    g_f6.cam_x = fmaxf(0.0f, g_f6.px - 320.0f);
    reset_scarf();
    pack_f6_exports();
}

void floor6_toggle_inflation(void) { g_f6.inflation_on = !g_f6.inflation_on; pack_f6_exports(); }
void floor6_toggle_log(void)       { g_f6.log_scale    = !g_f6.log_scale;    pack_f6_exports(); }
void floor6_toggle_freeze(void)    { g_f6.time_frozen  = !g_f6.time_frozen; if (g_f6.time_frozen) g_f6.freeze_wave = 0.01f; pack_f6_exports(); }
void floor6_set_rewind(int on)     { g_f6.rewinding    = on; if (on) g_f6.time_frozen = 0; pack_f6_exports(); }
void floor6_cycle_filter(void)     { g_f6.filter_mode  = (g_f6.filter_mode + 1) % 4; pack_f6_exports(); }

/* [E]: Pick up disc -> OR visibly pack all carried discs into open id BOX -> OR kick id BOX into the True Abyss! */
void floor6_interact(void) {
    if (g_f6.box_state == 0 && !g_f6.box_gone && fabsf(g_f6.px - g_f6.box_x) < 185.0f) {
        if (g_f6.held_discs > 0) {
            /* Open lid & launch all carried discs in visible arcs from hero into the box! */
            g_f6.box_lid = 1.0f;
            int delay = 0;
            for (int i = 0; i < F6_DISC_CNT; ++i) {
                if (g_f6.disc_state[i] == 1u) {
                    g_f6.disc_state[i] = 2u; /* flying_into_box */
                    g_f6.disc_arc_t[i] = -0.10f * (float)delay;
                    g_f6.disc_sx[i] = g_f6.px;
                    g_f6.disc_sy[i] = g_f6.py + 24.0f;
                    delay++;
                }
            }
            g_f6.held_discs = 0;
            pack_f6_exports();
            return;
        }
        /* All packed (or empty) -> KICK id BOX into the bottomless abyss! */
        g_f6.box_state = 1;
        g_f6.box_lid = 0.0f;
        g_f6.box_vx = 350.0f;
        g_f6.box_vy = 290.0f;
        g_f6.shake = 0.45f;
        pack_f6_exports();
        return;
    }
    /* Otherwise pick up nearest free disc onto hero's back! */
    int best = -1; float best_d = 125.0f;
    for (int i = 0; i < F6_DISC_CNT; ++i) {
        if (g_f6.disc_state[i] != 0u) continue;
        float d = hypotf(g_f6.disc_x[i] - g_f6.px, g_f6.disc_y[i] - (g_f6.py + 18.0f));
        if (d < best_d) { best_d = d; best = i; }
    }
    if (best >= 0) {
        g_f6.disc_state[best] = 1u; /* carried by hero! */
        g_f6.held_discs++;
        pack_f6_exports();
    }
}

void floor6_jump(void) {
    if (g_f6.jumps_left > 0) {
        g_f6.vy = (g_f6.jumps_left == 2) ? 495.0f : 430.0f;
        g_f6.jumps_left--;
        g_f6.on_ground = 0;
    }
}

void floor6_step(float dt, uint32_t keys) {
    if (g_f6.freeze_wave > 0.0f) {
        g_f6.freeze_wave += dt * 2.2f;
        if (g_f6.freeze_wave > 1.2f) g_f6.freeze_wave = 0.0f;
    }

    /* === TIME REWIND ([Z] held — restores discs, box from abyss, demons & hero!) === */
    if (g_f6.rewinding) {
        pop_snapshot();
        pop_snapshot();
        g_f6.time = fmaxf(0.0f, g_f6.time - dt * 2.0f);
        g_f6.sx[0] = g_f6.px; g_f6.sy[0] = g_f6.py + 24.0f;
        for (int i = 1; i < F6_SCARF_CNT; ++i) {
            g_f6.sx[i] += (g_f6.sx[i-1] - g_f6.sx[i]) * 0.35f;
            g_f6.sy[i] += (g_f6.sy[i-1] - g_f6.sy[i]) * 0.35f;
        }
        pack_f6_exports();
        return;
    }

    if (g_f6.shake > 0.0f) g_f6.shake = fmaxf(0.0f, g_f6.shake - dt * 2.4f);
    float wdt = g_f6.time_frozen ? 0.0f : dt;
    g_f6.time += wdt;

    if      (g_f6.px < 1980.0f) g_f6.slide = 0;
    else if (g_f6.px < 3350.0f) g_f6.slide = 1;
    else if (g_f6.px < 4620.0f) g_f6.slide = 2;
    else                        g_f6.slide = 3;

    /* === 1. HERO HOLLOW-KNIGHT / MARIO PLATFORMER PHYSICS === */
    float target_vx = 0.0f;
    if (keys & KEY_A) { target_vx -= 330.0f; g_f6.facing = -1; }
    if (keys & KEY_D) { target_vx += 330.0f; g_f6.facing =  1; }
    g_f6.vx += (target_vx - g_f6.vx) * fminf(1.0f, dt * 15.0f);
    g_f6.vy -= 1220.0f * dt;

    float prev_y = g_f6.py;
    g_f6.px = fmaxf(30.0f, g_f6.px + g_f6.vx * dt);
    g_f6.py += g_f6.vy * dt;
    g_f6.on_ground = 0;

    /* Bump & ride the 12 physical rolling discs! */
    for (int i = 0; i < F6_DISC_CNT; ++i) {
        if (g_f6.disc_state[i] != 0u) continue;
        float dx = g_f6.px - g_f6.disc_x[i];
        float dy = (g_f6.py + 18.0f) - g_f6.disc_y[i];
        float d  = sqrtf(dx*dx + dy*dy);
        if (d < 44.0f) {
            if (!g_f6.time_frozen) {
                float kick = (g_f6.vx != 0.0f) ? (g_f6.vx * 1.15f) : ((dx < 0.0f ? 1.0f : -1.0f) * 210.0f);
                g_f6.disc_vx[i] = kick;
                g_f6.disc_vy[i] = fmaxf(g_f6.disc_vy[i], 145.0f);
            }
            if (g_f6.vy <= 0.0f && prev_y >= g_f6.disc_y[i] + 10.0f) {
                g_f6.py = g_f6.disc_y[i] + 30.0f;
                g_f6.vy = 0.0f; g_f6.on_ground = 1; g_f6.jumps_left = 2;
            }
        }
    }

    /* Land on Microsoft Acquisition Tower Roofs in Zone 4 (Hollow Knight / Mario Platforming!) */
    if (g_f6.px > 4650.0f && g_f6.vy <= 0.0f) {
        for (int i = 0; i < F6_DEMON_CNT; ++i) {
            float roof_y = f6_ground_y(g_tower_x[i]) + g_tower_h[i];
            if (fabsf(g_f6.px - g_tower_x[i]) < g_tower_w[i] * 0.54f && prev_y >= roof_y - 12.0f && g_f6.py <= roof_y) {
                g_f6.py = roof_y; g_f6.vy = 0.0f; g_f6.on_ground = 1; g_f6.jumps_left = 2;
                break;
            }
        }
    }

    /* Mario-Stomp the DOOM Shotgun Demons patrolling tower roofs! */
    for (int i = 0; i < F6_DEMON_CNT; ++i) {
        if (!g_f6.dem_alive[i]) continue;
        float dx = fabsf(g_f6.px - g_f6.dem_x[i]);
        float dy = g_f6.py - g_f6.dem_y[i];
        if (dx < 30.0f && dy > 10.0f && dy < 48.0f && g_f6.vy < 0.0f) {
            g_f6.dem_alive[i] = 0u;
            g_f6.dem_stomped++;
            g_f6.vy = 480.0f; /* Classic Mario bounce off demon's head! */
            g_f6.jumps_left = 2;
            g_f6.shake = 0.40f;
        }
    }

    /* Ground collision (TRUE ABYSS at x in [3740..3980] returns -900 -> you fall until you rewind [Z]!) */
    float gy = f6_ground_y(g_f6.px);
    if (!g_f6.on_ground && g_f6.py <= gy) {
        g_f6.py = gy; g_f6.vy = 0.0f; g_f6.on_ground = 1; g_f6.jumps_left = 2;
    }
    if (g_f6.py < -260.0f) { g_f6.py = -260.0f; g_f6.vy = 0.0f; }

    float desired_cam = fmaxf(0.0f, g_f6.px - 320.0f);
    g_f6.cam_x += (desired_cam - g_f6.cam_x) * fminf(1.0f, dt * 7.5f);

    /* === 2. WORLD PHYSICS (PAUSED WHEN TIME IS FROZEN!) === */
    if (wdt > 0.0f) {
        if (g_f6.box_lid > 0.0f) g_f6.box_lid = fmaxf(0.0f, g_f6.box_lid - wdt * 0.9f);

        /* 2A. 12 Physical Discs (free rolling, carried stack behind hero, or flying in arc into id BOX!) */
        int stack_idx = 0;
        for (int i = 0; i < F6_DISC_CNT; ++i) {
            if (g_f6.disc_state[i] == 3u) continue; /* Packed inside box */
            if (g_f6.disc_state[i] == 1u) {
                /* Carried discs float neatly stacked behind hero's back! */
                g_f6.disc_x[i] = g_f6.px - (float)g_f6.facing * (22.0f + (float)stack_idx * 4.0f);
                g_f6.disc_y[i] = g_f6.py + 22.0f + (float)stack_idx * 10.0f;
                g_f6.disc_rot[i] = 0.0f;
                stack_idx++;
                continue;
            }
            if (g_f6.disc_state[i] == 2u) {
                /* Smooth parabolic arc flying from hero INTO the open id BOX! */
                g_f6.disc_arc_t[i] += wdt * 2.4f;
                float u = fminf(fmaxf(g_f6.disc_arc_t[i], 0.0f), 1.0f);
                g_f6.disc_x[i] = g_f6.disc_sx[i] + (g_f6.box_x - g_f6.disc_sx[i]) * u;
                g_f6.disc_y[i] = g_f6.disc_sy[i] + (g_f6.box_y + 10.0f - g_f6.disc_sy[i]) * u + sinf(u * PI_F) * 110.0f;
                g_f6.disc_rot[i] += 10.0f * wdt;
                if (g_f6.disc_arc_t[i] >= 1.0f) {
                    g_f6.disc_state[i] = 3u;
                    g_f6.discs_in_box++;
                    g_f6.box_lid = 0.8f;
                }
                continue;
            }
            /* Free rolling disc */
            g_f6.disc_vy[i] -= 1150.0f * wdt;
            g_f6.disc_x[i]  += g_f6.disc_vx[i] * wdt;
            g_f6.disc_y[i]  += g_f6.disc_vy[i] * wdt;
            g_f6.disc_rot[i] += (g_f6.disc_vx[i] / 32.0f) * wdt;

            float dgy = f6_ground_y(g_f6.disc_x[i]) + 30.0f;
            if (g_f6.disc_y[i] <= dgy) {
                g_f6.disc_y[i] = dgy;
                if (fabsf(g_f6.disc_vy[i]) > 90.0f) g_f6.disc_vy[i] = -g_f6.disc_vy[i] * 0.35f;
                else g_f6.disc_vy[i] = 0.0f;
                float slp = (f6_ground_y(g_f6.disc_x[i] + 8.0f) - f6_ground_y(g_f6.disc_x[i] - 8.0f)) / 16.0f;
                g_f6.disc_vx[i] = (g_f6.disc_vx[i] - slp * 420.0f * wdt) * expf(-wdt * 1.15f);
            }
            if (g_f6.box_state == 0 && !g_f6.box_gone && fabsf(g_f6.disc_x[i] - g_f6.box_x) < 58.0f && fabsf(g_f6.disc_y[i] - g_f6.box_y) < 65.0f) {
                g_f6.disc_state[i] = 3u;
                g_f6.discs_in_box++;
                g_f6.box_lid = 1.0f;
            }
        }
        /* Disc-disc elastic collisions */
        for (int i = 0; i < F6_DISC_CNT; ++i) {
            if (g_f6.disc_state[i] != 0u) continue;
            for (int j = i + 1; j < F6_DISC_CNT; ++j) {
                if (g_f6.disc_state[j] != 0u) continue;
                float dx = g_f6.disc_x[j] - g_f6.disc_x[i], dy = g_f6.disc_y[j] - g_f6.disc_y[i];
                float d  = sqrtf(dx*dx + dy*dy);
                if (d < 62.0f && d > 0.1f) {
                    float nx = dx / d, ny = dy / d, pen = (62.0f - d) * 0.5f;
                    g_f6.disc_x[i] -= nx*pen; g_f6.disc_y[i] -= ny*pen;
                    g_f6.disc_x[j] += nx*pen; g_f6.disc_y[j] += ny*pen;
                    float rv = (g_f6.disc_vx[j] - g_f6.disc_vx[i]) * nx;
                    if (rv < 0.0f) { g_f6.disc_vx[i] += rv*0.7f*nx; g_f6.disc_vx[j] -= rv*0.7f*nx; }
                }
            }
        }

        /* 2B. Tombstone drops in Zone 2 */
        if (g_f6.px > 1850.0f && g_f6.tomb_landed < 0.5f) {
            g_f6.tomb_vy -= 1800.0f * wdt;
            g_f6.tomb_y  += g_f6.tomb_vy * wdt;
            float tgy = f6_ground_y(2240.0f);
            if (g_f6.tomb_y <= tgy) { g_f6.tomb_y = tgy; g_f6.tomb_vy = 0.0f; g_f6.tomb_landed = 1.0f; g_f6.shake = 0.75f; }
        }

        /* 2C. id BOX -> Kicked into TRUE ABYSS -> Despawns after 2s offscreen -> MSFT Avalanche & 3D Case! */
        if (g_f6.box_state == 0) {
            g_f6.box_y = f6_ground_y(g_f6.box_x) + 28.0f;
            if (g_f6.px > 3730.0f && g_f6.held_discs == 0) floor6_interact();
        } else if (g_f6.box_state == 1) {
            g_f6.box_vy -= 1150.0f * wdt;
            g_f6.box_x  += g_f6.box_vx * wdt;
            g_f6.box_y  += g_f6.box_vy * wdt;
            g_f6.box_rot += 5.5f * wdt;
            /* Check if box is outside visible screen -> despawn after 2.0s (restored on [Z] Rewind!) */
            if (g_f6.box_y < -40.0f || g_f6.box_x < g_f6.cam_x - 120.0f || g_f6.box_x > g_f6.cam_x + 1120.0f) {
                g_f6.box_off_t += wdt;
                if (g_f6.box_off_t > 2.0f) g_f6.box_gone = 1;
            }
            if (g_f6.box_y < -120.0f) {
                g_f6.box_state = 2; g_f6.av_timer = 0.0f; g_f6.shake = 0.95f;
            }
        } else if (g_f6.box_state == 2) {
            if (!g_f6.box_gone) {
                g_f6.box_off_t += wdt;
                if (g_f6.box_off_t > 2.0f) g_f6.box_gone = 1;
            }
            g_f6.av_timer += wdt;
            if (g_f6.av_timer < 0.95f) {
                g_f6.av_cov = fminf(1.0f, g_f6.av_timer / 0.75f); g_f6.shake = 0.85f;
            } else if (g_f6.av_timer < 1.95f) {
                g_f6.dark_bg = 1.0f;
                g_f6.av_cov = fmaxf(0.0f, 1.0f - (g_f6.av_timer - 0.95f) / 0.85f);
            } else {
                g_f6.dark_bg = 1.0f; g_f6.av_cov = 0.0f; g_f6.box_state = 3;
            }
        } else if (g_f6.box_state == 3) {
            g_f6.dark_bg = 1.0f;
            g_f6.case_open = fminf(1.0f, g_f6.case_open + wdt * 1.25f);
            if (!g_f6.box_gone) { g_f6.box_off_t += wdt; if (g_f6.box_off_t > 2.0f) g_f6.box_gone = 1; }
        }

        /* 2D. Patrol DOOM Shotgun Demons along the roofs of Microsoft Acquisition Towers! */
        for (int i = 0; i < F6_DEMON_CNT; ++i) {
            if (!g_f6.dem_alive[i]) continue;
            float half_w = g_tower_w[i] * 0.42f;
            g_f6.dem_x[i] += g_f6.dem_dir[i] * (55.0f + (float)(i % 3) * 18.0f) * wdt;
            if (g_f6.dem_x[i] < g_tower_x[i] - half_w) { g_f6.dem_x[i] = g_tower_x[i] - half_w; g_f6.dem_dir[i] =  1.0f; }
            if (g_f6.dem_x[i] > g_tower_x[i] + half_w) { g_f6.dem_x[i] = g_tower_x[i] + half_w; g_f6.dem_dir[i] = -1.0f; }
            g_f6.dem_y[i] = f6_ground_y(g_tower_x[i]) + g_tower_h[i];
        }

        /* 2E. Dollar bills */
        for (int i = 0; i < F6_BILL_CNT; ++i) {
            g_f6.bx[i] += (g_f6.bvx[i] + sinf(g_f6.time * 3.0f + (float)i) * 30.0f) * wdt;
            g_f6.by[i] += g_f6.bvy[i] * wdt;
            g_f6.brot[i] += 2.2f * wdt;
            if (g_f6.by[i] < -50.0f) {
                g_f6.by[i] = 660.0f + f6_rand01() * 140.0f;
                g_f6.bx[i] = g_f6.cam_x - 80.0f + f6_rand01() * 1200.0f;
            }
        }
    }

    /* === 3. FLOWING SCARF === */
    g_f6.sx[0] = g_f6.px - (float)g_f6.facing * 4.0f;
    g_f6.sy[0] = g_f6.py + 24.0f;
    float wind_x = -g_f6.vx * 0.35f - (float)g_f6.facing * 40.0f;
    for (int i = 1; i < F6_SCARF_CNT; ++i) {
        g_f6.sx[i] += wind_x * dt;
        g_f6.sy[i] += (sinf(g_f6.time * 11.0f - (float)i * 0.7f) * 32.0f - 16.0f) * dt;
        float dx = g_f6.sx[i] - g_f6.sx[i-1], dy = g_f6.sy[i] - g_f6.sy[i-1];
        float d  = sqrtf(dx*dx + dy*dy);
        if (d > 7.5f) { g_f6.sx[i] = g_f6.sx[i-1] + dx*(7.5f/d); g_f6.sy[i] = g_f6.sy[i-1] + dy*(7.5f/d); }
    }

    record_snapshot();
    pack_f6_exports();
}

float *floor6_get_state(void)  { return g_f6_state; }
float *floor6_get_discs(void)  { return g_f6_discs; }
float *floor6_get_scarf(void)  { return g_f6_scarf; }
float *floor6_get_bills(void)  { return g_f6_bills; }
float *floor6_get_demons(void) { return g_f6_demons; }
