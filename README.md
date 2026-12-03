# id Software — Interactive Graphics Evolution Deck

**[Launch Live Demo](https://ichimoku-123321.github.io/id-software-deck/)**

A single-file interactive 3D presentation (`index.html`, ~2.9 MB, **zero external dependencies**) tracing the evolution of real-time graphics pioneered by id Software — built with a custom **C11 + WASM SIMD128** engine and **WebGL 2** shaders.

> *Note: Slide captions and HUD hints are in Russian, but all 3D stages, shaders, and interactive demos work out of the box.*

## What's Inside (6 Interactive Floors)

1. **Wolfenstein 3D (1992)** — 2D grid raycasting, wall projection, and the `cos` fisheye fix.
2. **DOOM (1993)** — Non-orthogonal walls, floor/ceiling heights, step-by-step **BSP tree** traversal, and vertical auto-aim.
3. **Quake (1996)** — True 3D room-over-room geometry, free pitch look, and a 5-stage 3D rasterization pipeline breakdown.
4. **Quake III Arena (1999)** — Curved Bézier surfaces, jump-pad trajectories, shotgun spread, and predictive AI lead targeting.
5. **DOOM 3 (2004) → Modern Shaders** — Unified dynamic lighting, procedural creature physics, and real-time black hole gravitational lensing.
6. **Economics of a Legend** — From a private studio to ZeniMax and Microsoft (with interactive time-rewind and screen filters).

## Controls

- `WASD` + `Mouse` / `Q` `E` — Move & look around
- `←` / `→` — Switch slides / render stages
- `↑` / `↓` — Move between floors
- `Space` / `LMB` / `E` — Jump, shoot, interact

---

## Bonus: The 3 AM Easter Egg (`Carmack.html`)

For those who actually read to the bottom of a README: there's an older presentation hidden in this repo — **[open `Carmack.html`](https://ichimoku-123321.github.io/id-software-deck/Carmack.html)**.

It was speedrun in ~8 hours overnight for an English class, two weeks before the main deck above. It includes Three.js scenes, 2D raytracing, an in-memory WASM port of **DOOM (Shareware E1M1)**, and a triangle-rasterized Sans skull at the end.

**Mandatory Disclaimers (Legacy Build):**
- **On engine lineage:** Yes, Slide 5 says `id Tech 3 → Source`. During the live presentation, the audience unanimously graded this deck a pure 5/5. Therefore, under the strict laws of academic totalitarianism, GoldSrc is hereby abolished and Source officially descends from id Tech 3. Appeals will not be accepted.
- **On nostalgia & questionable slides:** This file was compiled under severe sleep deprivation. It contains unpatched nostalgia, slightly awkward biographical slides, a couple of Russian UI buttons sneaking into an English deck, and a hardcoded `01 / 13` counter for 12 slides. Treat it like legacy code — view with `-Wno-deprecated` and a glass of optimism.

For all other questions, architectural disputes, or ratio attempts — feel free to yell at me on **[Twitter](https://www.youtube.com/watch?v=dQw4w9WgXcQ)** for free traffic.

## License & Credits

- `index.html` — Original code.
- `Carmack.html` — Embeds Three.js (MIT) and a WASM build of original DOOM (GNU GPL v2, id Software) with Shareware `DOOM1.WAD`.
