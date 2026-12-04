#ifndef ID_COMMON_H
#define ID_COMMON_H

#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include <string.h>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#define EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define EXPORT
void           floor5_reset_carrion(void);
float         *floor5_get_carrion_state(void);
float         *floor5_get_carrion_blobs(void);
float         *floor5_get_carrion_tents(void);
float         *floor5_get_carrion_beams(void);

void           floor5_interact(void);
float         *floor5_get_hl_state(void);

/* Floor 6 (Business & Stock Finale: Fourier 2D Platformer -> Alto's Odyssey on MSFT!) */
void   floor6_init(void);
void   floor6_set_slide(int slide);
void   floor6_step(float dt, uint32_t keys);
void   floor6_jump(void);
void   floor6_toggle_inflation(void);
void   floor6_toggle_log(void);
void   floor6_interact(void);
void   floor6_toggle_freeze(void);
void   floor6_set_rewind(int on);
void   floor6_cycle_filter(void);
float *floor6_get_state(void);
float *floor6_get_discs(void);
float *floor6_get_scarf(void);
float *floor6_get_bills(void);
float *floor6_get_demons(void);

#endif

#define FB_W 640
#define FB_H 360
#define TEX_SZ 64
#define NUM_TEXTURES 9
#define PI_F 3.14159265358979323846f

/* Key bitmask from JS host */
#define KEY_W     (1u << 0)
#define KEY_S     (1u << 1)
#define KEY_A     (1u << 2)
#define KEY_D     (1u << 3)
#define KEY_LEFT  (1u << 4)
#define KEY_RIGHT (1u << 5)
#define KEY_UP    (1u << 6) /* Pitch up (R) */
#define KEY_DOWN  (1u << 7) /* Pitch down (F) */
#define KEY_JUMP  (1u << 8) /* Jump (Space) */

extern uint32_t g_fb[FB_W * FB_H];
extern uint32_t g_tex[NUM_TEXTURES][TEX_SZ * TEX_SZ];

static inline uint32_t rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
}

static inline uint32_t shade_color(uint32_t c, float f) {
    float cf = fminf(fmaxf(f, 0.0f), 1.0f);
    uint32_t s = (uint32_t)(cf * 256.0f);
    uint32_t r = ((c & 0xFFu) * s) >> 8;
    uint32_t g = (((c >> 8) & 0xFFu) * s) >> 8;
    uint32_t b = (((c >> 16) & 0xFFu) * s) >> 8;
    return 0xFF000000u | (b << 16) | (g << 8) | r;
}

static inline uint32_t blend_color(uint32_t dst, uint32_t src, float alpha) {
    float ca = fminf(fmaxf(alpha, 0.0f), 1.0f);
    uint32_t a = (uint32_t)(ca * 256.0f);
    uint32_t inv = 256u - a;
    uint32_t r = ((dst & 0xFFu) * inv + (src & 0xFFu) * a) >> 8;
    uint32_t g = (((dst >> 8) & 0xFFu) * inv + ((src >> 8) & 0xFFu) * a) >> 8;
    uint32_t b = (((dst >> 16) & 0xFFu) * inv + ((src >> 16) & 0xFFu) * a) >> 8;
    return 0xFF000000u | (b << 16) | (g << 8) | r;
}

static inline void put_px(int x, int y, uint32_t c) {
    if ((unsigned)x < FB_W && (unsigned)y < FB_H) g_fb[y * FB_W + x] = c;
}

void draw_rect(int x0, int y0, int w, int h, uint32_t c);
void draw_line(int x0, int y0, int x1, int y1, uint32_t c, float alpha);
void draw_disc(int cx, int cy, int r, uint32_t c);

/* Floor 3 (Quake 1996) */
void  floor3_init(void);
void  floor3_set_slide(int slide);
void  floor3_step(float dt, uint32_t keys, float mouse_dx, float mouse_dy);
void  floor3_render(void);
int   floor3_get_tris_drawn(void);
int   floor3_get_verts_drawn(void);
float floor3_get_pitch_deg(void);
int   floor3_get_score_demons(void);
int   floor3_get_score_marines(void);

/* Floor 4 (Quake III Arena 1999) */
void  floor4_init(void);
void  floor4_set_slide(int slide);
void  floor4_step(float dt, uint32_t keys, float mouse_dx, float mouse_dy);
void  floor4_render(void);
void  floor4_fire(void);
int   floor4_get_hp(void);
int   floor4_get_ammo(void);
int   floor4_get_weapon(void);
int   floor4_get_frags(void);
int   floor4_get_deaths(void);
float floor4_get_speed(void);

/* Floor 5 (DOOM 3 2004 — DOD SoA + WASM SIMD128 + WebGL 2 GPU Backend) */
#define F5_DUST_DIM 16
#define F5_DUST_CNT (F5_DUST_DIM * F5_DUST_DIM * F5_DUST_DIM) /* 4096 = 2^12 */
#define F5_UBO_FLOATS 32

void     floor5_init(void);
void     floor5_set_slide(int slide);
void     floor5_step(float dt, uint32_t keys, float mouse_dx, float mouse_dy);
void     floor5_change_quality(int delta); /* O (-1) / P (+1) ошакаливание */
void     floor5_toggle_flash(void);
int      floor5_get_quality(void);
int      floor5_get_flash_on(void);
int      floor5_get_bsp_room(void);
float   *floor5_get_ubo(void);             /* 32 floats packed for WebGL 2 UBO */
uint8_t *floor5_get_dust_vox(void);
uint8_t *floor5_get_metal_tex(void);
uint8_t *floor5_get_matcap_tex(void);
void floor5_cycle_mat_mode(void);
void floor5_fire(void);
int floor5_get_mat_mode(void);
int floor5_get_has_shotgun(void);
float *floor5_get_gun_state(void);
const float *floor5_get_mesh(void);
const int32_t *floor5_get_mesh_meta(void);        /* 16x16x16 R8 3D voxel dust storm */

void           floor5_reset_carrion(void);
float         *floor5_get_carrion_state(void);
float         *floor5_get_carrion_blobs(void);
float         *floor5_get_carrion_tents(void);
float         *floor5_get_carrion_beams(void);

void           floor5_interact(void);
float         *floor5_get_hl_state(void);

/* Floor 6 (Business & Stock Finale: Fourier 2D Platformer -> Alto's Odyssey on MSFT!) */
void   floor6_init(void);
void   floor6_set_slide(int slide);
void   floor6_step(float dt, uint32_t keys);
void   floor6_jump(void);
void   floor6_toggle_inflation(void);
void   floor6_toggle_log(void);
void   floor6_interact(void);
void   floor6_toggle_freeze(void);
void   floor6_set_rewind(int on);
void   floor6_cycle_filter(void);
float *floor6_get_state(void);
float *floor6_get_discs(void);
float *floor6_get_scarf(void);
float *floor6_get_bills(void);
float *floor6_get_demons(void);

#endif
