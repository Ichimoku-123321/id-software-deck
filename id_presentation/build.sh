#!/usr/bin/env bash
set -euo pipefail

if ! command -v emcc >/dev/null 2>&1; then
  echo "emcc не найден. На Arch Linux: sudo pacman -S emscripten"
  exit 1
fi

python3 bake_assets.py

emcc id_engine.c floor3_quake.c floor4_q3a.c floor5_doom3.c floor6_business.c \
  -std=c11 -O3 -msimd128 -Wall -Wextra \
  --shell-file shell.html \
  -s SINGLE_FILE=1 \
  -s WASM=1 \
  -s ALLOW_MEMORY_GROWTH=0 \
  -s EXPORTED_FUNCTIONS='["_engine_init","_engine_step","_engine_render","_engine_set_slide","_engine_get_slide_count","_engine_change_floor","_engine_is_transitioning","_engine_toggle_fisheye","_engine_toggle_autoaim","_engine_toggle_bsp","_engine_toggle_stepdraw","_engine_fire","_engine_f5_quality","_engine_f5_toggle_flash","_engine_get_fb","_engine_get_width","_engine_get_height","_engine_get_floor","_engine_get_slide","_engine_get_fisheye","_engine_get_center_dist","_engine_get_center_raw","_engine_get_dda_steps","_engine_get_autoaim","_engine_get_bsp_sectors","_engine_get_total_sectors","_engine_get_xray_active","_engine_get_xray_hit","_engine_get_xray_dist","_engine_get_xray_dz","_engine_get_xray_pitch","_engine_get_stepdraw","_engine_get_lift_phase","_engine_get_f3_tris","_engine_get_f3_verts","_engine_get_f3_pitch","_engine_get_f3_demons","_engine_get_f3_marines","_engine_get_f4_hp","_engine_get_f4_ammo","_engine_get_f4_weapon","_engine_get_f4_frags","_engine_get_f4_deaths","_engine_get_f4_speed","_engine_get_f5_quality","_engine_get_f5_flash","_engine_get_f5_room","_engine_get_f5_ubo","_engine_get_f5_dust","_engine_get_f5_metal","_engine_f5_cycle_mat","_engine_f5_fire","_engine_get_f5_mat_mode","_engine_get_f5_shotgun","_engine_get_f5_matcap","_engine_get_f5_gun_state","_engine_get_f5_mesh","_engine_get_f5_mesh_meta","_engine_f5_reset_carrion","_engine_get_f5_carrion_state","_engine_get_f5_carrion_blobs","_engine_get_f5_carrion_tents","_engine_get_f5_carrion_beams","_engine_f5_interact","_engine_get_f5_hl_state","_engine_f6_jump","_engine_f6_toggle_infl","_engine_f6_toggle_log","_engine_get_f6_state","_engine_get_f6_discs","_engine_get_f6_scarf","_engine_get_f6_bills","_engine_f6_interact","_engine_f6_toggle_freeze","_engine_f6_set_rewind","_engine_f6_cycle_filter","_engine_get_f6_demons"]' \
  -s EXPORTED_RUNTIME_METHODS='["HEAPU8","HEAPF32","HEAP32"]' \
  -o id_presentation.html

echo "Готово! Собран автономный файл с WASM SIMD128: $(pwd)/id_presentation.html ($(du -h id_presentation.html | cut -f1))"
