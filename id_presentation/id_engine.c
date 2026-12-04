/*
 * id_engine.c — Unified C11 / WASM Diegetic Presentation Engine (Floors 1, 2, 3)
 * Zero idle work: strictly ticks & renders ONLY the active floor.
 *
 * Floor 1 [1.1..1.5]: 1991–1992 Wolfenstein (2D grid, DDA, morph, cos-fix, 1D Z-buf)
 * Floor 2 [2.1..2.6]: 1993 DOOM (2.5D sectors, reversible heights, BSP spinner,
 *                     immortal spawners, hitscan auto-aim, Lift -> Launch -> Starry Slipgate!)
 * Floor 3 [3.1..3.8]: 1996 Quake (True 3D rasterizer in floor3_quake.c)
 */

#include "id_common.h"

/* Shared framebuffer & textures */
uint32_t g_fb[FB_W * FB_H];
uint32_t g_tex[NUM_TEXTURES][TEX_SZ * TEX_SZ];
static float    g_zbuf[FB_W];
static uint32_t g_spr_tex[3][TEX_SZ * TEX_SZ];

void draw_rect(int x0, int y0, int w, int h, uint32_t c) {
    int x1 = x0 + w, y1 = y0 + h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > FB_W) x1 = FB_W;
    if (y1 > FB_H) y1 = FB_H;
    for (int y = y0; y < y1; ++y) {
        uint32_t *row = &g_fb[y * FB_W];
        for (int x = x0; x < x1; ++x) row[x] = c;
    }
}

void draw_line(int x0, int y0, int x1, int y1, uint32_t c, float alpha) {
    int dx = x1 - x0; if (dx < 0) dx = -dx;
    int dy = y1 - y0; if (dy < 0) dy = -dy;
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx - dy;
    for (int i = 0; i < 1200; ++i) {
        if ((unsigned)x0 < FB_W && (unsigned)y0 < FB_H) {
            g_fb[y0 * FB_W + x0] = (alpha >= 0.99f) ? c : blend_color(g_fb[y0 * FB_W + x0], c, alpha);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 <  dx) { err += dx; y0 += sy; }
    }
}

void draw_disc(int cx, int cy, int r, uint32_t c) {
    for (int dy = -r; dy <= r; ++dy) {
        for (int dx = -r; dx <= r; ++dx) {
            if (dx * dx + dy * dy <= r * r) put_px(cx + dx, cy + dy, c);
        }
    }
}

static void draw_dashed_line(int x0, int y0, int x1, int y1, uint32_t c, int dash) {
    int dx = x1 - x0; if (dx < 0) dx = -dx;
    int dy = y1 - y0; if (dy < 0) dy = -dy;
    int sx = (x0 < x1) ? 1 : -1, sy = (y0 < y1) ? 1 : -1, err = dx - dy;
    for (int i = 0; i < 1200; ++i) {
        if (((i / dash) & 1) == 0 && (unsigned)x0 < FB_W && (unsigned)y0 < FB_H) g_fb[y0 * FB_W + x0] = c;
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 <  dx) { err += dx; y0 += sy; }
    }
}

static void draw_rect_outline(int x0, int y0, int w, int h, uint32_t c) {
    draw_line(x0, y0, x0 + w, y0, c, 1.0f);
    draw_line(x0 + w, y0, x0 + w, y0 + h, c, 1.0f);
    draw_line(x0 + w, y0 + h, x0, y0 + h, c, 1.0f);
    draw_line(x0, y0 + h, x0, y0, c, 1.0f);
}

static void draw_spinner(int cx, int cy, int r, float t) {
    const int segs = 8;
    int head = ((int)(t * 10.0f)) % segs;
    for (int i = 0; i < segs; ++i) {
        float a = ((float)i / (float)segs) * 2.0f * PI_F;
        int px = cx + (int)roundf(cosf(a) * (float)r);
        int py = cy + (int)roundf(sinf(a) * (float)r);
        int dist = (head - i + segs) % segs;
        float br = 1.0f - (float)dist / (float)segs;
        uint32_t col = rgba((uint8_t)(70 + 185 * br), (uint8_t)(90 + 140 * br), (uint8_t)(120 + 135 * br), 255);
        draw_disc(px, py, (r >= 6) ? 1 : 0, col);
        put_px(px, py, col);
    }
}

static void stamp_glyph(uint32_t *tex, int ox, int oy, int scale, uint32_t col, const char *rows[7]) {
    for (int r = 0; r < 7; ++r) {
        for (int c = 0; c < 5; ++c) {
            if (rows[r][c] == '#') {
                for (int sy = 0; sy < scale; ++sy) {
                    for (int sx = 0; sx < scale; ++sx) {
                        int x = ox + c * scale + sx, y = oy + r * scale + sy;
                        if (x >= 0 && x < TEX_SZ && y >= 0 && y < TEX_SZ) tex[y * TEX_SZ + x] = col;
                    }
                }
            }
        }
    }
}

static void generate_textures(void) {
    for (int y = 0; y < TEX_SZ; ++y) {
        for (int x = 0; x < TEX_SZ; ++x) {
            uint8_t base = 36;
            if ((x % 16 == 0) || (y % 16 == 0)) base = 58;
            if (x == 0 || y == 0 || x == TEX_SZ - 1 || y == TEX_SZ - 1) base = 85;
            uint8_t n = (uint8_t)(((x * 17 ^ y * 31) & 7));
            g_tex[1][y * TEX_SZ + x] = rgba((uint8_t)(base + n), (uint8_t)(base + 8 + n), (uint8_t)(base + 22 + n), 255);

            uint32_t c2 = rgba(22, 34, 48, 255);
            if (y == 6 || y == 57) c2 = rgba(0, 229, 255, 255);
            else if (x == 2 || x == 61) c2 = rgba(38, 70, 96, 255);
            else if (((x & 7) == 0) && ((y & 7) == 0)) c2 = rgba(45, 90, 120, 255);
            g_tex[2][y * TEX_SZ + x] = c2;

            uint32_t c3 = rgba(42, 30, 22, 255);
            if (y == 6 || y == 57) c3 = rgba(255, 183, 3, 255);
            else if ((x % 8 == 0) || (y % 8 == 0)) c3 = rgba(56, 40, 28, 255);
            g_tex[3][y * TEX_SZ + x] = c3;

            uint32_t c4 = rgba(18, 42, 36, 255);
            if (y == 6 || y == 57) c4 = rgba(80, 250, 165, 255);
            else if (((x + y) & 15) == 0) c4 = rgba(26, 62, 52, 255);
            g_tex[4][y * TEX_SZ + x] = c4;

            float dx = (float)(x - 32), dy = (float)(y - 32);
            float dist = sqrtf(dx * dx + dy * dy);
            uint8_t glow = (dist < 28.0f) ? (uint8_t)(220.0f - dist * 6.0f) : 25;
            uint32_t c5 = rgba(glow, (uint8_t)(glow / 3), (uint8_t)(40 + glow / 2), 255);
            if (((x + y) / 6) % 2 == 0 && (x < 6 || x > 57 || y < 6 || y > 57)) c5 = rgba(255, 190, 11, 255);
            g_tex[5][y * TEX_SZ + x] = c5;

            uint8_t b6 = 44 + (uint8_t)((x * 13 ^ y * 29) & 11);
            uint32_t c6 = rgba((uint8_t)(b6 + 24), (uint8_t)(b6 + 6), (uint8_t)(b6 + 10), 255);
            if (y == 0 || y == 31 || y == 63 || x == 0 || x == 63) c6 = rgba(28, 18, 22, 255);
            if (y == 4 || y == 59) c6 = rgba(235, 94, 40, 255);
            g_tex[6][y * TEX_SZ + x] = c6;

            uint32_t c7 = rgba(48, 52, 62, 255);
            if (y < 10) c7 = (((x + y) / 6) % 2 == 0) ? rgba(255, 183, 3, 255) : rgba(24, 24, 28, 255);
            else if ((x % 16) == 0) c7 = rgba(32, 36, 44, 255);
            g_tex[7][y * TEX_SZ + x] = c7;

            /* 8: Slipgate arch frame (interior is dynamically animated with stars in render_floor2!) */
            uint32_t c8 = rgba(20, 28, 48, 255);
            if (x < 7 || x > 56 || y < 7 || y > 56) c8 = rgba(165, 125, 72, 255);
            g_tex[8][y * TEX_SZ + x] = c8;
        }
    }
    const char *g_I[7] = {"#####","..#..","..#..","..#..","..#..","..#..","#####"};
    const char *g_D[7] = {"####.","#...#","#...#","#...#","#...#","#...#","####."};
    const char *g_1[7] = {"..#..",".##..","..#..","..#..","..#..","..#..","#####"};
    const char *g_sl[7]= {"....#","...#.","...#.","..#..",".#...",".#...","#...."};
    const char *g_d[7] = {"....#","....#",".####","#...#","#...#","#...#",".####"};
    const char *g_C[7] = {".####","#....","#....","#....","#....","#....",".####"};
    const char *g_O[7] = {".###.","#...#","#...#","#...#","#...#","#...#",".###."};
    const char *g_S[7] = {".####","#....","#....",".###.","....#","....#","####."};
    const char *g_F[7] = {"#####","#....","#....","####.","#....","#....","#...."};
    const char *g_2[7] = {".###.","#...#","....#","..##.",".#...","#....","#####"};
    stamp_glyph(g_tex[2], 14, 18, 3, rgba(0, 240, 255, 255), g_I);
    stamp_glyph(g_tex[2], 34, 18, 3, rgba(0, 240, 255, 255), g_D);
    stamp_glyph(g_tex[3],  6, 20, 3, rgba(255, 209, 102, 255), g_1);
    stamp_glyph(g_tex[3], 24, 20, 3, rgba(255, 209, 102, 255), g_sl);
    stamp_glyph(g_tex[3], 42, 20, 3, rgba(255, 209, 102, 255), g_d);
    stamp_glyph(g_tex[4],  6, 22, 3, rgba(128, 237, 153, 255), g_C);
    stamp_glyph(g_tex[4], 24, 22, 3, rgba(128, 237, 153, 255), g_O);
    stamp_glyph(g_tex[4], 42, 22, 3, rgba(128, 237, 153, 255), g_S);
    stamp_glyph(g_tex[5], 14, 18, 3, rgba(255, 255, 255, 255), g_F);
    stamp_glyph(g_tex[5], 34, 18, 3, rgba(255, 255, 255, 255), g_2);

    /* Sprites 0, 1, 2 */
    for (int y = 0; y < TEX_SZ; ++y) {
        for (int x = 0; x < TEX_SZ; ++x) {
            float dx = (float)(x - 32) / 32.0f, dy = (float)(y - 30) / 32.0f;
            float r = sqrtf(dx * dx + dy * dy);
            uint32_t c0 = 0;
            if (r < 0.42f) {
                float core = 1.0f - r / 0.42f;
                c0 = rgba((uint8_t)(80 + 175 * core), (uint8_t)(220 + 35 * core), 255, 255);
            } else if (y > 42 && y < 60 && x > 22 && x < 42) {
                c0 = (y == 44 || y == 58) ? rgba(0, 229, 255, 255) : rgba(70, 90, 115, 255);
            }
            g_spr_tex[0][y * TEX_SZ + x] = c0;

            uint32_t c1 = 0;
            int ax = x - 32; if (ax < 0) ax = -ax;
            int ay = y - 28; if (ay < 0) ay = -ay;
            if (ax + ay < 18) c1 = rgba(255, (ax + ay > 14) ? 255 : 190, 90, 255);
            else if (y >= 48 && y <= 60 && ax < 12) c1 = rgba(90, 65, 50, 255);
            g_spr_tex[1][y * TEX_SZ + x] = c1;

            uint32_t c2 = 0;
            int ix = x - 32, adx = ix < 0 ? -ix : ix;
            if (y >= 6 && y <= 18 && adx >= 8 && adx <= 16 && (y - 6) >= (16 - adx)) c2 = rgba(255, 200, 120, 255);
            float hr = sqrtf((float)(ix * ix + (y - 20) * (y - 20)));
            if (hr < 11.0f) {
                c2 = rgba(190, 48, 56, 255);
                if (y >= 17 && y <= 21 && adx >= 3 && adx <= 6) c2 = rgba(255, 240, 80, 255);
            }
            if (y >= 29 && y <= 50 && adx <= (14 - (y - 29) / 4)) {
                c2 = rgba(145, 36, 46, 255);
                float cr = sqrtf((float)(ix * ix + (y - 39) * (y - 39)));
                if (cr < 5.5f) c2 = rgba(0, 245, 255, 255);
                else if (cr < 7.5f) c2 = rgba(255, 190, 11, 255);
            }
            if (y > 50 && y <= 61 && adx >= 3 && adx <= 9) c2 = rgba(105, 28, 36, 255);
            g_spr_tex[2][y * TEX_SZ + x] = c2;
        }
    }
}

/* --- Floor 1 Data --- */
#define F1_MAP_W 16
#define F1_MAP_H 16
#define F1_SPRITES 6

static const uint8_t g_f1_map[F1_MAP_H][F1_MAP_W] = {
    {1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},
    {1,0,0,0,0,0,2,0,0,3,0,0,0,0,5,1},
    {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1},
    {1,0,2,2,0,0,0,0,0,0,0,4,4,0,0,1},
    {1,0,2,0,0,0,3,0,0,4,0,0,4,0,0,1},
    {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1},
    {1,0,0,0,1,0,0,0,0,0,0,1,0,0,0,1},
    {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1},
    {1,0,0,0,1,0,0,0,0,0,0,1,0,0,0,1},
    {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1},
    {1,0,3,0,0,0,4,0,0,2,0,0,3,0,0,1},
    {1,0,3,3,0,0,0,0,0,0,0,3,3,0,0,1},
    {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1},
    {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1},
    {1,0,0,0,0,2,0,0,0,0,4,0,0,0,0,1},
    {1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},
};

typedef struct { float x, y; uint32_t color; uint8_t kind; } F1Sprite;
static const F1Sprite g_f1_sprites[F1_SPRITES] = {
    { 7.5f,  7.5f, 0xFFFFD166u, 1 }, { 4.5f,  2.5f, 0xFF56CFE1u, 0 },
    {11.5f,  2.5f, 0xFF80ED99u, 0 }, { 7.5f, 12.5f, 0xFFF72585u, 1 },
    {13.5f,  7.5f, 0xFF4CC9F0u, 0 }, {13.8f,  1.8f, 0xFFFF9F1Cu, 1 },
};

/* --- Floor 2 Data --- */
#define F2_MAX_SECTORS  9
#define F2_MAX_VERTS    8
#define F2_MAX_SPAWNERS 5
#define F2_MAX_SPARKS   48

typedef struct { float x0, y0, x1, y1; int neighbor; uint8_t tex; } Wall25D;
typedef struct {
    float target_floor_z, target_ceil_z, floor_z, ceil_z;
    uint32_t floor_col, ceil_col;
    float light;
    int num_walls;
    Wall25D walls[F2_MAX_VERTS];
    int visited;
    float cx, cy;
} Sector25D;

typedef struct {
    float x, y, base_x, base_y, height;
    int sector_id, alive;
    float respawn_timer, anim_phase, fire_cd;
} Spawner25D;

typedef struct { float x, y, z, vx, vy, vz, life; uint32_t color; } Spark25D;
typedef struct {
    float timer; int hit;
    float dist_2d, delta_z, pitch_deg;
    int aim_sx, aim_sy, hit_sx, hit_sy;
    float start_x, start_y, end_x, end_y;
} ShotXray;

static Sector25D  g_f2_sectors[F2_MAX_SECTORS];
static Spawner25D g_f2_spawners[F2_MAX_SPAWNERS];
static Spark25D   g_f2_sparks[F2_MAX_SPARKS];
static ShotXray   g_f2_xray;

typedef struct { float x0, y0, x1, y1; } BspSplit;
static const BspSplit g_f2_splits[6] = {
    { 0.0f,  6.2f, 16.0f,  6.2f }, { 0.0f,  8.0f, 16.0f,  8.0f },
    { 0.0f,  0.5f, 16.0f,  0.5f }, { 4.5f,  0.5f,  4.5f,  6.2f },
    {10.5f,  0.5f, 10.5f,  6.2f }, {10.0f,  8.0f, 10.0f, 13.0f },
};

static void build_sector(int id, float fz, float cz, uint32_t fc, uint32_t cc, float light,
                         int n, const float vx[], const float vy[], const int nb[], const uint8_t tex[]) {
    Sector25D *s = &g_f2_sectors[id];
    s->target_floor_z = fz; s->target_ceil_z = cz;
    s->floor_z = 0.0f; s->ceil_z = 4.8f;
    s->floor_col = fc; s->ceil_col = cc; s->light = light;
    s->num_walls = n; s->visited = 0;

    float area2 = 0.0f, cx = 0.0f, cy = 0.0f;
    for (int i = 0; i < n; ++i) {
        int j = (i + 1) % n;
        area2 += vx[i] * vy[j] - vx[j] * vy[i];
        cx += vx[i]; cy += vy[i];
    }
    s->cx = cx / (float)n; s->cy = cy / (float)n;

    if (area2 < 0.0f) {
        for (int i = 0; i < n; ++i) {
            int j = (i + 1) % n;
            s->walls[i] = (Wall25D){ vx[i], vy[i], vx[j], vy[j], nb[i], tex[i] };
        }
    } else {
        for (int i = 0; i < n; ++i) {
            int rev = (n - 1) - i, nxt = (rev + 1) % n;
            s->walls[i] = (Wall25D){ vx[nxt], vy[nxt], vx[rev], vy[rev], nb[rev], tex[rev] };
        }
    }
}

static void f2_reset_spawners(void) {
    g_f2_spawners[0] = (Spawner25D){ 5.4f, 10.5f, 5.4f, 10.5f, 1.5f, 3, 1, 0.0f, 0.0f, 1.4f };
    g_f2_spawners[1] = (Spawner25D){ 7.5f, 10.5f, 7.5f, 10.5f, 1.5f, 3, 1, 0.0f, 1.5f, 2.0f };
    g_f2_spawners[2] = (Spawner25D){12.6f,  2.8f,12.6f,  2.8f, 1.5f, 5, 1, 0.0f, 2.3f, 2.3f };
    g_f2_spawners[3] = (Spawner25D){ 7.5f, -1.8f, 7.5f, -1.8f, 1.5f, 7, 1, 0.0f, 0.7f, 1.9f };
    g_f2_spawners[4] = (Spawner25D){12.5f, 10.6f,12.5f, 10.6f, 1.5f, 6, 1, 0.0f, 3.1f, 2.1f };
}

static void init_floor2_map(void) {
    { const float vx[8]={4.5f,6.2f,8.8f,10.5f,11.2f,10.0f,5.0f,3.8f}, vy[8]={0.5f,0.5f,0.5f,0.5f,4.8f,6.2f,6.2f,4.8f};
      const int nb[8]={-1,7,-1,5,-1,1,-1,4}; const uint8_t tx[8]={6,7,6,7,6,7,6,7};
      build_sector(0, 0.0f, 5.2f, rgba(28,30,38,255), rgba(16,18,26,255), 1.0f, 8, vx, vy, nb, tx); }
    { const float vx[4]={5.0f,10.0f,10.0f,5.0f}, vy[4]={6.2f,6.2f,7.1f,7.1f};
      const int nb[4]={0,-1,2,-1}; const uint8_t tx[4]={7,6,7,6};
      build_sector(1, 0.7f, 5.2f, rgba(38,42,52,255), rgba(18,20,28,255), 0.95f, 4, vx, vy, nb, tx); }
    { const float vx[4]={5.0f,10.0f,10.0f,5.0f}, vy[4]={7.1f,7.1f,8.0f,8.0f};
      const int nb[4]={1,-1,3,-1}; const uint8_t tx[4]={7,6,7,6};
      build_sector(2, 1.4f, 5.2f, rgba(46,50,62,255), rgba(20,22,30,255), 0.92f, 4, vx, vy, nb, tx); }
    { const float vx[4]={3.5f,10.0f,10.0f,3.5f}, vy[4]={8.0f,8.0f,12.8f,12.8f};
      const int nb[4]={2,6,-1,-1}; const uint8_t tx[4]={7,5,2,6};
      build_sector(3, 2.2f, 5.8f, rgba(54,42,46,255), rgba(24,18,28,255), 1.0f, 4, vx, vy, nb, tx); }
    { const float vx[4]={1.2f,4.5f,3.8f,1.2f}, vy[4]={1.2f,0.5f,4.8f,4.2f};
      const int nb[4]={-1,0,-1,-1}; const uint8_t tx[4]={4,7,4,2};
      build_sector(4, 0.3f, 4.2f, rgba(22,38,34,255), rgba(14,24,22,255), 0.85f, 4, vx, vy, nb, tx); }
    { const float vx[4]={10.5f,14.5f,14.5f,11.2f}, vy[4]={0.5f,1.2f,4.5f,4.8f};
      const int nb[4]={-1,-1,-1,0}; const uint8_t tx[4]={3,3,3,7};
      build_sector(5, -0.8f, 5.0f, rgba(44,30,20,255), rgba(22,16,14,255), 0.80f, 4, vx, vy, nb, tx); }
    { const float vx[4]={10.0f,14.8f,14.8f,10.0f}, vy[4]={8.0f,8.0f,12.8f,12.8f};
      const int nb[4]={-1,-1,-1,3}; const uint8_t tx[4]={6,5,6,5};
      build_sector(6, 2.2f, 5.0f, rgba(36,26,48,255), rgba(18,12,26,255), 0.85f, 4, vx, vy, nb, tx); }
    { const float vx[6]={5.2f,6.4f,8.6f,9.8f,8.8f,6.2f}, vy[6]={-2.8f,-2.8f,-2.8f,-2.8f,0.5f,0.5f};
      const int nb[6]={-1,8,-1,-1,0,-1}; const uint8_t tx[6]={2,8,2,6,7,6};
      build_sector(7, 0.2f, 4.6f, rgba(24,34,48,255), rgba(12,18,28,255), 0.90f, 6, vx, vy, nb, tx); }
    { /* Sector 8: DOOM Lift -> Sharp Launch Up -> Starry Quake Slipgate on south wall (tex=8)! */
      const float vx[4]={6.4f,8.6f,8.6f,6.4f}, vy[4]={-4.6f,-4.6f,-2.8f,-2.8f};
      const int nb[4]={-1,-1,7,-1}; const uint8_t tx[4]={8,6,7,6};
      build_sector(8, 0.2f, 6.4f, rgba(0,95,120,255), rgba(12,26,42,255), 1.0f, 4, vx, vy, nb, tx); }
    f2_reset_spawners();
    memset(g_f2_sparks, 0, sizeof(g_f2_sparks));
    memset(&g_f2_xray, 0, sizeof(g_f2_xray));
}

static int point_in_sector(int sid, float px, float py) {
    const Sector25D *s = &g_f2_sectors[sid];
    int pos = 0, neg = 0;
    for (int i = 0; i < s->num_walls; ++i) {
        float ex = s->walls[i].x1 - s->walls[i].x0, ey = s->walls[i].y1 - s->walls[i].y0;
        float cross = ex * (py - s->walls[i].y0) - ey * (px - s->walls[i].x0);
        if (cross > 1e-4f) pos++; else if (cross < -1e-4f) neg++;
    }
    return (pos == 0 || neg == 0);
}

static int find_sector(float px, float py, int fallback) {
    for (int i = 0; i < F2_MAX_SECTORS; ++i) if (point_in_sector(i, px, py)) return i;
    return fallback;
}

/* --- Unified Engine State --- */
typedef struct {
    int   floor;            /* 1, 2, or 3 */
    int   slide;
    int   last_slide[7];
    float time;

    int   trans_active, trans_target_floor, trans_dir, trans_swapped;
    float trans_t;

    /* Floor 1 */
    float f1_px, f1_py, f1_angle, f1_morph, f1_morph_target;
    int   f1_fix_fisheye, f1_dda_steps;
    float f1_center_dist, f1_center_raw;

    /* Floor 2 */
    float f2_px, f2_py, f2_angle, f2_eye_z;
    int   f2_sector;
    float f2_height_morph, f2_height_target, f2_gun_deploy;
    int   f2_auto_aim, f2_bsp_xray, f2_step_draw, f2_sectors_drawn, f2_npcs_alive;
    float f2_step_timer, f2_muzzle_flash, f2_god_spark;
    /* DOOM Lift -> Launch -> Starry Slipgate state machine */
    int   f2_lift_phase; /* 0=idle, 1=lowering, 2=pause, 3=launching_up, 4=slipgate_open */
    float f2_lift_offset, f2_lift_pause;
} EngineState;

static EngineState g_st;

/* --- Floor 1 --- */
typedef struct { float raw_dist, perp_dist, hit_x, hit_y, wall_u; int side, tile, steps; } F1Hit;

static F1Hit f1_cast_ray(float ox, float oy, float ra, float ca) {
    float rdx = cosf(ra), rdy = sinf(ra);
    if (fabsf(rdx) < 1e-6f) rdx = (rdx >= 0.0f) ? 1e-6f : -1e-6f;
    if (fabsf(rdy) < 1e-6f) rdy = (rdy >= 0.0f) ? 1e-6f : -1e-6f;
    int mx = (int)ox, my = (int)oy;
    float dx = fabsf(1.0f / rdx), dy = fabsf(1.0f / rdy);
    int sx = (rdx < 0.0f) ? -1 : 1, sy = (rdy < 0.0f) ? -1 : 1;
    float side_x = (rdx < 0.0f) ? (ox - (float)mx) * dx : ((float)(mx + 1) - ox) * dx;
    float side_y = (rdy < 0.0f) ? (oy - (float)my) * dy : ((float)(my + 1) - oy) * dy;
    int side = 0, tile = 1, steps = 0;
    for (; steps < 64; ++steps) {
        if (side_x < side_y) { side_x += dx; mx += sx; side = 0; }
        else                 { side_y += dy; my += sy; side = 1; }
        if (mx < 0 || mx >= F1_MAP_W || my < 0 || my >= F1_MAP_H) { tile = 1; break; }
        tile = g_f1_map[my][mx];
        if (tile > 0) break;
    }
    float raw = (side == 0) ? (side_x - dx) : (side_y - dy);
    if (raw < 0.05f) raw = 0.05f;
    float hx = ox + rdx * raw, hy = oy + rdy * raw;
    F1Hit h = { raw, raw * cosf(ra - ca), hx, hy, (side == 0) ? (hy - floorf(hy)) : (hx - floorf(hx)), side, tile, steps + 1 };
    if (h.perp_dist < 0.05f) h.perp_dist = 0.05f;
    return h;
}

static void f1_render_2d(int ox, int oy, int cell, int show_rays) {
    for (int y = 0; y < F1_MAP_H; ++y) {
        for (int x = 0; x < F1_MAP_W; ++x) {
            uint8_t t = g_f1_map[y][x];
            uint32_t col = rgba(14, 18, 26, 255);
            if (t == 1) col = rgba(52, 68, 92, 255);
            else if (t == 2) col = rgba(0, 175, 210, 255);
            else if (t == 3) col = rgba(230, 155, 20, 255);
            else if (t == 4) col = rgba(60, 200, 130, 255);
            else if (t == 5) col = rgba(245, 70, 120, 255);
            draw_rect(ox + x * cell + 1, oy + y * cell + 1, cell - 2, cell - 2, col);
        }
    }
    for (int i = 0; i < F1_SPRITES; ++i)
        draw_disc(ox + (int)(g_f1_sprites[i].x * (float)cell), oy + (int)(g_f1_sprites[i].y * (float)cell), cell > 12 ? 3 : 2, g_f1_sprites[i].color);
    float fov = PI_F / 3.0f;
    int px = ox + (int)(g_st.f1_px * (float)cell), py = oy + (int)(g_st.f1_py * (float)cell);
    int n = show_rays ? 48 : 16;
    for (int i = 0; i < n; ++i) {
        float ra = g_st.f1_angle + ((float)i / (float)(n - 1) - 0.5f) * fov;
        F1Hit h = f1_cast_ray(g_st.f1_px, g_st.f1_py, ra, g_st.f1_angle);
        int hx = ox + (int)(h.hit_x * (float)cell), hy = oy + (int)(h.hit_y * (float)cell);
        draw_line(px, py, hx, hy, (i == n / 2) ? rgba(255, 95, 95, 255) : rgba(0, 235, 255, 255), show_rays ? 0.55f : 0.25f);
        if (show_rays) draw_disc(hx, hy, 2, rgba(255, 220, 90, 255));
    }
    draw_disc(px, py, cell > 12 ? 4 : 3, rgba(255, 255, 255, 255));
    draw_line(px, py, px + (int)(cosf(g_st.f1_angle) * (float)cell * 0.9f),
                      py + (int)(sinf(g_st.f1_angle) * (float)cell * 0.9f), rgba(255, 80, 80, 255), 1.0f);
}

static void render_floor1(void) {
    if (g_st.f1_morph < 0.02f) {
        draw_rect(0, 0, FB_W, FB_H, rgba(10, 13, 20, 255));
        int cell = 19;
        f1_render_2d((FB_W - F1_MAP_W * cell) / 2, (FB_H - F1_MAP_H * cell) / 2 + 10, cell, g_st.slide >= 1);
        F1Hit c = f1_cast_ray(g_st.f1_px, g_st.f1_py, g_st.f1_angle, g_st.f1_angle);
        g_st.f1_center_dist = c.perp_dist; g_st.f1_center_raw = c.raw_dist; g_st.f1_dda_steps = c.steps;
        return;
    }
    int half_h = FB_H / 2;
    for (int y = 0; y < FB_H; ++y) {
        uint32_t col = (y < half_h)
            ? rgba((uint8_t)(10 + 10 * y / half_h), (uint8_t)(14 + 14 * y / half_h), (uint8_t)(24 + 18 * y / half_h), 255)
            : rgba((uint8_t)(16 + 22 * (y - half_h) / half_h), (uint8_t)(18 + 20 * (y - half_h) / half_h), (uint8_t)(22 + 24 * (y - half_h) / half_h), 255);
        uint32_t *row = &g_fb[y * FB_W];
        for (int x = 0; x < FB_W; ++x) row[x] = col;
    }
    float fov = PI_F / 3.0f, proj = (float)FB_H * 0.92f * g_st.f1_morph;
    for (int x = 0; x < FB_W; ++x) {
        float ra = g_st.f1_angle + (((float)x / (float)FB_W) - 0.5f) * fov;
        F1Hit h = f1_cast_ray(g_st.f1_px, g_st.f1_py, ra, g_st.f1_angle);
        float dist = g_st.f1_fix_fisheye ? h.perp_dist : h.raw_dist;
        g_zbuf[x] = dist;
        if (x == FB_W / 2) { g_st.f1_center_dist = h.perp_dist; g_st.f1_center_raw = h.raw_dist; g_st.f1_dda_steps = h.steps; }
        int lh = (int)(proj / dist), y0 = half_h - lh / 2, y1 = half_h + lh / 2;
        int dy0 = y0 < 0 ? 0 : y0, dy1 = y1 >= FB_H ? FB_H - 1 : y1;
        int tid = (h.tile >= 1 && h.tile < 6) ? h.tile : 1;
        int tx = (int)(h.wall_u * (float)TEX_SZ); if (tx < 0) tx = 0; if (tx >= TEX_SZ) tx = TEX_SZ - 1;
        float shade = (1.0f / (1.0f + dist * dist * 0.032f)) * (h.side ? 0.72f : 1.0f);
        float step = (float)TEX_SZ / (float)(lh > 0 ? lh : 1), tp = (float)(dy0 - y0) * step;
        for (int y = dy0; y <= dy1; ++y) {
            g_fb[y * FB_W + x] = shade_color(g_tex[tid][(((int)tp) & (TEX_SZ - 1)) * TEX_SZ + tx], shade);
            tp += step;
        }
    }
    if (g_st.f1_morph > 0.35f) {
        int order[F1_SPRITES]; float sd[F1_SPRITES];
        for (int i = 0; i < F1_SPRITES; ++i) {
            order[i] = i; float dx = g_f1_sprites[i].x - g_st.f1_px, dy = g_f1_sprites[i].y - g_st.f1_py;
            sd[i] = dx * dx + dy * dy;
        }
        for (int i = 1; i < F1_SPRITES; ++i) {
            int ko = order[i]; float kd = sd[i]; int j = i - 1;
            while (j >= 0 && sd[j] < kd) { order[j + 1] = order[j]; sd[j + 1] = sd[j]; --j; }
            order[j + 1] = ko; sd[j + 1] = kd;
        }
        float bob = sinf(g_st.time * 3.0f) * 6.0f;
        for (int idx = 0; idx < F1_SPRITES; ++idx) {
            const F1Sprite *sp = &g_f1_sprites[order[idx]];
            float dx = sp->x - g_st.f1_px, dy = sp->y - g_st.f1_py, dist = sqrtf(dx * dx + dy * dy);
            if (dist < 0.25f) continue;
            float sa = atan2f(dy, dx) - g_st.f1_angle;
            while (sa > PI_F) sa -= 2.0f * PI_F;
            while (sa < -PI_F) sa += 2.0f * PI_F;
            if (fabsf(sa) > fov * 0.75f) continue;
            float perp = dist * cosf(sa); if (perp < 0.2f) continue;
            int sx_c = (int)((0.5f + sa / fov) * (float)FB_W), sh = (int)((proj * 0.78f) / perp);
            int dy0 = half_h - sh / 2 + (int)(bob / perp), dx0 = sx_c - sh / 2;
            float shade = 1.0f / (1.0f + perp * perp * 0.025f);
            const uint32_t *stex = g_spr_tex[sp->kind & 1u];
            for (int sx = 0; sx < sh; ++sx) {
                int x = dx0 + sx; if (x < 0 || x >= FB_W || perp >= g_zbuf[x]) continue;
                int tx = (sx * TEX_SZ) / sh;
                for (int sy = 0; sy < sh; ++sy) {
                    int y = dy0 + sy; if (y < 0 || y >= FB_H) continue;
                    uint32_t c = stex[((sy * TEX_SZ) / sh) * TEX_SZ + tx];
                    if ((c >> 24) > 0) g_fb[y * FB_W + x] = shade_color(c, shade);
                }
            }
        }
    }
    int cell = 6, ox = FB_W - F1_MAP_W * cell - 14, oy = 14;
    draw_rect(ox - 3, oy - 3, F1_MAP_W * cell + 6, F1_MAP_H * cell + 6, rgba(8, 12, 18, 255));
    f1_render_2d(ox, oy, cell, 1);
}

/* --- Floor 2 --- */
typedef struct { int sector_id, x0, x1, ytop[FB_W], ybot[FB_W]; } PortalJob;
#define MAX_PORTAL_JOBS 32
static PortalJob g_pqueue[MAX_PORTAL_JOBS];

static void f2_spawn_sparks(float x, float y, float z, uint32_t col, int count) {
    int spawned = 0;
    for (int i = 0; i < F2_MAX_SPARKS && spawned < count; ++i) {
        if (g_f2_sparks[i].life <= 0.0f) {
            float a = (float)(i * 73 + spawned * 41) * 0.17f;
            float spd = 1.2f + (float)(spawned % 5) * 0.45f;
            g_f2_sparks[i] = (Spark25D){ x, y, z, cosf(a) * spd, sinf(a) * spd, 1.4f + (float)(spawned % 4) * 0.5f, 0.55f, col };
            spawned++;
        }
    }
}

static float ray_seg_2d(float ox, float oy, float dx, float dy, float x0, float y0, float x1, float y1) {
    float sx = x1 - x0, sy = y1 - y0, denom = dx * sy - dy * sx;
    if (fabsf(denom) < 1e-6f) return 1e9f;
    float qpx = x0 - ox, qpy = y0 - oy;
    float t = (qpx * sy - qpy * sx) / denom, u = (qpx * dy - qpy * dx) / denom;
    return (t > 0.05f && u >= 0.0f && u <= 1.0f) ? t : 1e9f;
}

static void f2_fire_hitscan(void) {
    if (g_st.slide < 3) return;
    g_st.f2_muzzle_flash = 0.14f;
    float dx = cosf(g_st.f2_angle), dy = sinf(g_st.f2_angle);
    float wall_t = 30.0f;
    for (int s = 0; s < F2_MAX_SECTORS; ++s) {
        const Sector25D *sec = &g_f2_sectors[s];
        for (int w = 0; w < sec->num_walls; ++w) {
            if (sec->walls[w].neighbor >= 0) continue;
            float t = ray_seg_2d(g_st.f2_px, g_st.f2_py, dx, dy, sec->walls[w].x0, sec->walls[w].y0, sec->walls[w].x1, sec->walls[w].y1);
            if (t < wall_t) wall_t = t;
        }
    }
    int best_npc = -1; float best_t = wall_t;
    for (int i = 0; i < F2_MAX_SPAWNERS; ++i) {
        if (!g_f2_spawners[i].alive) continue;
        float vx = g_f2_spawners[i].x - g_st.f2_px, vy = g_f2_spawners[i].y - g_st.f2_py;
        float proj = vx * dx + vy * dy;
        if (proj <= 0.2f || proj >= best_t) continue;
        if (fabsf(vx * (-dy) + vy * dx) < 0.65f) { best_t = proj; best_npc = i; }
    }
    int half_w = FB_W / 2, half_h = FB_H / 2;
    float focal = (float)FB_H * 0.85f;
    g_f2_xray.timer = 1.6f; g_f2_xray.aim_sx = half_w; g_f2_xray.aim_sy = half_h;
    g_f2_xray.start_x = g_st.f2_px; g_f2_xray.start_y = g_st.f2_py;
    if (best_npc >= 0) {
        Spawner25D *sp = &g_f2_spawners[best_npc];
        float fz = g_f2_sectors[sp->sector_id].floor_z;
        float mid_z = fz + sp->height * 0.55f, dz = mid_z - g_st.f2_eye_z;
        int can_hit = g_st.f2_auto_aim || (g_st.f2_eye_z >= fz && g_st.f2_eye_z <= fz + sp->height);
        g_f2_xray.dist_2d = best_t; g_f2_xray.delta_z = dz;
        g_f2_xray.pitch_deg = atan2f(dz, best_t) * (180.0f / PI_F);
        g_f2_xray.end_x = sp->x; g_f2_xray.end_y = sp->y;
        if (can_hit) {
            g_f2_xray.hit = 1; g_f2_xray.hit_sx = half_w;
            g_f2_xray.hit_sy = half_h - (int)((dz * focal) / best_t);
            if (g_f2_xray.hit_sy < 12) g_f2_xray.hit_sy = 12;
            if (g_f2_xray.hit_sy >= FB_H - 12) g_f2_xray.hit_sy = FB_H - 12;
            sp->alive = 0; sp->respawn_timer = 1.6f;
            f2_spawn_sparks(sp->x, sp->y, mid_z, rgba(255, 209, 102, 255), 18);
            return;
        }
    }
    g_f2_xray.hit = 0; g_f2_xray.dist_2d = wall_t; g_f2_xray.delta_z = 0.0f; g_f2_xray.pitch_deg = 0.0f;
    g_f2_xray.hit_sx = half_w; g_f2_xray.hit_sy = half_h;
    g_f2_xray.end_x = g_st.f2_px + dx * wall_t; g_f2_xray.end_y = g_st.f2_py + dy * wall_t;
    f2_spawn_sparks(g_f2_xray.end_x, g_f2_xray.end_y, g_st.f2_eye_z, rgba(255, 77, 109, 255), 8);
}

static void f2_render_bsp_minimap(int ox, int oy, float scale, int show_splits) {
    const float y_top = 13.5f;
    for (int s = 0; s < F2_MAX_SECTORS; ++s) {
        const Sector25D *sec = &g_f2_sectors[s];
        uint32_t edge_col = sec->visited ? rgba(0, 235, 255, 255) : rgba(48, 54, 68, 255);
        for (int w = 0; w < sec->num_walls; ++w) {
            int x0 = ox + (int)(sec->walls[w].x0 * scale), y0 = oy + (int)((y_top - sec->walls[w].y0) * scale);
            int x1 = ox + (int)(sec->walls[w].x1 * scale), y1 = oy + (int)((y_top - sec->walls[w].y1) * scale);
            uint32_t wc = (sec->walls[w].neighbor >= 0) ? (sec->visited ? rgba(255,190,11,255) : rgba(75,58,28,255)) : edge_col;
            draw_line(x0, y0, x1, y1, wc, 1.0f);
        }
        int cx = ox + (int)(sec->cx * scale), cy = oy + (int)((y_top - sec->cy) * scale);
        if (!sec->visited) draw_spinner(cx, cy, (scale > 6.5f) ? 6 : 4, g_st.time);
        else if (s == 8 && g_st.slide == 5) draw_disc(cx, cy, 3, rgba(0, 245, 255, 255));
    }
    if (show_splits) {
        for (int i = 0; i < 6; ++i)
            draw_dashed_line(ox + (int)(g_f2_splits[i].x0 * scale), oy + (int)((y_top - g_f2_splits[i].y0) * scale),
                             ox + (int)(g_f2_splits[i].x1 * scale), oy + (int)((y_top - g_f2_splits[i].y1) * scale),
                             rgba(247, 37, 133, 255), 3);
    }
    if (g_st.slide >= 2) {
        for (int i = 0; i < F2_MAX_SPAWNERS; ++i) {
            const Spawner25D *sp = &g_f2_spawners[i];
            if (g_f2_sectors[sp->sector_id].visited)
                draw_disc(ox + (int)(sp->x * scale), oy + (int)((y_top - sp->y) * scale), 2,
                          sp->alive ? rgba(255, 80, 80, 255) : rgba(0, 229, 255, 255));
        }
    }
    if (g_f2_xray.timer > 0.0f)
        draw_line(ox + (int)(g_f2_xray.start_x * scale), oy + (int)((y_top - g_f2_xray.start_y) * scale),
                  ox + (int)(g_f2_xray.end_x * scale), oy + (int)((y_top - g_f2_xray.end_y) * scale),
                  g_f2_xray.hit ? rgba(255, 220, 60, 255) : rgba(255, 77, 109, 255), 1.0f);
    int px = ox + (int)(g_st.f2_px * scale), py = oy + (int)((y_top - g_st.f2_py) * scale);
    draw_disc(px, py, 3, rgba(255, 255, 255, 255));
    draw_line(px, py, px + (int)(cosf(g_st.f2_angle) * scale * 1.4f),
                      py - (int)(sinf(g_st.f2_angle) * scale * 1.4f), rgba(0, 255, 180, 255), 1.0f);
}

/* Shimmering Starry Slipgate pixel evaluator for Floor 2 [2.6] */
static inline uint32_t slipgate_pixel(int tx, int ty, float time) {
    if (tx < 6 || tx > 57 || ty < 6 || ty > 57) return rgba(165, 125, 70, 255);
    float u = ((float)tx / 64.0f) * 2.0f - 1.0f;
    float v = ((float)ty / 64.0f) * 2.0f - 1.0f;
    float r = sqrtf(u * u + v * v);
    float swirl = 0.5f + 0.5f * sinf(r * 9.0f - time * 5.5f + atan2f(v, u) * 3.0f);
    int sx = (int)(tx + time * 12.0f) & 63;
    int sy = (int)(ty + time * 6.0f) & 63;
    if (((sx * 37 ^ sy * 91) & 63) == 0) return rgba(255, 255, 255, 255);
    return rgba((uint8_t)(25 + 65 * swirl), (uint8_t)(80 + 130 * swirl), (uint8_t)(175 + 80 * swirl), 255);
}

static void render_floor2(void) {
    draw_rect(0, 0, FB_W, FB_H, rgba(10, 12, 18, 255));
    for (int x = 0; x < FB_W; ++x) g_zbuf[x] = 1e6f;
    for (int s = 0; s < F2_MAX_SECTORS; ++s) g_f2_sectors[s].visited = 0;

    int qhead = 0, qtail = 0;
    PortalJob *root = &g_pqueue[qtail++];
    root->sector_id = g_st.f2_sector; root->x0 = 0; root->x1 = FB_W - 1;
    for (int x = 0; x < FB_W; ++x) { root->ytop[x] = 0; root->ybot[x] = FB_H - 1; }

    float cos_a = cosf(g_st.f2_angle), sin_a = sinf(g_st.f2_angle);
    float hfov = (float)FB_W * 0.78f, vfov = (float)FB_H * 0.85f;
    int half_w = FB_W / 2, half_h = FB_H / 2;
    int max_jobs = g_st.f2_step_draw ? (1 + ((int)(g_st.f2_step_timer * 2.2f) % 7)) : MAX_PORTAL_JOBS;
    int jobs_done = 0, rendered_cnt[F2_MAX_SECTORS];
    memset(rendered_cnt, 0, sizeof(rendered_cnt));

    while (qhead < qtail && jobs_done < max_jobs) {
        PortalJob job = g_pqueue[qhead++];
        if (rendered_cnt[job.sector_id] >= 2) continue;
        rendered_cnt[job.sector_id]++; jobs_done++;
        Sector25D *sec = &g_f2_sectors[job.sector_id];
        sec->visited = 1;

        for (int w = 0; w < sec->num_walls; ++w) {
            const Wall25D *wall = &sec->walls[w];
            float dx0 = wall->x0 - g_st.f2_px, dy0 = wall->y0 - g_st.f2_py;
            float dx1 = wall->x1 - g_st.f2_px, dy1 = wall->y1 - g_st.f2_py;
            float tz0 = dx0 * cos_a + dy0 * sin_a, tx0 = dx0 * sin_a - dy0 * cos_a;
            float tz1 = dx1 * cos_a + dy1 * sin_a, tx1 = dx1 * sin_a - dy1 * cos_a;
            if (tz0 <= 0.1f && tz1 <= 0.1f) continue;

            float wall_len = sqrtf((wall->x1 - wall->x0) * (wall->x1 - wall->x0) + (wall->y1 - wall->y0) * (wall->y1 - wall->y0));
            float u0 = 0.0f, u1 = wall_len;
            const float near_z = 0.1f;
            if (tz0 < near_z) { float t = (near_z - tz0) / (tz1 - tz0); tx0 += (tx1 - tx0) * t; u0 += (u1 - u0) * t; tz0 = near_z; }
            if (tz1 < near_z) { float t = (near_z - tz1) / (tz0 - tz1); tx1 += (tx0 - tx1) * t; u1 += (u0 - u1) * t; tz1 = near_z; }

            float fx0 = (float)half_w + (tx0 * hfov) / tz0, fx1 = (float)half_w + (tx1 * hfov) / tz1;
            if (fx0 >= fx1) continue;
            int sx0 = (int)ceilf(fx0), sx1 = (int)floorf(fx1);
            int cx0 = sx0 < job.x0 ? job.x0 : sx0, cx1 = sx1 > job.x1 ? job.x1 : sx1;
            if (cx0 > cx1) continue;

            float inv_span = 1.0f / (fx1 - fx0), iz0 = 1.0f / tz0, iz1 = 1.0f / tz1, uz0 = u0 * iz0, uz1 = u1 * iz1;
            int has_portal = (wall->neighbor >= 0 && qtail < MAX_PORTAL_JOBS), p_open = 0, px_min = FB_W, px_max = -1;
            PortalJob *next_job = has_portal ? &g_pqueue[qtail] : NULL;
            if (next_job) {
                next_job->sector_id = wall->neighbor;
                for (int x = cx0; x <= cx1; ++x) { next_job->ytop[x] = FB_H; next_job->ybot[x] = -1; }
            }
            float n_floor = has_portal ? g_f2_sectors[wall->neighbor].floor_z : sec->floor_z;
            float n_ceil  = has_portal ? g_f2_sectors[wall->neighbor].ceil_z  : sec->ceil_z;

            for (int x = cx0; x <= cx1; ++x) {
                int yt = job.ytop[x], yb = job.ybot[x];
                if (yt > yb) continue;
                float alpha = ((float)x + 0.5f - fx0) * inv_span;
                if (alpha < 0.0f) alpha = 0.0f;
                if (alpha > 1.0f) alpha = 1.0f;
                float iz = iz0 + (iz1 - iz0) * alpha, z = 1.0f / iz, u = (uz0 + (uz1 - uz0) * alpha) * z;
                int cy = half_h - (int)(((sec->ceil_z - g_st.f2_eye_z) * vfov) * iz);
                int fy = half_h - (int)(((sec->floor_z - g_st.f2_eye_z) * vfov) * iz);
                float shade = sec->light / (1.0f + z * z * 0.018f);
                uint32_t c_col = shade_color(sec->ceil_col, 0.55f + 0.45f * shade);
                uint32_t f_col = shade_color(sec->floor_col, 0.55f + 0.45f * shade);

                int c_end = cy < yb ? cy : yb;
                for (int y = yt; y <= c_end; ++y) g_fb[y * FB_W + x] = c_col;
                int f_start = fy > yt ? fy : yt;
                for (int y = f_start; y <= yb; ++y) g_fb[y * FB_W + x] = f_col;

                int tx = ((int)floorf(u * 24.0f)) & (TEX_SZ - 1);
                int tid = (wall->tex < NUM_TEXTURES) ? wall->tex : 6;
                float z_over_vfov = z / vfov;

                if (wall->neighbor < 0) {
                    int wy0 = cy > yt ? cy : yt, wy1 = fy < yb ? fy : yb;
                    int is_slip = (tid == 8 && g_st.slide == 5 && g_st.f2_lift_phase >= 3);
                    for (int y = wy0; y <= wy1; ++y) {
                        float wz = g_st.f2_eye_z + (float)(half_h - y) * z_over_vfov;
                        int ty = ((int)floorf(-wz * 24.0f)) & (TEX_SZ - 1);
                        g_fb[y * FB_W + x] = is_slip ? slipgate_pixel(tx, ty, g_st.time)
                                                     : shade_color(g_tex[tid][ty * TEX_SZ + tx], shade);
                    }
                    if (z < g_zbuf[x]) g_zbuf[x] = z;
                } else {
                    int ncy = half_h - (int)(((n_ceil - g_st.f2_eye_z) * vfov) * iz);
                    int nfy = half_h - (int)(((n_floor - g_st.f2_eye_z) * vfov) * iz);
                    if ((g_st.slide == 2 || g_st.f2_bsp_xray) && fy >= yt && fy <= yb)
                        g_fb[fy * FB_W + x] = rgba(247, 37, 133, 255);
                    if (ncy > cy) {
                        int uy0 = cy > yt ? cy : yt, uy1 = ncy < yb ? ncy : yb;
                        for (int y = uy0; y <= uy1; ++y) {
                            float wz = g_st.f2_eye_z + (float)(half_h - y) * z_over_vfov;
                            g_fb[y * FB_W + x] = shade_color(g_tex[tid][(((int)floorf(-wz * 24.0f)) & (TEX_SZ - 1)) * TEX_SZ + tx], shade * 0.9f);
                        }
                    }
                    if (nfy < fy) {
                        int ly0 = nfy > yt ? nfy : yt, ly1 = fy < yb ? fy : yb;
                        for (int y = ly0; y <= ly1; ++y) {
                            float wz = g_st.f2_eye_z + (float)(half_h - y) * z_over_vfov;
                            g_fb[y * FB_W + x] = shade_color(g_tex[7][(((int)floorf((n_floor - wz) * 32.0f)) & (TEX_SZ - 1)) * TEX_SZ + tx], shade);
                        }
                    }
                    int open_t = yt; if (cy > open_t) open_t = cy; if (ncy > open_t) open_t = ncy;
                    int open_b = yb; if (fy < open_b) open_b = fy; if (nfy < open_b) open_b = nfy;
                    if (next_job && open_t <= open_b) {
                        next_job->ytop[x] = open_t; next_job->ybot[x] = open_b;
                        if (x < px_min) px_min = x;
                        if (x > px_max) px_max = x;
                        p_open = 1;
                    }
                }
            }
            if (next_job && p_open) { next_job->x0 = px_min; next_job->x1 = px_max; qtail++; }
        }
    }

    int vis = 0; for (int s = 0; s < F2_MAX_SECTORS; ++s) vis += g_f2_sectors[s].visited;
    g_st.f2_sectors_drawn = vis;

    int alive_cnt = 0;
    if (g_st.slide >= 2) {
        int order[F2_MAX_SPAWNERS]; float ndist[F2_MAX_SPAWNERS];
        for (int i = 0; i < F2_MAX_SPAWNERS; ++i) {
            order[i] = i; if (g_f2_spawners[i].alive) alive_cnt++;
            float dx = g_f2_spawners[i].x - g_st.f2_px, dy = g_f2_spawners[i].y - g_st.f2_py;
            ndist[i] = dx * dx + dy * dy;
        }
        for (int i = 1; i < F2_MAX_SPAWNERS; ++i) {
            int ko = order[i]; float kd = ndist[i]; int j = i - 1;
            while (j >= 0 && ndist[j] < kd) { order[j + 1] = order[j]; ndist[j + 1] = ndist[j]; --j; }
            order[j + 1] = ko; ndist[j + 1] = kd;
        }
        for (int idx = 0; idx < F2_MAX_SPAWNERS; ++idx) {
            Spawner25D *sp = &g_f2_spawners[order[idx]];
            if (!g_f2_sectors[sp->sector_id].visited) continue;
            float fz = g_f2_sectors[sp->sector_id].floor_z;
            float dx = sp->x - g_st.f2_px, dy = sp->y - g_st.f2_py;
            float tz = dx * cos_a + dy * sin_a, tx = dx * sin_a - dy * cos_a;
            if (tz < 0.25f) continue;
            int sx_c = half_w + (int)((tx * hfov) / tz);
            int pad_y = half_h - (int)(((fz - g_st.f2_eye_z) * vfov) / tz);
            int pad_w = (int)((0.55f * hfov) / tz); if (pad_w < 4) pad_w = 4;
            if (sx_c >= 0 && sx_c < FB_W && tz < g_zbuf[sx_c]) {
                draw_rect(sx_c - pad_w / 2, pad_y - 2, pad_w, 4, sp->alive ? rgba(0,229,255,255) : rgba(255,190,11,255));
                if (!sp->alive) draw_spinner(sx_c, pad_y - 16, 6, g_st.time);
            }
            if (!sp->alive) continue;
            float bob = sinf(sp->anim_phase * 4.0f) * 0.06f;
            int y_top = half_h - (int)(((fz + sp->height + bob - g_st.f2_eye_z) * vfov) / tz);
            int y_bot = half_h - (int)(((fz + bob - g_st.f2_eye_z) * vfov) / tz);
            int sh = y_bot - y_top; if (sh < 4) continue;
            int sw = (sh * 7) / 8, dx0 = sx_c - sw / 2;
            float shade = 1.0f / (1.0f + tz * tz * 0.015f);
            for (int sx = 0; sx < sw; ++sx) {
                int x = dx0 + sx; if (x < 0 || x >= FB_W || tz >= g_zbuf[x]) continue;
                int u = (sx * TEX_SZ) / sw;
                for (int sy = 0; sy < sh; ++sy) {
                    int y = y_top + sy; if (y < 0 || y >= FB_H) continue;
                    uint32_t c = g_spr_tex[2][((sy * TEX_SZ) / sh) * TEX_SZ + u];
                    if ((c >> 24) > 0) g_fb[y * FB_W + x] = shade_color(c, shade);
                }
            }
            if (g_st.slide == 3 || g_st.slide == 4)
                draw_rect_outline(dx0, y_top, sw, sh, (fz > g_st.f2_eye_z - 0.5f) ? rgba(255,209,102,255) : rgba(0,229,255,255));
        }
    }
    g_st.f2_npcs_alive = alive_cnt;

    for (int i = 0; i < F2_MAX_SPARKS; ++i) {
        if (g_f2_sparks[i].life <= 0.0f) continue;
        float dx = g_f2_sparks[i].x - g_st.f2_px, dy = g_f2_sparks[i].y - g_st.f2_py;
        float tz = dx * cos_a + dy * sin_a, tx = dx * sin_a - dy * cos_a;
        if (tz < 0.2f) continue;
        int sx = half_w + (int)((tx * hfov) / tz), sy = half_h - (int)(((g_f2_sparks[i].z - g_st.f2_eye_z) * vfov) / tz);
        if (sx >= 0 && sx < FB_W && tz < g_zbuf[sx]) draw_disc(sx, sy, tz < 4.0f ? 3 : 2, g_f2_sparks[i].color);
    }

    if (g_f2_xray.timer > 0.0f) {
        int gx = half_w, gy = FB_H - 36;
        if (g_f2_xray.hit) {
            draw_dashed_line(gx, gy, g_f2_xray.aim_sx, g_f2_xray.aim_sy, rgba(255, 77, 109, 255), 4);
            draw_line(g_f2_xray.aim_sx, g_f2_xray.aim_sy, g_f2_xray.hit_sx, g_f2_xray.hit_sy, rgba(80, 250, 165, 255), 1.0f);
            draw_line(gx, gy, g_f2_xray.hit_sx, g_f2_xray.hit_sy, rgba(255, 220, 60, 255), 1.0f);
            draw_disc(g_f2_xray.hit_sx, g_f2_xray.hit_sy, 5, rgba(255, 220, 60, 255));
        } else {
            draw_line(gx, gy, g_f2_xray.aim_sx, g_f2_xray.aim_sy, rgba(255, 77, 109, 255), 1.0f);
            draw_disc(g_f2_xray.aim_sx, g_f2_xray.aim_sy, 4, rgba(255, 77, 109, 255));
        }
    }

    if (g_st.f2_gun_deploy > 0.02f) {
        uint32_t xh = g_st.f2_auto_aim ? rgba(80, 250, 165, 255) : rgba(255, 77, 109, 255);
        draw_line(half_w - 7, half_h, half_w - 2, half_h, xh, g_st.f2_gun_deploy);
        draw_line(half_w + 2, half_h, half_w + 7, half_h, xh, g_st.f2_gun_deploy);
        draw_line(half_w, half_h - 7, half_w, half_h - 2, xh, g_st.f2_gun_deploy);
        draw_line(half_w, half_h + 2, half_w, half_h + 7, xh, g_st.f2_gun_deploy);
        int y_off = (int)((1.0f - g_st.f2_gun_deploy) * 55.0f) + (int)(sinf(g_st.time * 6.0f) * 2.0f);
        draw_rect(half_w - 14, FB_H - 36 + y_off, 28, 36, rgba(32, 38, 48, 255));
        draw_rect(half_w - 8,  FB_H - 42 + y_off, 16, 14, rgba(58, 68, 84, 255));
        draw_rect(half_w - 3,  FB_H - 40 + y_off,  6,  4, xh);
        if (g_st.f2_muzzle_flash > 0.0f) { draw_disc(half_w, FB_H - 46 + y_off, 10, rgba(255,220,90,255)); }
    }
    if (g_st.f2_god_spark > 0.0f) draw_rect_outline(2, 2, FB_W - 5, FB_H - 5, rgba(0, 235, 255, 255));

    int rw = 104, rh = 104, ox = FB_W - rw - 10, oy = 10;
    draw_rect(ox - 2, oy - 2, rw + 4, rh + 4, rgba(8, 12, 18, 255));
    f2_render_bsp_minimap(ox + 2, oy + 4, 5.4f, g_st.f2_bsp_xray || g_st.slide == 2);
}

/* --- Universal Transition --- */
static void render_transition_overlay(void) {
    if (!g_st.trans_active) return;
    float p = 1.0f - fabsf(g_st.trans_t * 2.0f - 1.0f);
    if (p < 0.0f) p = 0.0f;
    if (p > 1.0f) p = 1.0f;
    int bar_h = (int)(p * (float)(FB_H / 2 + 12));
    uint32_t dark = rgba(5, 8, 14, 255);
    uint32_t glow = (g_st.trans_dir > 0) ? rgba(255, 190, 11, 255) : rgba(0, 229, 255, 255);
    draw_rect(0, 0, FB_W, bar_h, dark);
    draw_rect(0, FB_H - bar_h, FB_W, bar_h, dark);
    draw_rect(0, bar_h, FB_W, 2, glow);
    draw_rect(0, FB_H - bar_h - 2, FB_W, 2, glow);
    for (int y = bar_h + 2; y < FB_H - bar_h - 2; y += 4) {
        uint32_t *row = &g_fb[y * FB_W];
        for (int x = 0; x < FB_W; ++x) row[x] = blend_color(row[x], glow, p * 0.25f);
    }
}

/* --- Step per active floor --- */
static int f1_walkable(float x, float y) {
    const float r = 0.22f;
    int c[4][2]={{(int)(x-r),(int)(y-r)},{(int)(x+r),(int)(y-r)},{(int)(x-r),(int)(y+r)},{(int)(x+r),(int)(y+r)}};
    for (int i = 0; i < 4; ++i) {
        if (c[i][0]<0||c[i][0]>=F1_MAP_W||c[i][1]<0||c[i][1]>=F1_MAP_H||g_f1_map[c[i][1]][c[i][0]]!=0) return 0;
    }
    return 1;
}

static void step_floor1(float dt, uint32_t keys, float mouse_dx) {
    float diff = g_st.f1_morph_target - g_st.f1_morph;
    g_st.f1_morph += diff * (dt * 6.5f);
    if (fabsf(diff) < 0.002f) g_st.f1_morph = g_st.f1_morph_target;
    if (keys & KEY_LEFT)  g_st.f1_angle -= 2.4f * dt;
    if (keys & KEY_RIGHT) g_st.f1_angle += 2.4f * dt;
    g_st.f1_angle += mouse_dx * 0.0035f;
    float spd = 3.2f * dt, fx = cosf(g_st.f1_angle), fy = sinf(g_st.f1_angle), rx = -fy, ry = fx, mx = 0, my = 0;
    if (keys & KEY_W) { mx += fx * spd; my += fy * spd; }
    if (keys & KEY_S) { mx -= fx * spd; my -= fy * spd; }
    if (keys & KEY_D) { mx += rx * spd; my += ry * spd; }
    if (keys & KEY_A) { mx -= rx * spd; my -= ry * spd; }
    if (f1_walkable(g_st.f1_px + mx, g_st.f1_py)) g_st.f1_px += mx;
    if (f1_walkable(g_st.f1_px, g_st.f1_py + my)) g_st.f1_py += my;
}

EXPORT void engine_change_floor(int delta);

static void step_floor2(float dt, uint32_t keys, float mouse_dx) {
    float hdiff = g_st.f2_height_target - g_st.f2_height_morph;
    g_st.f2_height_morph += hdiff * (dt * 4.5f);
    if (fabsf(hdiff) < 0.002f) g_st.f2_height_morph = g_st.f2_height_target;
    for (int s = 0; s < F2_MAX_SECTORS; ++s) {
        g_f2_sectors[s].floor_z = g_f2_sectors[s].target_floor_z * g_st.f2_height_morph;
        g_f2_sectors[s].ceil_z  = 4.8f + (g_f2_sectors[s].target_ceil_z - 4.8f) * g_st.f2_height_morph;
    }

    /* DOOM Lift -> Pause -> SHARP LAUNCH UP -> Starry Slipgate -> Floor 3! */
    if (g_st.slide == 5 && g_st.f2_sector == 8) {
        if (g_st.f2_lift_phase == 0) g_st.f2_lift_phase = 1;
        if (g_st.f2_lift_phase == 1) {
            g_st.f2_lift_offset -= dt * 1.6f;
            if (g_st.f2_lift_offset <= -1.9f) { g_st.f2_lift_offset = -1.9f; g_st.f2_lift_phase = 2; g_st.f2_lift_pause = 0.28f; }
        } else if (g_st.f2_lift_phase == 2) {
            g_st.f2_lift_pause -= dt;
            if (g_st.f2_lift_pause <= 0.0f) g_st.f2_lift_phase = 3;
        } else if (g_st.f2_lift_phase == 3) {
            /* Sharp upward launch! */
            g_st.f2_lift_offset += dt * 7.5f;
            if (g_st.f2_lift_offset >= 1.6f) { g_st.f2_lift_offset = 1.6f; g_st.f2_lift_phase = 4; }
        } else if (g_st.f2_lift_phase == 4) {
            /* Walking forward into the shimmering Slipgate triggers universal Floor 3 transition! */
            if (g_st.f2_py < -3.95f && !g_st.trans_active) {
                engine_change_floor(1);
                g_st.f2_lift_phase = 0;
                g_st.f2_lift_offset = 0.0f;
            }
        }
    } else {
        g_st.f2_lift_phase = 0;
        g_st.f2_lift_offset += (0.0f - g_st.f2_lift_offset) * (dt * 4.0f);
    }
    g_f2_sectors[8].floor_z += g_st.f2_lift_offset;

    g_st.f2_gun_deploy += (((g_st.slide >= 3) ? 1.0f : 0.0f) - g_st.f2_gun_deploy) * (dt * 8.0f);
    if (g_st.f2_step_draw) g_st.f2_step_timer += dt;

    if (keys & KEY_LEFT)  g_st.f2_angle += 2.3f * dt;
    if (keys & KEY_RIGHT) g_st.f2_angle -= 2.3f * dt;
    g_st.f2_angle -= mouse_dx * 0.0035f;

    float spd = 3.6f * dt, fx = cosf(g_st.f2_angle), fy = sinf(g_st.f2_angle), rx = fy, ry = -fx, mx = 0, my = 0;
    if (keys & KEY_W) { mx += fx * spd; my += fy * spd; }
    if (keys & KEY_S) { mx -= fx * spd; my -= fy * spd; }
    if (keys & KEY_D) { mx += rx * spd; my += ry * spd; }
    if (keys & KEY_A) { mx -= rx * spd; my -= ry * spd; }

    float nx = g_st.f2_px + mx, ny = g_st.f2_py + my;
    int cand = find_sector(nx, ny, -1);
    if (cand >= 0 && (g_f2_sectors[cand].floor_z - g_f2_sectors[g_st.f2_sector].floor_z) <= 0.95f) {
        g_st.f2_px = nx; g_st.f2_py = ny; g_st.f2_sector = cand;
    }
    g_st.f2_eye_z += ((g_f2_sectors[g_st.f2_sector].floor_z + 1.55f) - g_st.f2_eye_z) * (dt * 12.0f);

    if (g_st.f2_muzzle_flash > 0.0f) g_st.f2_muzzle_flash -= dt;
    if (g_st.f2_god_spark > 0.0f)    g_st.f2_god_spark -= dt;
    if (g_f2_xray.timer > 0.0f)      g_f2_xray.timer -= dt;

    if (g_st.slide >= 2) {
        for (int i = 0; i < F2_MAX_SPAWNERS; ++i) {
            Spawner25D *sp = &g_f2_spawners[i];
            if (!sp->alive) {
                sp->respawn_timer -= dt;
                if (sp->respawn_timer <= 0.0f) {
                    sp->alive = 1; sp->x = sp->base_x; sp->y = sp->base_y;
                    f2_spawn_sparks(sp->x, sp->y, g_f2_sectors[sp->sector_id].floor_z + 0.8f, rgba(0,229,255,255), 10);
                }
            } else if (g_f2_sectors[sp->sector_id].visited) {
                sp->anim_phase += dt;
                sp->x = sp->base_x + sinf(sp->anim_phase * 1.4f) * 0.45f;
                sp->fire_cd -= dt;
                if (sp->fire_cd <= 0.0f && g_st.slide >= 3) {
                    sp->fire_cd = 2.4f + (float)(i % 3) * 0.6f;
                    f2_spawn_sparks(sp->x, sp->y, g_f2_sectors[sp->sector_id].floor_z + 1.0f, rgba(255,90,90,255), 3);
                    g_st.f2_god_spark = 0.10f;
                }
            }
        }
    }
    for (int i = 0; i < F2_MAX_SPARKS; ++i) {
        if (g_f2_sparks[i].life <= 0.0f) continue;
        g_f2_sparks[i].life -= dt;
        g_f2_sparks[i].x += g_f2_sparks[i].vx * dt;
        g_f2_sparks[i].y += g_f2_sparks[i].vy * dt;
        g_f2_sparks[i].z += g_f2_sparks[i].vz * dt;
        g_f2_sparks[i].vz -= 5.5f * dt;
    }
}

/* --- Exported C11 / WASM API --- */
EXPORT void engine_init(void) {
    memset(&g_st, 0, sizeof(g_st));
    g_st.floor = 1; g_st.slide = 0;
    g_st.f1_px = 2.5f; g_st.f1_py = 7.5f; g_st.f1_angle = -0.15f; g_st.f1_fix_fisheye = 1;
    init_floor2_map();
    g_st.f2_px = 7.5f; g_st.f2_py = 2.6f; g_st.f2_angle = PI_F * 0.5f;
    g_st.f2_sector = 0; g_st.f2_eye_z = 1.55f; g_st.f2_auto_aim = 1;
    generate_textures();
    floor3_init();
    floor4_init();
    floor5_init();
    floor6_init();
}

EXPORT int engine_get_slide_count(void) {
    if (g_st.floor == 1) return 5;
    if (g_st.floor == 2) return 6;
    if (g_st.floor == 3) return 8;
    if (g_st.floor == 4) return 5;
    if (g_st.floor == 5) return 4;
    return 4; /* Floor 6: [6.1..6.4] Fourier Platformer -> Alto MSFT */
}

EXPORT void engine_set_slide(int s) {
    int max_s = engine_get_slide_count() - 1;
    if (s < 0) s = 0;
    if (s > max_s) s = max_s;
    g_st.slide = s;
    g_st.last_slide[g_st.floor] = s;

    if (g_st.floor == 1) {
        g_st.f1_morph_target = (s >= 2) ? 1.0f : 0.0f;
        if (s != 3) g_st.f1_fix_fisheye = 1;
    } else if (g_st.floor == 2) {
        g_st.f2_height_target = (s >= 1) ? 1.0f : 0.0f;
        g_st.f2_bsp_xray      = (s == 2) ? 1 : 0;
        if (s != 2) g_st.f2_step_draw = 0;
    } else if (g_st.floor == 3) {
        floor3_set_slide(s);
    } else if (g_st.floor == 4) {
        floor4_set_slide(s);
    } else if (g_st.floor == 5) {
        floor5_set_slide(s);
    } else if (g_st.floor == 6) {
        floor6_set_slide(s);
    }
}

EXPORT void engine_change_floor(int delta) {
    if (g_st.trans_active) return;
    int target = g_st.floor + delta;
    if (target < 1 || target > 6) return;
    g_st.trans_active = 1;
    g_st.trans_target_floor = target;
    g_st.trans_dir = (delta > 0) ? 1 : -1;
    g_st.trans_t = 0.0f;
    g_st.trans_swapped = 0;
}

EXPORT void engine_step(float dt, uint32_t keys, float mouse_dx, float mouse_dy) {
    if (dt > 0.05f) dt = 0.05f;
    g_st.time += dt;

    if (g_st.trans_active) {
        g_st.trans_t += dt * 2.4f;
        if (!g_st.trans_swapped && g_st.trans_t >= 0.5f) {
            g_st.trans_swapped = 1;
            g_st.floor = g_st.trans_target_floor;
            engine_set_slide(g_st.last_slide[g_st.floor]);
        }
        if (g_st.trans_t >= 1.0f) { g_st.trans_active = 0; g_st.trans_t = 0.0f; }
    }

    /* Strictly tick ONLY the active floor! */
    if      (g_st.floor == 1) step_floor1(dt, keys, mouse_dx);
    else if (g_st.floor == 2) step_floor2(dt, keys, mouse_dx);
    else if (g_st.floor == 3) floor3_step(dt, keys, mouse_dx, mouse_dy);
    else if (g_st.floor == 4) floor4_step(dt, keys, mouse_dx, mouse_dy);
    else if (g_st.floor == 5) floor5_step(dt, keys, mouse_dx, mouse_dy);
    else                      floor6_step(dt, keys);
}

EXPORT void engine_render(void) {
    if      (g_st.floor == 1) render_floor1();
    else if (g_st.floor == 2) render_floor2();
    else if (g_st.floor == 3) floor3_render();
    else if (g_st.floor == 4) floor4_render();
    else                      draw_rect(0, 0, FB_W, FB_H, rgba(8, 10, 14, 255));
    render_transition_overlay();
}

EXPORT void engine_toggle_fisheye(void)  { g_st.f1_fix_fisheye = !g_st.f1_fix_fisheye; }
EXPORT void engine_toggle_autoaim(void)  { g_st.f2_auto_aim    = !g_st.f2_auto_aim; }
EXPORT void engine_toggle_bsp(void)      { g_st.f2_bsp_xray    = !g_st.f2_bsp_xray; }
EXPORT void engine_toggle_stepdraw(void) { g_st.f2_step_draw   = !g_st.f2_step_draw; g_st.f2_step_timer = 0.0f; }
EXPORT void engine_fire(void)            { if (g_st.floor == 2) f2_fire_hitscan(); else if (g_st.floor == 4) floor4_fire(); }

EXPORT uint32_t *engine_get_fb(void)            { return g_fb; }
EXPORT int       engine_get_width(void)         { return FB_W; }
EXPORT int       engine_get_height(void)        { return FB_H; }
EXPORT int       engine_get_floor(void)         { return g_st.floor; }
EXPORT int       engine_get_slide(void)         { return g_st.slide; }
EXPORT int       engine_get_fisheye(void)       { return g_st.f1_fix_fisheye; }
EXPORT float     engine_get_center_dist(void)   { return g_st.f1_center_dist; }
EXPORT float     engine_get_center_raw(void)    { return g_st.f1_center_raw; }
EXPORT int       engine_get_dda_steps(void)     { return g_st.f1_dda_steps; }
EXPORT int       engine_get_autoaim(void)       { return g_st.f2_auto_aim; }
EXPORT int       engine_get_bsp_sectors(void)   { return g_st.f2_sectors_drawn; }
EXPORT int       engine_get_total_sectors(void) { return F2_MAX_SECTORS; }
EXPORT int       engine_get_xray_active(void)   { return g_f2_xray.timer > 0.0f ? 1 : 0; }
EXPORT int       engine_get_xray_hit(void)      { return g_f2_xray.hit; }
EXPORT float     engine_get_xray_dist(void)     { return g_f2_xray.dist_2d; }
EXPORT float     engine_get_xray_dz(void)       { return g_f2_xray.delta_z; }
EXPORT float     engine_get_xray_pitch(void)    { return g_f2_xray.pitch_deg; }
EXPORT int       engine_get_stepdraw(void)      { return g_st.f2_step_draw; }
EXPORT int       engine_get_lift_phase(void)    { return g_st.f2_lift_phase; }
EXPORT int       engine_get_f3_tris(void)       { return floor3_get_tris_drawn(); }
EXPORT int       engine_get_f3_verts(void)      { return floor3_get_verts_drawn(); }
EXPORT float     engine_get_f3_pitch(void)      { return floor3_get_pitch_deg(); }
EXPORT int       engine_get_f3_demons(void)     { return floor3_get_score_demons(); }
EXPORT int       engine_get_f3_marines(void)    { return floor3_get_score_marines(); }

EXPORT int   engine_get_f4_hp(void)     { return floor4_get_hp(); }
EXPORT int   engine_get_f4_ammo(void)   { return floor4_get_ammo(); }
EXPORT int   engine_get_f4_weapon(void) { return floor4_get_weapon(); }
EXPORT int   engine_get_f4_frags(void)  { return floor4_get_frags(); }
EXPORT int   engine_get_f4_deaths(void) { return floor4_get_deaths(); }
EXPORT float engine_get_f4_speed(void)  { return floor4_get_speed(); }

EXPORT int      engine_is_transitioning(void) { return g_st.trans_active; }
EXPORT void     engine_f5_quality(int d)      { floor5_change_quality(d); }
EXPORT void     engine_f5_toggle_flash(void)  { floor5_toggle_flash(); }
EXPORT int      engine_get_f5_quality(void)   { return floor5_get_quality(); }
EXPORT int      engine_get_f5_flash(void)     { return floor5_get_flash_on(); }
EXPORT int      engine_get_f5_room(void)      { return floor5_get_bsp_room(); }
EXPORT float   *engine_get_f5_ubo(void)       { return floor5_get_ubo(); }
EXPORT uint8_t *engine_get_f5_dust(void)      { return floor5_get_dust_vox(); }

EXPORT uint8_t *engine_get_f5_metal(void)     { return floor5_get_metal_tex(); }

EXPORT void     engine_f5_cycle_mat(void)      { floor5_cycle_mat_mode(); }
EXPORT void     engine_f5_fire(void)           { floor5_fire(); }
EXPORT int      engine_get_f5_mat_mode(void)   { return floor5_get_mat_mode(); }
EXPORT int      engine_get_f5_shotgun(void)    { return floor5_get_has_shotgun(); }
EXPORT uint8_t *engine_get_f5_matcap(void)     { return floor5_get_matcap_tex(); }

EXPORT float         *engine_get_f5_gun_state(void) { return floor5_get_gun_state(); }
EXPORT const float   *engine_get_f5_mesh(void)      { return floor5_get_mesh(); }
EXPORT const int32_t *engine_get_f5_mesh_meta(void) { return floor5_get_mesh_meta(); }

EXPORT void   engine_f5_reset_carrion(void)    { floor5_reset_carrion(); }
EXPORT float *engine_get_f5_carrion_state(void){ return floor5_get_carrion_state(); }
EXPORT float *engine_get_f5_carrion_blobs(void){ return floor5_get_carrion_blobs(); }
EXPORT float *engine_get_f5_carrion_tents(void){ return floor5_get_carrion_tents(); }
EXPORT float *engine_get_f5_carrion_beams(void){ return floor5_get_carrion_beams(); }

EXPORT void   engine_f5_interact(void)         { floor5_interact(); }
EXPORT float *engine_get_f5_hl_state(void)     { return floor5_get_hl_state(); }

EXPORT void   engine_f6_jump(void)             { floor6_jump(); }
EXPORT void   engine_f6_toggle_infl(void)      { floor6_toggle_inflation(); }
EXPORT void   engine_f6_toggle_log(void)       { floor6_toggle_log(); }
EXPORT float *engine_get_f6_state(void)        { return floor6_get_state(); }
EXPORT float *engine_get_f6_discs(void)        { return floor6_get_discs(); }
EXPORT float *engine_get_f6_scarf(void)        { return floor6_get_scarf(); }
EXPORT float *engine_get_f6_bills(void)        { return floor6_get_bills(); }

EXPORT void   engine_f6_interact(void)         { floor6_interact(); }
EXPORT void   engine_f6_toggle_freeze(void)    { floor6_toggle_freeze(); }
EXPORT void   engine_f6_set_rewind(int on)     { floor6_set_rewind(on); }
EXPORT void   engine_f6_cycle_filter(void)     { floor6_cycle_filter(); }
EXPORT float *engine_get_f6_demons(void)       { return floor6_get_demons(); }
