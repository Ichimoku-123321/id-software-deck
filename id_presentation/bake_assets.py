#!/usr/bin/env python3
"""
bake_assets.py — Compile-time 3D Mesh & Vertex-AO Baker for Floor 5 (DOOM 3 WebGL 2).
Rooms 1, 2 & 3 (Horror Shadow Corridor + Carrion Ambush Bay) + 12.6k-tri Chrome Revolver
+ Ceiling Fan + Unit Box (Metaball Volume & Flying Beams) + GPU Bezier Tentacle Tube!
"""

import math, os

# Vertex format: [px, py, pz, nx, ny, nz, u, v, packed_mat_ao]
# matIds:
#   0 = UAC metal wall/ribs
#   1 = floor / wet concrete
#   2 = bulkhead door
#   3 = crate / pedestal / flying steel beam
#   4 = emissive lamp (Room 1 red, Room 2 cool white, Room 3 amber pendulum)
#   5 = mirror chrome (MatCap + SG)
#   6 = refractive crystal glass (Snell + RGB dispersion)
#   7 = tessellated showcase wall (M = Flat / Normal / Vertex 3D Displacement!)
#   8 = chrome revolver metal (MatCap + SG)
#   9 = revolver ergonomic walnut/rubber grip
#  10 = armored Mars panoramic window quad
#  11 = polished brass (cartridges, accents)
#  12 = Carrion organic flesh (GPU Bezier tentacles!)

def v_add(a, b): return (a[0]+b[0], a[1]+b[1], a[2]+b[2])
def v_sub(a, b): return (a[0]-b[0], a[1]-b[1], a[2]-b[2])
def v_mul(a, s): return (a[0]*s, a[1]*s, a[2]*s)
def v_dot(a, b): return a[0]*b[0] + a[1]*b[1] + a[2]*b[2]
def v_cross(a, b): return (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])
def v_norm(v):
    l = math.sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2])
    return (0.0, 1.0, 0.0) if l < 1e-7 else (v[0]/l, v[1]/l, v[2]/l)

def bake_room_ao(p):
    px, py, pz = p
    ao = 1.0
    if pz < 6.0:
        hw, ch = 2.5, 3.0
    elif pz < 15.4:
        hw, ch = 3.2, 3.2
    else:
        hw, ch = 2.4, 3.2
    d_wall = max(0.0, hw - abs(px))
    d_flr  = max(0.0, py)
    d_ceil = max(0.0, ch - py)
    ao *= 0.64 + 0.36 * min(1.0, (d_wall + d_flr) / 0.85)
    ao *= 0.70 + 0.30 * min(1.0, (d_wall + d_ceil) / 0.85)
    crates = [(-1.55, 0.55, 0.4, 0.55), (-1.45, 0.42, -2.4, 0.55), (1.55, 0.35, -4.6, 0.45)]
    for cx, cy, cz, cr in crates:
        dist = math.sqrt((px-cx)**2 + (pz-cz)**2)
        if py < 0.25 and dist < cr + 0.55:
            ao *= 0.52 + 0.48 * max(0.0, (dist - cr) / 0.55)
    return max(0.22, min(0.98, ao))

def emit_tri(buf, a, b, c, na, nb, nc, ua, ub, uc, mat_id, ao_override=None, use_room_ao=True):
    for p, n, uv in ((a, na, ua), (b, nb, ub), (c, nc, uc)):
        ao = max(0.15, min(0.98, ao_override)) if ao_override is not None else (bake_room_ao(p) if use_room_ao else 0.96)
        buf.extend([p[0], p[1], p[2], n[0], n[1], n[2], uv[0], uv[1], float(mat_id) + ao])

def emit_quad(buf, a, b, c, d, u_rep, v_rep, mat_id, use_room_ao=True, expected_n=None):
    n = v_norm(v_cross(v_sub(b, a), v_sub(c, a)))
    if expected_n is not None and v_dot(n, expected_n) < 0.5:
        a, b, c, d = a, d, c, b
        n = v_norm(v_cross(v_sub(b, a), v_sub(c, a)))
    emit_tri(buf, a, b, c, n, n, n, (0,0), (u_rep,0), (u_rep,v_rep), mat_id, None, use_room_ao)
    emit_tri(buf, a, c, d, n, n, n, (0,0), (u_rep,v_rep), (0,v_rep), mat_id, None, use_room_ao)

def emit_box(buf, center, half, mat_id, uv_scale=0.5, use_room_ao=True):
    cx, cy, cz = center
    hx, hy, hz = half
    v = [
        (cx-hx, cy-hy, cz-hz), (cx+hx, cy-hy, cz-hz), (cx+hx, cy+hy, cz-hz), (cx-hx, cy+hy, cz-hz),
        (cx-hx, cy-hy, cz+hz), (cx+hx, cy-hy, cz+hz), (cx+hx, cy+hy, cz+hz), (cx-hx, cy+hy, cz+hz),
    ]
    emit_quad(buf, v[0], v[3], v[2], v[1], hx*2*uv_scale, hy*2*uv_scale, mat_id, use_room_ao, (0,0,-1))
    emit_quad(buf, v[4], v[5], v[6], v[7], hx*2*uv_scale, hy*2*uv_scale, mat_id, use_room_ao, (0,0, 1))
    emit_quad(buf, v[0], v[4], v[7], v[3], hz*2*uv_scale, hy*2*uv_scale, mat_id, use_room_ao, (-1,0,0))
    emit_quad(buf, v[1], v[2], v[6], v[5], hz*2*uv_scale, hy*2*uv_scale, mat_id, use_room_ao, ( 1,0,0))
    emit_quad(buf, v[3], v[7], v[6], v[2], hx*2*uv_scale, hz*2*uv_scale, mat_id, use_room_ao, (0, 1,0))
    emit_quad(buf, v[0], v[1], v[5], v[4], hx*2*uv_scale, hz*2*uv_scale, mat_id, use_room_ao, (0,-1,0))

def emit_sphere(buf, center, radius, stacks, slices, mat_id):
    cx, cy, cz = center
    for i in range(stacks):
        p0, p1 = math.pi * i / stacks, math.pi * (i + 1) / stacks
        for j in range(slices):
            t0, t1 = 2.0 * math.pi * j / slices, 2.0 * math.pi * (j + 1) / slices
            def pt(p, t):
                nx, ny, nz = math.sin(p)*math.cos(t), math.cos(p), math.sin(p)*math.sin(t)
                return ((cx + nx*radius, cy + ny*radius, cz + nz*radius), (nx, ny, nz), (t/(2*math.pi), p/math.pi))
            p00, n00, u00 = pt(p0, t0); p10, n10, u10 = pt(p1, t0)
            p11, n11, u11 = pt(p1, t1); p01, n01, u01 = pt(p0, t1)
            if i > 0: emit_tri(buf, p00, p10, p11, n00, n10, n11, u00, u10, u11, mat_id, 0.96, False)
            if i < stacks - 1: emit_tri(buf, p00, p11, p01, n00, n11, n01, u00, u11, u01, mat_id, 0.96, False)

# ==============================================================================
# ANALYTICAL PARAMETRIC SURFACE ENGINE
# ==============================================================================

def emit_parametric_grid(buf, grid, mat_id, ao_grid=None, closed_u=False, closed_v=False, flip_n=False):
    nu, nv = len(grid), len(grid[0])
    norms = [[None]*nv for _ in range(nu)]
    for i in range(nu):
        im = (i - 1) % nu if closed_u else max(0, i - 1)
        ip = (i + 1) % nu if closed_u else min(nu - 1, i + 1)
        for j in range(nv):
            jm = (j - 1) % nv if closed_v else max(0, j - 1)
            jp = (j + 1) % nv if closed_v else min(nv - 1, j + 1)
            n = v_norm(v_cross(v_sub(grid[ip][j], grid[im][j]), v_sub(grid[i][jp], grid[i][jm])))
            if flip_n: n = (-n[0], -n[1], -n[2])
            norms[i][j] = n

    iu_max = nu if closed_u else nu - 1
    jv_max = nv if closed_v else nv - 1
    for i in range(iu_max):
        i1 = (i + 1) % nu
        u0, u1 = i / max(1, iu_max), (i + 1) / max(1, iu_max)
        for j in range(jv_max):
            j1 = (j + 1) % nv
            v0, v1 = j / max(1, jv_max), (j + 1) / max(1, jv_max)
            p00, p10, p11, p01 = grid[i][j], grid[i1][j], grid[i1][j1], grid[i][j1]
            n00, n10, n11, n01 = norms[i][j], norms[i1][j], norms[i1][j1], norms[i][j1]
            ao00 = ao_grid[i][j]   if ao_grid else 0.96
            ao10 = ao_grid[i1][j]  if ao_grid else 0.96
            ao11 = ao_grid[i1][j1] if ao_grid else 0.96
            ao01 = ao_grid[i][j1]  if ao_grid else 0.96
            for (p, n, uv, ao) in ((p00,n00,(u0,v0),ao00),(p10,n10,(u1,v0),ao10),(p11,n11,(u1,v1),ao11)):
                buf.extend([p[0],p[1],p[2], n[0],n[1],n[2], uv[0],uv[1], float(mat_id)+max(0.15,min(0.98,ao))])
            for (p, n, uv, ao) in ((p00,n00,(u0,v0),ao00),(p11,n11,(u1,v1),ao11),(p01,n01,(u0,v1),ao01)):
                buf.extend([p[0],p[1],p[2], n[0],n[1],n[2], uv[0],uv[1], float(mat_id)+max(0.15,min(0.98,ao))])

def cubic_bezier(p0, p1, p2, p3, t):
    u = 1.0 - t
    b0, b1, b2, b3 = u*u*u, 3*u*u*t, 3*u*t*t, t*t*t
    return (b0*p0[0]+b1*p1[0]+b2*p2[0]+b3*p3[0],
            b0*p0[1]+b1*p1[1]+b2*p2[1]+b3*p3[1],
            b0*p0[2]+b1*p1[2]+b2*p2[2]+b3*p3[2])

def cubic_bezier_tan(p0, p1, p2, p3, t):
    u = 1.0 - t
    d0, d1, d2 = 3*u*u, 6*u*t, 3*t*t
    return v_norm((d0*(p1[0]-p0[0])+d1*(p2[0]-p1[0])+d2*(p3[0]-p2[0]),
                   d0*(p1[1]-p0[1])+d1*(p2[1]-p1[1])+d2*(p3[1]-p2[1]),
                   d0*(p1[2]-p0[2])+d1*(p2[2]-p1[2])+d2*(p3[2]-p2[2])))

def superellipse(theta, rx, ry, power=2.0):
    c, s = math.cos(theta), math.sin(theta)
    p = 2.0 / power
    return ((1.0 if c >= 0 else -1.0) * (abs(c)**p) * rx,
            (1.0 if s >= 0 else -1.0) * (abs(s)**p) * ry)

def emit_bezier_tube(buf, p0, p1, p2, p3, segs_t, segs_r, rx_fn, ry_fn, mat_id, power=2.0, cap_ends=True, ao_fn=None):
    grid, aos = [], []
    for i in range(segs_t + 1):
        t = i / segs_t
        c = cubic_bezier(p0, p1, p2, p3, t)
        T = cubic_bezier_tan(p0, p1, p2, p3, t)
        N = v_norm(v_cross(T, (1.0, 0.0, 0.0)))
        B = v_norm(v_cross(N, T))
        rx, ry = rx_fn(t), ry_fn(t)
        row, arow = [], []
        for j in range(segs_r):
            th = 2.0 * math.pi * j / segs_r
            lx, ly = superellipse(th, rx, ry, power)
            row.append(v_add(c, v_add(v_mul(B, lx), v_mul(N, ly))))
            arow.append(ao_fn(t, th) if ao_fn else 0.94)
        grid.append(row); aos.append(arow)
    emit_parametric_grid(buf, grid, mat_id, aos, closed_u=False, closed_v=True, flip_n=False)
    if cap_ends:
        for idx, sign in ((0, -1.0), (segs_t, 1.0)):
            t = 0.0 if idx == 0 else 1.0
            c = cubic_bezier(p0, p1, p2, p3, t)
            n = v_mul(cubic_bezier_tan(p0, p1, p2, p3, t), sign)
            ring = grid[idx]
            for j in range(segs_r):
                j1 = (j + 1) % segs_r
                if sign > 0: emit_tri(buf, c, ring[j], ring[j1], n, n, n, (0.5,0.5), (0,0), (1,0), mat_id, 0.90, False)
                else:        emit_tri(buf, c, ring[j1], ring[j], n, n, n, (0.5,0.5), (1,0), (0,0), mat_id, 0.90, False)

def emit_lathe_z(buf, cx, cy, z_profile, segs_r, mat_id, power=2.0, flute_fn=None, cap_start=True, cap_end=True):
    grid, aos = [], []
    for z, rx, ry, base_ao in z_profile:
        row, arow = [], []
        for j in range(segs_r):
            th = 2.0 * math.pi * j / segs_r
            sc, ao = (1.0, base_ao)
            if flute_fn:
                sc, f_ao = flute_fn(z, th)
                ao *= f_ao
            lx, ly = superellipse(th, rx * sc, ry * sc, power)
            row.append((cx + lx, cy + ly, z))
            arow.append(ao)
        grid.append(row); aos.append(arow)
    emit_parametric_grid(buf, grid, mat_id, aos, closed_u=False, closed_v=True, flip_n=True)
    if cap_start:
        z0, ring = z_profile[0][0], grid[0]
        for j in range(segs_r):
            j1 = (j + 1) % segs_r
            emit_tri(buf, (cx, cy, z0), ring[j1], ring[j], (0,0,-1), (0,0,-1), (0,0,-1), (0.5,0.5), (1,0), (0,0), mat_id, 0.88, False)
    if cap_end:
        z1, ring = z_profile[-1][0], grid[-1]
        for j in range(segs_r):
            j1 = (j + 1) % segs_r
            emit_tri(buf, (cx, cy, z1), ring[j], ring[j1], (0,0,1), (0,0,1), (0,0,1), (0.5,0.5), (0,0), (1,0), mat_id, 0.88, False)

# ==============================================================================
# STATIC WORLD: ROOM 1 (AIRLOCK) + ROOM 2 (LAB) + ROOM 3 (HORROR SHADOW CORRIDOR)
# ==============================================================================

def build_static_world():
    buf = []
    # === ROOM 1: UAC MARS AIRLOCK (X in [-2.5..2.5], Y in [0..3.0], Z in [-6.0..6.0]) ===
    for iz in range(-6, 6, 2):
        for ix in (-2.5, 0.0):
            emit_quad(buf, (ix, 0, iz), (ix+2.5, 0, iz), (ix+2.5, 0, iz+2), (ix, 0, iz+2), 1.2, 1.0, 1, True, (0, 1, 0))
            emit_quad(buf, (ix, 3, iz), (ix+2.5, 3, iz), (ix+2.5, 3, iz+2), (ix, 3, iz+2), 1.2, 1.0, 0, True, (0, -1, 0))
    for iz in range(-6, 6, 2):
        emit_quad(buf, (-2.5, 0, iz), (-2.5, 0, iz+2), (-2.5, 3, iz+2), (-2.5, 3, iz), 1.0, 1.5, 0, True, (1, 0, 0))
    emit_quad(buf, (-2.5, 0, -6), (2.5, 0, -6), (2.5, 3, -6), (-2.5, 3, -6), 2.5, 1.5, 0, True, (0, 0, 1))
    emit_quad(buf, (2.5, 0, 6.0), (2.5, 0, 3.8), (2.5, 3.0, 3.8), (2.5, 3.0, 6.0), 1.1, 1.5, 0, True, (-1, 0, 0))
    emit_quad(buf, (2.5, 0, -3.8), (2.5, 0, -6.0), (2.5, 3.0, -6.0), (2.5, 3.0, -3.8), 1.1, 1.5, 0, True, (-1, 0, 0))
    emit_quad(buf, (2.5, 0, 3.8), (2.5, 0, -3.8), (2.5, 0.65, -3.8), (2.5, 0.65, 3.8), 3.8, 0.35, 0, True, (-1, 0, 0))
    emit_quad(buf, (2.5, 2.55, 3.8), (2.5, 2.55, -3.8), (2.5, 3.0, -3.8), (2.5, 3.0, 3.8), 3.8, 0.25, 0, True, (-1, 0, 0))
    emit_box(buf, (2.46, 1.60, -1.3), (0.07, 0.96, 0.07), 0)
    emit_box(buf, (2.46, 1.60,  1.3), (0.07, 0.96, 0.07), 0)
    for z in (-4.8, -2.4, 0.0, 2.4, 4.8):
        emit_box(buf, (-2.32, 1.5, z), (0.20, 1.5, 0.14), 0)
        emit_box(buf, (0.0, 2.88, z), (2.5, 0.14, 0.14), 0)
    emit_box(buf, (-1.55, 0.55,  0.4), (0.55, 0.55, 0.55), 3)
    emit_box(buf, (-1.45, 0.42, -2.4), (0.42, 0.42, 0.65), 3)
    emit_box(buf, ( 1.55, 0.35, -4.6), (0.45, 0.35, 0.45), 3)
    emit_sphere(buf, (-1.2, 2.84, 1.5), 0.16, 8, 12, 4)

    # Bulkhead doorway frame 1 (Room 1 -> Room 2 at Z = 5.95)
    emit_box(buf, (-2.85, 1.6, 5.95), (0.45, 1.6, 0.20), 0)
    emit_box(buf, ( 2.85, 1.6, 5.95), (0.45, 1.6, 0.20), 0)
    emit_box(buf, ( 0.0,  3.05, 5.95), (3.2, 0.20, 0.20), 0)

    # === ROOM 2: MATERIAL & LIGHT LAB (X in [-3.2..3.2], Y in [0..3.2], Z in [6.0..15.3]) ===
    for iz in (6.0, 8.3, 10.6, 13.0):
        z1 = min(15.3, iz + 2.35)
        for ix in (-3.2, 0.0):
            emit_quad(buf, (ix, 0, iz), (ix+3.2, 0, iz), (ix+3.2, 0, z1), (ix, 0, z1), 1.6, 1.2, 1, True, (0, 1, 0))
            emit_quad(buf, (ix, 3.2, iz), (ix+3.2, 3.2, iz), (ix+3.2, 3.2, z1), (ix, 3.2, z1), 1.6, 1.2, 0, True, (0, -1, 0))
    # Right wall of Room 2
    emit_quad(buf, (3.2, 0, 15.3), (3.2, 0, 6.0), (3.2, 3.2, 6.0), (3.2, 3.2, 15.3), 4.5, 1.6, 0, True, (-1, 0, 0))
    # Left wall of Room 2: Tessellated 3D-Displacement Showcase Wall (M-key: Flat/Normal/3D-Disp!)
    emit_quad(buf, (-3.2, 0, 6.0), (-3.2, 0, 7.6), (-3.2, 3.2, 7.6), (-3.2, 3.2, 6.0), 0.8, 1.6, 0, True, (1, 0, 0))
    emit_quad(buf, (-3.2, 0, 13.8), (-3.2, 0, 15.3), (-3.2, 3.2, 15.3), (-3.2, 3.2, 13.8), 0.8, 1.6, 0, True, (1, 0, 0))
    nz_g, ny_g = 24, 12
    for iy in range(ny_g):
        y0, y1 = 3.2 * iy / ny_g, 3.2 * (iy + 1) / ny_g
        for iz in range(nz_g):
            z0 = 7.6 + 6.2 * iz / nz_g
            z1 = 7.6 + 6.2 * (iz + 1) / nz_g
            emit_quad(buf, (-3.2, y0, z0), (-3.2, y0, z1), (-3.2, y1, z1), (-3.2, y1, z0), 0.25, 0.25, 7, False, (1, 0, 0))

    emit_box(buf, (0.0, 3.12, 10.8), (1.15, 0.06, 0.18), 4, 1.0, False)
    emit_box(buf, (-1.70, 0.47, 10.5), (0.42, 0.47, 0.42), 3)
    emit_box(buf, ( 1.70, 0.47, 10.5), (0.42, 0.47, 0.42), 3)
    emit_box(buf, ( 0.00, 0.47, 11.2), (0.45, 0.47, 0.45), 3)
    emit_sphere(buf, (-1.70, 1.46, 10.5), 0.44, 16, 24, 5)
    emit_sphere(buf, ( 1.70, 1.46, 10.5), 0.44, 16, 24, 6)

    # Bulkhead doorway frame 2 (Room 2 -> Room 3 Horror Corridor at Z = 15.35)
    emit_box(buf, (-2.80, 1.6, 15.35), (0.48, 1.6, 0.22), 0)
    emit_box(buf, ( 2.80, 1.6, 15.35), (0.48, 1.6, 0.22), 0)
    emit_box(buf, ( 0.0,  3.05, 15.35), (3.2, 0.22, 0.22), 0)

    # === ROOM 3: HORROR SHADOW CORRIDOR + CARRION AMBUSH BAY (Z in [15.4..28.0]) ===
    # Main corridor X in [-2.4..2.4], Y in [0..3.2], with a dark right-side Ambush Alcove at Z in [22.2..26.0], X in [2.4..5.2]!
    for iz in (15.4, 17.9, 20.4, 22.9, 25.4):
        z1 = min(28.0, iz + 2.55)
        for ix in (-2.4, 0.0):
            emit_quad(buf, (ix, 0, iz), (ix+2.4, 0, iz), (ix+2.4, 0, z1), (ix, 0, z1), 1.2, 1.2, 1, True, (0, 1, 0))
            emit_quad(buf, (ix, 3.2, iz), (ix+2.4, 3.2, iz), (ix+2.4, 3.2, z1), (ix, 3.2, z1), 1.2, 1.2, 0, True, (0, -1, 0))
    # Left wall of Room 3
    for iz in (15.4, 18.5, 21.6, 24.8):
        z1 = min(28.0, iz + 3.2)
        emit_quad(buf, (-2.4, 0, iz), (-2.4, 0, z1), (-2.4, 3.2, z1), (-2.4, 3.2, iz), 1.6, 1.6, 0, True, (1, 0, 0))
    # Right wall of Room 3 with Ambush Corner opening at Z in [22.2..26.0]
    emit_quad(buf, (2.4, 0, 22.2), (2.4, 0, 15.4), (2.4, 3.2, 15.4), (2.4, 3.2, 22.2), 3.4, 1.6, 0, True, (-1, 0, 0))
    emit_quad(buf, (2.4, 0, 28.0), (2.4, 0, 26.0), (2.4, 3.2, 26.0), (2.4, 3.2, 28.0), 1.0, 1.6, 0, True, (-1, 0, 0))
    # Dark Ambush Alcove (X in [2.4..5.2], Z in [22.2..26.0]) where Carrion bursts out!
    emit_quad(buf, (2.4, 0, 22.2), (5.2, 0, 22.2), (5.2, 0, 26.0), (2.4, 0, 26.0), 1.4, 1.8, 1, True, (0, 1, 0))
    emit_quad(buf, (2.4, 3.2, 22.2), (5.2, 3.2, 22.2), (5.2, 3.2, 26.0), (2.4, 3.2, 26.0), 1.4, 1.8, 0, True, (0, -1, 0))
    emit_quad(buf, (5.2, 0, 26.0), (5.2, 0, 22.2), (5.2, 3.2, 22.2), (5.2, 3.2, 26.0), 1.8, 1.6, 0, True, (-1, 0, 0))
    emit_quad(buf, (2.4, 0, 22.2), (5.2, 0, 22.2), (5.2, 3.2, 22.2), (2.4, 3.2, 22.2), 1.4, 1.6, 0, True, (0, 0, 1))
    emit_quad(buf, (2.4, 0, 26.0), (5.2, 0, 26.0), (5.2, 3.2, 26.0), (2.4, 3.2, 26.0), 1.4, 1.6, 0, True, (0, 0, -1))
    # Elevator doorway frame at Z = 28.0 (connects Room 3 -> Elevator Shaft -> Half-Life Chamber!)
    emit_box(buf, (-2.00, 1.6, 28.0), (0.42, 1.6, 0.22), 0)
    emit_box(buf, ( 2.00, 1.6, 28.0), (0.42, 1.6, 0.22), 0)
    emit_box(buf, ( 0.00, 3.05, 28.0), (2.4, 0.20, 0.22), 0)

    # === ELEVATOR SHAFT (X in [-1.8..1.8], Z in [28.1..31.5], Y in [-22.2..3.2]) ===
    # Side walls full height
    for iy in range(-22, 3, 4):
        y1 = min(3.2, iy + 4.0)
        emit_quad(buf, (-1.8, iy, 28.1), (-1.8, iy, 31.5), (-1.8, y1, 31.5), (-1.8, y1, 28.1), 1.6, 2.0, 0, False, (1, 0, 0))
        emit_quad(buf, ( 1.8, iy, 31.5), ( 1.8, iy, 28.1), ( 1.8, y1, 28.1), ( 1.8, y1, 31.5), 1.6, 2.0, 0, False, (-1, 0, 0))
    # Front shaft wall (Z=28.1) strictly BELOW Y = -0.1 so top elevator doorway (Y in [0..3.2]) is 100% OPEN!
    emit_quad(buf, (-1.8, -22.2, 28.1), (1.8, -22.2, 28.1), (1.8, -0.1, 28.1), (-1.8, -0.1, 28.1), 1.8, 11.0, 0, False, (0, 0, 1))
    # Rear shaft wall (Z=31.5) strictly ABOVE Y = -18.8 so bottom Half-Life chamber exit (Y in [-22..-18.8]) is 100% OPEN!
    emit_quad(buf, (1.8, -18.8, 31.5), (-1.8, -18.8, 31.5), (-1.8, 3.2, 31.5), (1.8, 3.2, 31.5), 1.8, 11.0, 0, False, (0, 0, -1))
    # Shaft warning stripes / steel crossbars rushing past during freefall!
    for sy in (-2.0, -6.0, -10.0, -14.0, -18.0):
        emit_box(buf, (-1.72, sy, 29.8), (0.08, 0.14, 1.6), 2, 1.0, False)
        emit_box(buf, ( 1.72, sy, 29.8), (0.08, 0.14, 1.6), 2, 1.0, False)

    # === ROOM 4: HALF-LIFE ANTI-MASS SPECTROMETER TEST CHAMBER (Y in [-22.0..-10.5], X in [-6.2..6.2], Z in [31.5..46.5]) ===
    # Floor (Y = -22.0) & High Industrial Ceiling (Y = -10.5)
    for iz in (31.5, 35.25, 39.0, 42.75):
        z1 = min(46.5, iz + 3.75)
        for ix in (-6.2, -3.1, 0.0, 3.1):
            emit_quad(buf, (ix, -22.0, iz), (ix+3.1, -22.0, iz), (ix+3.1, -22.0, z1), (ix, -22.0, z1), 1.5, 1.5, 1, False, (0, 1, 0))
            emit_quad(buf, (ix, -10.5, iz), (ix+3.1, -10.5, iz), (ix+3.1, -10.5, z1), (ix, -10.5, z1), 1.5, 1.5, 0, False, (0, -1, 0))
    # Chamber Perimeter Walls
    emit_quad(buf, (-6.2, -22.0, 31.5), (-6.2, -22.0, 46.5), (-6.2, -10.5, 46.5), (-6.2, -10.5, 31.5), 7.5, 5.5, 0, False, (1, 0, 0))
    emit_quad(buf, ( 6.2, -22.0, 46.5), ( 6.2, -22.0, 31.5), ( 6.2, -10.5, 31.5), ( 6.2, -10.5, 46.5), 7.5, 5.5, 0, False, (-1, 0, 0))
    emit_quad(buf, (-6.2, -22.0, 46.5), ( 6.2, -22.0, 46.5), ( 6.2, -10.5, 46.5), (-6.2, -10.5, 46.5), 6.2, 5.5, 0, False, (0, 0, -1))
    # Front wall (Z = 31.5) around elevator exit opening (X in [-1.8..1.8], Y in [-22.0..-18.8])
    emit_quad(buf, (-6.2, -22.0, 31.5), (-1.8, -22.0, 31.5), (-1.8, -10.5, 31.5), (-6.2, -10.5, 31.5), 2.2, 5.5, 0, False, (0, 0, 1))
    emit_quad(buf, ( 1.8, -22.0, 31.5), ( 6.2, -22.0, 31.5), ( 6.2, -10.5, 31.5), ( 1.8, -10.5, 31.5), 2.2, 5.5, 0, False, (0, 0, 1))
    emit_quad(buf, (-1.8, -18.8, 31.5), ( 1.8, -18.8, 31.5), ( 1.8, -10.5, 31.5), (-1.8, -10.5, 31.5), 1.8, 4.0, 0, False, (0, 0, 1))

    # Central Anti-Mass Spectrometer Overhead Column & Floor Receiver Ring at (0, -22, 40.0)
    emit_box(buf, (0.0, -12.6, 40.0), (1.15, 2.1, 1.15), 0, 0.5, False)
    emit_box(buf, (0.0, -14.8, 40.0), (1.55, 0.35, 1.55), 2, 0.5, False)
    # 3 Wall Emitter Pylons around center (0, 40.0)
    emit_box(buf, ( 0.0, -18.8, 45.8), (0.65, 3.2, 0.55), 2, 0.5, False)
    emit_box(buf, (-5.5, -18.8, 37.5), (0.55, 3.2, 0.65), 2, 0.5, False)
    emit_box(buf, ( 5.5, -18.8, 37.5), (0.55, 3.2, 0.65), 2, 0.5, False)
    # Floor hazard target ring under spectrometer
    # Open Half-Life target receiver bay ring (4 hazard rails + glowing center emitter pad!)
    emit_box(buf, (-1.15, -21.90, 40.0), (0.14, 0.12, 1.25), 2, 0.6, False)
    emit_box(buf, ( 1.15, -21.90, 40.0), (0.14, 0.12, 1.25), 2, 0.6, False)
    emit_box(buf, ( 0.00, -21.90, 41.2), (1.25, 0.12, 0.14), 2, 0.6, False)
    emit_box(buf, ( 0.00, -21.96, 40.0), (0.55, 0.05, 0.55), 4, 1.0, False)

    # Upper Control Catwalk & Ramp-Stairs along Left Wall (X in [-6.1..-4.2], Z in [33.5..42.5])!
    # Ramp climbs linearly from Y=-22.0 at Z=33.5 to Y=-18.4 at Z=39.5
    emit_quad(buf, (-6.1, -22.0, 33.5), (-4.2, -22.0, 33.5), (-4.2, -18.4, 39.5), (-6.1, -18.4, 39.5), 1.0, 3.0, 0, False, (0, 1, 0))
    # Upper Control Platform (X in [-6.1..-3.6], Z in [39.5..43.0], Y = -18.4)
    emit_box(buf, (-4.85, -18.55, 41.25), (1.25, 0.16, 1.75), 0, 0.5, False)
    # Support pillars under catwalk
    emit_box(buf, (-4.25, -20.2, 39.7), (0.14, 1.8, 0.14), 0, 0.5, False)
    emit_box(buf, (-4.25, -20.2, 42.8), (0.14, 1.8, 0.14), 0, 0.5, False)
    # Control Console Desk + Glowing Launch Button on Catwalk at (-3.85, -17.55, 40.8)!
    emit_box(buf, (-3.95, -17.85, 40.8), (0.35, 0.55, 0.75), 0, 0.8, False)
    emit_box(buf, (-3.80, -17.26, 40.8), (0.14, 0.08, 0.18), 4, 1.0, False) # Glowing Rotor Start Button!

    # Overhead Chamber Lamps (Cool Black Mesa fluorescent strips)
    emit_box(buf, (-3.5, -10.65, 36.0), (1.4, 0.08, 0.25), 4, 1.0, False)
    emit_box(buf, ( 3.5, -10.65, 36.0), (1.4, 0.08, 0.25), 4, 1.0, False)
    emit_box(buf, ( 0.0, -10.65, 43.8), (1.8, 0.08, 0.25), 4, 1.0, False)
    # Industrial Horror Ribs along Room 3
    for z in (17.2, 19.6, 22.0, 26.2):
        emit_box(buf, (-2.24, 1.6, z), (0.18, 1.6, 0.14), 0)
        emit_box(buf, ( 0.0,  3.08, z), (2.4, 0.14, 0.14), 0)
        if z < 22.1 or z > 26.0:
            emit_box(buf, (2.24, 1.6, z), (0.18, 1.6, 0.14), 0)
    # Ceiling fan shaft rim at (0, 3.12, 21.0)
    emit_box(buf, (-1.35, 3.10, 21.0), (0.12, 0.12, 1.45), 0)
    emit_box(buf, ( 1.35, 3.10, 21.0), (0.12, 0.12, 1.45), 0)
    emit_box(buf, ( 0.0,  3.10, 19.65), (1.45, 0.12, 0.12), 0)
    emit_box(buf, ( 0.0,  3.10, 22.35), (1.45, 0.12, 0.12), 0)
    return buf

def build_door_leaf():
    buf = []
    emit_box(buf, (0.0, 1.45, 0.0), (1.28, 1.48, 0.16), 2, 0.5, False)
    return buf

def build_window_quad():
    buf = []
    emit_quad(buf, (2.48, 0.65, 3.8), (2.48, 0.65, -3.8), (2.48, 2.55, -3.8), (2.48, 2.55, 3.8), 1.0, 1.0, 10, False, (-1, 0, 0))
    return buf

def build_ceiling_fan():
    """4-blade industrial ceiling fan (centered at origin, rotates around Y at (0, 3.00, 21.0))."""
    buf = []
    emit_box(buf, (0.0, 0.0, 0.0), (0.18, 0.08, 0.18), 0, 1.0, False)
    emit_box(buf, (0.0, 0.0, 0.0), (1.25, 0.025, 0.15), 0, 1.0, False)
    emit_box(buf, (0.0, 0.0, 0.0), (0.15, 0.025, 1.25), 0, 1.0, False)
    return buf

def build_unit_box():
    """Unit cube [-1..1]^3 for Carrion local metaball raymarch volume, pendulum lamp, & flying beams."""
    buf = []
    emit_box(buf, (0.0, 0.0, 0.0), (1.0, 1.0, 1.0), 3, 1.0, False)
    return buf

def build_unit_tentacle():
    """
    High-detail Parametric Unit Tube (16x14) for GPU Twisted Muscle Bundles & Tendon Strands!
    aPos = (cos(theta), sin(theta), t in [0..1]), aUV = (theta/(2*pi), t).
    """
    buf = []
    segs_t, segs_r = 16, 14
    for i in range(segs_t):
        t0, t1 = i / segs_t, (i + 1) / segs_t
        for j in range(segs_r):
            th0 = 2.0 * math.pi * j / segs_r
            th1 = 2.0 * math.pi * (j + 1) / segs_r
            c0, s0 = math.cos(th0), math.sin(th0)
            c1, s1 = math.cos(th1), math.sin(th1)
            p00 = (c0, s0, t0); p10 = (c0, s0, t1)
            p11 = (c1, s1, t1); p01 = (c1, s1, t0)
            n0, n1 = (c0, s0, 0.0), (c1, s1, 0.0)
            emit_tri(buf, p00, p10, p11, n0, n0, n1, (j/segs_r, t0), (j/segs_r, t1), ((j+1)/segs_r, t1), 12, 0.94, False)
            emit_tri(buf, p00, p11, p01, n0, n1, n1, (j/segs_r, t0), ((j+1)/segs_r, t1), ((j+1)/segs_r, t0), 12, 0.94, False)
    return buf

def build_flesh_core():
    """Fibrous sculpted meat bulb (matId=12) for the 12 XPBD core nodes + VoxelFlow deform/bend!"""
    buf = []
    stacks, slices = 10, 14
    grid, aos = [], []
    for i in range(stacks + 1):
        ph = math.pi * i / stacks
        row, arow = [], []
        for j in range(slices):
            th = 2.0 * math.pi * j / slices
            # Sculpted striated muscle ridges (not a smooth jelly sphere!)
            ridge = 1.0 + 0.16 * math.cos(5.0 * th + 2.5 * ph) * math.sin(ph) + 0.09 * math.sin(3.0 * ph - 2.0 * th)
            x = math.sin(ph) * math.cos(th) * ridge
            y = math.cos(ph) * ridge
            z = math.sin(ph) * math.sin(th) * ridge
            row.append((x, y, z))
            arow.append(0.74 + 0.24 * max(0.0, math.cos(5.0 * th + 2.5 * ph)))
        grid.append(row); aos.append(arow)
    emit_parametric_grid(buf, grid, 12, aos, closed_u=False, closed_v=True, flip_n=True)
    return buf

def build_eye_and_fang():
    """Creepy white sclera eye (mat 13) & sharp curved fangs ring (mat 14) on Carrion's maw!"""
    buf = []
    # Unit sphere for eye/fangs
    emit_sphere(buf, (0.0, 0.0, 0.0), 1.0, 6, 10, 13)
    return buf

def build_elevator_cabin():
    """UAC Industrial Elevator Cabin (centered at X=0, Z=29.8, floor at Y=0 relative to elev_y)."""
    buf = []
    # Floor & Ceiling
    emit_box(buf, (0.0, -0.10, 0.0), (1.68, 0.10, 1.58), 1, 0.5, False)
    emit_box(buf, (0.0,  3.02, 0.0), (1.68, 0.10, 1.58), 0, 0.5, False)
    # Side walls & ceiling lamp & glowing button panel on right wall!
    emit_box(buf, (-1.62, 1.46, 0.0), (0.08, 1.46, 1.58), 0, 0.5, False)
    emit_box(buf, ( 1.62, 1.46, 0.0), (0.08, 1.46, 1.58), 0, 0.5, False)
    emit_box(buf, ( 0.00, 2.90, 0.0), (0.45, 0.05, 0.45), 4, 1.0, False)
    # Glowing Elevator Call/Descend Button on right wall (+X = 1.50, Y = 1.35)
    emit_box(buf, ( 1.52, 1.35, 0.25), (0.06, 0.18, 0.14), 4, 1.0, False)
    return buf

def build_spectrometer_rotor():
    """Iconic Half-Life Anti-Mass Spectrometer 3-arm rotating ring rotor!"""
    buf = []
    # Central hub ring
    emit_lathe_z(buf, 0.0, 0.0, [(-0.22,0.52,0.52,0.92),(0.22,0.52,0.52,0.92)], 16, 0, power=2.0)
    # 3 heavy hazard-striped radial arms + outer curved counterweight pods
    for k in range(3):
        ang = 2.0 * math.pi * k / 3.0
        ca, sa = math.cos(ang), math.sin(ang)
        # Arm segments along radial direction
        for r in (0.95, 1.65, 2.35):
            cx, cz = ca * r, sa * r
            emit_box(buf, (cx, 0.0, cz), (0.28, 0.18, 0.28), 2 if r > 2.0 else 0, 0.8, False)
        # Tip emitter pod
        emit_box(buf, (ca * 2.75, -0.18, sa * 2.75), (0.32, 0.34, 0.32), 2, 0.8, False)
        emit_sphere(buf, (ca * 2.75, -0.42, sa * 2.75), 0.14, 6, 8, 4)
    return buf

def build_specimen_cart():
    """Half-Life Specimen Cart with glowing GG-3883 Xen Crystal on top!"""
    buf = []
    # Steel cart chassis + push handle + 4 wheels
    emit_box(buf, (0.0, 0.42, 0.0), (0.42, 0.08, 0.52), 0, 1.0, False)
    emit_box(buf, (0.0, 0.78, -0.46), (0.40, 0.36, 0.05), 0, 1.0, False)
    for sx in (-0.34, 0.34):
        for sz in (-0.38, 0.38):
            emit_box(buf, (sx, 0.18, sz), (0.07, 0.18, 0.07), 0, 1.0, False)
    # Specimen clamp pedestal
    emit_box(buf, (0.0, 0.62, 0.06), (0.22, 0.14, 0.22), 2, 1.0, False)
    # Glowing Golden-Amber GG-3883 Crystal (faceted crystal shards using matId=11 brass/crystal!)
    emit_box(buf, ( 0.00, 0.94,  0.06), (0.11, 0.22, 0.11), 11, 1.0, False)
    emit_box(buf, ( 0.09, 0.88,  0.12), (0.07, 0.16, 0.07), 11, 1.0, False)
    emit_box(buf, (-0.08, 0.86, -0.02), (0.06, 0.15, 0.06), 11, 1.0, False)
    return buf

def build_energy_beam():
    """Glowing emissive energy beam prism (matId=4) for the Anti-Mass Spectrometer!"""
    buf = []
    emit_box(buf, (0.0, 0.0, 0.0), (1.0, 1.0, 1.0), 4, 1.0, False)
    return buf

def build_maw_teeth():
    """Ring of 8 sharp white curved fangs (mat 14) framing Carrion's gaping maw!"""
    buf = []
    for k in range(8):
        ang = 2.0 * math.pi * k / 8.0
        ca, sa = math.cos(ang), math.sin(ang)
        # Sharp cone pointing inward & slightly forward (+Z)
        base = (ca * 0.24, sa * 0.24, 0.18)
        tip  = (ca * 0.09, sa * 0.09, 0.34)
        # 4-sided fang pyramid
        rx, ry = -sa * 0.045, ca * 0.045
        p0 = (base[0]+rx, base[1]+ry, base[2])
        p1 = (base[0]-rx, base[1]-ry, base[2])
        p2 = (base[0], base[1], base[2]-0.055)
        p3 = (base[0], base[1], base[2]+0.055)
        for a, b in ((p0,p3),(p3,p1),(p1,p2),(p2,p0)):
            n = v_norm(v_cross(v_sub(b, a), v_sub(tip, a)))
            emit_tri(buf, a, b, tip, n, n, n, (0,0), (1,0), (0.5,1), 14, 0.96, False)
    return buf

# ==============================================================================
# HIGH-POLY ANALYTICAL CHROME REVOLVER (12,616 TRIS)
# ==============================================================================

def build_revolver_body():
    buf = []
    barrel_prof = [
        (0.060, 0.025, 0.026, 0.80), (0.075, 0.027, 0.028, 0.94),
        (0.160, 0.026, 0.027, 0.96), (0.320, 0.025, 0.026, 0.96),
        (0.455, 0.025, 0.026, 0.96), (0.472, 0.027, 0.028, 0.98),
        (0.482, 0.024, 0.025, 0.95), (0.485, 0.014, 0.014, 0.60),
        (0.440, 0.013, 0.013, 0.22),
    ]
    emit_lathe_z(buf, 0.0, 0.068, barrel_prof, 32, 8, power=2.4, cap_start=True, cap_end=False)
    lug_prof = [
        (0.060, 0.016, 0.020, 0.72), (0.078, 0.019, 0.024, 0.90),
        (0.260, 0.018, 0.024, 0.92), (0.445, 0.018, 0.023, 0.92),
        (0.468, 0.015, 0.018, 0.85), (0.476, 0.008, 0.010, 0.78),
    ]
    emit_lathe_z(buf, 0.0, 0.036, lug_prof, 24, 8, power=3.6)
    emit_lathe_z(buf, 0.0, 0.035, [(0.06,0.008,0.008,0.75),(0.29,0.008,0.008,0.92),(0.305,0.010,0.010,0.96),(0.312,0.007,0.007,0.88)], 16, 11)
    emit_lathe_z(buf, 0.0, 0.105, [(0.055,0.013,0.008,0.86),(0.065,0.015,0.009,0.96),(0.465,0.014,0.009,0.96),(0.478,0.011,0.007,0.90)], 20, 8, power=4.0)
    for pz in (0.105, 0.210, 0.315, 0.420):
        emit_lathe_z(buf, 0.0, 0.092, [(pz-0.016,0.011,0.013,0.84),(pz,0.013,0.015,0.94),(pz+0.016,0.011,0.013,0.84)], 14, 8, power=3.0)
    emit_bezier_tube(buf, (0.0,0.110,0.415),(0.0,0.116,0.435),(0.0,0.128,0.455),(0.0,0.132,0.468), 10, 12,
                     lambda t: 0.0055*(1.0-0.25*t), lambda t: 0.008+0.006*math.sin(math.pi*t), 8, power=3.5)
    emit_sphere(buf, (0.0, 0.131, 0.465), 0.0048, 6, 10, 11)
    emit_lathe_z(buf, 0.0, 0.096, [(-0.118,0.022,0.012,0.84),(-0.095,0.025,0.014,0.95),(0.045,0.024,0.014,0.95),(0.068,0.022,0.012,0.88)], 24, 8, power=4.0)
    emit_lathe_z(buf, 0.0, -0.026, [(-0.125,0.022,0.019,0.84),(-0.095,0.026,0.022,0.94),(0.045,0.025,0.022,0.94),(0.070,0.020,0.019,0.84)], 24, 8, power=3.6)
    emit_lathe_z(buf, 0.0, 0.035, [(-0.135,0.024,0.040,0.84),(-0.118,0.036,0.056,0.94),(-0.092,0.044,0.060,0.96),(-0.072,0.046,0.058,0.90),(-0.066,0.036,0.048,0.72)], 32, 8, power=2.4)
    emit_lathe_z(buf, 0.0, 0.110, [(-0.112,0.016,0.008,0.90),(-0.088,0.016,0.008,0.92)], 14, 8, power=4.0)
    for sx in (-1, 1):
        emit_sphere(buf, (sx*0.026, -0.015, -0.075), 0.007, 6, 10, 11)
        emit_sphere(buf, (sx*0.026,  0.002, -0.095), 0.006, 6, 10, 11)
    emit_bezier_tube(buf, (0.0,-0.032,0.038),(0.0,-0.084,0.032),(0.0,-0.092,-0.075),(0.0,-0.040,-0.092), 24, 16, lambda t: 0.0085, lambda t: 0.0062, 8, power=2.8)
    emit_bezier_tube(buf, (0.0,-0.030,-0.032),(0.0,-0.048,-0.036),(0.0,-0.064,-0.024),(0.0,-0.074,-0.012), 16, 14, lambda t: 0.0055*(1.0-0.30*t), lambda t: 0.0068*(1.0-0.35*t), 11, power=2.6)
    emit_bezier_tube(buf, (0.0,0.048,-0.105),(0.0,0.088,-0.118),(0.0,0.112,-0.132),(0.0,0.104,-0.156), 18, 16, lambda t: 0.0088*(1.0-0.15*t), lambda t: 0.0115*(1.0-0.38*t), 8, power=3.2)
    emit_bezier_tube(buf, (0.0,0.008,-0.112),(0.0,-0.048,-0.145),(0.0,-0.118,-0.168),(0.0,-0.186,-0.192), 28, 28,
                     lambda t: 0.018+0.008*math.sin(math.pi*t*0.85), lambda t: 0.028+0.015*t, 8, power=2.6)
    emit_bezier_tube(buf, (0.0,-0.008,-0.116),(0.0,-0.058,-0.142),(0.0,-0.122,-0.164),(0.0,-0.184,-0.186), 34, 32,
                     lambda t: (0.023+0.009*math.sin(math.pi*t*0.9))*(0.92+0.08*math.cos(t*2.0)),
                     lambda t: 0.029+0.016*t+0.0038*math.sin(t*6.0*math.pi)*math.sin(math.pi*t), 9, power=2.4,
                     ao_fn=lambda t, th: (0.78+0.22*min(1.0,t*5.0))*(0.90+0.10*math.sin(t*48.0)*math.sin(th*12.0)))
    emit_sphere(buf, (0.0, -0.186, -0.188), 0.026, 8, 16, 8)
    for sx in (-1, 1): emit_sphere(buf, (sx*0.027, -0.082, -0.152), 0.0085, 6, 12, 11)
    return buf

def build_revolver_cylinder():
    buf = []
    z0, z1, R0, n_ax = -0.064, 0.056, 0.0485, 18
    rings = []
    for i in range(n_ax + 1):
        u = i / n_ax
        bevel = 0.88 + 0.12*(u/0.08) if u < 0.08 else (0.88 + 0.12*((1.0-u)/0.08) if u > 0.92 else 1.0)
        rings.append((z0 + (z1 - z0)*u, R0*bevel, R0*bevel, 0.96))
    def flute_fn(z, th):
        u = (z - z0) / (z1 - z0)
        if 0.14 < u < 0.82:
            env = math.sin(math.pi * (u - 0.14) / 0.68) ** 0.65
            gr = max(0.0, math.cos(6.0 * th)) ** 1.85
            return 1.0 - 0.165*env*gr, 1.0 - 0.32*env*gr
        if 0.06 <= u <= 0.13:
            nt = max(0.0, math.cos(6.0 * th + math.pi)) ** 8.0
            return 1.0 - 0.05*nt, 1.0 - 0.25*nt
        return 1.0, 0.96
    emit_lathe_z(buf, 0.0, 0.035, rings, 72, 8, power=2.0, flute_fn=flute_fn)
    for k in range(6):
        ang = (k + 0.5) * (math.pi / 3.0)
        cx, cy = math.cos(ang)*0.0275, 0.035 + math.sin(ang)*0.0275
        emit_lathe_z(buf, cx, cy, [(-0.069,0.0115,0.0115,0.94),(-0.063,0.0115,0.0115,0.85)], 14, 11)
        emit_lathe_z(buf, cx, cy, [(0.052,0.010,0.010,0.45),(0.058,0.006,0.006,0.88)], 12, 11)
    emit_lathe_z(buf, 0.0, 0.035, [(-0.072,0.008,0.008,0.88),(0.064,0.008,0.008,0.92)], 16, 8)
    return buf

def write_header(out_path):
    parts = [
        ("WORLD", build_static_world()),
        ("DOOR",  build_door_leaf()),
        ("WIN",   build_window_quad()),
        ("REVB",  build_revolver_body()),
        ("REVC",  build_revolver_cylinder()),
        ("FAN",   build_ceiling_fan()),
        ("BOX",   build_unit_box()),
        ("TENT",  build_unit_tentacle()),
        ("CORE",  build_flesh_core()),
        ("EYE",   build_eye_and_fang()),
        ("MAW",   build_maw_teeth()),
        ("ELEV",  build_elevator_cabin()),
        ("ROTOR", build_spectrometer_rotor()),
        ("CART",  build_specimen_cart()),
        ("BEAM",  build_energy_beam()),
    ]
    all_verts, off = [], 0
    defs = []
    for name, data in parts:
        cnt = len(data) // 9
        defs.append((name, off, cnt))
        all_verts.extend(data)
        off += cnt

    with open(out_path, "w", encoding="utf-8") as f:
        f.write("/* AUTO-GENERATED AT COMPILE TIME by bake_assets.py — DO NOT EDIT */\n")
        f.write("#ifndef F5_BAKED_MESH_H\n#define F5_BAKED_MESH_H\n\n")
        for name, o, c in defs:
            f.write(f"#define F5_V_{name}_OFF {o}\n#define F5_V_{name}_CNT {c}\n")
        f.write(f"#define F5_V_TOTAL_CNT {off}\n#define F5_V_STRIDE 9\n\n")
        f.write(f"static const float g_f5_mesh[{len(all_verts)}] = {{\n")
        for i in range(0, len(all_verts), 9):
            f.write("  " + ",".join(f"{x:.4f}f" for x in all_verts[i:i+9]) + ",\n")
        f.write("};\n\n#endif\n")

    summary = " ".join(f"{n}={c//3}t" for n, _, c in defs)
    print(f"Baked f5_baked_mesh.h: {off} verts ({off//3} tris) | {summary}")

if __name__ == "__main__":
    write_header(os.path.join(os.path.dirname(os.path.abspath(__file__)), "f5_baked_mesh.h"))
