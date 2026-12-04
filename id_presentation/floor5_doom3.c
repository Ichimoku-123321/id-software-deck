/*
 * floor5_doom3.c — Этаж 5 [5.1–5.3]: DOOM 3 (2004) — Hardware Rasterized WebGL 2 Backend!
 *   - Room 1 [5.1]: UAC Airlock + Mars 3D Voxel Dust Storm (SIMD128) + Flashlight
 *   - Room 2 [5.2]: Material Lab (Chrome, Crystal, 3D-Disp Wall) + 12.6k-tri Chrome Revolver
 *   - Room 3 [5.3]: Horror Shadow Corridor + 72-NODE HIERARCHICAL XPBD CARRION / CARNAGE!
 *       * 72 SoA Verlet/XPBD nodes (12 core mass nodes + 12x5 tentacle chains)
 *       * True Sticky Pinning: nodes touching ceiling/walls lock (inv_mass=0) and pull the mass forward!
 *       * VoxelFlow volume-preserving squash/stretch (sy, 1/sqrt(sy)) + parabolic bend*t^2 inertia!
 *       * 28 twisted fibrous muscle & tendon strands + 12 sculpted meat bulbs + tracking eyes & fanged maw!
 */

#include "id_common.h"
#include "f5_baked_mesh.h"

#ifdef __wasm_simd128__
#include <wasm_simd128.h>
#endif

#define DUST_SHIFT_Y 4u
#define DUST_SHIFT_Z 8u
#define DUST_MASK    15u

#define METAL_SZ     256
#define METAL_BYTES  (METAL_SZ * METAL_SZ * 4)
#define MATCAP_SZ    128
#define MATCAP_BYTES (MATCAP_SZ * MATCAP_SZ * 4)

static float   g_dust_base[F5_DUST_CNT]   __attribute__((aligned(16)));
static uint8_t g_dust_r8[F5_DUST_CNT]     __attribute__((aligned(16)));
static uint8_t g_metal_tex[METAL_BYTES]   __attribute__((aligned(16)));
static uint8_t g_matcap_tex[MATCAP_BYTES] __attribute__((aligned(16)));

static const int32_t g_mesh_meta[31] = {
    F5_V_WORLD_OFF, F5_V_WORLD_CNT,
    F5_V_DOOR_OFF,  F5_V_DOOR_CNT,
    F5_V_WIN_OFF,   F5_V_WIN_CNT,
    F5_V_REVB_OFF,  F5_V_REVB_CNT,
    F5_V_REVC_OFF,  F5_V_REVC_CNT,
    F5_V_FAN_OFF,   F5_V_FAN_CNT,
    F5_V_BOX_OFF,   F5_V_BOX_CNT,
    F5_V_TENT_OFF,  F5_V_TENT_CNT,
    F5_V_CORE_OFF,  F5_V_CORE_CNT,
    F5_V_EYE_OFF,   F5_V_EYE_CNT,
    F5_V_MAW_OFF,   F5_V_MAW_CNT,
    F5_V_ELEV_OFF,  F5_V_ELEV_CNT,
    F5_V_ROTOR_OFF, F5_V_ROTOR_CNT,
    F5_V_CART_OFF,  F5_V_CART_CNT,
    F5_V_BEAM_OFF,  F5_V_BEAM_CNT,
    F5_V_TOTAL_CNT
};

#define F5_BOX_CNT 8
static const float g_box_minx[F5_BOX_CNT] = { -2.10f, -1.87f,  1.10f, -2.15f,  1.25f, -0.45f,  99.0f,  99.0f };
static const float g_box_maxx[F5_BOX_CNT] = { -1.00f, -1.03f,  2.00f, -1.25f,  2.15f,  0.45f, 100.0f, 100.0f };
static const float g_box_minz[F5_BOX_CNT] = { -0.15f, -3.05f, -5.05f, 10.05f, 10.05f, 10.75f,  99.0f,  99.0f };
static const float g_box_maxz[F5_BOX_CNT] = {  0.95f, -1.75f, -4.15f, 10.95f, 10.95f, 11.65f, 100.0f, 100.0f };
static const float g_box_topy[F5_BOX_CNT] = {  1.10f,  0.84f,  0.70f,  0.95f,  0.95f,  0.95f,   0.0f,   0.0f };

#define C_CORE_CNT   12
#define C_TENT_CNT   12
#define C_TENT_SEGS   5
#define C_NODE_CNT   (C_CORE_CNT + C_TENT_CNT * C_TENT_SEGS) /* 72 XPBD nodes! */
#define C_STRAND_CNT 28 /* 12 tentacles + 12 core muscle bundles + 4 tendon webs */
#define CARRION_BEAMS 3

static float g_ubo[F5_UBO_FLOATS]           __attribute__((aligned(16)));
static float g_gun_state[8]                 __attribute__((aligned(16)));
static float g_carrion_state[16]            __attribute__((aligned(16)));
static float g_carrion_nodes[C_CORE_CNT*8]  __attribute__((aligned(16))); /* 12 * (px,py,pz,rad,deform,bx,bz,hit) */
static float g_carrion_strands[C_STRAND_CNT*16] __attribute__((aligned(16))); /* 28 * (P0..P3, r0, r1, strain, twist) */
static float g_carrion_beams[24]            __attribute__((aligned(16)));
static float g_hl_state[16]                 __attribute__((aligned(16)));

typedef struct {
    float px, py, pz;
    float vx, vy, vz;
    float rx, ry, rz;
    float avx, avy, avz;
} SteelBeam;

/* SoA 72-Node Hierarchical XPBD Graph! */
typedef struct {
    float   x[C_NODE_CNT],  y[C_NODE_CNT],  z[C_NODE_CNT];
    float  px[C_NODE_CNT], py[C_NODE_CNT], pz[C_NODE_CNT];
    float  im[C_NODE_CNT]; /* inverse mass (0 = pinned to wall/ceiling!) */
    uint8_t pinned[C_NODE_CNT];
    float  pin_timer[C_TENT_CNT];
    float  seek_x[C_TENT_CNT], seek_y[C_TENT_CNT], seek_z[C_TENT_CNT];
    float  strain[C_TENT_CNT];
    /* VoxelFlow Volume-Preserving Squash/Stretch & Parabolic Bend Oscillators on Core Nodes! */
    float  deform[C_CORE_CNT], deform_vel[C_CORE_CNT];
    float  bend_x[C_CORE_CNT], bend_z[C_CORE_CNT];
    float  bend_vx[C_CORE_CNT], bend_vz[C_CORE_CNT];
} CarrionGraph;

typedef struct {
    int   slide;
    int   quality;
    int   flash_on;
    int   mat_mode;
    int   has_revolver;
    int   bsp_room;
    uint32_t frame_idx;
    float time;
    float px, py, pz, vy;
    int   on_ground;
    float yaw, pitch;
    float door_t, door_target;
    float door2_t, door2_target;
    float gun_recoil;
    float cyl_angle, cyl_target;
    float bx, by, bz, bvx, bvy, bvz, blife;

    /* === 72-NODE XPBD CARRION === */
    int   c_state; /* 0=LURKING, 1=AMBUSH, 2=HUNTING, 3=DISSOLVING */
    int   c_hp;
    int   respawns;
    float hit_flash;
    float death_flash;
    float respawn_timer;
    float screen_shake;
    float dissolve_t;
    CarrionGraph g;
    SteelBeam beams[CARRION_BEAMS];

    /* === ROOM 4: FALLING ELEVATOR + HALF-LIFE ANTI-MASS SPECTROMETER + GARGANTUA === */
    float door3_t, door3_target;
    int   elev_state;    /* 0=WAIT_TOP, 1=DESCENDING, 2=FREEFALL!, 3=CRASHED_OPEN */
    float elev_y, elev_vy, elev_door_exit;
    int   hl_phase;      /* 0=IDLE, 1=SPIN_UP, 2=BEAM_READY, 3=CASCADE, 4=BH_SUCK, 5=BLACKOUT */
    float hl_timer;
    float rotor_speed, rotor_angle;
    float cart_x, cart_y, cart_z, cart_vx, cart_vz;
    float beam_power, bh_radius, blackout, cascade_flash, suck_pull;
    int   prompt_id;
} Floor5State;

static Floor5State g_f5;

static inline uint32_t vox_idx(uint32_t x, uint32_t y, uint32_t z) {
    return ((z & DUST_MASK) << DUST_SHIFT_Z) | ((y & DUST_MASK) << DUST_SHIFT_Y) | (x & DUST_MASK);
}

static void pick_surface_seek(int k, float cx, float cy, float cz, float dir_x, float dir_z) {
    float fk = (float)k;
    float spread_x = sinf(fk * 2.13f + g_f5.time * 1.3f) * 1.9f;
    float lead_z = cz + dir_z * (1.45f + (float)(k % 3) * 0.55f) + cosf(fk * 1.7f) * 0.45f;
    lead_z = fminf(fmaxf(lead_z, 15.65f), 27.7f);
    int surf = k % 4;
    if (surf == 0 || (surf == 3 && cy > 1.75f)) {
        /* Ceiling grip! */
        g_f5.g.seek_x[k] = fminf(fmaxf(cx + dir_x * 0.8f + spread_x * 0.85f, -2.25f), 2.25f);
        g_f5.g.seek_y[k] = 3.19f;
        g_f5.g.seek_z[k] = lead_z;
    } else if (surf == 1) {
        /* Left corridor wall */
        g_f5.g.seek_x[k] = -2.39f;
        g_f5.g.seek_y[k] = fminf(fmaxf(cy + sinf(fk * 3.1f) * 0.8f, 0.55f), 3.10f);
        g_f5.g.seek_z[k] = lead_z;
    } else if (surf == 2) {
        /* Right wall (or ceiling over ambush alcove) */
        if (lead_z > 22.1f && lead_z < 26.1f) {
            g_f5.g.seek_x[k] = fminf(fmaxf(cx + 0.9f, -1.8f), 2.25f);
            g_f5.g.seek_y[k] = 3.19f;
        } else {
            g_f5.g.seek_x[k] = 2.39f;
            g_f5.g.seek_y[k] = fminf(fmaxf(cy + cosf(fk * 2.7f) * 0.8f, 0.55f), 3.10f);
        }
        g_f5.g.seek_z[k] = lead_z;
    } else {
        /* Floor lunge grip when swooping low! */
        g_f5.g.seek_x[k] = fminf(fmaxf(cx + spread_x * 0.7f, -2.15f), 2.15f);
        g_f5.g.seek_y[k] = 0.02f;
        g_f5.g.seek_z[k] = lead_z;
    }
}

static void reset_hl_chamber(int keep_elevator_down);

void floor5_reset_carrion(void) {
    if (g_f5.bsp_room == 3 || g_f5.hl_phase >= 3) {
        reset_hl_chamber(1);
        g_f5.px = 0.0f; g_f5.py = -22.0f; g_f5.pz = 32.2f; g_f5.vy = 0.0f;
        g_f5.yaw = 0.0f; g_f5.pitch = 0.05f;
        return;
    }
    g_f5.c_state = 0;
    g_f5.c_hp = 5;
    g_f5.hit_flash = 0.0f;
    g_f5.dissolve_t = 0.0f;
    memset(&g_f5.g, 0, sizeof(g_f5.g));

    const float cx = 3.45f, cy = 2.65f, cz = 24.1f;
    /* Init 12 Core Nodes in a clustered organic ball */
    for (int i = 0; i < C_CORE_CNT; ++i) {
        float fi = (float)i;
        float r = (i == 0) ? 0.0f : (0.28f + 0.14f * (float)(i % 3));
        float a = fi * 2.39996f; /* Golden angle */
        float y_off = (i == 0) ? 0.0f : (sinf(fi * 1.9f) * 0.24f);
        g_f5.g.x[i] = g_f5.g.px[i] = cx + cosf(a) * r;
        g_f5.g.y[i] = g_f5.g.py[i] = cy + y_off;
        g_f5.g.z[i] = g_f5.g.pz[i] = cz + sinf(a) * r;
        g_f5.g.im[i] = (i == 0) ? 0.45f : 0.85f;
        g_f5.g.pinned[i] = 0;
    }

    /* Init 12 x 5 = 60 Tentacle XPBD Nodes; 4 front tentacles already creeping out of corner! */
    for (int k = 0; k < C_TENT_CNT; ++k) {
        int base_idx = C_CORE_CNT + k * C_TENT_SEGS;
        float tx = (k < 4) ? 2.15f : (3.35f + cosf((float)k) * 0.6f);
        float ty = (k & 1) ? 3.18f : (1.55f + (float)(k % 3) * 0.45f);
        float tz = 22.15f + (float)(k % 4) * 0.75f;
        g_f5.g.seek_x[k] = tx; g_f5.g.seek_y[k] = ty; g_f5.g.seek_z[k] = tz;
        g_f5.g.strain[k] = 1.0f;
        g_f5.g.pin_timer[k] = 0.0f;
        for (int s = 0; s < C_TENT_SEGS; ++s) {
            int idx = base_idx + s;
            float u = (float)s / (float)(C_TENT_SEGS - 1);
            g_f5.g.x[idx] = g_f5.g.px[idx] = g_f5.g.x[k] + (tx - g_f5.g.x[k]) * u;
            g_f5.g.y[idx] = g_f5.g.py[idx] = g_f5.g.y[k] + (ty - g_f5.g.y[k]) * u;
            g_f5.g.z[idx] = g_f5.g.pz[idx] = g_f5.g.z[k] + (tz - g_f5.g.z[k]) * u;
            g_f5.g.im[idx] = (s == C_TENT_SEGS - 1) ? 0.0f : 1.0f;
            g_f5.g.pinned[idx] = (s == C_TENT_SEGS - 1) ? 1u : 0u;
        }
    }

    const float bx[3] = { 2.25f, 2.35f, 2.10f };
    const float by[3] = { 0.95f, 1.35f, 0.55f };
    const float bz[3] = { 22.4f, 22.9f, 22.15f };
    for (int i = 0; i < CARRION_BEAMS; ++i) {
        g_f5.beams[i].px = bx[i]; g_f5.beams[i].py = by[i]; g_f5.beams[i].pz = bz[i];
        g_f5.beams[i].vx = g_f5.beams[i].vy = g_f5.beams[i].vz = 0.0f;
        g_f5.beams[i].rx = 0.15f * (float)i; g_f5.beams[i].ry = 0.35f * (float)i; g_f5.beams[i].rz = 0.25f;
        g_f5.beams[i].avx = g_f5.beams[i].avy = g_f5.beams[i].avz = 0.0f;
    }
}

static inline void solve_dist_constraint(CarrionGraph *g, int a, int b, float rest, float stiff) {
    float wa = g->pinned[a] ? 0.0f : g->im[a];
    float wb = g->pinned[b] ? 0.0f : g->im[b];
    float wsum = wa + wb;
    if (wsum < 1e-6f) return;
    float dx = g->x[b] - g->x[a];
    float dy = g->y[b] - g->y[a];
    float dz = g->z[b] - g->z[a];
    float d  = sqrtf(dx*dx + dy*dy + dz*dz);
    if (d < 1e-5f) return;
    float corr = ((d - rest) / d) * (stiff / wsum);
    g->x[a] += dx * corr * wa; g->y[a] += dy * corr * wa; g->z[a] += dz * corr * wa;
    g->x[b] -= dx * corr * wb; g->y[b] -= dy * corr * wb; g->z[b] -= dz * corr * wb;
}

static void clamp_node_to_corridor(CarrionGraph *g, int i, int allow_pin) {
    float x = g->x[i], y = g->y[i], z = g->z[i];
    int touched = 0;
    float max_x = (z > 22.15f && z < 26.05f) ? 5.12f : 2.36f;
    if (x < -2.36f) { x = -2.36f; touched = 1; }
    if (x >  max_x) { x =  max_x; touched = 1; }
    if (y <  0.04f) { y =  0.04f; touched = 1; }
    if (y >  3.16f) { y =  3.16f; touched = 1; }
    if (z < 15.60f) { z = 15.60f; touched = 1; }
    if (z > 27.85f) { z = 27.85f; touched = 1; }
    g->x[i] = x; g->y[i] = y; g->z[i] = z;
    if (touched && allow_pin) {
        g->pinned[i] = 1u;
        g->px[i] = x; g->py[i] = y; g->pz[i] = z;
    }
}

static void step_carrion(float dt) {
    CarrionGraph *g = &g_f5.g;
    float t = g_f5.time;
    if (g_f5.hit_flash > 0.0f)    g_f5.hit_flash    = fmaxf(0.0f, g_f5.hit_flash - dt * 3.6f);
    if (g_f5.death_flash > 0.0f)  g_f5.death_flash  = fmaxf(0.0f, g_f5.death_flash - dt * 1.4f);

    if (g_f5.respawn_timer > 0.0f) {
        g_f5.respawn_timer -= dt;
        if (g_f5.respawn_timer <= 0.0f) {
            g_f5.px = 0.0f; g_f5.py = 0.0f; g_f5.pz = 16.0f; g_f5.vy = 0.0f;
            g_f5.yaw = 0.0f; g_f5.pitch = 0.04f;
            g_f5.respawns++;
            floor5_reset_carrion();
        }
        return;
    }

    float cx = g->x[0], cy = g->y[0], cz = g->z[0];
    float dxp = g_f5.px - cx, dzp = g_f5.pz - cz;
    float dist2d = sqrtf(dxp*dxp + dzp*dzp);
    float inv_d = 1.0f / fmaxf(dist2d, 0.001f);
    float dir_x = dxp * inv_d, dir_z = dzp * inv_d;

    /* 1. State Transitions */
    if (g_f5.c_state == 0 && g_f5.pz > 17.6f) {
        g_f5.c_state = 1; /* PROJECTILE-SPEED AMBUSH BURST! */
        g_f5.screen_shake = 1.0f;
        for (int i = 0; i < C_CORE_CNT; ++i) {
            g->px[i] = g->x[i] + 15.5f * dt; /* Massive -X impulse! */
            g->pz[i] = g->z[i] +  8.5f * dt; /* Massive -Z impulse! */
            g->deform_vel[i] = -4.2f;        /* VoxelFlow squash shock! */
            g->bend_vx[i] = -3.6f; g->bend_vz[i] = -2.4f;
        }
        for (int k = 0; k < C_TENT_CNT; ++k) {
            int tip = C_CORE_CNT + k * C_TENT_SEGS + (C_TENT_SEGS - 1);
            g->pinned[tip] = 0u;
            pick_surface_seek(k, 0.0f, 2.5f, 21.8f, dir_x, dir_z);
        }
        /* Scatter 3 steel beams across the corridor! */
        const float bvx[3] = { -4.8f, -3.6f, -5.8f };
        const float bvy[3] = {  3.2f,  4.5f,  2.6f };
        const float bvz[3] = { -6.8f, -5.4f, -8.0f };
        for (int i = 0; i < CARRION_BEAMS; ++i) {
            g_f5.beams[i].vx = bvx[i]; g_f5.beams[i].vy = bvy[i]; g_f5.beams[i].vz = bvz[i];
            g_f5.beams[i].avx = 6.5f + (float)i * 2.2f;
            g_f5.beams[i].avy = 4.2f - (float)i * 3.1f;
            g_f5.beams[i].avz = 5.1f + (float)i * 1.7f;
        }
    } else if (g_f5.c_state == 1 && cx < 0.35f) {
        g_f5.c_state = 2; /* Transition to relentless sticky-tentacle ceiling hunt! */
    } else if (g_f5.c_state == 3) {
        g_f5.dissolve_t = fminf(1.0f, g_f5.dissolve_t + dt * 0.38f);
    }

    /* 2. Verlet Integration (Real Inertia!) + VoxelFlow Squash/Bend Oscillators! */
    float damp = (g_f5.c_state == 3) ? 0.92f : 0.965f;
    float grav = (g_f5.c_state == 3) ? -12.0f : -2.2f;
    for (int i = 0; i < C_NODE_CNT; ++i) {
        if (g->pinned[i]) continue;
        float vx = (g->x[i] - g->px[i]) * damp;
        float vy = (g->y[i] - g->py[i]) * damp;
        float vz = (g->z[i] - g->pz[i]) * damp;
        g->px[i] = g->x[i]; g->py[i] = g->y[i]; g->pz[i] = g->z[i];
        g->x[i] += vx;
        g->y[i] += vy + grav * dt * dt;
        g->z[i] += vz;
    }

    /* VoxelFlow spring-damper deform/bend (k=220, c=14 from vf_phys_avx1.c!) */
    for (int i = 0; i < C_CORE_CNT; ++i) {
        float vx = (g->x[i] - g->px[i]) / fmaxf(dt, 0.001f);
        float vz = (g->z[i] - g->pz[i]) / fmaxf(dt, 0.001f);
        g->deform_vel[i] = (g->deform_vel[i] - 220.0f * g->deform[i] * dt) * (1.0f - fminf(0.8f, 14.0f * dt));
        g->deform[i]     = fminf(fmaxf(g->deform[i] + g->deform_vel[i] * dt, -0.35f), 0.38f);
        g->bend_vx[i]    = (g->bend_vx[i] - 220.0f * (g->bend_x[i] + vx * 0.025f) * dt) * (1.0f - fminf(0.8f, 14.0f * dt));
        g->bend_vz[i]    = (g->bend_vz[i] - 220.0f * (g->bend_z[i] + vz * 0.025f) * dt) * (1.0f - fminf(0.8f, 14.0f * dt));
        g->bend_x[i]     = fminf(fmaxf(g->bend_x[i] + g->bend_vx[i] * dt, -0.32f), 0.32f);
        g->bend_z[i]     = fminf(fmaxf(g->bend_z[i] + g->bend_vz[i] * dt, -0.32f), 0.32f);
    }

    /* 3. Tentacle Sticky Pinning, Reaching & Muscle-Pull Locomotion! */
    int pinned_cnt = 0;
    float pull_x = 0.0f, pull_y = 0.0f, pull_z = 0.0f;
    for (int k = 0; k < C_TENT_CNT; ++k) {
        int base = C_CORE_CNT + k * C_TENT_SEGS;
        int tip  = base + (C_TENT_SEGS - 1);
        float dtx = g->x[tip] - g->x[k], dty = g->y[tip] - g->y[k], dtz = g->z[tip] - g->z[k];
        float len = sqrtf(dtx*dtx + dty*dty + dtz*dtz);
        g->strain[k] = len / 1.55f;

        if (g_f5.c_state == 3) {
            /* Dissolve: unpin all tentacles & crawl outward along floor! */
            g->pinned[tip] = 0u;
            float ang = (float)k * (2.0f * PI_F / (float)C_TENT_CNT);
            g->x[tip] += cosf(ang) * 1.4f * dt;
            g->z[tip] += sinf(ang) * 1.4f * dt;
            continue;
        }
        if (g_f5.c_state == 0) continue; /* Lurk: stay planted in ambush alcove */

        if (g->pinned[tip]) {
            pinned_cnt++;
            g->pin_timer[k] += dt;
            /* Behind player-direction or over-stretched? SNAP OFF! */
            float fwd_dot = dtx * dir_x + dtz * dir_z;
            if (len > 2.65f || (fwd_dot < -0.55f && g->pin_timer[k] > 0.22f) || g->pin_timer[k] > 1.35f) {
                g->pinned[tip] = 0u;
                g->pin_timer[k] = 0.0f;
                pick_surface_seek(k, cx, cy, cz, dir_x, dir_z);
            } else {
                /* Active muscle contraction pulling core toward planted anchor! */
                float w = (fwd_dot > -0.1f) ? 1.0f : 0.25f;
                pull_x += (g->x[tip] - cx) * w;
                pull_y += (g->y[tip] - cy) * w;
                pull_z += (g->z[tip] - cz) * w;
            }
        } else {
            /* Whip tip rapidly toward seek point on ceiling/wall until it sticks! */
            float sx = g->seek_x[k] - g->x[tip];
            float sy = g->seek_y[k] - g->y[tip];
            float sz = g->seek_z[k] - g->z[tip];
            float sd = sqrtf(sx*sx + sy*sy + sz*sz);
            if (sd > 0.05f) {
                float whip = 13.5f * dt / sd;
                if (whip > 1.0f) whip = 1.0f;
                g->x[tip] += sx * whip;
                g->y[tip] += sy * whip;
                g->z[tip] += sz * whip;
            }
            clamp_node_to_corridor(g, tip, 1); /* Sticks automatically on surface contact! */
        }
    }

    /* Core locomotion strictly driven by planted tentacles + swoop toward player face! */
    if (g_f5.c_state == 2) {
        float target_y = (dist2d < 3.6f) ? (g_f5.py + 1.52f) : 2.65f;
        float traction = (pinned_cnt > 0) ? (0.45f + 0.55f * fminf(1.0f, (float)pinned_cnt / 5.0f)) : 0.25f;
        float drive = 16.5f * traction * dt * dt;
        float px_acc = dir_x * drive + pull_x * (1.8f * dt * dt);
        float py_acc = (target_y - cy) * (8.5f * dt * dt) + pull_y * (0.9f * dt * dt);
        float pz_acc = dir_z * drive + pull_z * (1.8f * dt * dt);
        for (int i = 0; i < C_CORE_CNT; ++i) {
            g->x[i] += px_acc;
            g->y[i] += py_acc;
            g->z[i] += pz_acc;
        }
    } else if (g_f5.c_state == 3) {
        /* Spread core nodes apart along floor as monster dissolves! */
        for (int i = 1; i < C_CORE_CNT; ++i) {
            float ang = (float)i * 2.39996f;
            g->x[i] += cosf(ang) * 1.1f * dt;
            g->z[i] += sinf(ang) * 1.1f * dt;
        }
    }

    /* 4. 4-Iteration XPBD Distance Constraint Solver (Hierarchical Core + 12 Tentacle Chains!) */
    float core_stiff = (g_f5.c_state == 3) ? 0.04f : 0.72f;
    float core_rest  = (g_f5.c_state == 3) ? 1.45f : 0.44f;
    for (int iter = 0; iter < 4; ++iter) {
        /* Core hierarchical star + ring constraints */
        for (int i = 1; i < C_CORE_CNT; ++i) {
            solve_dist_constraint(g, 0, i, core_rest, core_stiff);
            int nxt = (i % (C_CORE_CNT - 1)) + 1;
            solve_dist_constraint(g, i, nxt, core_rest * 1.15f, core_stiff * 0.65f);
        }
        /* 12 Tentacle XPBD chains (node 0 welded to core node k, chain s=0..4) */
        for (int k = 0; k < C_TENT_CNT; ++k) {
            int base = C_CORE_CNT + k * C_TENT_SEGS;
            g->x[base] = g->x[k]; g->y[base] = g->y[k]; g->z[base] = g->z[k];
            float seg_rest = (g->pinned[base + C_TENT_SEGS - 1]) ? 0.36f : 0.46f;
            for (int s = 0; s < C_TENT_SEGS - 1; ++s) {
                solve_dist_constraint(g, base + s, base + s + 1, seg_rest, 0.85f);
            }
        }
        /* Corridor wall/ceiling/floor collision */
        for (int i = 0; i < C_NODE_CNT; ++i) {
            if (!g->pinned[i]) clamp_node_to_corridor(g, i, 0);
        }
    }

    /* 5. Check Revolver 3D Bullet Impact against ANY Core Node! */
    if (g_f5.blife > 0.0f && (g_f5.c_state == 1 || g_f5.c_state == 2)) {
        for (int i = 0; i < C_CORE_CNT; ++i) {
            float bdx = g_f5.bx - g->x[i], bdy = g_f5.by - g->y[i], bdz = g_f5.bz - g->z[i];
            if (bdx*bdx + bdy*bdy + bdz*bdz < 0.72f * 0.72f) {
                g_f5.blife = 0.0f;
                g_f5.c_hp--;
                g_f5.hit_flash = 1.0f;
                g_f5.screen_shake = 0.55f;
                /* Physical knockback + VoxelFlow squash shock across core! */
                for (int j = 0; j < C_CORE_CNT; ++j) {
                    g->px[j] -= g_f5.bvx * 0.0085f;
                    g->pz[j] -= g_f5.bvz * 0.0085f;
                    g->deform_vel[j] = -5.2f;
                    g->bend_vx[j] = g_f5.bvx * 0.14f;
                    g->bend_vz[j] = g_f5.bvz * 0.14f;
                }
                /* Rip half the tentacles off the walls from the impact! */
                for (int k = 0; k < C_TENT_CNT; k += 2) {
                    g->pinned[C_CORE_CNT + k * C_TENT_SEGS + (C_TENT_SEGS - 1)] = 0u;
                }
                if (g_f5.c_hp <= 0) { g_f5.c_state = 3; g_f5.dissolve_t = 0.0f; }
                break;
            }
        }
    }

    /* 6. Check Player Grab -> Crimson Flash & Respawn! */
    if (g_f5.c_state == 2 && g_f5.pz > 15.4f) {
        float pdy = (g_f5.py + 1.45f) - g->y[0];
        float d3 = sqrtf(dxp*dxp + pdy*pdy + dzp*dzp);
        if (d3 < 1.15f) {
            g_f5.death_flash = 1.0f;
            g_f5.screen_shake = 1.0f;
            g_f5.respawn_timer = 0.65f;
        }
    }

    /* 7. Update 3 Flying Steel Beams */
    for (int i = 0; i < CARRION_BEAMS; ++i) {
        SteelBeam *b = &g_f5.beams[i];
        if (fabsf(b->vx) > 0.02f || fabsf(b->vz) > 0.02f || b->py > 0.14f) {
            b->vy -= 14.0f * dt;
            b->px += b->vx * dt; b->py += b->vy * dt; b->pz += b->vz * dt;
            b->rx += b->avx * dt; b->ry += b->avy * dt; b->rz += b->avz * dt;
            if (b->py < 0.12f) {
                b->py = 0.12f; b->vy = -b->vy * 0.35f;
                b->vx *= 0.65f; b->vz *= 0.65f;
                b->avx *= 0.55f; b->avy *= 0.55f; b->avz *= 0.55f;
            }
            if (b->px < -2.2f) { b->px = -2.2f; b->vx = -b->vx * 0.45f; }
            if (b->px >  2.2f && b->pz < 22.2f) { b->px = 2.2f; b->vx = -b->vx * 0.45f; }
            if (b->pz < 15.8f) { b->pz = 15.8f; b->vz = -b->vz * 0.45f; }
        }
    }
    (void)t;
}


static void reset_hl_chamber(int keep_elevator_down) {
    if (!keep_elevator_down) {
        g_f5.elev_state = 0;
        g_f5.elev_y = 0.0f;
        g_f5.elev_vy = 0.0f;
        g_f5.elev_door_exit = 0.0f;
    } else {
        g_f5.elev_state = 3;
        g_f5.elev_y = -22.0f;
        g_f5.elev_vy = 0.0f;
        g_f5.elev_door_exit = 1.0f;
    }
    g_f5.hl_phase = 0;
    g_f5.hl_timer = 0.0f;
    g_f5.rotor_speed = 0.0f;
    g_f5.rotor_angle = 0.0f;
    g_f5.cart_x = 0.0f; g_f5.cart_y = -22.0f; g_f5.cart_z = 35.2f;
    g_f5.cart_vx = g_f5.cart_vz = 0.0f;
    g_f5.beam_power = 0.0f;
    g_f5.bh_radius = 0.0f;
    g_f5.blackout = 0.0f;
    g_f5.cascade_flash = 0.0f;
    g_f5.suck_pull = 0.0f;
    g_f5.prompt_id = 0;
}

void floor5_interact(void) {
    /* 1. Inside Elevator Cabin at Top -> Start Descent (then cable snaps!) */
    if (g_f5.elev_state == 0 && g_f5.pz > 28.05f && g_f5.pz < 31.5f) {
        g_f5.elev_state = 1;
        g_f5.elev_vy = -2.2f;
        g_f5.screen_shake = 0.25f;
        return;
    }
    /* 2. On Upper Control Catwalk Console -> Start Anti-Mass Spectrometer Rotors! */
    if (g_f5.elev_state == 3 && g_f5.hl_phase == 0 && g_f5.py > -19.5f) {
        float dx = g_f5.px - (-3.85f), dz = g_f5.pz - 40.8f;
        if (dx*dx + dz*dz < 2.6f * 2.6f) {
            g_f5.hl_phase = 1;
            g_f5.hl_timer = 0.0f;
            g_f5.screen_shake = 0.35f;
        }
    }
}

static void step_hl_chamber(float dt) {
    g_f5.door3_t += (g_f5.door3_target - g_f5.door3_t) * fminf(1.0f, dt * 4.5f);
    if (g_f5.cascade_flash > 0.0f) g_f5.cascade_flash = fmaxf(0.0f, g_f5.cascade_flash - dt * 1.4f);

    /* === A. FALLING ELEVATOR SEQUENCE === */
    if (g_f5.elev_state == 1) { /* Smooth initial descent -> then CABLE SNAPS at Y = -5.5! */
        g_f5.elev_y += g_f5.elev_vy * dt;
        g_f5.px = fminf(fmaxf(g_f5.px, -1.25f), 1.25f);
        g_f5.pz = fminf(fmaxf(g_f5.pz, 28.5f), 31.0f);
        g_f5.py = g_f5.elev_y;
        g_f5.vy = 0.0f;
        if (g_f5.elev_y <= -5.5f) {
            g_f5.elev_state = 2; /* CABLE SNAP -> FREEFALL! */
            g_f5.elev_vy = -5.0f;
            g_f5.screen_shake = 1.0f;
        }
    } else if (g_f5.elev_state == 2) { /* FREEFALL DOWN THE SHAFT! */
        g_f5.elev_vy -= 22.0f * dt;
        g_f5.elev_y += g_f5.elev_vy * dt;
        g_f5.px = fminf(fmaxf(g_f5.px, -1.25f), 1.25f);
        g_f5.pz = fminf(fmaxf(g_f5.pz, 28.5f), 31.0f);
        g_f5.py = g_f5.elev_y;
        g_f5.vy = 0.0f;
        g_f5.screen_shake = 0.85f;
        if (g_f5.elev_y <= -22.0f) {
            g_f5.elev_y = -22.0f;
            g_f5.elev_vy = 0.0f;
            g_f5.elev_state = 3; /* CRASH LANDING -> DOORS OPEN TO HALF-LIFE CHAMBER! */
            g_f5.py = -22.0f;
            g_f5.screen_shake = 1.0f;
            g_f5.cascade_flash = 0.75f;
        }
    } else if (g_f5.elev_state == 3) {
        g_f5.elev_door_exit += (1.0f - g_f5.elev_door_exit) * fminf(1.0f, dt * 3.5f);
    }

    /* === B. HALF-LIFE ANTI-MASS SPECTROMETER + GARGANTUA BLACK HOLE === */
    if (g_f5.hl_phase == 1) { /* Spinning up rotors 0% -> 100%! */
        g_f5.rotor_speed = fminf(1.0f, g_f5.rotor_speed + dt * 0.28f);
        g_f5.beam_power  = g_f5.rotor_speed * g_f5.rotor_speed;
        g_f5.screen_shake = fmaxf(g_f5.screen_shake, g_f5.rotor_speed * 0.14f);
        if (g_f5.rotor_speed >= 1.0f) {
            g_f5.hl_phase = 2; /* BEAM READY -> PUSH THE GG-3883 CRYSTAL CART IN! */
        }
    } else if (g_f5.hl_phase == 2) {
        g_f5.rotor_speed = 1.0f;
        g_f5.beam_power = 1.0f + 0.18f * sinf(g_f5.time * 14.0f);
    } else if (g_f5.hl_phase == 3) { /* RESONANCE CASCADE! (1.4s before Black Hole tears open!) */
        g_f5.hl_timer += dt;
        g_f5.rotor_speed = 1.0f + g_f5.hl_timer * 1.4f;
        g_f5.beam_power = 2.4f + sinf(g_f5.time * 38.0f) * 1.2f;
        g_f5.screen_shake = 0.75f;
        /* Cart rattles wildly in the beam */
        g_f5.cart_x += sinf(g_f5.time * 42.0f) * 0.6f * dt;
        if (g_f5.hl_timer >= 1.35f) {
            g_f5.hl_phase = 4; /* GARGANTUA BLACK HOLE TEARS OPEN & SUCKS EVERYTHING IN! */
            g_f5.hl_timer = 0.0f;
            g_f5.cascade_flash = 1.0f;
            g_f5.bh_radius = 0.25f;
        }
    } else if (g_f5.hl_phase == 4) { /* BLACK HOLE GRAVITATIONAL SUCTION UP TO EVENT HORIZON! */
        g_f5.hl_timer += dt;
        g_f5.rotor_speed = 2.8f;
        g_f5.beam_power = 0.0f;
        g_f5.bh_radius = fminf(4.25f, g_f5.bh_radius + dt * 0.72f);
        const float bhx = 0.0f, bhy = -16.6f, bhz = 40.0f;

        /* Suck the specimen cart straight into Gargantua! */
        float cdx = bhx - g_f5.cart_x, cdy = bhy - g_f5.cart_y, cdz = bhz - g_f5.cart_z;
        g_f5.cart_x += cdx * dt * 2.2f;
        g_f5.cart_y += cdy * dt * 2.2f;
        g_f5.cart_z += cdz * dt * 2.2f;

        /* Unstoppable F = GM/r^2 gravitational pull on the player! */
        float pdx = bhx - g_f5.px, pdy = bhy - (g_f5.py + 1.4f), pdz = bhz - g_f5.pz;
        float dist = sqrtf(pdx*pdx + pdy*pdy + pdz*pdz);
        float pull = (1.6f + g_f5.hl_timer * 1.55f) * (12.0f / fmaxf(dist * dist, 1.8f));
        pull = fminf(pull, 14.5f);
        float inv_d = 1.0f / fmaxf(dist, 0.001f);
        g_f5.px += pdx * inv_d * pull * dt;
        g_f5.pz += pdz * inv_d * pull * dt;
        /* Lift player off the floor into the black hole maw! */
        if (g_f5.hl_timer > 0.65f) {
            g_f5.py += pdy * inv_d * pull * 0.85f * dt;
            g_f5.vy = 0.0f;
            g_f5.on_ground = 0;
        }
        g_f5.suck_pull = fminf(1.0f, 3.2f / fmaxf(dist, 1.2f));
        g_f5.screen_shake = fminf(1.0f, 0.25f + g_f5.suck_pull * 0.85f);

        /* Crossed Event Horizon -> Absolute Blackout (no interior, per spec!) */
        if (dist < 1.55f || g_f5.hl_timer > 7.5f) {
            g_f5.hl_phase = 5;
            g_f5.blackout = 1.0f;
            g_f5.screen_shake = 0.0f;
        }
    } else if (g_f5.hl_phase == 5) {
        g_f5.blackout = 1.0f;
    }

    g_f5.rotor_angle += g_f5.rotor_speed * 4.8f * dt;

    /* === C. PUSH SPECIMEN CART PHYSICALLY INTO THE BEAM! === */
    if (g_f5.elev_state == 3 && g_f5.hl_phase <= 2 && g_f5.py < -20.5f) {
        float dx = g_f5.cart_x - g_f5.px;
        float dz = g_f5.cart_z - g_f5.pz;
        float d  = sqrtf(dx*dx + dz*dz);
        if (d < 1.15f && d > 0.001f) {
            float push = (1.15f - d) * 6.5f;
            g_f5.cart_vx += (dx / d) * push * dt * 10.0f;
            g_f5.cart_vz += (dz / d) * push * dt * 10.0f;
        }
        g_f5.cart_x = fminf(fmaxf(g_f5.cart_x + g_f5.cart_vx * dt, -5.2f), 5.2f);
        g_f5.cart_z = fminf(fmaxf(g_f5.cart_z + g_f5.cart_vz * dt, 32.5f), 45.2f);
        g_f5.cart_vx *= expf(-dt * 5.5f);
        g_f5.cart_vz *= expf(-dt * 5.5f);
        g_f5.cart_y = -22.0f;

        /* Trigger Resonance Cascade when cart enters center beam (0, 40) while rotors at 100%! */
        float bdx = g_f5.cart_x - 0.0f, bdz = g_f5.cart_z - 40.0f;
        if (g_f5.hl_phase == 2 && (bdx*bdx + bdz*bdz) < 1.45f * 1.45f) {
            g_f5.hl_phase = 3;
            g_f5.hl_timer = 0.0f;
            g_f5.cascade_flash = 0.9f;
        }
    }

    /* Contextual diegetic prompt ID */
    g_f5.prompt_id = 0;
    if (g_f5.hl_phase == 5) g_f5.prompt_id = 5;
    else if (g_f5.hl_phase == 3 || g_f5.hl_phase == 4) g_f5.prompt_id = 4;
    else if (g_f5.elev_state == 0 && g_f5.pz > 28.05f && g_f5.pz < 31.5f) g_f5.prompt_id = 1;
    else if (g_f5.elev_state == 3 && g_f5.hl_phase == 0) {
        float dx = g_f5.px - (-3.85f), dz = g_f5.pz - 40.8f;
        if (g_f5.py > -19.5f && dx*dx + dz*dz < 2.6f * 2.6f) g_f5.prompt_id = 2;
    } else if (g_f5.elev_state == 3 && g_f5.hl_phase == 2) {
        g_f5.prompt_id = 3;
    }
}

static void bake_matcap_texture(void) {
    for (int y = 0; y < MATCAP_SZ; ++y) {
        float ny = 1.0f - ((float)y + 0.5f) / (float)MATCAP_SZ * 2.0f;
        for (int x = 0; x < MATCAP_SZ; ++x) {
            float nx = ((float)x + 0.5f) / (float)MATCAP_SZ * 2.0f - 1.0f;
            float r2 = nx * nx + ny * ny;
            float nz = (r2 < 1.0f) ? sqrtf(1.0f - r2) : 0.0f;
            float top_box   = expf(-((nx - 0.16f)*(nx - 0.16f)*3.6f + (ny - 0.56f)*(ny - 0.56f)*13.0f));
            float key_glint = expf(-((nx + 0.34f)*(nx + 0.34f)*16.0f + (ny - 0.34f)*(ny - 0.34f)*16.0f));
            float horizon   = expf(-(ny * ny) * 26.0f) * 0.48f;
            float fresnel   = powf(1.0f - nz, 3.0f);
            float warm_bot  = fmaxf(-ny, 0.0f) * 0.30f;
            float cr = 0.10f + top_box*0.98f + key_glint*0.88f + horizon*0.38f + fresnel*0.45f + warm_bot*0.52f;
            float cg = 0.12f + top_box*1.04f + key_glint*0.92f + horizon*0.42f + fresnel*0.54f + warm_bot*0.24f;
            float cb = 0.15f + top_box*1.14f + key_glint*0.98f + horizon*0.54f + fresnel*0.70f + warm_bot*0.14f;
            int idx = (y * MATCAP_SZ + x) * 4;
            g_matcap_tex[idx+0] = (uint8_t)(fminf(fmaxf(cr, 0.0f), 1.0f) * 255.0f);
            g_matcap_tex[idx+1] = (uint8_t)(fminf(fmaxf(cg, 0.0f), 1.0f) * 255.0f);
            g_matcap_tex[idx+2] = (uint8_t)(fminf(fmaxf(cb, 0.0f), 1.0f) * 255.0f);
            g_matcap_tex[idx+3] = 255u;
        }
    }
}

static void bake_metal_texture(void) {
    for (int y = 0; y < METAL_SZ; ++y) {
        for (int x = 0; x < METAL_SZ; ++x) {
            uint32_t h1 = (uint32_t)((x * 374761393u) ^ (y * 668265263u));
            h1 = (h1 ^ (h1 >> 13)) * 1274126177u;
            float grain = (float)((h1 >> 16) & 255u) / 255.0f;
            uint32_t hs = (uint32_t)(((x >> 3) * 19349663u) ^ (y * 83492791u));
            float brush = (float)((hs >> 12) & 255u) / 255.0f;
            float base = 0.24f + 0.08f * brush + 0.05f * grain;
            float r = base * 0.96f, g = base * 1.00f, b = base * 1.06f, height = 0.55f + 0.15f * brush;
            int px = x & 127, py = y & 127;
            if (px < 3 || py < 3 || px > 124 || py > 124) { r *= 0.35f; g *= 0.35f; b *= 0.38f; height = 0.12f; }
            else if (px == 3 || py == 3)                   { r *= 1.35f; g *= 1.35f; b *= 1.38f; height = 0.85f; }
            int rx = (px < 64) ? (px - 10) : (px - 118);
            int ry = (py < 64) ? (py - 10) : (py - 118);
            if (rx * rx + ry * ry <= 10) { r += 0.14f; g += 0.14f; b += 0.15f; height = 0.96f; }
            uint32_t hsc = (uint32_t)(((x + y * 3) * 2654435761u) >> 20);
            if ((hsc & 255u) > 249u) { r += 0.18f; g += 0.17f; b += 0.16f; height = 0.30f; }
            int idx = (y * METAL_SZ + x) * 4;
            g_metal_tex[idx+0] = (uint8_t)(fminf(fmaxf(r, 0.0f), 1.0f) * 255.0f);
            g_metal_tex[idx+1] = (uint8_t)(fminf(fmaxf(g, 0.0f), 1.0f) * 255.0f);
            g_metal_tex[idx+2] = (uint8_t)(fminf(fmaxf(b, 0.0f), 1.0f) * 255.0f);
            g_metal_tex[idx+3] = (uint8_t)(fminf(fmaxf(height, 0.0f), 1.0f) * 255.0f);
        }
    }
}

static void init_dust_voxels(void) {
    for (uint32_t z = 0; z < F5_DUST_DIM; ++z) {
        for (uint32_t y = 0; y < F5_DUST_DIM; ++y) {
            float h_fall = 1.0f - ((float)y / (float)F5_DUST_DIM) * 0.78f;
            for (uint32_t x = 0; x < F5_DUST_DIM; ++x) {
                float fx = (float)x * (2.0f * PI_F / 16.0f);
                float fz = (float)z * (2.0f * PI_F / 16.0f);
                float fyr = (float)y * (2.0f * PI_F / 16.0f);
                float n1 = sinf(fx + fz) * cosf(fyr - fx);
                float n2 = sinf(fx * 2.0f - fz * 2.0f + 1.3f) * 0.5f;
                float n3 = cosf(fz * 3.0f + fyr * 2.0f) * 0.25f;
                float d = fminf(fmaxf((0.42f + 0.36f * n1 + 0.20f * n2 + 0.12f * n3) * h_fall, 0.0f), 1.0f);
                uint32_t idx = vox_idx(x, y, z);
                g_dust_base[idx] = d; g_dust_r8[idx] = (uint8_t)(d * 255.0f);
            }
        }
    }
}

static void step_dust_voxels_simd(float t) {
    float epi_x = t * 3.2f + 2.2f * cosf(t * 0.75f) + 0.9f * cosf(t * 1.9f);
    float epi_z = t * 1.1f + 2.2f * sinf(t * 0.75f) + 0.9f * sinf(t * 1.9f);
    uint32_t shift_x = ((uint32_t)((int)floorf(epi_x) & 15));
    uint32_t shift_z = ((uint32_t)((int)floorf(epi_z) & 15));
    float gust = 0.80f + 0.28f * sinf(t * 1.6f);
    float bias = 0.10f * sinf(t * 2.4f);

#ifdef __wasm_simd128__
    v128_t v_gust = wasm_f32x4_splat(gust), v_bias = wasm_f32x4_splat(bias);
    v128_t v_zero = wasm_f32x4_splat(0.0f), v_one = wasm_f32x4_splat(1.0f), v_255 = wasm_f32x4_splat(255.0f);
    for (uint32_t z = 0; z < F5_DUST_DIM; ++z) {
        uint32_t sz = (z + shift_z) & DUST_MASK;
        for (uint32_t y = 0; y < F5_DUST_DIM; ++y) {
            uint32_t row_dst = (z << DUST_SHIFT_Z) | (y << DUST_SHIFT_Y);
            uint32_t row_src = (sz << DUST_SHIFT_Z) | (y << DUST_SHIFT_Y);
            for (uint32_t x = 0; x < F5_DUST_DIM; x += 4u) {
                float tmp[4] = {
                    g_dust_base[row_src | ((x + 0u + shift_x) & DUST_MASK)],
                    g_dust_base[row_src | ((x + 1u + shift_x) & DUST_MASK)],
                    g_dust_base[row_src | ((x + 2u + shift_x) & DUST_MASK)],
                    g_dust_base[row_src | ((x + 3u + shift_x) & DUST_MASK)]
                };
                v128_t v_c = wasm_f32x4_min(wasm_f32x4_max(wasm_f32x4_add(wasm_f32x4_mul(wasm_v128_load(tmp), v_gust), v_bias), v_zero), v_one);
                float out4[4];
                wasm_v128_store(out4, wasm_f32x4_mul(v_c, v_255));
                g_dust_r8[row_dst | (x + 0u)] = (uint8_t)out4[0];
                g_dust_r8[row_dst | (x + 1u)] = (uint8_t)out4[1];
                g_dust_r8[row_dst | (x + 2u)] = (uint8_t)out4[2];
                g_dust_r8[row_dst | (x + 3u)] = (uint8_t)out4[3];
            }
        }
    }
#else
    for (uint32_t z = 0; z < F5_DUST_DIM; ++z) {
        uint32_t sz = (z + shift_z) & DUST_MASK;
        for (uint32_t y = 0; y < F5_DUST_DIM; ++y) {
            uint32_t row_dst = (z << DUST_SHIFT_Z) | (y << DUST_SHIFT_Y);
            uint32_t row_src = (sz << DUST_SHIFT_Z) | (y << DUST_SHIFT_Y);
            for (uint32_t x = 0; x < F5_DUST_DIM; ++x) {
                float d = fminf(fmaxf(g_dust_base[row_src | ((x + shift_x) & DUST_MASK)] * gust + bias, 0.0f), 1.0f);
                g_dust_r8[row_dst | x] = (uint8_t)(d * 255.0f);
            }
        }
    }
#endif
}

static void pack_strand(int idx, float x0, float y0, float z0, float x1, float y1, float z1,
                        float x2, float y2, float z2, float x3, float y3, float z3,
                        float r0, float r1, float strain, float twist) {
    int o = idx * 16;
    g_carrion_strands[o+0]=x0;  g_carrion_strands[o+1]=y0;  g_carrion_strands[o+2]=z0;
    g_carrion_strands[o+3]=x1;  g_carrion_strands[o+4]=y1;  g_carrion_strands[o+5]=z1;
    g_carrion_strands[o+6]=x2;  g_carrion_strands[o+7]=y2;  g_carrion_strands[o+8]=z2;
    g_carrion_strands[o+9]=x3;  g_carrion_strands[o+10]=y3; g_carrion_strands[o+11]=z3;
    g_carrion_strands[o+12]=r0; g_carrion_strands[o+13]=r1;
    g_carrion_strands[o+14]=strain; g_carrion_strands[o+15]=twist;
}

static void pack_ubo(void) {
    float shk_x = sinf(g_f5.time * 58.0f) * g_f5.screen_shake * 0.045f;
    float shk_y = cosf(g_f5.time * 47.0f) * g_f5.screen_shake * 0.035f;
    float cy = cosf(g_f5.yaw + shk_x),   sy = sinf(g_f5.yaw + shk_x);
    float cp = cosf(g_f5.pitch + shk_y), sp = sinf(g_f5.pitch + shk_y);
    float fwd_x = sy * cp, fwd_y = sp, fwd_z = cy * cp;
    float rgt_x = cy,      rgt_y = 0.0f, rgt_z = -sy;
    float up_x  = -sy * sp, up_y = cp, up_z = -cy * sp;

    float flk1 = sinf(g_f5.time * 13.0f) * sinf(g_f5.time * 29.0f);
    float flk2 = 0.5f + 0.5f * sinf(g_f5.time * 3.1f);
    float em_flicker = (flk1 > 0.42f) ? (0.12f + 0.45f * flk2) : (0.55f + 0.45f * flk2);

    float sun_x = 0.86f, sun_y = 0.24f, sun_z = 0.44f;
    float sun_inv = 1.0f / sqrtf(sun_x * sun_x + sun_y * sun_y + sun_z * sun_z);

    g_ubo[0]  = g_f5.px;   g_ubo[1]  = g_f5.py + 1.55f; g_ubo[2]  = g_f5.pz;   g_ubo[3]  = g_f5.time;
    g_ubo[4]  = fwd_x;     g_ubo[5]  = fwd_y;           g_ubo[6]  = fwd_z;     g_ubo[7]  = g_f5.door_t;
    g_ubo[8]  = rgt_x;     g_ubo[9]  = rgt_y;           g_ubo[10] = rgt_z;     g_ubo[11] = (float)g_f5.flash_on;
    g_ubo[12] = up_x;      g_ubo[13] = up_y;            g_ubo[14] = up_z;      g_ubo[15] = em_flicker;
    g_ubo[16] = (float)g_f5.quality;
    g_ubo[17] = (g_f5.quality < 3) ? 1.0f : 0.0f;
    g_ubo[18] = (float)(g_f5.frame_idx & 1u);
    g_ubo[19] = (float)g_f5.bsp_room;
    g_ubo[20] = sun_x * sun_inv; g_ubo[21] = sun_y * sun_inv; g_ubo[22] = sun_z * sun_inv;
    g_ubo[23] = g_f5.time * 0.45f;
    g_ubo[24] = -1.2f; g_ubo[25] = 2.84f; g_ubo[26] = 1.5f; g_ubo[27] = 1.55f * em_flicker;
    g_ubo[28] = (float)g_f5.mat_mode;
    g_ubo[29] = 0.88f; g_ubo[30] = 0.65f;
    g_ubo[31] = (float)g_f5.has_revolver * 2.0f + g_f5.gun_recoil;

    g_gun_state[0] = g_f5.bx; g_gun_state[1] = g_f5.by; g_gun_state[2] = g_f5.bz; g_gun_state[3] = g_f5.blife;
    g_gun_state[4] = g_f5.cyl_angle; g_gun_state[5] = g_f5.gun_recoil;
    g_gun_state[6] = (float)g_f5.has_revolver; g_gun_state[7] = g_f5.yaw;

    CarrionGraph *g = &g_f5.g;
    float t = g_f5.time;
    float fan_ang = t * 3.6f;
    float pend_ang = sinf(t * 2.15f) * 0.58f;
    float pend_x = sinf(pend_ang) * 0.65f;
    float pend_y = 3.15f - cosf(pend_ang) * 0.62f;
    float pend_z = 21.0f;
    float shrink = 1.0f - g_f5.dissolve_t * 0.78f;

    g_carrion_state[0]  = g->x[0]; g_carrion_state[1] = g->y[0]; g_carrion_state[2] = g->z[0];
    g_carrion_state[3]  = (float)C_STRAND_CNT;
    g_carrion_state[4]  = (float)g_f5.c_state;
    g_carrion_state[5]  = (float)g_f5.c_hp;
    g_carrion_state[6]  = g_f5.hit_flash;
    g_carrion_state[7]  = g_f5.death_flash;
    g_carrion_state[8]  = g_f5.door2_t;
    g_carrion_state[9]  = fan_ang;
    g_carrion_state[10] = pend_x; g_carrion_state[11] = pend_y; g_carrion_state[12] = pend_z;
    g_carrion_state[13] = g_f5.screen_shake;
    g_carrion_state[14] = g_f5.dissolve_t;
    g_carrion_state[15] = (float)g_f5.respawns;

    /* Pack 12 Core Meat Bulbs with VoxelFlow deform & bend! */
    for (int i = 0; i < C_CORE_CNT; ++i) {
        int o = i * 8;
        float r = ((i == 0) ? 0.34f : (0.19f + 0.05f * (float)(i % 3))) * shrink;
        g_carrion_nodes[o+0] = g->x[i]; g_carrion_nodes[o+1] = g->y[i]; g_carrion_nodes[o+2] = g->z[i];
        g_carrion_nodes[o+3] = r;
        g_carrion_nodes[o+4] = g->deform[i];
        g_carrion_nodes[o+5] = g->bend_x[i];
        g_carrion_nodes[o+6] = g->bend_z[i];
        g_carrion_nodes[o+7] = g_f5.hit_flash;
    }

    /* Pack 28 Twisted Fibrous Muscle Strands:
     *   [0..11]  = 12 XPBD Crawling Tentacles (from 5-node chains)
     *   [12..23] = 12 Thick Interwoven Core Muscle Bundles bridging core nodes
     *   [24..27] = 4 Thin Taut Tendon Webs stretching between tentacles & core! */
    for (int k = 0; k < C_TENT_CNT; ++k) {
        int b = C_CORE_CNT + k * C_TENT_SEGS;
        pack_strand(k,
            g->x[b+0], g->y[b+0], g->z[b+0],
            g->x[b+1], g->y[b+1], g->z[b+1],
            g->x[b+3], g->y[b+3], g->z[b+3],
            g->x[b+4], g->y[b+4], g->z[b+4],
            0.138f * shrink, 0.028f * shrink, g->strain[k], 7.0f + (float)(k % 3) * 2.0f);
    }
    for (int i = 0; i < 12; ++i) {
        int a = i;
        int b = (i + 3) % C_CORE_CNT;
        float mx = 0.5f * (g->x[a] + g->x[b]);
        float my = 0.5f * (g->y[a] + g->y[b]);
        float mz = 0.5f * (g->z[a] + g->z[b]);
        float bow = 0.18f * sinf((float)i * 1.7f + t * 4.0f);
        pack_strand(12 + i,
            g->x[a], g->y[a], g->z[a],
            mx + bow, my + 0.12f, mz - bow,
            mx - bow, my - 0.08f, mz + bow,
            g->x[b], g->y[b], g->z[b],
            0.125f * shrink, 0.115f * shrink, 1.15f + fabsf(g->deform[a]) * 1.6f, 9.0f);
    }
    for (int w = 0; w < 4; ++w) {
        int t1 = C_CORE_CNT + (w * 3) * C_TENT_SEGS + 2;
        int t2 = C_CORE_CNT + ((w * 3 + 1) % C_TENT_CNT) * C_TENT_SEGS + 3;
        float mx = 0.5f * (g->x[t1] + g->x[t2]);
        float my = 0.5f * (g->y[t1] + g->y[t2]) - 0.14f;
        float mz = 0.5f * (g->z[t1] + g->z[t2]);
        pack_strand(24 + w,
            g->x[t1], g->y[t1], g->z[t1],
            mx, my, mz, mx, my, mz,
            g->x[t2], g->y[t2], g->z[t2],
            0.036f * shrink, 0.028f * shrink, 1.75f, 12.0f);
    }

    g_hl_state[0]  = g_f5.door3_t;
    g_hl_state[1]  = g_f5.elev_y;
    g_hl_state[2]  = (float)g_f5.elev_state;
    g_hl_state[3]  = (float)g_f5.hl_phase;
    g_hl_state[4]  = g_f5.rotor_speed;
    g_hl_state[5]  = g_f5.rotor_angle;
    g_hl_state[6]  = g_f5.cart_x; g_hl_state[7] = g_f5.cart_y; g_hl_state[8] = g_f5.cart_z;
    g_hl_state[9]  = g_f5.beam_power;
    g_hl_state[10] = g_f5.bh_radius;
    g_hl_state[11] = g_f5.blackout;
    g_hl_state[12] = (float)g_f5.prompt_id;
    g_hl_state[13] = g_f5.elev_door_exit;
    g_hl_state[14] = g_f5.cascade_flash;
    g_hl_state[15] = g_f5.suck_pull;

    for (int i = 0; i < CARRION_BEAMS; ++i) {
        const SteelBeam *b = &g_f5.beams[i];
        int o = i * 8;
        g_carrion_beams[o+0]=b->px; g_carrion_beams[o+1]=b->py; g_carrion_beams[o+2]=b->pz;
        g_carrion_beams[o+3]=b->rx; g_carrion_beams[o+4]=b->ry; g_carrion_beams[o+5]=b->rz;
        g_carrion_beams[o+6]=0.10f; g_carrion_beams[o+7]=0.85f;
    }
}

void floor5_init(void) {
    memset(&g_f5, 0, sizeof(g_f5));
    g_f5.px = -0.65f; g_f5.py = 0.0f; g_f5.pz = -4.5f;
    g_f5.on_ground = 1;
    g_f5.yaw = 0.24f; g_f5.pitch = -0.02f;
    g_f5.quality = 2;
    g_f5.flash_on = 1;
    g_f5.mat_mode = 2;
    bake_matcap_texture();
    bake_metal_texture();
    init_dust_voxels();
    floor5_reset_carrion();
    reset_hl_chamber(0);
    pack_ubo();
}

void floor5_set_slide(int slide) {
    if (slide < 0) slide = 0;
    if (slide > 3) slide = 3;
    g_f5.slide = slide;
    g_f5.door_target  = (slide >= 1) ? 1.0f : 0.0f;
    g_f5.door2_target = (slide >= 2) ? 1.0f : 0.0f;
    g_f5.door3_target = (slide >= 3) ? 1.0f : 0.0f;
}

void floor5_change_quality(int delta) {
    g_f5.quality += delta;
    if (g_f5.quality < 0) g_f5.quality = 0;
    if (g_f5.quality > 3) g_f5.quality = 3;
}

void floor5_toggle_flash(void)   { g_f5.flash_on = !g_f5.flash_on; }
void floor5_cycle_mat_mode(void) { g_f5.mat_mode = (g_f5.mat_mode + 1) % 3; }

void floor5_fire(void) {
    if (g_f5.prompt_id == 1 || g_f5.prompt_id == 2) { floor5_interact(); return; }
    if (g_f5.has_revolver && g_f5.gun_recoil < 0.25f) {
        g_f5.gun_recoil = 1.0f;
        g_f5.cyl_target += PI_F / 3.0f;
        float cy = cosf(g_f5.yaw),   sy = sinf(g_f5.yaw);
        float cp = cosf(g_f5.pitch), sp = sinf(g_f5.pitch);
        float fx = sy * cp, fy = sp, fz = cy * cp;
        float rx = cy, rz = -sy;
        g_f5.bx = g_f5.px + rx * 0.20f + fx * 0.65f;
        g_f5.by = g_f5.py + 1.40f + fy * 0.65f;
        g_f5.bz = g_f5.pz + rz * 0.20f + fz * 0.65f;
        g_f5.bvx = fx * 30.0f; g_f5.bvy = fy * 30.0f; g_f5.bvz = fz * 30.0f;
        g_f5.blife = 0.75f;
    } else if (!g_f5.has_revolver) {
        g_f5.flash_on = !g_f5.flash_on;
    }
}

void floor5_step(float dt, uint32_t keys, float mouse_dx, float mouse_dy) {
    g_f5.time += dt;
    if (g_f5.screen_shake > 0.0f) g_f5.screen_shake = fmaxf(0.0f, g_f5.screen_shake - dt * 2.5f);
    g_f5.frame_idx++;
    g_f5.door_t  += (g_f5.door_target  - g_f5.door_t)  * (dt * 4.5f);
    g_f5.door2_t += (g_f5.door2_target - g_f5.door2_t) * (dt * 4.5f);
    g_f5.cyl_angle += (g_f5.cyl_target - g_f5.cyl_angle) * (dt * 14.0f);
    if (g_f5.gun_recoil > 0.0f) {
        g_f5.gun_recoil -= dt * 3.8f;
        if (g_f5.gun_recoil < 0.0f) g_f5.gun_recoil = 0.0f;
    }

    if (g_f5.blife > 0.0f) {
        g_f5.blife -= dt;
        g_f5.bx += g_f5.bvx * dt; g_f5.by += g_f5.bvy * dt; g_f5.bz += g_f5.bvz * dt;
        float bw = (g_f5.bz > 15.4f) ? 2.4f : ((g_f5.bz > 6.0f) ? 3.15f : 2.45f);
        if (fabsf(g_f5.bx) > bw || g_f5.by < 0.05f || g_f5.by > 3.18f || g_f5.bz < -5.95f || g_f5.bz > 27.9f) {
            g_f5.bvx = g_f5.bvy = g_f5.bvz = 0.0f;
            if (g_f5.blife > 0.22f) g_f5.blife = 0.22f;
        }
    }

    if (keys & KEY_LEFT)  g_f5.yaw -= 2.0f * dt;
    if (keys & KEY_RIGHT) g_f5.yaw += 2.0f * dt;
    if (keys & KEY_UP)    g_f5.pitch += 1.4f * dt;
    if (keys & KEY_DOWN)  g_f5.pitch -= 1.4f * dt;
    g_f5.yaw   += mouse_dx * 0.0032f;
    g_f5.pitch -= mouse_dy * 0.0032f;
    g_f5.pitch = fminf(fmaxf(g_f5.pitch, -1.15f), 1.15f);

    float spd = 3.7f * dt;
    float fx = sinf(g_f5.yaw), fz = cosf(g_f5.yaw), rx = fz, rz = -fx;
    float nx = g_f5.px, nz = g_f5.pz;
    if (keys & KEY_W) { nx += fx * spd; nz += fz * spd; }
    if (keys & KEY_S) { nx -= fx * spd; nz -= fz * spd; }
    if (keys & KEY_D) { nx += rx * spd; nz += rz * spd; }
    if (keys & KEY_A) { nx -= rx * spd; nz -= rz * spd; }

    if ((keys & KEY_JUMP) && g_f5.on_ground) { g_f5.vy = 5.6f; g_f5.on_ground = 0; }
    g_f5.vy -= 14.5f * dt;
    g_f5.py += g_f5.vy * dt;

    float max_z = (g_f5.elev_state == 3 && g_f5.elev_door_exit > 0.5f) ? 45.8f
                : ((g_f5.door3_t > 0.65f) ? 31.0f
                : ((g_f5.door2_t > 0.65f) ? 27.4f
                : ((g_f5.door_t  > 0.65f) ? 14.7f : 5.35f)));
    float min_z = (g_f5.elev_state == 3) ? 28.5f : -5.35f;
    float max_x = (nz > 31.5f) ? 5.85f : ((nz > 28.0f) ? 1.32f : ((nz > 15.4f) ? 2.02f : ((nz > 6.1f) ? 2.75f : 2.05f)));
    nx = fminf(fmaxf(nx, -max_x), max_x);
    nz = fminf(fmaxf(nz, min_z), max_z);

    const float rad = 0.32f;
    float floor_h = (nz > 31.5f) ? -22.0f : ((nz > 28.0f) ? g_f5.elev_y : 0.0f);
    /* Left-wall Ramp & Upper Control Catwalk in Half-Life Test Chamber! */
    if (nz > 31.5f && nx < -3.55f) {
        if (nx < -4.05f && nz >= 33.4f && nz <= 39.6f) {
            float u = fminf(fmaxf((nz - 33.5f) / 6.0f, 0.0f), 1.0f);
            float ry = -22.0f + u * 3.6f;
            if (g_f5.py >= ry - 0.65f) floor_h = ry;
        } else if (nz > 39.4f && nz <= 43.2f && g_f5.py >= -19.2f) {
            floor_h = -18.4f;
        }
    }
    for (int i = 0; i < F5_BOX_CNT; ++i) {
        float x0 = g_box_minx[i] - rad, x1 = g_box_maxx[i] + rad;
        float z0 = g_box_minz[i] - rad, z1 = g_box_maxz[i] + rad;
        if (nx > x0 && nx < x1 && nz > z0 && nz < z1) {
            if (g_f5.py >= g_box_topy[i] - 0.25f) {
                if (g_box_topy[i] > floor_h) floor_h = g_box_topy[i];
            } else {
                float dx_l = nx - x0, dx_r = x1 - nx, dz_b = nz - z0, dz_f = z1 - nz;
                if (fminf(dx_l, dx_r) < fminf(dz_b, dz_f)) nx = (dx_l < dx_r) ? x0 : x1;
                else                                       nz = (dz_b < dz_f) ? z0 : z1;
            }
        }
    }

    if (g_f5.py <= floor_h) { g_f5.py = floor_h; g_f5.vy = 0.0f; g_f5.on_ground = 1; }
    else                    { g_f5.on_ground = 0; }

    g_f5.px = nx; g_f5.pz = nz;
    g_f5.bsp_room = (g_f5.pz > 28.0f) ? 3 : ((g_f5.pz > 15.35f) ? 2 : ((g_f5.pz > 5.9f) ? 1 : 0));

    if (!g_f5.has_revolver) {
        float dx = g_f5.px - 0.0f, dz = g_f5.pz - 11.2f;
        if (dx * dx + dz * dz < 1.75f * 1.75f) {
            g_f5.has_revolver = 1;
            g_f5.gun_recoil = 0.55f;
            g_f5.cyl_target += PI_F * 2.0f;
        }
    }

    if (g_f5.bsp_room == 0) step_dust_voxels_simd(g_f5.time);
    if (g_f5.bsp_room == 2 || g_f5.slide == 2) step_carrion(dt);
    if (g_f5.bsp_room == 3 || g_f5.slide >= 3) step_hl_chamber(dt);
    pack_ubo();
}

int            floor5_get_quality(void)        { return g_f5.quality; }
int            floor5_get_flash_on(void)       { return g_f5.flash_on; }
int            floor5_get_bsp_room(void)       { return g_f5.bsp_room; }
int            floor5_get_mat_mode(void)       { return g_f5.mat_mode; }
int            floor5_get_has_shotgun(void)    { return g_f5.has_revolver; }
float         *floor5_get_ubo(void)            { return g_ubo; }
float         *floor5_get_gun_state(void)      { return g_gun_state; }
const float   *floor5_get_mesh(void)           { return g_f5_mesh; }
const int32_t *floor5_get_mesh_meta(void)      { return g_mesh_meta; }
uint8_t       *floor5_get_dust_vox(void)       { return g_dust_r8; }
uint8_t       *floor5_get_metal_tex(void)      { return g_metal_tex; }
uint8_t       *floor5_get_matcap_tex(void)     { return g_matcap_tex; }
float         *floor5_get_carrion_state(void)  { return g_carrion_state; }
float         *floor5_get_carrion_blobs(void)  { return g_carrion_nodes; }   /* 12 core nodes (96 floats) */
float         *floor5_get_carrion_tents(void)  { return g_carrion_strands; } /* 28 muscle strands (448 floats) */
float         *floor5_get_carrion_beams(void)  { return g_carrion_beams; }

float         *floor5_get_hl_state(void)       { return g_hl_state; }
