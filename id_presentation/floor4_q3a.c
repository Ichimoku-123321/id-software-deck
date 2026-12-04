/*
 * floor4_q3a.c — Этаж 4 [4.1..4.5]: Quake III Arena (1999)
 * Cosmic Q3DM17-inspired arena, quadratic Bezier arches, always-active spawn checkpoint,
 * jump pads with visible 3D parabolic arcs, rotating medkits/ammo/BFG cells,
 * 3D Shotgun (8-pellet cone + recoil), smart lead-targeting AI bots (mortal player!),
 * and slow, devastating BFG2000 that ionizes everything (including launching player's
 * visible ragdoll corpse if fired at feet!).
 */

#include "id_common.h"

static float g_zbuf4[FB_W * FB_H];

typedef struct { float x, y, z; } V3;
typedef struct { float x, y, z, u, v; } Vt3;
typedef struct {
    V3 a, b, c;
    uint32_t color;
    uint8_t  emissive; /* 1 = ignore lighting (glowing pads/BFG/trails) */
} Tri4;

#define MAX_TRIS4 2600
static Tri4 g_tris4[MAX_TRIS4];
static int  g_tri4_cnt = 0;

/* Floating Q3DM17 Space Platforms */
typedef struct { float x0, x1, z0, z1, y, thick; uint32_t col; } Plat4;
static const Plat4 g_plats[3] = {
    { -7.5f,  7.5f, -7.5f,  7.5f, 0.0f, 0.6f, 0xFF564A42u }, /* 0: Main Arena Deck */
    { -5.0f,  5.0f,  9.0f, 15.5f, 4.2f, 0.6f, 0xFF604E42u }, /* 1: Upper BFG Deck */
    {-14.5f, -9.0f, -3.5f,  3.5f, 2.4f, 0.6f, 0xFF445260u }, /* 2: West Medkit Deck */
};

/* Jump Pads */
typedef struct { float x, y, z, vx, vy, vz; } JumpPad4;
static const JumpPad4 g_pads[3] = {
    {  0.0f, 0.05f,  6.0f,  0.0f, 11.4f,  6.2f }, /* Main -> Upper BFG Deck */
    { -6.0f, 0.05f,  0.0f, -6.2f,  9.2f,  0.0f }, /* Main -> West Medkit Deck */
    {-10.2f, 2.45f,  0.0f,  6.4f,  7.4f,  0.0f }, /* West -> Main Deck */
};

/* Pickups: 0=Medkit (+25HP), 1=Shotgun Shells (+8), 2=BFG Cells (+2) */
#define NUM_PICKUPS 6
typedef struct {
    float x, y, z;
    int   kind;
    int   active;
    float respawn_t;
} Pickup4;

/* AI Bots */
#define NUM_BOTS 2
typedef struct {
    float x, y, z, vx, vy, vz, yaw;
    int   hp, alive;
    float respawn_t, fire_cd, jump_cd, hit_flash;
    uint32_t color;
} Bot4;

/* Projectiles: 0=Bot Plasma, 1=BFG2000 Slow Ionizer Orb */
#define MAX_PROJ4 20
typedef struct {
    float x, y, z, vx, vy, vz;
    int   kind;
    int   from_player;
    float life;
} Proj4;

/* Shotgun 3D Pellet Tracers */
#define MAX_TRACERS 16
typedef struct {
    V3 a, b;
    float life;
} Tracer4;

/* Flying Gibs & Player Ragdoll Corpse (visible from checkpoint after BFG self-ionization!) */
#define MAX_GIBS4 48
typedef struct {
    float x, y, z, vx, vy, vz, ry;
    float sx, sy, sz;
    uint32_t color;
    float life;
} Gib4;

typedef struct {
    int   active;
    float x, y, z, vx, vy, vz, rot;
    float life;
} Corpse4;

/* Expanding BFG2000 Shockwave */
typedef struct {
    int   active;
    float x, y, z, radius, max_radius, life;
} Shockwave4;

typedef struct {
    int   slide;        /* 0..4 ([4.1]..[4.5]) */
    float time;
    float px, py, pz;
    float vx, vy, vz;
    int   on_ground;
    float yaw, pitch;
    int   hp;
    int   shells;
    int   bfg_cells;
    int   frags;
    int   deaths;
    float fire_cd;
    float gun_kick;
    float dmg_flash;
    float pickup_flash;
    float bfg_flash;
    uint32_t rng;
} Floor4State;

static Floor4State g_f4;
static Pickup4     g_pickups[NUM_PICKUPS];
static Bot4        g_bots[NUM_BOTS];
static Proj4       g_projs[MAX_PROJ4];
static Tracer4     g_tracers[MAX_TRACERS];
static Gib4        g_gibs4[MAX_GIBS4];
static Corpse4     g_corpse;
static Shockwave4  g_wave;

static float frand4(void) {
    g_f4.rng = g_f4.rng * 1664525u + 1013904223u;
    return (float)((g_f4.rng >> 8) & 0xFFFFu) / 65535.0f;
}

static inline V3 v3s(V3 a, V3 b) { return (V3){a.x - b.x, a.y - b.y, a.z - b.z}; }
static inline V3 v3x(V3 a, V3 b) {
    return (V3){ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
static inline float v3d(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 v3n(V3 v) {
    float l = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    return (l < 1e-6f) ? (V3){0, 1, 0} : (V3){v.x / l, v.y / l, v.z / l};
}

static void push_tri4(V3 a, V3 b, V3 c, uint32_t col, uint8_t em) {
    if (g_tri4_cnt < MAX_TRIS4) g_tris4[g_tri4_cnt++] = (Tri4){ a, b, c, col, em };
}

static void push_quad4(V3 a, V3 b, V3 c, V3 d, uint32_t col, uint8_t em) {
    push_tri4(a, b, c, col, em);
    push_tri4(a, c, d, col, em);
}

static void push_box4(V3 center, V3 half, float yaw, uint32_t col, uint8_t em) {
    float ca = cosf(yaw), sa = sinf(yaw);
    V3 v[8];
    const float sx[8] = {-1, 1, 1,-1,-1, 1, 1,-1};
    const float sy[8] = {-1,-1, 1, 1,-1,-1, 1, 1};
    const float sz[8] = {-1,-1,-1,-1, 1, 1, 1, 1};
    for (int i = 0; i < 8; ++i) {
        float lx = sx[i] * half.x, ly = sy[i] * half.y, lz = sz[i] * half.z;
        v[i] = (V3){ center.x + lx * ca - lz * sa, center.y + ly, center.z + lx * sa + lz * ca };
    }
    push_quad4(v[0], v[3], v[2], v[1], col, em);
    push_quad4(v[4], v[5], v[6], v[7], col, em);
    push_quad4(v[0], v[4], v[7], v[3], col, em);
    push_quad4(v[1], v[2], v[6], v[5], col, em);
    push_quad4(v[3], v[7], v[6], v[2], col, em);
    push_quad4(v[0], v[1], v[5], v[4], col, em);
}

/* Quadratic Bezier Arch Builder: B(t) = (1-t)^2 P0 + 2(1-t)t P1 + t^2 P2 */
static void push_bezier_arch(V3 p0, V3 p1, V3 p2, float width, float thick, int segs, uint32_t col) {
    V3 prev = p0;
    for (int i = 1; i <= segs; ++i) {
        float t = (float)i / (float)segs;
        float omt = 1.0f - t;
        V3 cur = {
            omt * omt * p0.x + 2.0f * omt * t * p1.x + t * t * p2.x,
            omt * omt * p0.y + 2.0f * omt * t * p1.y + t * t * p2.y,
            omt * omt * p0.z + 2.0f * omt * t * p1.z + t * t * p2.z
        };
        V3 mid = { (prev.x + cur.x) * 0.5f, (prev.y + cur.y) * 0.5f, (prev.z + cur.z) * 0.5f };
        V3 dir = v3s(cur, prev);
        float len = sqrtf(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
        /* Build clean prism segment along curve */
        float hx = width * 0.5f;
        float hy = thick * 0.5f;
        float hz = (len * 0.52f > 0.25f) ? (len * 0.52f) : 0.25f;
        push_box4(mid, (V3){hx, hy, hz}, atan2f(dir.x, dir.z), col, 0);
        prev = cur;
    }
}

/* Chunky low-poly Octahedron/Sphere (for BFG2000 orb & shockwave!) */
static void push_octa_sphere(V3 c, float r, float rot, uint32_t col, uint8_t em) {
    float ca = cosf(rot), sa = sinf(rot);
    V3 top = { c.x, c.y + r, c.z }, bot = { c.x, c.y - r, c.z };
    V3 ring[4];
    for (int i = 0; i < 4; ++i) {
        float a = rot + (float)i * (PI_F * 0.5f);
        ring[i] = (V3){ c.x + cosf(a) * r, c.y, c.z + sinf(a) * r };
    }
    (void)ca; (void)sa;
    for (int i = 0; i < 4; ++i) {
        int j = (i + 1) & 3;
        push_tri4(top, ring[i], ring[j], col, em);
        push_tri4(bot, ring[j], ring[i], shade_color(col, 0.8f), em);
    }
}

/* --- Spawning & Respawn --- */
static void spawn_gibs4(float x, float y, float z, uint32_t col, int count) {
    int n = 0;
    for (int i = 0; i < MAX_GIBS4 && n < count; ++i) {
        if (g_gibs4[i].life <= 0.0f) {
            float a = frand4() * 2.0f * PI_F;
            float spd = 2.5f + frand4() * 6.5f;
            g_gibs4[i] = (Gib4){
                x, y + 0.7f, z, cosf(a) * spd, 4.5f + frand4() * 5.5f, sinf(a) * spd,
                frand4() * 6.0f, 0.14f, 0.14f, 0.14f, col, 2.2f
            };
            n++;
        }
    }
}

static void respawn_player_at_checkpoint(int drop_corpse, float blast_vx, float blast_vy, float blast_vz) {
    if (drop_corpse) {
        g_corpse = (Corpse4){
            1, g_f4.px, g_f4.py + 0.6f, g_f4.pz,
            blast_vx, blast_vy, blast_vz, g_f4.yaw, 7.0f
        };
        spawn_gibs4(g_f4.px, g_f4.py, g_f4.pz, rgba(80, 255, 130, 255), 14);
        g_f4.deaths++;
        g_f4.dmg_flash = 0.55f;
    }
    /* Always respawn cleanly on the glowing Spawn Checkpoint Pad! */
    g_f4.px = 0.0f; g_f4.py = 0.2f; g_f4.pz = -4.8f;
    g_f4.vx = g_f4.vy = g_f4.vz = 0.0f;
    g_f4.yaw = 0.0f; g_f4.pitch = 0.05f;
    g_f4.on_ground = 1;
    g_f4.hp = 100;
    if (g_f4.shells < 12) g_f4.shells = 12;
    if (g_f4.bfg_cells < 4) g_f4.bfg_cells = 4;
}

static float get_q3_floor_y(float x, float z, float cur_y) {
    for (int i = 0; i < 3; ++i) {
        if (x >= g_plats[i].x0 && x <= g_plats[i].x1 &&
            z >= g_plats[i].z0 && z <= g_plats[i].z1 &&
            cur_y >= g_plats[i].y - 0.8f) {
            return g_plats[i].y;
        }
    }
    return -100.0f; /* Space void! */
}

/* --- BFG2000 Detonation: Ionizes EVERYTHING in radius! --- */
static void detonate_bfg2000(float bx, float by, float bz) {
    g_wave = (Shockwave4){ 1, bx, by, bz, 0.5f, 7.5f, 0.55f };
    g_f4.bfg_flash = 0.28f;
    spawn_gibs4(bx, by, bz, rgba(60, 255, 110, 255), 16);

    /* Ionize every bot in radius! */
    for (int i = 0; i < NUM_BOTS; ++i) {
        if (!g_bots[i].alive) continue;
        float dx = g_bots[i].x - bx, dy = (g_bots[i].y + 0.9f) - by, dz = g_bots[i].z - bz;
        float d = sqrtf(dx * dx + dy * dy + dz * dz);
        if (d < 7.8f) {
            g_bots[i].alive = 0;
            g_bots[i].respawn_t = 2.4f;
            g_f4.frags++;
            spawn_gibs4(g_bots[i].x, g_bots[i].y, g_bots[i].z, rgba(70, 255, 130, 255), 14);
        }
    }

    /* Self-ionization! If player shot BFG at feet -> launches visible corpse & respawns at checkpoint! */
    float pdx = g_f4.px - bx, pdy = (g_f4.py + 0.8f) - by, pdz = g_f4.pz - bz;
    float pd = sqrtf(pdx * pdx + pdy * pdy + pdz * pdz);
    if (pd < 4.2f) {
        float inv = 1.0f / (pd + 0.2f);
        respawn_player_at_checkpoint(1, pdx * inv * 9.0f, 11.5f, pdz * inv * 9.0f);
    }
}

void floor4_fire(void) {
    if (g_f4.slide < 2 || g_f4.fire_cd > 0.0f) return;

    float cy = cosf(g_f4.yaw),   sy = sinf(g_f4.yaw);
    float cp = cosf(g_f4.pitch), sp = sinf(g_f4.pitch);
    V3 fwd = { sy * cp, sp, cy * cp };
    V3 rgt = { cy, 0.0f, -sy };
    V3 up  = v3x(fwd, rgt);
    V3 eye = { g_f4.px, g_f4.py + 1.55f, g_f4.pz };

    if (g_f4.slide <= 3) {
        /* === 3D SHOTGUN: 8-pellet vector spread cone + recoil impulse! === */
        if (g_f4.shells <= 0) return;
        g_f4.shells--;
        g_f4.fire_cd = 0.55f;
        g_f4.gun_kick = 1.0f;

        /* Physical recoil impulse backward */
        g_f4.vx -= fwd.x * 2.8f;
        g_f4.vz -= fwd.z * 2.8f;

        for (int p = 0; p < 8; ++p) {
            float sx = (frand4() - 0.5f) * 0.16f;
            float sy_off = (frand4() - 0.5f) * 0.12f;
            V3 dir = v3n((V3){ fwd.x + rgt.x * sx + up.x * sy_off,
                               fwd.y + rgt.y * sx + up.y * sy_off,
                               fwd.z + rgt.z * sx + up.z * sy_off });
            float best_t = 22.0f;
            int hit_bot = -1;
            for (int b = 0; b < NUM_BOTS; ++b) {
                if (!g_bots[b].alive) continue;
                V3 to_b = { g_bots[b].x - eye.x, (g_bots[b].y + 0.95f) - eye.y, g_bots[b].z - eye.z };
                float proj = v3d(to_b, dir);
                if (proj <= 0.2f || proj >= best_t) continue;
                V3 closest = { dir.x * proj - to_b.x, dir.y * proj - to_b.y, dir.z * proj - to_b.z };
                if (v3d(closest, closest) < 0.72f) { best_t = proj; hit_bot = b; }
            }
            if (hit_bot >= 0) {
                g_bots[hit_bot].hp -= 18;
                g_bots[hit_bot].hit_flash = 0.12f;
                g_bots[hit_bot].vx += dir.x * 3.0f;
                g_bots[hit_bot].vz += dir.z * 3.0f;
                g_bots[hit_bot].vy += 1.2f;
                if (g_bots[hit_bot].hp <= 0) {
                    g_bots[hit_bot].alive = 0;
                    g_bots[hit_bot].respawn_t = 2.6f;
                    g_f4.frags++;
                    spawn_gibs4(g_bots[hit_bot].x, g_bots[hit_bot].y, g_bots[hit_bot].z, g_bots[hit_bot].color, 12);
                }
            }
            /* Save visible 3D pellet tracer */
            for (int t = 0; t < MAX_TRACERS; ++t) {
                if (g_tracers[t].life <= 0.0f) {
                    g_tracers[t] = (Tracer4){
                        { eye.x + rgt.x * 0.22f, eye.y - 0.16f, eye.z + rgt.z * 0.22f },
                        { eye.x + dir.x * best_t, eye.y + dir.y * best_t, eye.z + dir.z * best_t },
                        0.16f
                    };
                    break;
                }
            }
        }
    } else {
        /* === BFG2000: Slow, massive green plasma orb! === */
        if (g_f4.bfg_cells <= 0) return;
        g_f4.bfg_cells--;
        g_f4.fire_cd = 1.15f;
        g_f4.gun_kick = 1.5f;
        g_f4.vx -= fwd.x * 4.2f;
        g_f4.vz -= fwd.z * 4.2f;

        for (int i = 0; i < MAX_PROJ4; ++i) {
            if (g_projs[i].life <= 0.0f) {
                g_projs[i] = (Proj4){
                    eye.x + fwd.x * 0.8f, eye.y - 0.15f + fwd.y * 0.8f, eye.z + fwd.z * 0.8f,
                    fwd.x * 7.2f, fwd.y * 7.2f, fwd.z * 7.2f,
                    1, 1, 4.5f
                };
                break;
            }
        }
    }
}

/* --- Build Floor 4 Cosmic Q3DM17 Scene --- */
static void build_q3a_scene(void) {
    g_tri4_cnt = 0;

    /* 1. Floating Space Platforms */
    for (int i = 0; i < 3; ++i) {
        const Plat4 *p = &g_plats[i];
        V3 c = { (p->x0 + p->x1) * 0.5f, p->y - p->thick * 0.5f, (p->z0 + p->z1) * 0.5f };
        V3 h = { (p->x1 - p->x0) * 0.5f, p->thick * 0.5f, (p->z1 - p->z0) * 0.5f };
        push_box4(c, h, 0.0f, p->col, 0);
        /* Neon rim accent */
        push_box4((V3){c.x, p->y - 0.04f, p->z0 + 0.08f}, (V3){h.x, 0.05f, 0.08f}, 0.0f, rgba(255, 165, 30, 255), 1);
        push_box4((V3){c.x, p->y - 0.04f, p->z1 - 0.08f}, (V3){h.x, 0.05f, 0.08f}, 0.0f, rgba(255, 165, 30, 255), 1);
    }

    /* 2. Always-visible Glowing Spawn Checkpoint Pad at (0, 0, -4.8) */
    push_box4((V3){0.0f, 0.04f, -4.8f}, (V3){1.25f, 0.05f, 1.25f}, g_f4.time * 0.6f, rgba(0, 229, 255, 255), 1);
    push_box4((V3){0.0f, 0.08f, -4.8f}, (V3){0.75f, 0.04f, 0.75f}, -g_f4.time * 0.9f, rgba(160, 250, 255, 255), 1);

    /* 3. Quadratic Bezier Arches (signature Q3A curves!) */
    int bez_segs = (g_f4.slide == 0) ? 7 : 8;
    push_bezier_arch((V3){-7.0f, 0.0f,  2.5f}, (V3){ 0.0f, 8.8f,  2.5f}, (V3){ 7.0f, 0.0f,  2.5f}, 0.55f, 0.45f, bez_segs, rgba(175, 130, 75, 255));
    push_bezier_arch((V3){-7.0f, 0.0f, -2.5f}, (V3){ 0.0f, 8.8f, -2.5f}, (V3){ 7.0f, 0.0f, -2.5f}, 0.55f, 0.45f, bez_segs, rgba(175, 130, 75, 255));
    push_bezier_arch((V3){-4.6f, 4.2f, 14.5f}, (V3){ 0.0f, 9.6f, 14.5f}, (V3){ 4.6f, 4.2f, 14.5f}, 0.45f, 0.40f, bez_segs, rgba(195, 140, 70, 255));

    /* 4. Jump Pads + Visible 3D Parabolic Trajectory Arcs (on [4.2+]) */
    for (int i = 0; i < 3; ++i) {
        uint32_t jcol = (g_f4.slide >= 1) ? rgba(255, 200, 40, 255) : rgba(90, 80, 70, 255);
        push_box4((V3){g_pads[i].x, g_pads[i].y, g_pads[i].z}, (V3){1.0f, 0.08f, 1.0f}, 0.0f, jcol, g_f4.slide >= 1);
        if (g_f4.slide >= 1) {
            /* Glowing parabolic dots r(t) = r0 + v0*t + 0.5*g*t^2! */
            for (int k = 1; k <= 7; ++k) {
                float t = (float)k * 0.16f + fmodf(g_f4.time * 0.4f, 0.16f);
                float ax = g_pads[i].x + g_pads[i].vx * t;
                float ay = g_pads[i].y + g_pads[i].vy * t - 0.5f * 15.0f * t * t;
                float az = g_pads[i].z + g_pads[i].vz * t;
                if (ay > -1.0f) {
                    push_box4((V3){ax, ay, az}, (V3){0.11f, 0.11f, 0.11f}, g_f4.time * 2.0f, rgba(255, 225, 80, 255), 1);
                }
            }
        }
    }

    /* 5. Classic Q3A Rotating Pickups (Medkits, Shells, BFG Cells) */
    for (int i = 0; i < NUM_PICKUPS; ++i) {
        if (!g_pickups[i].active) continue;
        float bob = sinf(g_f4.time * 3.5f + (float)i) * 0.15f;
        V3 pos = { g_pickups[i].x, g_pickups[i].y + 0.55f + bob, g_pickups[i].z };
        if (g_pickups[i].kind == 0) {
            /* Medkit: white box + green cross */
            push_box4(pos, (V3){0.35f, 0.25f, 0.35f}, g_f4.time * 2.0f, rgba(235, 245, 255, 255), 0);
            push_box4((V3){pos.x, pos.y + 0.28f, pos.z}, (V3){0.22f, 0.06f, 0.08f}, g_f4.time * 2.0f, rgba(40, 240, 120, 255), 1);
            push_box4((V3){pos.x, pos.y + 0.28f, pos.z}, (V3){0.08f, 0.06f, 0.22f}, g_f4.time * 2.0f, rgba(40, 240, 120, 255), 1);
        } else if (g_pickups[i].kind == 1) {
            /* Shotgun Shells: amber crate */
            push_box4(pos, (V3){0.32f, 0.22f, 0.24f}, g_f4.time * 2.2f, rgba(255, 165, 30, 255), 0);
        } else {
            /* BFG2000 Cell: glowing emerald core */
            push_octa_sphere(pos, 0.36f, g_f4.time * 2.8f, rgba(50, 255, 120, 255), 1);
        }
    }

    /* 6. Smart Q3A AI Bots (on [4.4] & [4.5]) */
    if (g_f4.slide >= 3) {
        for (int i = 0; i < NUM_BOTS; ++i) {
            const Bot4 *b = &g_bots[i];
            if (!b->alive) continue;
            uint32_t bc = (b->hit_flash > 0.0f) ? rgba(255, 255, 255, 255) : b->color;
            push_box4((V3){b->x, b->y + 0.95f, b->z}, (V3){0.36f, 0.45f, 0.26f}, b->yaw, bc, 0);
            push_box4((V3){b->x, b->y + 1.62f, b->z}, (V3){0.24f, 0.24f, 0.24f}, b->yaw, rgba(255, 210, 90, 255), 0);
            push_box4((V3){b->x, b->y + 0.32f, b->z}, (V3){0.26f, 0.32f, 0.18f}, b->yaw, shade_color(bc, 0.7f), 0);
        }
    }

    /* 7. Projectiles (Bot Red Plasma & Slow Massive Green BFG2000 Orb!) */
    for (int i = 0; i < MAX_PROJ4; ++i) {
        if (g_projs[i].life <= 0.0f) continue;
        if (g_projs[i].kind == 1) {
            push_octa_sphere((V3){g_projs[i].x, g_projs[i].y, g_projs[i].z}, 0.65f, g_f4.time * 7.0f, rgba(60, 255, 110, 255), 1);
            push_octa_sphere((V3){g_projs[i].x, g_projs[i].y, g_projs[i].z}, 0.35f, -g_f4.time * 9.0f, rgba(220, 255, 230, 255), 1);
        } else {
            push_octa_sphere((V3){g_projs[i].x, g_projs[i].y, g_projs[i].z}, 0.22f, g_f4.time * 10.0f, rgba(255, 70, 80, 255), 1);
        }
    }

    /* 8. Expanding BFG2000 Shockwave */
    if (g_wave.active) {
        push_octa_sphere((V3){g_wave.x, g_wave.y, g_wave.z}, g_wave.radius, g_f4.time * 6.0f, rgba(40, 255, 120, 255), 1);
    }

    /* 9. Player's Flying Ragdoll Corpse (visible from checkpoint!) */
    if (g_corpse.active) {
        push_box4((V3){g_corpse.x, g_corpse.y, g_corpse.z}, (V3){0.55f, 0.22f, 0.30f}, g_corpse.rot, rgba(70, 185, 255, 255), 0);
        push_box4((V3){g_corpse.x + cosf(g_corpse.rot) * 0.55f, g_corpse.y + 0.05f, g_corpse.z + sinf(g_corpse.rot) * 0.55f},
                  (V3){0.22f, 0.22f, 0.22f}, g_corpse.rot, rgba(160, 255, 180, 255), 1);
    }

    /* 10. Flying Gibs */
    for (int i = 0; i < MAX_GIBS4; ++i) {
        if (g_gibs4[i].life <= 0.0f) continue;
        push_box4((V3){g_gibs4[i].x, g_gibs4[i].y, g_gibs4[i].z},
                  (V3){g_gibs4[i].sx, g_gibs4[i].sy, g_gibs4[i].sz}, g_gibs4[i].ry, g_gibs4[i].color, 1);
    }
}

/* --- Software 3D Rasterizer (with Cosmic Skybox & First-Person 3D Weapon) --- */
static inline float edge4(float ax, float ay, float bx, float by, float cx, float cy) {
    return (cx - ax) * (by - ay) - (cy - ay) * (bx - ax);
}

static int clip_near4(const V3 in[3], float nz, V3 out[6]) {
    V3 ins[3], outs[3]; int ni = 0, no = 0;
    for (int i = 0; i < 3; ++i) { if (in[i].z >= nz) ins[ni++] = in[i]; else outs[no++] = in[i]; }
    if (ni == 0) return 0;
    if (ni == 3) { out[0] = in[0]; out[1] = in[1]; out[2] = in[2]; return 1; }
    if (ni == 1) {
        float t1 = (nz - ins[0].z) / (outs[0].z - ins[0].z);
        float t2 = (nz - ins[0].z) / (outs[1].z - ins[0].z);
        out[0] = ins[0];
        out[1] = (V3){ ins[0].x + (outs[0].x - ins[0].x) * t1, ins[0].y + (outs[0].y - ins[0].y) * t1, nz };
        out[2] = (V3){ ins[0].x + (outs[1].x - ins[0].x) * t2, ins[0].y + (outs[1].y - ins[0].y) * t2, nz };
        return 1;
    }
    float t1 = (nz - ins[0].z) / (outs[0].z - ins[0].z);
    float t2 = (nz - ins[1].z) / (outs[0].z - ins[1].z);
    V3 c1 = { ins[0].x + (outs[0].x - ins[0].x) * t1, ins[0].y + (outs[0].y - ins[0].y) * t1, nz };
    V3 c2 = { ins[1].x + (outs[0].x - ins[1].x) * t2, ins[1].y + (outs[0].y - ins[1].y) * t2, nz };
    out[0] = ins[0]; out[1] = ins[1]; out[2] = c1;
    out[3] = ins[1]; out[4] = c2;     out[5] = c1;
    return 2;
}

static void rast_tri4(const V3 v[3], uint32_t col, int check_z) {
    const float focal = (float)FB_H * 0.90f, hw = (float)FB_W * 0.5f, hh = (float)FB_H * 0.5f;
    float sx[3], sy[3], iz[3];
    for (int i = 0; i < 3; ++i) {
        iz[i] = 1.0f / v[i].z;
        sx[i] = hw + v[i].x * focal * iz[i];
        sy[i] = hh - v[i].y * focal * iz[i];
    }
    float area = edge4(sx[0], sy[0], sx[1], sy[1], sx[2], sy[2]);
    if (fabsf(area) < 0.5f) return;
    int i0 = 0, i1 = 1, i2 = 2;
    if (area < 0.0f) { i1 = 2; i2 = 1; area = -area; }
    float inv_a = 1.0f / area;

    int x0 = (int)floorf(fminf(sx[0], fminf(sx[1], sx[2])));
    int x1 = (int)ceilf (fmaxf(sx[0], fmaxf(sx[1], sx[2])));
    int y0 = (int)floorf(fminf(sy[0], fminf(sy[1], sy[2])));
    int y1 = (int)ceilf (fmaxf(sy[0], fmaxf(sy[1], sy[2])));
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= FB_W) x1 = FB_W - 1;
    if (y1 >= FB_H) y1 = FB_H - 1;
    if (x0 > x1 || y0 > y1) return;

    for (int y = y0; y <= y1; ++y) {
        float py = (float)y + 0.5f;
        uint32_t *fb = &g_fb[y * FB_W];
        float    *zb = &g_zbuf4[y * FB_W];
        for (int x = x0; x <= x1; ++x) {
            float px = (float)x + 0.5f;
            float w0 = edge4(sx[i1], sy[i1], sx[i2], sy[i2], px, py);
            if (w0 < 0.0f) continue;
            float w1 = edge4(sx[i2], sy[i2], sx[i0], sy[i0], px, py);
            if (w1 < 0.0f) continue;
            float w2 = edge4(sx[i0], sy[i0], sx[i1], sy[i1], px, py);
            if (w2 < 0.0f) continue;
            float cur_iz = (w0 * iz[i0] + w1 * iz[i1] + w2 * iz[i2]) * inv_a;
            if (check_z) {
                if (cur_iz <= zb[x]) continue;
                zb[x] = cur_iz;
            }
            fb[x] = col;
        }
    }
}

static void render_cosmic_sky(void) {
    int yaw_shift = (int)(g_f4.yaw * 180.0f);
    int pit_shift = (int)(g_f4.pitch * 180.0f);
    for (int y = 0; y < FB_H; ++y) {
        float ny = (float)y / (float)FB_H;
        uint8_t nr = (uint8_t)(8 + 26 * (1.0f - fabsf(ny - 0.5f) * 2.0f));
        uint8_t ng = (uint8_t)(10 + 14 * (1.0f - ny));
        uint8_t nb = (uint8_t)(24 + 40 * (1.0f - fabsf(ny - 0.45f) * 1.8f));
        uint32_t base = rgba(nr, ng, nb, 255);
        uint32_t *row = &g_fb[y * FB_W];
        for (int x = 0; x < FB_W; ++x) {
            int sx = (x + yaw_shift) & 511;
            int sy = (y - pit_shift) & 511;
            uint32_t h = (uint32_t)((sx * 374761393u) ^ (sy * 668265263u));
            h = (h ^ (h >> 13)) * 1274126177u;
            row[x] = ((h & 1023u) == 0u) ? rgba(235, 245, 255, 255) : base;
        }
    }
}

/* First-person 3D Shotgun ([4.3..4.4]) or BFG2000 ([4.5]) rendered in camera space! */
static void render_viewmodel_3d(void) {
    if (g_f4.slide < 2) return;
    float bob = sinf(g_f4.time * 7.0f) * 0.015f;
    float kick = g_f4.gun_kick * 0.14f;

    /* Helper lambda-style box directly in camera space (no Z-test against world so gun never clips!) */
    V3 parts[3][2]; /* [part][0]=center, [1]=half */
    uint32_t cols[3];
    int nparts = 0;

    if (g_f4.slide <= 3) {
        /* Double-Barrel 3D Shotgun */
        parts[0][0] = (V3){ 0.24f, -0.24f + bob, 0.72f - kick }; parts[0][1] = (V3){0.055f, 0.055f, 0.28f}; cols[0] = rgba(95, 102, 115, 255);
        parts[1][0] = (V3){ 0.32f, -0.24f + bob, 0.72f - kick }; parts[1][1] = (V3){0.055f, 0.055f, 0.28f}; cols[1] = rgba(125, 132, 145, 255);
        parts[2][0] = (V3){ 0.28f, -0.32f + bob, 0.56f - kick }; parts[2][1] = (V3){0.095f, 0.065f, 0.18f}; cols[2] = rgba(135, 86, 48, 255);
        nparts = 3;
    } else {
        /* Chunky Emerald BFG2000 */
        parts[0][0] = (V3){ 0.28f, -0.28f + bob, 0.76f - kick }; parts[0][1] = (V3){0.14f, 0.12f, 0.30f}; cols[0] = rgba(68, 76, 86, 255);
        parts[1][0] = (V3){ 0.28f, -0.22f + bob, 0.88f - kick }; parts[1][1] = (V3){0.08f, 0.07f, 0.22f}; cols[1] = rgba(50, 255, 120, 255);
        parts[2][0] = (V3){ 0.28f, -0.35f + bob, 0.62f - kick }; parts[2][1] = (V3){0.16f, 0.06f, 0.18f}; cols[2] = rgba(42, 48, 56, 255);
        nparts = 3;
    }

    const float sx[8] = {-1, 1, 1,-1,-1, 1, 1,-1};
    const float sy[8] = {-1,-1, 1, 1,-1,-1, 1, 1};
    const float sz[8] = {-1,-1,-1,-1, 1, 1, 1, 1};
    const int faces[6][4] = {
        {0,3,2,1}, {4,5,6,7}, {0,4,7,3}, {1,2,6,5}, {3,7,6,2}, {0,1,5,4}
    };
    const float fshade[6] = {0.75f, 0.9f, 0.82f, 0.68f, 1.0f, 0.55f};

    /* Clear depth buffer for viewmodel pass so Shotgun & BFG2000 self-occlude cleanly (outward faces only!) */
    memset(g_zbuf4, 0, sizeof(g_zbuf4));
    for (int p = 0; p < nparts; ++p) {
        V3 c = parts[p][0], h = parts[p][1], v[8];
        for (int i = 0; i < 8; ++i) v[i] = (V3){ c.x + sx[i] * h.x, c.y + sy[i] * h.y, c.z + sz[i] * h.z };
        for (int f = 0; f < 6; ++f) {
            V3 t1[3] = { v[faces[f][0]], v[faces[f][1]], v[faces[f][2]] };
            V3 t2[3] = { v[faces[f][0]], v[faces[f][2]], v[faces[f][3]] };
            V3 cn = v3x(v3s(t1[1], t1[0]), v3s(t1[2], t1[0]));
            if (v3d(cn, t1[0]) > 0.0f) continue;
            uint32_t sc = shade_color(cols[p], fshade[f]);
            rast_tri4(t1, sc, 1);
            rast_tri4(t2, sc, 1);
        }
    }
}

/* ============================================================================
 * FLOOR 4 PUBLIC LIFECYCLE
 * ============================================================================ */
void floor4_init(void) {
    memset(&g_f4, 0, sizeof(g_f4));
    g_f4.rng = 0x1337BEEFu;
    g_f4.shells = 16;
    g_f4.bfg_cells = 5;
    respawn_player_at_checkpoint(0, 0, 0, 0);

    /* Place classic Q3A pickups */
    g_pickups[0] = (Pickup4){ -11.8f, 2.4f,  0.0f, 0, 1, 0.0f }; /* Medkit on West Deck */
    g_pickups[1] = (Pickup4){   4.8f, 0.0f, -4.8f, 0, 1, 0.0f }; /* Medkit on Main Deck */
    g_pickups[2] = (Pickup4){  -4.8f, 0.0f, -4.8f, 1, 1, 0.0f }; /* Shotgun Shells */
    g_pickups[3] = (Pickup4){   4.8f, 0.0f,  4.8f, 1, 1, 0.0f }; /* Shotgun Shells */
    g_pickups[4] = (Pickup4){   0.0f, 4.2f, 12.2f, 2, 1, 0.0f }; /* BFG2000 Cells on Upper Deck! */
    g_pickups[5] = (Pickup4){   0.0f, 0.0f,  0.0f, 2, 1, 0.0f }; /* BFG2000 Cells center */

    /* 2 Smart Q3A Bots */
    g_bots[0] = (Bot4){ -3.5f, 0.0f,  3.5f, 0,0,0, 0, 100, 1, 0, 1.2f, 1.0f, 0, rgba(235, 70, 60, 255) };
    g_bots[1] = (Bot4){  2.5f, 4.2f, 11.5f, 0,0,0, 0, 100, 1, 0, 1.5f, 1.4f, 0, rgba(210, 80, 235, 255) };

    memset(g_projs, 0, sizeof(g_projs));
    memset(g_tracers, 0, sizeof(g_tracers));
    memset(g_gibs4, 0, sizeof(g_gibs4));
    memset(&g_corpse, 0, sizeof(g_corpse));
    memset(&g_wave, 0, sizeof(g_wave));
}

void floor4_set_slide(int slide) {
    if (slide < 0) slide = 0;
    if (slide > 4) slide = 4;
    g_f4.slide = slide;
    if (slide >= 4 && g_f4.bfg_cells < 4) g_f4.bfg_cells = 4;
}

void floor4_step(float dt, uint32_t keys, float mouse_dx, float mouse_dy) {
    g_f4.time += dt;
    if (g_f4.fire_cd > 0.0f)      g_f4.fire_cd -= dt;
    if (g_f4.gun_kick > 0.0f)     { g_f4.gun_kick -= dt * 5.0f; if (g_f4.gun_kick < 0.0f) g_f4.gun_kick = 0.0f; }
    if (g_f4.dmg_flash > 0.0f)    g_f4.dmg_flash -= dt;
    if (g_f4.pickup_flash > 0.0f) g_f4.pickup_flash -= dt;
    if (g_f4.bfg_flash > 0.0f)    g_f4.bfg_flash -= dt;

    /* Unlocked 3D look */
    if (keys & KEY_LEFT)  g_f4.yaw -= 2.2f * dt;
    if (keys & KEY_RIGHT) g_f4.yaw += 2.2f * dt;
    if (keys & KEY_UP)    g_f4.pitch += 1.6f * dt;
    if (keys & KEY_DOWN)  g_f4.pitch -= 1.6f * dt;
    g_f4.yaw   += mouse_dx * 0.0035f;
    g_f4.pitch -= mouse_dy * 0.0035f;
    if (g_f4.pitch >  1.22f) g_f4.pitch =  1.22f;
    if (g_f4.pitch < -1.22f) g_f4.pitch = -1.22f;

    /* Quake III Acceleration & Air Control Physics */
    float fx = sinf(g_f4.yaw), fz = cosf(g_f4.yaw), rx = fz, rz = -fx;
    float wish_x = 0.0f, wish_z = 0.0f;
    if (keys & KEY_W) { wish_x += fx; wish_z += fz; }
    if (keys & KEY_S) { wish_x -= fx; wish_z -= fz; }
    if (keys & KEY_D) { wish_x += rx; wish_z += rz; }
    if (keys & KEY_A) { wish_x -= rx; wish_z -= rz; }
    float wl = sqrtf(wish_x * wish_x + wish_z * wish_z);
    if (wl > 0.01f) { wish_x /= wl; wish_z /= wl; }

    float accel = g_f4.on_ground ? 10.0f : 2.6f;
    float target_spd = 7.0f;
    g_f4.vx += (wish_x * target_spd - g_f4.vx) * (dt * accel);
    g_f4.vz += (wish_z * target_spd - g_f4.vz) * (dt * accel);

    if ((keys & KEY_JUMP) && g_f4.on_ground) {
        g_f4.vy = 7.4f;
        g_f4.on_ground = 0;
    }

    /* Gravity */
    g_f4.vy -= 15.0f * dt;
    g_f4.px += g_f4.vx * dt;
    g_f4.py += g_f4.vy * dt;
    g_f4.pz += g_f4.vz * dt;

    float fy = get_q3_floor_y(g_f4.px, g_f4.pz, g_f4.py);
    if (g_f4.py <= fy && g_f4.vy <= 0.0f) {
        g_f4.py = fy; g_f4.vy = 0.0f; g_f4.on_ground = 1;
    } else if (g_f4.py > fy + 0.1f) {
        g_f4.on_ground = 0;
    }

    /* Fall into space void -> automatic checkpoint return! */
    if (g_f4.py < -9.0f) {
        respawn_player_at_checkpoint(0, 0, 0, 0);
    }

    /* Jump Pads (active on [4.2+]) */
    if (g_f4.slide >= 1) {
        for (int i = 0; i < 3; ++i) {
            float dx = g_f4.px - g_pads[i].x, dy = g_f4.py - g_pads[i].y, dz = g_f4.pz - g_pads[i].z;
            if (fabsf(dx) < 1.05f && fabsf(dz) < 1.05f && fabsf(dy) < 0.65f) {
                g_f4.vx = g_pads[i].vx;
                g_f4.vy = g_pads[i].vy;
                g_f4.vz = g_pads[i].vz;
                g_f4.on_ground = 0;
            }
        }
    }

    /* Pickups collision & respawn */
    for (int i = 0; i < NUM_PICKUPS; ++i) {
        if (!g_pickups[i].active) {
            g_pickups[i].respawn_t -= dt;
            if (g_pickups[i].respawn_t <= 0.0f) g_pickups[i].active = 1;
            continue;
        }
        float dx = g_f4.px - g_pickups[i].x, dy = g_f4.py - g_pickups[i].y, dz = g_f4.pz - g_pickups[i].z;
        if (dx * dx + dy * dy + dz * dz < 1.6f) {
            if (g_pickups[i].kind == 0 && g_f4.hp < 100) {
                g_f4.hp += 25; if (g_f4.hp > 100) g_f4.hp = 100;
                g_pickups[i].active = 0; g_pickups[i].respawn_t = 7.0f; g_f4.pickup_flash = 0.2f;
            } else if (g_pickups[i].kind == 1) {
                g_f4.shells += 8;
                g_pickups[i].active = 0; g_pickups[i].respawn_t = 6.0f; g_f4.pickup_flash = 0.2f;
            } else if (g_pickups[i].kind == 2) {
                g_f4.bfg_cells += 2;
                g_pickups[i].active = 0; g_pickups[i].respawn_t = 8.0f; g_f4.pickup_flash = 0.2f;
            }
        }
    }

    /* Smart Q3A AI Bots (Lead-targeting + strafing + jumping on [4.4+]) */
    if (g_f4.slide >= 3) {
        for (int i = 0; i < NUM_BOTS; ++i) {
            Bot4 *b = &g_bots[i];
            if (b->hit_flash > 0.0f) b->hit_flash -= dt;
            if (!b->alive) {
                b->respawn_t -= dt;
                if (b->respawn_t <= 0.0f) {
                    b->alive = 1; b->hp = 100;
                    b->x = (i == 0) ? -4.0f : 2.5f;
                    b->y = (i == 0) ? 0.2f : 4.4f;
                    b->z = (i == 0) ? 4.0f : 12.0f;
                    b->vx = b->vy = b->vz = 0.0f;
                }
                continue;
            }
            float dx = g_f4.px - b->x, dz = g_f4.pz - b->z;
            float dist = sqrtf(dx * dx + dz * dz) + 0.01f;
            b->yaw = atan2f(dx, dz);

            /* Strafe safely within own platform bounds */
            float strafe = sinf(g_f4.time * 1.9f + (float)i * 2.5f);
            float tx = b->x + (-dz / dist) * strafe * 3.2f * dt;
            float tz = b->z + ( dx / dist) * strafe * 3.2f * dt;
            if (get_q3_floor_y(tx, tz, b->y) > -50.0f) { b->x = tx; b->z = tz; }

            b->vy -= 15.0f * dt;
            b->x += b->vx * dt; b->y += b->vy * dt; b->z += b->vz * dt;
            b->vx *= (1.0f - dt * 4.0f); b->vz *= (1.0f - dt * 4.0f);
            float bfy = get_q3_floor_y(b->x, b->z, b->y);
            if (b->y <= bfy) { b->y = bfy; b->vy = 0.0f; }
            if (b->y < -9.0f) { b->alive = 0; b->respawn_t = 2.0f; continue; }

            /* Mathematical Lead-Targeting: p_lead = p_player + v_player * (dist / v_shot) */
            b->fire_cd -= dt;
            if (b->fire_cd <= 0.0f) {
                b->fire_cd = 1.35f + frand4() * 0.7f;
                float shot_spd = 13.0f;
                float lead_t = dist / shot_spd;
                V3 lead_dir = v3n((V3){
                    (g_f4.px + g_f4.vx * lead_t) - b->x,
                    (g_f4.py + 0.9f) - (b->y + 1.1f),
                    (g_f4.pz + g_f4.vz * lead_t) - b->z
                });
                for (int p = 0; p < MAX_PROJ4; ++p) {
                    if (g_projs[p].life <= 0.0f) {
                        g_projs[p] = (Proj4){ b->x, b->y + 1.1f, b->z,
                                              lead_dir.x * shot_spd, lead_dir.y * shot_spd, lead_dir.z * shot_spd,
                                              0, 0, 3.0f };
                        break;
                    }
                }
            }
        }
    }

    /* Update Projectiles (Bot Plasma & Slow BFG2000 Ionizer) */
    for (int i = 0; i < MAX_PROJ4; ++i) {
        Proj4 *p = &g_projs[i];
        if (p->life <= 0.0f) continue;
        p->life -= dt;
        p->x += p->vx * dt; p->y += p->vy * dt; p->z += p->vz * dt;

        if (p->kind == 1) {
            /* BFG2000 orb: detonates on platform hit or bot proximity! */
            float fy_p = get_q3_floor_y(p->x, p->z, p->y);
            int boom = (p->y <= fy_p + 0.35f && fy_p > -50.0f) || (p->life <= 0.0f);
            for (int b = 0; b < NUM_BOTS && !boom; ++b) {
                if (!g_bots[b].alive) continue;
                float dx = p->x - g_bots[b].x, dy = p->y - (g_bots[b].y + 0.9f), dz = p->z - g_bots[b].z;
                if (dx * dx + dy * dy + dz * dz < 1.6f) boom = 1;
            }
            if (boom) {
                detonate_bfg2000(p->x, p->y, p->z);
                p->life = 0.0f;
            }
        } else {
            /* Bot plasma hits mortal player! */
            float dx = p->x - g_f4.px, dy = p->y - (g_f4.py + 0.9f), dz = p->z - g_f4.pz;
            if (dx * dx + dy * dy + dz * dz < 0.95f) {
                p->life = 0.0f;
                g_f4.hp -= 18;
                g_f4.dmg_flash = 0.25f;
                g_f4.vx += p->vx * 0.25f;
                g_f4.vz += p->vz * 0.25f;
                if (g_f4.hp <= 0) {
                    respawn_player_at_checkpoint(1, p->vx * 0.4f, 6.5f, p->vz * 0.4f);
                }
            }
        }
    }

    /* Update Shockwave, Corpse, Tracers, Gibs */
    if (g_wave.active) {
        g_wave.life -= dt;
        g_wave.radius += (g_wave.max_radius - g_wave.radius) * (dt * 9.0f);
        if (g_wave.life <= 0.0f) g_wave.active = 0;
    }

    if (g_corpse.active) {
        g_corpse.life -= dt;
        g_corpse.vy -= 15.0f * dt;
        g_corpse.x += g_corpse.vx * dt;
        g_corpse.y += g_corpse.vy * dt;
        g_corpse.z += g_corpse.vz * dt;
        g_corpse.rot += dt * 3.5f;
        float cfy = get_q3_floor_y(g_corpse.x, g_corpse.z, g_corpse.y);
        if (g_corpse.y < cfy + 0.22f && cfy > -50.0f) {
            g_corpse.y = cfy + 0.22f;
            g_corpse.vy = -g_corpse.vy * 0.45f;
            g_corpse.vx *= 0.72f; g_corpse.vz *= 0.72f;
        }
        if (g_corpse.life <= 0.0f || g_corpse.y < -15.0f) g_corpse.active = 0;
    }

    for (int i = 0; i < MAX_TRACERS; ++i) if (g_tracers[i].life > 0.0f) g_tracers[i].life -= dt;
    for (int i = 0; i < MAX_GIBS4; ++i) {
        if (g_gibs4[i].life <= 0.0f) continue;
        g_gibs4[i].life -= dt;
        g_gibs4[i].vy -= 15.0f * dt;
        g_gibs4[i].x += g_gibs4[i].vx * dt;
        g_gibs4[i].y += g_gibs4[i].vy * dt;
        g_gibs4[i].z += g_gibs4[i].vz * dt;
        g_gibs4[i].ry += dt * 5.0f;
        float gfy = get_q3_floor_y(g_gibs4[i].x, g_gibs4[i].z, g_gibs4[i].y);
        if (g_gibs4[i].y < gfy + 0.14f && gfy > -50.0f) {
            g_gibs4[i].y = gfy + 0.14f;
            g_gibs4[i].vy = -g_gibs4[i].vy * 0.5f;
            g_gibs4[i].vx *= 0.75f; g_gibs4[i].vz *= 0.75f;
        }
    }
}

void floor4_render(void) {
    render_cosmic_sky();
    memset(g_zbuf4, 0, sizeof(g_zbuf4));
    build_q3a_scene();

    float cy = cosf(g_f4.yaw),   sy = sinf(g_f4.yaw);
    float cp = cosf(g_f4.pitch), sp = sinf(g_f4.pitch);
    float eye_y = g_f4.py + 1.55f;
    V3 ldir = v3n((V3){0.42f, 0.82f, -0.38f});

    for (int i = 0; i < g_tri4_cnt; ++i) {
        const Tri4 *t = &g_tris4[i];
        V3 pts[3] = { t->a, t->b, t->c }, cam[3];
        for (int k = 0; k < 3; ++k) {
            float dx = pts[k].x - g_f4.px, dy = pts[k].y - eye_y, dz = pts[k].z - g_f4.pz;
            float rx = dx * cy - dz * sy, rz = dx * sy + dz * cy;
            cam[k] = (V3){ rx, dy * cp - rz * sp, dy * sp + rz * cp };
        }
        /* Back-face cull */
        V3 cn = v3x(v3s(cam[1], cam[0]), v3s(cam[2], cam[0]));
        if (v3d(cn, cam[0]) > 0.0f) continue;

        uint32_t col = t->color;
        if (!t->emissive) {
            V3 n = v3n(v3x(v3s(t->b, t->a), v3s(t->c, t->a)));
            float ndl = v3d(n, ldir);
            float sh = 0.30f + 0.70f * (ndl > 0.0f ? ndl : -ndl * 0.2f);
            col = shade_color(col, sh);
        }

        V3 clipped[6];
        int nt = clip_near4(cam, 0.2f, clipped);
        for (int c = 0; c < nt; ++c) rast_tri4(&clipped[c * 3], col, 1);
    }

    /* Draw 3D Shotgun Pellet Tracers */
    const float focal = (float)FB_H * 0.90f, hw = (float)FB_W * 0.5f, hh = (float)FB_H * 0.5f;
    for (int i = 0; i < MAX_TRACERS; ++i) {
        if (g_tracers[i].life <= 0.0f) continue;
        V3 ends[2] = { g_tracers[i].a, g_tracers[i].b }, c[2];
        for (int k = 0; k < 2; ++k) {
            float dx = ends[k].x - g_f4.px, dy = ends[k].y - eye_y, dz = ends[k].z - g_f4.pz;
            float rx = dx * cy - dz * sy, rz = dx * sy + dz * cy;
            c[k] = (V3){ rx, dy * cp - rz * sp, dy * sp + rz * cp };
        }
        if (c[0].z > 0.25f && c[1].z > 0.25f) {
            draw_line((int)(hw + c[0].x * focal / c[0].z), (int)(hh - c[0].y * focal / c[0].z),
                      (int)(hw + c[1].x * focal / c[1].z), (int)(hh - c[1].y * focal / c[1].z),
                      rgba(255, 225, 90, 255), 0.9f);
        }
    }

    /* First-person 3D Shotgun / BFG2000 */
    render_viewmodel_3d();

    /* Centered Q3A Crosshair (when armed on [4.3+]) */
    if (g_f4.slide >= 2) {
        int cx = FB_W / 2, cy_s = FB_H / 2;
        uint32_t xc = (g_f4.slide == 4) ? rgba(60, 255, 120, 255) : rgba(255, 200, 50, 255);
        draw_line(cx - 8, cy_s, cx - 3, cy_s, xc, 1.0f);
        draw_line(cx + 3, cy_s, cx + 8, cy_s, xc, 1.0f);
        draw_line(cx, cy_s - 8, cx, cy_s - 3, xc, 1.0f);
        draw_line(cx, cy_s + 3, cx, cy_s + 8, xc, 1.0f);
    }

    /* Screen rim flashes (damage / pickup / BFG ionization) */
    if (g_f4.dmg_flash > 0.0f) {
        draw_rect(0, 0, FB_W, 5, rgba(255, 40, 60, 255));
        draw_rect(0, FB_H - 5, FB_W, 5, rgba(255, 40, 60, 255));
    } else if (g_f4.bfg_flash > 0.0f) {
        draw_rect(0, 0, FB_W, 5, rgba(50, 255, 120, 255));
        draw_rect(0, FB_H - 5, FB_W, 5, rgba(50, 255, 120, 255));
    } else if (g_f4.pickup_flash > 0.0f) {
        draw_rect(0, 0, FB_W, 4, rgba(0, 229, 255, 255));
    }
}

int   floor4_get_hp(void)     { return g_f4.hp; }
int   floor4_get_ammo(void)   { return (g_f4.slide <= 3) ? g_f4.shells : g_f4.bfg_cells; }
int   floor4_get_weapon(void) { return (g_f4.slide < 2) ? 0 : ((g_f4.slide <= 3) ? 1 : 2); }
int   floor4_get_frags(void)  { return g_f4.frags; }
int   floor4_get_deaths(void) { return g_f4.deaths; }
float floor4_get_speed(void)  { return sqrtf(g_f4.vx * g_f4.vx + g_f4.vz * g_f4.vz); }
