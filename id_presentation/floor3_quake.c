/*
 * floor3_quake.c — Этаж 3 [3.1..3.8]: Quake (1996) True 3D Software Rasterizer in Pure C11
 *
 * Strictly zero extra hotkeys — full GPU pipeline unfolds via Left/Right arrows:
 *   [3.1] Slipgate exit, unlocked camera pitch, bridge retracted
 *   [3.2] Animated 3D overhead bridge (true room-over-room!)
 *   [3.3] Stage 1: Vertex Cloud (Points)
 *   [3.4] Stage 2: Wireframe (Triangles)
 *   [3.5] Stage 3: Monotone Flat Fill WITHOUT Z-Buffer (broken depth!)
 *   [3.6] Stage 4: 2D Z-Buffer ON (Depth Map shading: near=bright, far=dark)
 *   [3.7] Stage 5: Flat Lighting (N · L Lambertian shading)
 *   [3.8] Stage 6: 1996 Procedural Textures + 3D Physics + Eternal 2v2 AI Brawl
 *                  (2 Red Demons vs 2 Blue Space Marines)
 */

#include "id_common.h"

/* 2D Z-Buffer for Floor 3 (640 x 360 floats) */
static float g_zbuf2d[FB_W * FB_H];

/* 3D Math types */
typedef struct { float x, y, z; } Vec3;
typedef struct { float x, y, z, u, v; } Vert3;

typedef struct {
    Vec3  a, b, c;
    float ua, va, ub, vb, uc, vc;
    uint32_t color;
    uint8_t  tex_id;
    uint8_t  is_slipgate;
} Tri3D;

#define MAX_SCENE_TRIS 2400
static Tri3D g_tris[MAX_SCENE_TRIS];
static int   g_tri_count = 0;

/* Quake 1996 chunky procedural textures (local to Floor 3) */
#define Q_TEX_STONE  0
#define Q_TEX_BRONZE 1
#define Q_TEX_BRIDGE 2
#define Q_TEX_FLOOR  3
#define Q_TEX_DEMON  4
#define Q_TEX_MARINE 5
static uint32_t g_qtex[6][TEX_SZ * TEX_SZ];

/* 2v2 AI Fighters + 3D Rockets + Bouncing Low-Poly Gibs */
#define NUM_FIGHTERS 4
#define MAX_ROCKETS  16
#define MAX_GIBS     40

typedef struct {
    float x, y, z;
    float vx, vy, vz;
    float yaw;
    int   team;       /* 0 = Red Demon, 1 = Blue Space Marine */
    int   hp;
    int   alive;
    float respawn_t;
    float fire_cd;
    float jump_cd;
    float hit_flash;
} Fighter3D;

typedef struct {
    float x, y, z, vx, vy, vz;
    int   team;
    float life;
} Rocket3D;

typedef struct {
    float x, y, z, vx, vy, vz;
    float rx, ry;
    uint32_t color;
    float life;
} Gib3D;

typedef struct {
    int   slide;           /* 0..7 ([3.1]..[3.8]) */
    float time;
    float px, py, pz;      /* Y is UP in 3D space! */
    float vy;
    int   on_ground;
    float yaw, pitch;      /* UNLOCKED pitch! */
    float bridge_t;        /* 0.0 retracted -> 1.0 extended */
    float bridge_target;
    int   tris_drawn;
    int   verts_drawn;
    int   score_demons;
    int   score_marines;
    uint32_t rng;
} Floor3State;

static Floor3State g_f3;
static Fighter3D   g_fighters[NUM_FIGHTERS];
static Rocket3D    g_rockets[MAX_ROCKETS];
static Gib3D       g_gibs[MAX_GIBS];

static float frand(void) {
    g_f3.rng = g_f3.rng * 1664525u + 1013904223u;
    return (float)((g_f3.rng >> 8) & 0xFFFFu) / 65535.0f;
}

static inline Vec3 v3_sub(Vec3 a, Vec3 b) { return (Vec3){a.x - b.x, a.y - b.y, a.z - b.z}; }
static inline Vec3 v3_cross(Vec3 a, Vec3 b) {
    return (Vec3){ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
static inline float v3_dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline Vec3 v3_norm(Vec3 v) {
    float len = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len < 1e-6f) return (Vec3){0.0f, 1.0f, 0.0f};
    float inv = 1.0f / len;
    return (Vec3){ v.x * inv, v.y * inv, v.z * inv };
}

/* --- Chunky 1996 Quake Procedural Textures --- */
static void generate_quake_textures(void) {
    for (int y = 0; y < TEX_SZ; ++y) {
        for (int x = 0; x < TEX_SZ; ++x) {
            /* 0: Gothic brown stone blocks (classic Quake 1 palette!) */
            int bx = (x + ((y / 16) & 1) * 16) % 32;
            int by = y % 16;
            uint8_t n = (uint8_t)(((x * 37 ^ y * 53) + (x & y) * 11) & 15);
            uint8_t br = (bx == 0 || by == 0) ? 24 : (uint8_t)(62 + n);
            g_qtex[Q_TEX_STONE][y * TEX_SZ + x] = rgba((uint8_t)(br + 14), (uint8_t)(br + 2), (uint8_t)(br - 10), 255);

            /* 1: Riveted bronze metal */
            uint8_t mb = (uint8_t)(72 + ((x * 19 ^ y * 23) & 15));
            uint32_t mc = rgba((uint8_t)(mb + 38), (uint8_t)(mb + 12), (uint8_t)(mb - 20), 255);
            if (x == 0 || y == 0 || x == 63 || y == 63) mc = rgba(36, 26, 18, 255);
            if (((x == 6 || x == 57) && (y == 6 || y == 57))) mc = rgba(180, 140, 80, 255);
            g_qtex[Q_TEX_BRONZE][y * TEX_SZ + x] = mc;

            /* 2: Industrial bridge grate */
            uint32_t bc = rgba(52, 46, 40, 255);
            if ((x % 8) < 2 || (y % 8) < 2) bc = rgba(96, 82, 66, 255);
            if (y < 5 || y > 58) bc = (((x / 6) & 1) ? rgba(210, 145, 25, 255) : rgba(30, 26, 22, 255));
            g_qtex[Q_TEX_BRIDGE][y * TEX_SZ + x] = bc;

            /* 3: Stone arena floor tiles */
            uint8_t fn = (uint8_t)(((x * 13 ^ y * 29) & 11));
            uint8_t fb = (x % 32 == 0 || y % 32 == 0) ? 20 : (uint8_t)(42 + fn);
            g_qtex[Q_TEX_FLOOR][y * TEX_SZ + x] = rgba((uint8_t)(fb + 8), (uint8_t)(fb + 4), fb, 255);

            /* 4: Red Demon skin */
            uint8_t dn = (uint8_t)(((x * 23 ^ y * 17) & 15));
            g_qtex[Q_TEX_DEMON][y * TEX_SZ + x] = rgba((uint8_t)(165 + dn * 4), (uint8_t)(38 + dn), (uint8_t)(34 + dn), 255);

            /* 5: Blue Space Marine armor */
            uint8_t mn = (uint8_t)(((x * 17 ^ y * 31) & 15));
            uint32_t sm = rgba((uint8_t)(36 + mn), (uint8_t)(105 + mn * 3), (uint8_t)(185 + mn * 3), 255);
            if (y > 26 && y < 38) sm = rgba(220, 195, 70, 255);
            g_qtex[Q_TEX_MARINE][y * TEX_SZ + x] = sm;
        }
    }
}

/* --- Geometry Builder Helpers --- */
static void push_tri(Vec3 a, Vec3 b, Vec3 c,
                     float ua, float va, float ub, float vb, float uc, float vc,
                     uint32_t col, uint8_t tex, uint8_t slip) {
    if (g_tri_count >= MAX_SCENE_TRIS) return;
    g_tris[g_tri_count++] = (Tri3D){ a, b, c, ua, va, ub, vb, uc, vc, col, tex, slip };
}

static void push_quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, float u_rep, float v_rep,
                      uint32_t col, uint8_t tex, uint8_t slip) {
    push_tri(a, b, c, 0.0f, 0.0f, u_rep, 0.0f, u_rep, v_rep, col, tex, slip);
    push_tri(a, c, d, 0.0f, 0.0f, u_rep, v_rep, 0.0f, v_rep, col, tex, slip);
}

/* Axis-aligned or yaw-rotated 3D box (12 triangles!) */
static void push_box_rot(Vec3 center, Vec3 half, float yaw, uint32_t col, uint8_t tex) {
    float ca = cosf(yaw), sa = sinf(yaw);
    Vec3 v[8];
    const float sx[8] = {-1, 1, 1,-1,-1, 1, 1,-1};
    const float sy[8] = {-1,-1, 1, 1,-1,-1, 1, 1};
    const float sz[8] = {-1,-1,-1,-1, 1, 1, 1, 1};
    for (int i = 0; i < 8; ++i) {
        float lx = sx[i] * half.x;
        float ly = sy[i] * half.y;
        float lz = sz[i] * half.z;
        v[i] = (Vec3){ center.x + lx * ca - lz * sa, center.y + ly, center.z + lx * sa + lz * ca };
    }
    /* Outward CCW faces */
    push_quad(v[0], v[3], v[2], v[1], 1.0f, 1.0f, col, tex, 0); /* -Z */
    push_quad(v[4], v[5], v[6], v[7], 1.0f, 1.0f, col, tex, 0); /* +Z */
    push_quad(v[0], v[4], v[7], v[3], 1.0f, 1.0f, col, tex, 0); /* -X */
    push_quad(v[1], v[2], v[6], v[5], 1.0f, 1.0f, col, tex, 0); /* +X */
    push_quad(v[3], v[7], v[6], v[2], 1.0f, 1.0f, col, tex, 0); /* +Y */
    push_quad(v[0], v[1], v[5], v[4], 1.0f, 1.0f, col, tex, 0); /* -Y */
}

/* Chunky 1996 Low-Poly Relic/Golem Centerpiece (~60 triangles) */
static void push_lowpoly_centerpiece(Vec3 pos, float rot) {
    /* Pedestal base (12 tris) */
    push_box_rot((Vec3){pos.x, pos.y + 0.35f, pos.z}, (Vec3){0.9f, 0.35f, 0.9f}, 0.0f,
                 rgba(120, 102, 84, 255), Q_TEX_STONE);
    /* Rotating chunky torso (12 tris) */
    push_box_rot((Vec3){pos.x, pos.y + 1.45f, pos.z}, (Vec3){0.55f, 0.65f, 0.42f}, rot,
                 rgba(185, 130, 75, 255), Q_TEX_BRONZE);
    /* Rotating horned head (12 tris) */
    push_box_rot((Vec3){pos.x, pos.y + 2.45f, pos.z}, (Vec3){0.35f, 0.32f, 0.35f}, rot * 1.2f,
                 rgba(215, 165, 95, 255), Q_TEX_BRONZE);
    /* Intersecting orbiting ring (2 boxes = 24 tris — makes Z-buffer ON vs OFF super dramatic!) */
    float ca = cosf(rot * 1.6f), sa = sinf(rot * 1.6f);
    push_box_rot((Vec3){pos.x + ca * 0.85f, pos.y + 1.6f, pos.z + sa * 0.85f},
                 (Vec3){0.22f, 0.22f, 0.85f}, rot * 1.6f, rgba(0, 210, 235, 255), Q_TEX_MARINE);
    push_box_rot((Vec3){pos.x - ca * 0.85f, pos.y + 1.6f, pos.z - sa * 0.85f},
                 (Vec3){0.22f, 0.22f, 0.85f}, rot * 1.6f, rgba(235, 80, 65, 255), Q_TEX_DEMON);
}

/* Chunky 1996 Low-Poly Fighter (~60 triangles: torso, head, 2 arms, 2 legs) */
static void push_fighter_mesh(const Fighter3D *f) {
    uint32_t body_c = (f->team == 0) ? rgba(210, 58, 48, 255) : rgba(58, 135, 225, 255);
    uint32_t head_c = (f->team == 0) ? rgba(245, 175, 65, 255) : rgba(110, 225, 255, 255);
    if (f->hit_flash > 0.0f) { body_c = rgba(255, 255, 255, 255); head_c = body_c; }
    uint8_t tex = (f->team == 0) ? Q_TEX_DEMON : Q_TEX_MARINE;

    float ca = cosf(f->yaw), sa = sinf(f->yaw);
    float stride = sinf(g_f3.time * 9.0f + f->x) * 0.16f;

    /* Torso */
    push_box_rot((Vec3){f->x, f->y + 0.95f, f->z}, (Vec3){0.34f, 0.42f, 0.24f}, f->yaw, body_c, tex);
    /* Head / Helmet */
    push_box_rot((Vec3){f->x, f->y + 1.60f, f->z}, (Vec3){0.22f, 0.22f, 0.22f}, f->yaw, head_c, tex);
    /* Left & Right Legs */
    push_box_rot((Vec3){f->x - ca * 0.18f + sa * stride, f->y + 0.30f, f->z - sa * 0.18f - ca * stride},
                 (Vec3){0.12f, 0.30f, 0.14f}, f->yaw, shade_color(body_c, 0.75f), tex);
    push_box_rot((Vec3){f->x + ca * 0.18f - sa * stride, f->y + 0.30f, f->z + sa * 0.18f + ca * stride},
                 (Vec3){0.12f, 0.30f, 0.14f}, f->yaw, shade_color(body_c, 0.75f), tex);
    /* Weapon Arm pointing forward (+Z in local) */
    push_box_rot((Vec3){f->x + ca * 0.40f + sa * 0.25f, f->y + 1.05f, f->z + sa * 0.40f - ca * 0.25f},
                 (Vec3){0.10f, 0.10f, 0.36f}, f->yaw, rgba(175, 165, 150, 255), Q_TEX_BRONZE);
}

/* --- Build Full 3D Quake Arena Scene --- */
static void build_quake_scene(void) {
    g_tri_count = 0;
    const float W = 9.0f, H = 7.2f, L = 10.0f; /* Arena: X in [-9,9], Y in [0,7.2], Z in [-10,10] */

    /* Floor & Ceiling (subdivided into 2x2 quads so near-clipping & lighting look crisp) */
    for (int iz = -2; iz < 2; ++iz) {
        for (int ix = -2; ix < 2; ++ix) {
            float x0 = (float)ix * (W * 0.5f), x1 = x0 + (W * 0.5f);
            float z0 = (float)iz * (L * 0.5f), z1 = z0 + (L * 0.5f);
            push_quad((Vec3){x0, 0, z0}, (Vec3){x1, 0, z0}, (Vec3){x1, 0, z1}, (Vec3){x0, 0, z1},
                      2.0f, 2.0f, rgba(96, 86, 74, 255), Q_TEX_FLOOR, 0);
            push_quad((Vec3){x0, H, z1}, (Vec3){x1, H, z1}, (Vec3){x1, H, z0}, (Vec3){x0, H, z0},
                      2.0f, 2.0f, rgba(64, 56, 52, 255), Q_TEX_STONE, 0);
        }
    }

    /* 4 Gothic Arena Walls */
    push_quad((Vec3){-W, 0,  L}, (Vec3){ W, 0,  L}, (Vec3){ W, H,  L}, (Vec3){-W, H,  L}, 4.0f, 2.0f, rgba(120, 98, 78, 255), Q_TEX_STONE, 0);
    push_quad((Vec3){ W, 0, -L}, (Vec3){-W, 0, -L}, (Vec3){-W, H, -L}, (Vec3){ W, H, -L}, 4.0f, 2.0f, rgba(120, 98, 78, 255), Q_TEX_STONE, 0);
    push_quad((Vec3){-W, 0, -L}, (Vec3){-W, 0,  L}, (Vec3){-W, H,  L}, (Vec3){-W, H, -L}, 4.0f, 2.0f, rgba(112, 92, 74, 255), Q_TEX_STONE, 0);
    push_quad((Vec3){ W, 0,  L}, (Vec3){ W, 0, -L}, (Vec3){ W, H, -L}, (Vec3){ W, H,  L}, 4.0f, 2.0f, rgba(112, 92, 74, 255), Q_TEX_STONE, 0);

    /* Ceiling gothic rafters (reward looking UP with unlocked pitch!) */
    for (int i = -1; i <= 1; ++i) {
        push_box_rot((Vec3){0.0f, H - 0.35f, (float)i * 5.0f}, (Vec3){W, 0.35f, 0.4f}, 0.0f,
                     rgba(135, 100, 68, 255), Q_TEX_BRONZE);
    }

    /* Corner pillars */
    push_box_rot((Vec3){-7.8f, H * 0.5f,  8.6f}, (Vec3){0.7f, H * 0.5f, 0.7f}, 0.0f, rgba(145, 110, 74, 255), Q_TEX_BRONZE);
    push_box_rot((Vec3){ 7.8f, H * 0.5f,  8.6f}, (Vec3){0.7f, H * 0.5f, 0.7f}, 0.0f, rgba(145, 110, 74, 255), Q_TEX_BRONZE);
    push_box_rot((Vec3){-7.8f, H * 0.5f, -8.6f}, (Vec3){0.7f, H * 0.5f, 0.7f}, 0.0f, rgba(145, 110, 74, 255), Q_TEX_BRONZE);
    push_box_rot((Vec3){ 7.8f, H * 0.5f, -8.6f}, (Vec3){0.7f, H * 0.5f, 0.7f}, 0.0f, rgba(145, 110, 74, 255), Q_TEX_BRONZE);

    /* Starry Quake Slipgate Arch at Z = -9.6 (portal you entered from!) */
    push_box_rot((Vec3){-1.6f, 1.8f, -9.5f}, (Vec3){0.3f, 1.8f, 0.35f}, 0.0f, rgba(160, 125, 80, 255), Q_TEX_BRONZE);
    push_box_rot((Vec3){ 1.6f, 1.8f, -9.5f}, (Vec3){0.3f, 1.8f, 0.35f}, 0.0f, rgba(160, 125, 80, 255), Q_TEX_BRONZE);
    push_box_rot((Vec3){ 0.0f, 3.7f, -9.5f}, (Vec3){1.9f, 0.3f, 0.35f}, 0.0f, rgba(160, 125, 80, 255), Q_TEX_BRONZE);
    push_quad((Vec3){-1.3f, 0.1f, -9.45f}, (Vec3){1.3f, 0.1f, -9.45f},
              (Vec3){1.3f, 3.4f, -9.45f}, (Vec3){-1.3f, 3.4f, -9.45f},
              1.0f, 1.0f, rgba(40, 160, 255, 255), Q_TEX_MARINE, 1);

    /* Animated 3D Overhead Bridge (Room-over-Room! Retracted on [3.1], slides out on [3.2+]) */
    if (g_f3.bridge_t > 0.02f) {
        float bt = g_f3.bridge_t;
        float half_span = 4.5f * bt;
        float by = 3.1f;
        /* Left & right halves sliding inward to meet over the player's head! */
        push_box_rot((Vec3){-W + half_span, by, 1.0f}, (Vec3){half_span, 0.25f, 1.6f}, 0.0f,
                     rgba(165, 130, 88, 255), Q_TEX_BRIDGE);
        push_box_rot((Vec3){ W - half_span, by, 1.0f}, (Vec3){half_span, 0.25f, 1.6f}, 0.0f,
                     rgba(165, 130, 88, 255), Q_TEX_BRIDGE);
        /* Low-poly safety side rails on the bridge */
        push_box_rot((Vec3){0.0f, by + 0.55f, 2.5f}, (Vec3){W * bt, 0.12f, 0.12f}, 0.0f,
                     rgba(205, 155, 70, 255), Q_TEX_BRONZE);
        push_box_rot((Vec3){0.0f, by + 0.55f, -0.5f}, (Vec3){W * bt, 0.12f, 0.12f}, 0.0f,
                     rgba(205, 155, 70, 255), Q_TEX_BRONZE);

        /* Sloped 3D Ramp on the right side (X in [5.5..8.5], Z from -5.5 up to -0.6) */
        if (bt > 0.5f) {
            float ry = by * ((bt - 0.5f) * 2.0f);
            Vec3 r0 = {5.8f, 0.0f, -6.0f}, r1 = {8.4f, 0.0f, -6.0f};
            Vec3 r2 = {8.4f, ry,   -0.6f}, r3 = {5.8f, ry,   -0.6f};
            push_quad(r0, r1, r2, r3, 2.0f, 3.0f, rgba(140, 115, 85, 255), Q_TEX_BRIDGE, 0);
            push_quad(r3, r2, r1, r0, 2.0f, 3.0f, rgba(95, 75, 58, 255), Q_TEX_BRIDGE, 0);
        }
    }

    /* Rotating Low-Poly Centerpiece (visible on [3.2]..[3.7] for pipeline inspection!) */
    if (g_f3.slide >= 1 && g_f3.slide <= 6) {
        push_lowpoly_centerpiece((Vec3){0.0f, 0.0f, 5.2f}, g_f3.time * 0.9f);
    }

    /* Eternal 2v2 AI Brawl (2 Red Demons vs 2 Blue Space Marines) on [3.8]! */
    if (g_f3.slide == 7) {
        for (int i = 0; i < NUM_FIGHTERS; ++i) {
            if (g_fighters[i].alive) push_fighter_mesh(&g_fighters[i]);
        }
        for (int i = 0; i < MAX_ROCKETS; ++i) {
            if (g_rockets[i].life <= 0.0f) continue;
            uint32_t rc = (g_rockets[i].team == 0) ? rgba(255, 120, 40, 255) : rgba(80, 230, 255, 255);
            push_box_rot((Vec3){g_rockets[i].x, g_rockets[i].y, g_rockets[i].z},
                         (Vec3){0.16f, 0.16f, 0.16f}, g_f3.time * 8.0f, rc,
                         (g_rockets[i].team == 0) ? Q_TEX_DEMON : Q_TEX_MARINE);
        }
        for (int i = 0; i < MAX_GIBS; ++i) {
            if (g_gibs[i].life <= 0.0f) continue;
            push_box_rot((Vec3){g_gibs[i].x, g_gibs[i].y, g_gibs[i].z},
                         (Vec3){0.14f, 0.14f, 0.14f}, g_gibs[i].ry, g_gibs[i].color, Q_TEX_BRONZE);
        }
    }
}

/* --- Software 3D Triangle Rasterizer --- */
static inline float edge_fn(float ax, float ay, float bx, float by, float cx, float cy) {
    return (cx - ax) * (by - ay) - (cy - ay) * (bx - ax);
}

/* Near-plane clip a triangle against z >= near_z (produces 0, 1, or 2 triangles) */
static int clip_tri_near(const Vert3 in[3], float near_z, Vert3 out[6]) {
    Vert3 inside[3], outside[3];
    int n_in = 0, n_out = 0;
    for (int i = 0; i < 3; ++i) {
        if (in[i].z >= near_z) inside[n_in++] = in[i];
        else                   outside[n_out++] = in[i];
    }
    if (n_in == 0) return 0;
    if (n_in == 3) {
        out[0] = in[0]; out[1] = in[1]; out[2] = in[2];
        return 1;
    }
    if (n_in == 1) {
        float t1 = (near_z - inside[0].z) / (outside[0].z - inside[0].z);
        float t2 = (near_z - inside[0].z) / (outside[1].z - inside[0].z);
        out[0] = inside[0];
        out[1] = (Vert3){
            inside[0].x + (outside[0].x - inside[0].x) * t1,
            inside[0].y + (outside[0].y - inside[0].y) * t1, near_z,
            inside[0].u + (outside[0].u - inside[0].u) * t1,
            inside[0].v + (outside[0].v - inside[0].v) * t1
        };
        out[2] = (Vert3){
            inside[0].x + (outside[1].x - inside[0].x) * t2,
            inside[0].y + (outside[1].y - inside[0].y) * t2, near_z,
            inside[0].u + (outside[1].u - inside[0].u) * t2,
            inside[0].v + (outside[1].v - inside[0].v) * t2
        };
        return 1;
    }
    /* n_in == 2 -> produces 2 triangles */
    float t1 = (near_z - inside[0].z) / (outside[0].z - inside[0].z);
    float t2 = (near_z - inside[1].z) / (outside[0].z - inside[1].z);
    Vert3 c1 = {
        inside[0].x + (outside[0].x - inside[0].x) * t1,
        inside[0].y + (outside[0].y - inside[0].y) * t1, near_z,
        inside[0].u + (outside[0].u - inside[0].u) * t1,
        inside[0].v + (outside[0].v - inside[0].v) * t1
    };
    Vert3 c2 = {
        inside[1].x + (outside[0].x - inside[1].x) * t2,
        inside[1].y + (outside[0].y - inside[1].y) * t2, near_z,
        inside[1].u + (outside[0].u - inside[1].u) * t2,
        inside[1].v + (outside[0].v - inside[1].v) * t2
    };
    out[0] = inside[0]; out[1] = inside[1]; out[2] = c1;
    out[3] = inside[1]; out[4] = c2;        out[5] = c1;
    return 2;
}

static void rasterize_tri(const Vert3 v[3], uint32_t flat_col, float light,
                          uint8_t tex_id, uint8_t is_slip, int mode) {
    /*
     * mode:
     *   0 = Points only ([3.3])
     *   1 = Wireframe ([3.4])
     *   2 = Monotone flat WITHOUT Z-buffer ([3.5])
     *   3 = 2D Z-buffer ON + Depth Map shading ([3.6])
     *   4 = 2D Z-buffer ON + Flat Lighting N·L ([3.7])
     *   5 = 2D Z-buffer ON + 1996 Textures + Lighting ([3.1], [3.2], [3.8])
     */
    const float focal = (float)FB_H * 0.90f;
    const float hw = (float)FB_W * 0.5f;
    const float hh = (float)FB_H * 0.5f;

    float sx[3], sy[3], iz[3], uz[3], vz[3];
    for (int i = 0; i < 3; ++i) {
        iz[i] = 1.0f / v[i].z;
        sx[i] = hw + v[i].x * focal * iz[i];
        sy[i] = hh - v[i].y * focal * iz[i];
        uz[i] = v[i].u * iz[i];
        vz[i] = v[i].v * iz[i];
    }

    if (mode == 0) {
        /* Stage 1: Vertex Cloud */
        for (int i = 0; i < 3; ++i) {
            int ix = (int)sx[i], iy = (int)sy[i];
            if ((unsigned)ix < FB_W && (unsigned)iy < FB_H) {
                draw_disc(ix, iy, 1, rgba(210, 235, 255, 255));
                g_f3.verts_drawn++;
            }
        }
        return;
    }

    if (mode == 1) {
        /* Stage 2: Wireframe */
        uint32_t wc = rgba(0, 230, 255, 255);
        draw_line((int)sx[0], (int)sy[0], (int)sx[1], (int)sy[1], wc, 1.0f);
        draw_line((int)sx[1], (int)sy[1], (int)sx[2], (int)sy[2], wc, 1.0f);
        draw_line((int)sx[2], (int)sy[2], (int)sx[0], (int)sy[0], wc, 1.0f);
        g_f3.tris_drawn++;
        return;
    }

    float area = edge_fn(sx[0], sy[0], sx[1], sy[1], sx[2], sy[2]);
    if (fabsf(area) < 0.5f) return;
    /* Keep consistent winding for barycentric coords */
    int i0 = 0, i1 = 1, i2 = 2;
    if (area < 0.0f) { i1 = 2; i2 = 1; area = -area; }
    float inv_area = 1.0f / area;

    int min_x = (int)floorf(fminf(sx[0], fminf(sx[1], sx[2])));
    int max_x = (int)ceilf (fmaxf(sx[0], fmaxf(sx[1], sx[2])));
    int min_y = (int)floorf(fminf(sy[0], fminf(sy[1], sy[2])));
    int max_y = (int)ceilf (fmaxf(sy[0], fmaxf(sy[1], sy[2])));
    if (min_x < 0) min_x = 0;
    if (min_y < 0) min_y = 0;
    if (max_x >= FB_W) max_x = FB_W - 1;
    if (max_y >= FB_H) max_y = FB_H - 1;
    if (min_x > max_x || min_y > max_y) return;

    g_f3.tris_drawn++;
    const uint32_t *tex = g_qtex[tex_id % 6];
    uint32_t shaded_flat = shade_color(flat_col, light);
    uint32_t mono_col = rgba(135, 148, 170, 255);

    for (int y = min_y; y <= max_y; ++y) {
        float py = (float)y + 0.5f;
        uint32_t *fb_row = &g_fb[y * FB_W];
        float    *zb_row = &g_zbuf2d[y * FB_W];

        for (int x = min_x; x <= max_x; ++x) {
            float px = (float)x + 0.5f;
            float w0 = edge_fn(sx[i1], sy[i1], sx[i2], sy[i2], px, py);
            if (w0 < 0.0f) continue;
            float w1 = edge_fn(sx[i2], sy[i2], sx[i0], sy[i0], px, py);
            if (w1 < 0.0f) continue;
            float w2 = edge_fn(sx[i0], sy[i0], sx[i1], sy[i1], px, py);
            if (w2 < 0.0f) continue;

            w0 *= inv_area; w1 *= inv_area; w2 *= inv_area;
            float cur_iz = w0 * iz[i0] + w1 * iz[i1] + w2 * iz[i2];

            if (mode >= 3) {
                /* 2D Z-Buffer test (larger 1/z = closer!) */
                if (cur_iz <= zb_row[x]) continue;
                zb_row[x] = cur_iz;
            }

            if (mode == 2) {
                /* Stage 3: Monotone flat WITHOUT Z-buffer */
                fb_row[x] = mono_col;
            } else if (mode == 3) {
                /* Stage 4: 2D Z-Buffer Depth Map visualization! */
                float z = 1.0f / cur_iz;
                float d = 1.0f - (z / 18.0f);
                if (d < 0.08f) d = 0.08f;
                if (d > 1.0f) d = 1.0f;
                uint8_t g = (uint8_t)(d * 245.0f);
                fb_row[x] = rgba(g, (uint8_t)(g * 0.96f), (uint8_t)(g < 220 ? g + 25 : 255), 255);
            } else if (mode == 4) {
                /* Stage 5: Flat N·L Lighting */
                fb_row[x] = shaded_flat;
            } else {
                /* Stage 6: 1996 Procedural Textures + Distance Fog + Starry Slipgate */
                float z = 1.0f / cur_iz;
                float u = (w0 * uz[i0] + w1 * uz[i1] + w2 * uz[i2]) * z;
                float tv = (w0 * vz[i0] + w1 * vz[i1] + w2 * vz[i2]) * z;
                if (is_slip) {
                    /* Shimmering starry Quake Slipgate shader! */
                    float su = u * 2.0f - 1.0f, sv = tv * 2.0f - 1.0f;
                    float r = sqrtf(su * su + sv * sv);
                    float swirl = sinf(r * 10.0f - g_f3.time * 5.0f + atan2f(sv, su) * 3.0f);
                    int star_hash = (((int)(u * 40.0f + g_f3.time * 3.0f) * 37) ^ ((int)(tv * 40.0f) * 91)) & 63;
                    uint8_t cr = (uint8_t)(30 + 60 * (0.5f + 0.5f * swirl));
                    uint8_t cg = (uint8_t)(90 + 110 * (0.5f + 0.5f * swirl));
                    uint8_t cb = (uint8_t)(180 + 75 * (0.5f + 0.5f * swirl));
                    if (star_hash == 0) { cr = 255; cg = 255; cb = 255; }
                    fb_row[x] = rgba(cr, cg, cb, 255);
                } else {
                    int tx = ((int)floorf(u * (float)TEX_SZ)) & (TEX_SZ - 1);
                    int ty = ((int)floorf(tv * (float)TEX_SZ)) & (TEX_SZ - 1);
                    float fog = 1.0f / (1.0f + z * z * 0.0045f);
                    fb_row[x] = shade_color(tex[ty * TEX_SZ + tx], light * (0.35f + 0.65f * fog));
                }
            }
        }
    }
}

/* --- 2v2 AI Brawl + 3D Physics Step --- */
static void reset_fighters(void) {
    g_fighters[0] = (Fighter3D){-4.2f, 0.0f,  4.5f, 0,0,0, 0.0f, 0, 3, 1, 0, 0.8f, 1.0f, 0};
    g_fighters[1] = (Fighter3D){-2.8f, 3.35f, 1.0f, 0,0,0, 0.0f, 0, 3, 1, 0, 1.2f, 1.5f, 0};
    g_fighters[2] = (Fighter3D){ 4.2f, 0.0f,  4.5f, 0,0,0, 3.1f, 1, 3, 1, 0, 0.6f, 1.2f, 0};
    g_fighters[3] = (Fighter3D){ 2.8f, 3.35f, 1.0f, 0,0,0, 3.1f, 1, 3, 1, 0, 1.0f, 0.9f, 0};
    memset(g_rockets, 0, sizeof(g_rockets));
    memset(g_gibs, 0, sizeof(g_gibs));
}

static void spawn_gibs(float x, float y, float z, uint32_t col) {
    int n = 0;
    for (int i = 0; i < MAX_GIBS && n < 10; ++i) {
        if (g_gibs[i].life <= 0.0f) {
            float a = frand() * 2.0f * PI_F;
            float spd = 2.0f + frand() * 4.0f;
            g_gibs[i] = (Gib3D){ x, y + 0.8f, z, cosf(a) * spd, 4.0f + frand() * 4.5f, sinf(a) * spd,
                                 frand() * 6.0f, frand() * 6.0f, col, 1.6f };
            n++;
        }
    }
}

static float get_floor_height_at(float x, float z, float cur_y) {
    /* Overhead bridge deck at Y = 3.35 (Z in [-0.6..2.6]) */
    if (g_f3.bridge_t > 0.8f && z >= -0.6f && z <= 2.6f && cur_y >= 2.2f) return 3.35f;
    /* Right-side sloped ramp (X in [5.5..8.7], Z in [-6.0..-0.6]) */
    if (g_f3.bridge_t > 0.8f && x >= 5.5f && x <= 8.7f && z >= -6.0f && z <= -0.6f) {
        float t = (z - (-6.0f)) / 5.4f;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        return t * 3.35f;
    }
    return 0.0f;
}

static void step_ai_brawl(float dt) {
    for (int i = 0; i < NUM_FIGHTERS; ++i) {
        Fighter3D *f = &g_fighters[i];
        if (f->hit_flash > 0.0f) f->hit_flash -= dt;
        if (!f->alive) {
            f->respawn_t -= dt;
            if (f->respawn_t <= 0.0f) {
                f->alive = 1; f->hp = 3;
                f->x = (f->team == 0) ? (-5.5f + frand() * 3.0f) : (2.5f + frand() * 3.0f);
                f->z = 2.5f + frand() * 4.5f;
                f->y = (i & 1) ? 3.35f : 0.0f;
                f->vx = f->vy = f->vz = 0.0f;
            }
            continue;
        }

        /* Pick nearest living enemy */
        int target = -1; float best_d = 1e9f;
        for (int j = 0; j < NUM_FIGHTERS; ++j) {
            if (!g_fighters[j].alive || g_fighters[j].team == f->team) continue;
            float dx = g_fighters[j].x - f->x, dz = g_fighters[j].z - f->z;
            float d = dx * dx + dz * dz;
            if (d < best_d) { best_d = d; target = j; }
        }

        if (target >= 0) {
            float dx = g_fighters[target].x - f->x;
            float dy = g_fighters[target].y - f->y;
            float dz = g_fighters[target].z - f->z;
            float dist = sqrtf(dx * dx + dz * dz) + 0.01f;
            f->yaw = atan2f(dx, dz);

            /* Strafe + approach */
            float strafe = sinf(g_f3.time * 1.7f + (float)i * 2.1f);
            float move_dir = (dist > 4.2f) ? 1.0f : -0.35f;
            f->vx += ((dx / dist) * move_dir * 3.0f + (-dz / dist) * strafe * 2.8f - f->vx) * dt * 3.5f;
            f->vz += ((dz / dist) * move_dir * 3.0f + ( dx / dist) * strafe * 2.8f - f->vz) * dt * 3.5f;

            /* Parabolic 3D jump */
            f->jump_cd -= dt;
            if (f->jump_cd <= 0.0f && f->y <= get_floor_height_at(f->x, f->z, f->y) + 0.05f) {
                f->vy = 6.4f + frand() * 1.8f;
                f->jump_cd = 1.4f + frand() * 1.8f;
            }

            /* Fire 3D rocket! */
            f->fire_cd -= dt;
            if (f->fire_cd <= 0.0f) {
                f->fire_cd = 0.75f + frand() * 0.7f;
                for (int r = 0; r < MAX_ROCKETS; ++r) {
                    if (g_rockets[r].life <= 0.0f) {
                        float d3 = sqrtf(dx * dx + dy * dy + dz * dz) + 0.01f;
                        g_rockets[r] = (Rocket3D){
                            f->x, f->y + 1.0f, f->z,
                            (dx / d3) * 11.5f, (dy / d3) * 11.5f, (dz / d3) * 11.5f,
                            f->team, 2.0f
                        };
                        break;
                    }
                }
            }
        }

        /* 3D Gravity & Arena Bounds */
        f->vy -= 15.0f * dt;
        f->x += f->vx * dt;
        f->y += f->vy * dt;
        f->z += f->vz * dt;

        float fl_y = get_floor_height_at(f->x, f->z, f->y);
        if (f->y < fl_y) { f->y = fl_y; f->vy = 0.0f; }
        if (f->x < -7.2f) { f->x = -7.2f; f->vx = -f->vx * 0.5f; }
        if (f->x >  7.2f) { f->x =  7.2f; f->vx = -f->vx * 0.5f; }
        if (f->z < -5.0f) { f->z = -5.0f; f->vz = -f->vz * 0.5f; }
        if (f->z >  8.0f) { f->z =  8.0f; f->vz = -f->vz * 0.5f; }
    }

    /* Update 3D Rockets & Knockback Impulse */
    for (int r = 0; r < MAX_ROCKETS; ++r) {
        if (g_rockets[r].life <= 0.0f) continue;
        g_rockets[r].life -= dt;
        g_rockets[r].x += g_rockets[r].vx * dt;
        g_rockets[r].y += g_rockets[r].vy * dt;
        g_rockets[r].z += g_rockets[r].vz * dt;
        if (fabsf(g_rockets[r].x) > 8.8f || fabsf(g_rockets[r].z) > 9.8f || g_rockets[r].y < 0.0f) {
            g_rockets[r].life = 0.0f;
            continue;
        }
        for (int i = 0; i < NUM_FIGHTERS; ++i) {
            Fighter3D *f = &g_fighters[i];
            if (!f->alive || f->team == g_rockets[r].team) continue;
            float dx = g_rockets[r].x - f->x;
            float dy = g_rockets[r].y - (f->y + 0.9f);
            float dz = g_rockets[r].z - f->z;
            if (dx * dx + dy * dy + dz * dz < 0.85f) {
                g_rockets[r].life = 0.0f;
                f->hp--;
                f->hit_flash = 0.12f;
                /* 3D Knockback Impulse! */
                f->vx += g_rockets[r].vx * 0.55f;
                f->vz += g_rockets[r].vz * 0.55f;
                f->vy += 4.8f;
                if (f->hp <= 0) {
                    f->alive = 0; f->respawn_t = 1.6f;
                    if (g_rockets[r].team == 0) g_f3.score_demons++;
                    else                        g_f3.score_marines++;
                    spawn_gibs(f->x, f->y, f->z, (f->team == 0) ? rgba(235, 70, 55, 255) : rgba(70, 175, 255, 255));
                }
                break;
            }
        }
    }

    /* Update Bouncing Low-Poly Gibs */
    for (int i = 0; i < MAX_GIBS; ++i) {
        if (g_gibs[i].life <= 0.0f) continue;
        g_gibs[i].life -= dt;
        g_gibs[i].vy -= 15.0f * dt;
        g_gibs[i].x += g_gibs[i].vx * dt;
        g_gibs[i].y += g_gibs[i].vy * dt;
        g_gibs[i].z += g_gibs[i].vz * dt;
        g_gibs[i].ry += dt * 5.0f;
        if (g_gibs[i].y < 0.14f) {
            g_gibs[i].y = 0.14f;
            g_gibs[i].vy = -g_gibs[i].vy * 0.55f;
            g_gibs[i].vx *= 0.78f;
            g_gibs[i].vz *= 0.78f;
        }
    }
}

/* ============================================================================
 * FLOOR 3 PUBLIC LIFECYCLE
 * ============================================================================ */
void floor3_init(void) {
    memset(&g_f3, 0, sizeof(g_f3));
    g_f3.px = 0.0f; g_f3.py = 0.0f; g_f3.pz = -6.8f;
    g_f3.yaw = 0.0f; g_f3.pitch = 0.12f;
    g_f3.on_ground = 1;
    g_f3.rng = 0x5F3759DFu;
    generate_quake_textures();
    reset_fighters();
}

void floor3_set_slide(int slide) {
    if (slide < 0) slide = 0;
    if (slide > 7) slide = 7;
    g_f3.slide = slide;
    g_f3.bridge_target = (slide >= 1) ? 1.0f : 0.0f;
}

void floor3_step(float dt, uint32_t keys, float mouse_dx, float mouse_dy) {
    g_f3.time += dt;

    /* Reversible bridge slide animation ([3.1] <-> [3.2]) */
    float bdiff = g_f3.bridge_target - g_f3.bridge_t;
    g_f3.bridge_t += bdiff * (dt * 4.2f);
    if (fabsf(bdiff) < 0.002f) g_f3.bridge_t = g_f3.bridge_target;

    /* UNLOCKED 3D Camera Yaw + Pitch! */
    if (keys & KEY_LEFT)  g_f3.yaw -= 2.2f * dt;
    if (keys & KEY_RIGHT) g_f3.yaw += 2.2f * dt;
    if (keys & KEY_UP)    g_f3.pitch += 1.6f * dt;
    if (keys & KEY_DOWN)  g_f3.pitch -= 1.6f * dt;
    g_f3.yaw   += mouse_dx * 0.0035f;
    g_f3.pitch -= mouse_dy * 0.0035f;
    if (g_f3.pitch >  1.22f) g_f3.pitch =  1.22f;
    if (g_f3.pitch < -1.22f) g_f3.pitch = -1.22f;

    /* Free 3D movement + jumping onto the bridge! */
    float spd = 5.2f * dt;
    float fx = sinf(g_f3.yaw), fz = cosf(g_f3.yaw);
    float rx = fz, rz = -fx;
    float nx = g_f3.px, nz = g_f3.pz;
    if (keys & KEY_W) { nx += fx * spd; nz += fz * spd; }
    if (keys & KEY_S) { nx -= fx * spd; nz -= fz * spd; }
    if (keys & KEY_D) { nx += rx * spd; nz += rz * spd; }
    if (keys & KEY_A) { nx -= rx * spd; nz -= rz * spd; }

    if (nx > -8.2f && nx < 8.2f) g_f3.px = nx;
    if (nz > -8.8f && nz < 9.0f) g_f3.pz = nz;

    if ((keys & KEY_JUMP) && g_f3.on_ground) {
        g_f3.vy = 6.8f;
        g_f3.on_ground = 0;
    }
    g_f3.vy -= 16.0f * dt;
    g_f3.py += g_f3.vy * dt;

    float fl_y = get_floor_height_at(g_f3.px, g_f3.pz, g_f3.py);
    if (g_f3.py <= fl_y) {
        g_f3.py = fl_y;
        g_f3.vy = 0.0f;
        g_f3.on_ground = 1;
    }

    if (g_f3.slide == 7) step_ai_brawl(dt);
}

void floor3_render(void) {
    /* Map slide 0..7 to exact GPU pipeline stage! */
    int mode = 5;
    if      (g_f3.slide == 2) mode = 0; /* [3.3] Vertex Cloud */
    else if (g_f3.slide == 3) mode = 1; /* [3.4] Wireframe */
    else if (g_f3.slide == 4) mode = 2; /* [3.5] Monotone Flat WITHOUT Z-Buffer */
    else if (g_f3.slide == 5) mode = 3; /* [3.6] 2D Z-Buffer ON (Depth Map) */
    else if (g_f3.slide == 6) mode = 4; /* [3.7] Flat Lighting N·L */
    else                      mode = 5; /* [3.1], [3.2], [3.8] Textured 1996 Quake */

    /* Clear FB & 2D Z-Buffer */
    uint32_t bg = (mode <= 1) ? rgba(5, 8, 14, 255) : rgba(16, 13, 12, 255);
    draw_rect(0, 0, FB_W, FB_H, bg);
    memset(g_zbuf2d, 0, sizeof(g_zbuf2d));

    build_quake_scene();
    g_f3.tris_drawn = 0;
    g_f3.verts_drawn = 0;

    float cy = cosf(g_f3.yaw),   sy = sinf(g_f3.yaw);
    float cp = cosf(g_f3.pitch), sp = sinf(g_f3.pitch);
    float eye_y = g_f3.py + 1.65f;
    Vec3 light_dir = v3_norm((Vec3){0.45f, 0.80f, -0.38f});

    for (int i = 0; i < g_tri_count; ++i) {
        /* On [3.5] (NO Z-buffer), draw in reverse order so back walls & far faces blatantly overwrite front! */
        int idx = (mode == 2) ? (g_tri_count - 1 - i) : i;
        const Tri3D *t = &g_tris[idx];

        /* Face normal & N·L lighting */
        Vec3 n = v3_norm(v3_cross(v3_sub(t->b, t->a), v3_sub(t->c, t->a)));
        float ndl = v3_dot(n, light_dir);
        float light = 0.28f + 0.72f * (ndl > 0.0f ? ndl : -ndl * 0.25f);

        /* Transform 3 vertices into camera space: Yaw then Pitch */
        Vec3 pts[3] = { t->a, t->b, t->c };
        float us[3] = { t->ua, t->ub, t->uc };
        float vs[3] = { t->va, t->vb, t->vc };
        Vert3 cam[3];

        for (int k = 0; k < 3; ++k) {
            float dx = pts[k].x - g_f3.px;
            float dy = pts[k].y - eye_y;
            float dz = pts[k].z - g_f3.pz;
            /* Rotate by -yaw around Y */
            float rx = dx * cy - dz * sy;
            float rz = dx * sy + dz * cy;
            /* Rotate by -pitch around X */
            float ry = dy * cp - rz * sp;
            float fz = dy * sp + rz * cp;
            cam[k] = (Vert3){ rx, ry, fz, us[k], vs[k] };
        }

        /* Back-face cull in camera space (skip on wireframe/points & broken-Z demo!) */
        if (mode >= 3) {
            Vec3 e1 = { cam[1].x - cam[0].x, cam[1].y - cam[0].y, cam[1].z - cam[0].z };
            Vec3 e2 = { cam[2].x - cam[0].x, cam[2].y - cam[0].y, cam[2].z - cam[0].z };
            Vec3 cn = v3_cross(e1, e2);
            if (cn.x * cam[0].x + cn.y * cam[0].y + cn.z * cam[0].z > 0.0f) continue;
        }

        Vert3 clipped[6];
        int ntris = clip_tri_near(cam, 0.18f, clipped);
        for (int ct = 0; ct < ntris; ++ct) {
            rasterize_tri(&clipped[ct * 3], t->color, light, t->tex_id, t->is_slipgate, mode);
        }
    }
}

int   floor3_get_tris_drawn(void)    { return g_f3.tris_drawn; }
int   floor3_get_verts_drawn(void)   { return g_f3.verts_drawn; }
float floor3_get_pitch_deg(void)     { return g_f3.pitch * (180.0f / PI_F); }
int   floor3_get_score_demons(void)  { return g_f3.score_demons; }
int   floor3_get_score_marines(void) { return g_f3.score_marines; }
