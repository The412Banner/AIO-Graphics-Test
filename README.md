# AIO Graphics Test

An all-in-one graphics **diagnostic + benchmark** tool for the **Winlator / GameHub / GameNative**
Wine graphics stack on Android (DXVK, VKD3D-Proton, Turnip, Zink). One Windows `.exe` you drop
into a container — it replaces `vkcube.exe`, `GPUInfo.exe`, and the whole `3d-tests` kit
(DX8/9/11/12 + GL demos) with a single, touch-friendly, instrumented binary that renders the
**same cube through every graphics API** so you can see exactly which translation layer is broken
or slow. On top of the diagnostic cubes it bundles a gallery of detailed **procedural showcase
scenes** (a photoreal planet, a neon-rain city, moonlit dunes, a volumetric nebula, a "Seascape"
ocean) that double as fragment-heavy benchmarks, two **interactive fly-cams** (a terrain flyer and
an Earth→Mars orbital flyer with gamepad support), a **disk-speed benchmark**, and full **light /
dark themes**.

> ## 🧭 What's new in v2 — one window, no pop-ups
>
> **v2 is a ground-up interface rebuild.** In v1 each test opened in its own separate window. In
> v2 the app is a **single window** with a docked menu on the right and **one live render viewport**
> — every API and every scene renders **in place, inside that viewport**, and you **swap between them
> instantly** without a single pop-up window. It's rebuilt on **[Dear ImGui](https://github.com/ocornut/imgui)**
> (the immediate-mode UI behind RenderDoc, Tracy, and most GPU tooling) for a polished, fluid,
> professional instrument feel, with a live HUD, a frametime graph, and a telemetry read-out
> composited over the render.
>
> **This is v2.5.1** — the single-window app with an **[HDR test card](#hdr-test-card)**, fullscreen for every test, an unattended `--sweep`, an **Upscaler Test** chart, a new **[NPU Upscaler Test](#npu-upscaler-test)** for the in-game upscalers of Bannerlator and DroidDeck, a launch command for every test, the **Cursor Test** built in, DX11 scene windows that keep drawing while they are resized, a Direct3D 8 test that runs on newer DXVK, the real GPU and driver names under each test, error codes when a DirectX test cannot start, and benchmark results that count every frame. Grab it from the [Releases](https://github.com/The412Banner/AIO-Graphics-Test/releases) page.

Forked from Khronos [Vulkan-Tools `vkcube`](https://github.com/KhronosGroup/Vulkan-Tools)
(`cube.c`, tag `sdk-1.3.239.0`, Apache-2.0). The self-contained pre-codegen base links `vulkan-1`
directly (no `cube_functions.h` generation step).

> **Idea & inspiration:** [**Nick (@Xnick417x)**](https://github.com/Xnick417x) — co-author. See [Credits](#credits).
>
> **▶ Showcase video:** https://youtu.be/gKhwjwjGvWI

## Download

Grab the latest `AIO-Graphics-Test-64bit.exe` (or `-32bit.exe`) from the
[**Releases**](https://github.com/The412Banner/AIO-Graphics-Test/releases) page, drop it into a
Winlator container, and run it — no install. The container already provides `vulkan-1.dll` (every
Winlator container does). The exe's embedded cube icon is used as the shortcut art when you add it
to a container.

## The interface (v2)

A single, resizable window built for a touchscreen (Winlator is touch-first), themeable light or
dark:

- **Live render viewport** (left) — the selected test renders here, in place. Pick another test and
  it **swaps into the same viewport instantly** — no new window ever opens. A translucent HUD pill
  shows the active **API + live FPS + a scrolling frametime graph**; a telemetry strip along the
  bottom reports **resolution, present mode, the detected rendering path** (e.g. `Direct3D 11 -> DXVK ->
  Vulkan`), and the **GPU** the test runs on. The viewport stays a dark instrument surface in both themes.
- **Docked menu** (right) — every test grouped and one tap away: **Graphics Backends**, **Display
  Tests** (the [HDR test card](#hdr-test-card) and the Cursor Test), **DX11 Scenes**, **Showcase Demos**,
  **Scaling Tests**, and **Tools**. Every entry also has a [launch command](#launch-command-for-every-test). Each row carries a per-API colour chip; the selected row is
  highlighted. Toggle between a compact **List** and a visual **Grid** from the toolbar.
- **Fullscreen** — a one-tap button (or **F11**) makes the running test a true fullscreen window:
  one borderless window over the whole screen, taskbar included, rendering at the screen's own size
  (menu, toolbar, and strips slide away, the HUD stays). That is what a compositor needs to put the
  frames straight on the display (zero-copy); the HUD's `fullscreen: yes (W x H at 0,0)` line says
  whether it is met. Exit with the on-screen **Exit Fullscreen** pill or **F11 / Esc** — it always
  drops back to the exact view you left, test still running. It works for every backend, scene and
  running benchmark, and for the [HDR test card](#hdr-test-card).
- **Aspect-correct resize** — drag any edge or corner and the render re-fits the window's aspect
  cleanly (square faces stay square, native resolution, no stretching), coalesced so a drag stays
  smooth.
- **Light / dark theme** — toggle from the toolbar; the chrome re-themes, the render screen stays
  dark.

## Screenshots

<table>
<tr>
<td width="50%"><img src="docs/screenshots/vulkan-grid-light.png" alt="Vulkan — Grid layout, Light theme"><br><sub><b>Vulkan</b> — Grid menu, light theme</sub></td>
<td width="50%"><img src="docs/screenshots/d3d12.png" alt="Direct3D 12"><br><sub><b>Direct3D 12</b> → VKD3D → Turnip</sub></td>
</tr>
<tr>
<td><img src="docs/screenshots/d3d11.png" alt="Direct3D 11"><br><sub><b>Direct3D 11</b> → DXVK → Turnip</sub></td>
<td><img src="docs/screenshots/d3d10.png" alt="Direct3D 10"><br><sub><b>Direct3D 10</b> → DXVK → Turnip</sub></td>
</tr>
<tr>
<td><img src="docs/screenshots/d3d9.png" alt="Direct3D 9"><br><sub><b>Direct3D 9</b> → DXVK → Turnip</sub></td>
<td><img src="docs/screenshots/d3d8.png" alt="Direct3D 8"><br><sub><b>Direct3D 8</b> → d3d9 → DXVK</sub></td>
</tr>
<tr>
<td><img src="docs/screenshots/directdraw.png" alt="DirectDraw (DX7)"><br><sub><b>DirectDraw (DX7)</b> — the legacy path DXVK doesn't implement</sub></td>
<td><img src="docs/screenshots/gpu-info.png" alt="GPU Info"><br><sub><b>GPU Info</b> — Vulkan + OpenGL device report</sub></td>
</tr>
<tr>
<td><img src="docs/screenshots/benchmark.png" alt="Benchmark suite"><br><sub><b>Benchmark</b> — per-test + Run All, avg / lows</sub></td>
<td><img src="docs/screenshots/disk-speed.png" alt="Disk Speed"><br><sub><b>Disk Speed</b> — CPDT-matched in-container storage test</sub></td>
</tr>
</table>

*Every backend renders in the same window and swaps in place — no test opens its own window.*

## What it does

- **Multi-API renderer** — the same cube through **every** graphics API in the Winlator stack, so
  5 / 6 / 7 / 8 / 9 / 10 / 11 / 12 are all covered — and in v2 **all of them render inside the one
  viewport and swap in place**:

  | Backend | Path it exercises |
  |---|---|
  | **Vulkan**     | native Vulkan → **Turnip** (no translation — the baseline) |
  | **OpenGL**     | OpenGL → **Zink / wined3d** → Vulkan |
  | **DirectDraw (DX5/6/7)** | **Wine `ddraw`** → wined3d → OpenGL — the legacy path **DXVK does not implement**, a genuinely different stack from everything below. A Direct3D 7 immediate-mode cube + a pure-2D blit test. |
  | **Direct3D 8** | **DXVK** d3d8 → d3d9 → Vulkan |
  | **Direct3D 9** | **DXVK** d3d9 → Vulkan |
  | **Direct3D 10**| **DXVK** d3d10 → d3d11 → Vulkan |
  | **Direct3D 11**| **DXVK** d3d11 → Vulkan |
  | **Direct3D 12**| **VKD3D-Proton** d3d12 → Vulkan |

  > **Two builds, two bitnesses.** Each release ships `AIO-Graphics-Test-64bit.exe` (**64-bit**) and
  > `AIO-Graphics-Test-32bit.exe` (**32-bit**). A 64-bit process can only load the container's *x64*
  > DXVK / VKD3D / ddraw DLLs; a 32-bit process loads the separate *x32* set. Since almost every
  > legacy DirectX game (and all DX5/6/7 titles) runs as 32-bit, the x86 build tests DLLs the x64
  > build physically can't reach. Use whichever matches the game you're debugging — or run both to
  > compare the two DLL sets.

- **DX11 test suite** — Direct3D 11 has the deepest coverage: a suite of scenes, each stressing a
  different part of the pipeline / DXVK:

  | Scene | Exercises |
  |---|---|
  | Spinning cube | baseline pipeline |
  | Textured cube | texture upload + SRV + sampler |
  | Instanced (512 cubes) | instanced draw throughput |
  | Tessellation | hull/domain shaders (feature level 11) |
  | Compute particles | the D3D11 compute path (UAV/SRV) |
  | **Dolphin** | the classic **DolphinVS** underwater scene — the real mesh tweened across 3 keyframes, seafloor + 32-frame animated caustics (see [Credits](#credits)) |
  | Raymarch SDF | a signed-distance field marched in the pixel shader over a fullscreen triangle — a heavy **fragment-ALU** workload (a different bottleneck from the geometry scenes) |
  | GS exploder | the **geometry-shader** stage — each triangle pushed out along its face normal (the only scene that exercises GS; emulated on Turnip) |
  | Cel shading | quantised toon bands + a silhouette outline |
  | Matcap | a procedural matcap (no texture) — view-space normal → chrome-ball lighting |
  | Atomics | a histogram built with **`InterlockedAdd`** atomics + clear-UAV + a structured-buffer SRV-in-VS (a correctness probe for the translation layer) |
  | Draw stress (128–2048) | thousands of **individual draw calls** (not instanced) → **CPU/submit-bound**, a different axis from every GPU-bound scene; pick the draw count to map the scaling curve |

- **Demo Scenes** — a gallery of procedural **showcase** scenes (all ray-marched in the D3D11 pixel
  shader, so they double as heavy fragment-ALU stress tests):

  | Scene | What it renders |
  |---|---|
  | **Space** | a photoreal planet from orbit — multi-octave terrain, biomes + ice caps, drifting clouds with shadowing, ocean sun-glint, atmospheric limb scattering, night-side city lights, cratered asteroids, ACES tonemap |
  | **Cityscape** | a rainy neon night — hashed buildings with a real skyline, lit windows (frames/curtains/occupant silhouettes), neon signs, taxis, rooftop water tanks + AC units, a wet reflective street, animated rain, cinematic grade |
  | **Desert** | a moonlit dune sea — rolling heightfield dunes, cool moonlight + soft terrain shadows, wind ripples, a craters moon and a star field |
  | **Detailed Nebula** | volumetric emission/absorption — glowing gas (red → magenta → reflection-blue temperature palette) + dark dust lanes, three embedded stars lighting the gas from within, dithered front-to-back march |
  | **Ocean v2** | a "Seascape" sea — choppy summed wave octaves, binary-search heightmap trace, Fresnel sky-reflection vs deep-water refraction, subsurface crest glow, sun specular + sun disk |
  | **Free Look** 🎮 | an **interactive** SkyFly-style fly-cam over a ridged-mountain + ocean heightfield with volumetric fly-through clouds, altitude atmosphere fading to a star field. Auto-cruises; steer with the cursor / **WASD** / arrows, wheel = speed |
  | **Planet Fly (Earth + Mars)** 🎮 | leave the surface, watch the horizon **curve into a full globe** from orbit (oceans, ice caps, clouds, atmospheric limb), then fly **~2500 u to a second planet — Mars** (rusty dunes, CO₂ caps, thin sky) and descend onto it. Surface-relative 6-DOF camera with gravity re-orientation; **gamepad (XInput)** supported |
  | Showcase · Raymarch SDF · Mandelbulb · Volumetric nebula · Ocean · Cel · Matcap | the original lighter procedural scenes (reflections + soft shadows, a raw SDF march, a fractal, simple volumetrics, toon, chrome matcap) |

  > 🎮 **Free Look** and **Planet Fly** are camera-controlled (keyboard / cursor-steer / gamepad),
  > steered directly inside the viewport; the rest of the gallery is auto-animated.

- **Scaling Tests** — static, pixel-exact D3D11 cards for comparing an emulator compositor's
  upscalers (SGSR, FSR, NIS, RCAS, CAS, ...): run the test below the screen resolution, then switch
  the upscaler. **Combo Card**, **Zone Plate**, **Resolution Wedge**, **Lines & Diagonals**,
  **Checkerboard**, **Hard Edges**, **Banding Test**, and the **Upscaler Test** chart, one labelled
  screen with:

  | Region | What it shows up |
  |---|---|
  | Line fan | 37 aliased 1 px lines, 0–180° in 5° steps (edge-direction handling) |
  | Zone plate, Siemens star (48 cycles) | aliasing and moiré up to 2 px periods |
  | Checkerboards 1 / 2 / 4 px | the finest detail a scaler keeps or smears |
  | Text | 1 px bitmap text white on black, black on white, double size, yellow on blue, low contrast (sharpening halos / ringing) |
  | Line pairs | vertical, horizontal and 45° bars, 2 / 3 / 4 / 6 px periods |
  | Hard edges | white disc on black, rotated black square on white, 8-step grey wedge |
  | Colour edges | red/green, blue/green, red/blue, magenta/green, yellow/blue, cyan/red: slanted edges and 2 px stripes |
  | Ramps | grey 0–255, dark 0–32, red, green, blue, hue, dark hue (banding) |
  | Soft noise / grain | smooth value noise and 1 px grain |

  The header shows the render size. Its pixels depend only on position and render size, so
  screenshots taken at different times can be compared pixel for pixel (`--fullscreen --nohud` keeps
  the window frame and the FPS bar out of the picture). **M** (or `--motion`) adds a slow pan and zoom
  for watching temporal behaviour; the moving chart is resampled nearest-neighbour, so some 1 px lines
  double while it moves. Keys on the other cards: **C** next card, **K** colour, **A** 4:3 letterbox;
  Banding Test: **D** dither, **M** dither pattern. In the app the keys work while the pointer is over
  the viewport.

- **Cursor Test** (Display Tests) — colour mouse cursors without a game: colour quadrants (channel
  order), soft alpha shadow, 64×64 size, an animated cursor, the standard arrow and a hidden cursor,
  plus a GDI strip (text, gradient, AlphaBlend, StretchBlt) for 2D drawing regressions. It opens in a
  window of its own (a cursor belongs to a window) and is built into both exes (`--cursortest`).

- **Native-Vulkan scenes** — beyond the textured cube, the Vulkan backend has a **Phong-lit** cube
  (full ambient + diffuse + specular on the *native* VK path, no DXVK) and a **mesh-shader probe**
  that reports whether the device/driver exposes `VK_EXT_mesh_shader` (Turnip on Adreno currently
  does not — the probe is the diagnostic).

- **GPU / driver report** — **Vulkan** and **OpenGL** shown side by side (device, driver + API
  version, memory, features yes/no, extensions). Replaces `GPUInfo.exe`.

- **Benchmark** — times a run and reports **Avg / Min / Max** + **1%-low** FPS (with a per-frame
  **CSV**). Every frame counts. Max is the best rate held for a tenth of a second, Min the slowest
  single frame. A short **warm-up window** is excluded so first-frame shader compilation doesn't skew
  the result.
  - **Tick what to run** — every test is a checkbox (**Select All / Clear All**); the many D3D11
    scenes collapse under one **Direct3D 11** group (and draw-stress under one **Draw Stress**
    sub-row).
  - **Run Selected / Run All** — sweeps the ticked tests **sequentially and hands-free** (no GPU
    contention between tests); results fill in as each finishes.
  - **Selectable length** — 15 / 30 / 45 / 60 s — and a **Vsync toggle**.
  - **Results** — the full Avg/Min/Max for every test, with a **run picker**: each sweep is saved to
    disk with a **timestamp**, so previous runs survive app restarts.
  - **Report** — `AIO Results\Benchmark\AIO-Graphics-Test_bench_report_<time>.txt` (and the same
    report as `..._latest.txt`) lists each test with its render size and whether it ran in true
    fullscreen. Tap the corner button during a run to benchmark in fullscreen.
  - **Unattended sweep** — launch with `--sweep 15` to run the eight graphics backends for 15 s each
    in true fullscreen, uncapped, write the report and close (see [CLI shortcuts](#cli-shortcuts)).
- **Semaphore Probe** — benchmarks the instanced D3D11 cube with **timeline vs binary** semaphores
  to measure the Turnip-kgsl timeline-semaphore regression, and prints a plain verdict (e.g. *"binary
  is 1.7× faster"*). (The binary path only differs on a DXVK build that honors
  `DXVK_DISABLE_TIMELINE_SEMAPHORES`.)
- **Disk Speed** — a non-graphics view that measures **sequential** and **random 4 KB** read/write
  throughput (MB/s + IOPS) against a temp file in `%TEMP%` (created and deleted each run) — i.e. the
  *in-container* storage speed a game actually gets. Pick **256 / 512 / 1024 / 2048 MB** (default
  **1024 MB**). **Cancel** stops a run early and deletes the temp files:
  - **Run (quick)** — fast, but Wine usually serves reads from the OS page cache (RAM), so read
    numbers are RAM-fast. Good for seeing the cache benefit.
  - **Real-Flash Read** — before *each* read it writes a RAM-sized **cache-buster** to evict the test
    file from the page cache, so reads happen *cold* and reflect true storage speed. Both **write**
    figures are always real (committed straight to storage).
  - **CrossPlatformDiskTest-matched method** — the random tests run a fixed **7 s** over a **shuffled
    set of unique 4 KB offsets** (each block touched at most once), and random write is **flushed per
    operation**. Mirrors the popular [CrossPlatformDiskTest](https://github.com/maxim-saplin/CrossPlatformDiskTest)
    methodology, so numbers line up on the same device (use a 1 GiB file for apples-to-apples).
  - **Storage class** — translates sequential speed into a consumer tier (eMMC / UFS 2.1 / 3.1 / 4.0
    / SSD), hedged *"or better"* since Wine overhead means the real chip may be a tier higher.
  - **Clear Temp Files** — deletes any multi-GB test files left behind if a run was interrupted, and
    reports the space freed.
  - **What's this?** — a scrollable in-app explainer of all of the above.
- **Live HUD** — the viewport always shows the active API + live FPS + a scrolling **frametime
  graph** as an integrated overlay, in windowed and fullscreen alike.
- **Hang watchdog** — if a backend deadlocks (e.g. a broken GL stack blocking in `SwapBuffers`), it
  self-recovers instead of locking up the container.
- **Robust by design** — DXVK / VKD3D / d3dcompiler are all loaded **dynamically**, so the exe
  launches and shows a graceful notice even on a container that lacks them. All output is written to
  disk too, so results survive a PRoot/Termux OOM-kill mid-test.

## HDR test card

**Display Tests → HDR** checks whether HDR10 really reaches the screen, and shows exactly what the
game side (DXGI / DXVK) is told about that screen — on a light, mostly black test card instead of a
heavy game. It is a Direct3D 11 test, so it takes the same path an HDR game takes through DXVK.

While it is selected, the window switches to a real **HDR10 swapchain** (flip model, 10-bit
`R10G10B10A2`, PQ / BT.2020) and switches back when you pick another test. If anything along the way
isn't available, the card shows SDR and says why on screen — it never just fails.

- **What DXGI reports about your screen** — `IDXGIOutput6::GetDesc1`: colour space, bit depth, peak /
  full-frame / minimum brightness and colour primaries, with a plain verdict: *"DXGI reports your
  screen (~1345 nits)"* when the screen's own description reached DXVK, or *"DXGI reports DXVK's
  stand-in (1499/799/0.01)"* when it didn't. The primaries are labelled the same way: your screen's
  colours (and the gamut they are close to), or DXVK's P3 / Rec.709 stand-in.
- **Patterns you can judge by eye** — brightness patches at 80, 203 (SDR white), 400, 600, 1000
  nits, your screen's peak and 10000 nits; a PQ ramp from 0 to 10000 nits that stops getting brighter
  where your screen clips; 10-bit vs 8-bit banding strips (steps in both mean something in the chain
  is 8-bit); a slowly moving sun at your screen's peak; and BT.709 vs BT.2020 colour rows.
- **Three modes** — **HDR10**, **scRGB** (16-bit float, converted by DXVK for the screen) and
  **SDR** (8-bit sRGB) for a straight A/B. Tap to switch.
- **Vulkan surface probe** — asks the window system directly, with no DXVK involved, which formats
  and colour spaces it offers (and whether HDR10 comes with a 10-bit format).
- **Values panel** — every number, the colour-space support results, the `SetColorSpace1` /
  `SetHDRMetaData` results and a short "what to look for" guide. Drag to scroll; **Re-check** asks
  again after you change an emulator setting.
- **True fullscreen / zero-copy** — the corner button turns the card into one borderless window over
  the whole screen, taskbar included, with the swapchain at exactly the screen size. That is what a
  compositor needs to put the frames straight on the display (zero-copy). The header's
  `fullscreen:` line says whether that is met, next to the local time (so photos line up with logs).
  **Exit Fullscreen** or **Esc** goes back.
- **Report** — `AIO Results\HDR\AIO-Graphics-Test_hdr.txt`, plus a copy in `Z:\usr\tmp\` when that
  folder exists. It is rewritten after every change and every 5 s, so it is current even when the
  app is closed from outside.
- **Light load** — vsync with a 60 fps cap by default (30 fps or no cap in the Values panel).

HDR needs DXVK with HDR enabled (`DXVK_HDR=1`; Bannerlator sets it when its HDR output setting is
on) and a screen that offers HDR10. To open the app straight on the card (e.g. from a Start-menu
shortcut), launch it with **`--hdr`**.

## NPU Upscaler Test

**Scaling Tests → NPU Upscaler Test** checks the in-game upscaler of Bannerlator and DroidDeck (FSR 4 on
the Qualcomm NPU, or their GPU engines) without a big game. It opens a Direct3D 12 window with a moving,
lit cube scene, draws it below the window size, and hands it to the AMD FidelityFX API the way an FSR game
does: colour, depth, motion vectors and camera jitter.

- Turn on the in-game upscaler for this program in the app first (Auto finds it, because
  `amd_fidelityfx_dx12.dll` sits next to the exe). The app then swaps in its own upscaler and its overlay
  shows which engine runs.
- With the upscaler off you get a plain stretch, so you can compare on and off.
- The line at the top shows the upscaler that answered, render size → window size, FPS and the upscale
  time on the GPU. **Space** pauses the motion (for still pictures), **Esc** closes.
- `--quality quality|balanced|performance|ultra` (default performance, half size each way), `--window`
  for a 1280x720 window instead of the whole screen, `--bench <sec>` for a timed run; the run also writes
  `AIO Results\Benchmark\AIO-Graphics-Test_npu_upscaler.txt` with the upscaler and sizes.
- 64-bit only: the 32-bit exe opens the test but always shows the plain stretch.

## CLI shortcuts

The single-window app is the primary interface, but the individual backends are still scriptable for
power users and automation:

| Flag | What it does |
|------|--------------|
| *(default)* | Opens the single-window app |
| `--hdr` | Opens the single-window app straight on the [HDR test card](#hdr-test-card) (Display Tests → HDR) |
| `--sweep <sec>` | Unattended benchmark: the eight graphics backends (Vulkan, OpenGL, D3D12, D3D11, D3D10, D3D9, D3D8, DirectDraw), `<sec>` seconds each (default 15), in true fullscreen with vsync off; writes `AIO Results\Benchmark\AIO-Graphics-Test_bench_report_latest.txt` (plus the timestamped copy), then closes. If the app stops rendering for 60 s it writes what finished, marked incomplete, and exits |
| `--gpuinfo` / `--report` | Dump GL + VK adapter info to console + `AIO-Graphics-Test_report.txt`, then exit |
| `--cube vk\|gl\|dx7\|dx8\|dx9\|dx10\|dx11\|dx12` | Run a single backend headless (its own window) — used by scripting and the benchmark sweeps |
| `--cube ddraw2d` | The pure-2D DirectDraw blit test (`dx7` = the DirectDraw 3D cube) |
| `--cube vk --scene phong\|meshshader` | Native-VK Phong-lit cube, or the mesh-shader probe |
| `--cube dx11 --scene <name>` | Pick a DX11 scene. **Pipeline:** `spin` `textured` `instanced` `tess` `compute` `dolphin` `gsexplode` `atomics` `drawstress`. **Showcases:** `space` `city` `desert` `nebula2` `ocean2` `showcase` `raymarch` `ocean` `mandelbulb` `nebula` `cel` `matcap`. **Interactive:** `freelook` `planet`. **Scaling tests:** `scaletest_combo` `scaletest_zoneplate` `scaletest_wedge` `scaletest_grid` `scaletest_checker` `scaletest_edges` `banding` `upscale` |
| `--cube dx12 --scene npu` | The [NPU Upscaler Test](#npu-upscaler-test) (`--quality q\|b\|p\|u`, `--window`) |
| `--cube dx11 --scene drawstress --draws <n>` | Draw-stress with N draws (128 / 256 / 512 / 1024 / 2048) |
| `--width <w> --height <h>` | DX11 scenes: window client size in pixels (either one alone keeps 640 / 480 for the other). Default: the 640x480 window |
| `--fullscreen` | With `--cube dx11`: one borderless window over the whole Wine desktop, at its size. Without `--cube`: the app opens in its true fullscreen |
| `--nohud` | DX11 scenes: no FPS bar (for pixel-identical screenshots) |
| `--motion` | `--scene upscale`: start with the pan/zoom on (**M** toggles it) |
| `--cursortest` | Opens the Cursor Test window |
| `--open <name>` | Opens the app on any entry of its test list: `--open "Disk Speed"`, `--open disk-speed`, `--open zone-plate` (case, spaces and punctuation are ignored) |
| `--bench <sec>` | Run the launched cube as a timed benchmark (avg/min/max/1%-low + CSV) |
| `--vsync` | Present with vsync (default is uncapped) |
| `--autoclose <sec>` | Auto-dismiss the benchmark result popup after N s (Run All uses 3) |
| `--semaphore timeline\|binary` | Force the DXVK semaphore path (the probe uses this) |

### Launch command for every test
`--cube ...` runs the test in a window of its own (with `--bench <sec>` / `--autoclose <sec>`; DX11 scenes also take `--width` / `--height` / `--fullscreen` / `--nohud`). `--open <name>` opens the app with that entry selected (add `--fullscreen` for its true fullscreen).

| List entry | Command |
|---|---|
| **Graphics Backends** | |
| Vulkan | `--cube vk` |
| OpenGL | `--cube gl` |
| Direct3D 12 | `--cube dx12` |
| Direct3D 11 | `--cube dx11` |
| Direct3D 10 | `--cube dx10` |
| Direct3D 9 | `--cube dx9` |
| Direct3D 8 | `--cube dx8` |
| DirectDraw (DX7) | `--cube dx7` (2D blit: `--cube ddraw2d`) |
| **Display Tests** | |
| HDR | `--hdr` (opens the app on the card) |
| Cursor Test | `--cursortest` |
| **DX11 Scenes** | |
| Spin | `--cube dx11 --scene spin` |
| Textured | `--cube dx11 --scene textured` |
| Instanced 512x | `--cube dx11 --scene instanced` |
| Tessellation | `--cube dx11 --scene tess` |
| Compute Particles | `--cube dx11 --scene compute` |
| GS Exploder | `--cube dx11 --scene gsexplode` |
| Atomics | `--cube dx11 --scene atomics` |
| Dolphin | `--cube dx11 --scene dolphin` |
| Banding Test | `--cube dx11 --scene banding` |
| Draw Stress 128 / 256 / 512 / 1024 / 2048 | `--cube dx11 --scene drawstress --draws 128` (or 256, 512, 1024, 2048) |
| **Showcase Demos** | |
| Free Look | `--cube dx11 --scene freelook` |
| Planet Fly | `--cube dx11 --scene planet` |
| Raymarch SDF | `--cube dx11 --scene raymarch` |
| Ocean | `--cube dx11 --scene ocean` |
| Ocean v2 | `--cube dx11 --scene ocean2` |
| Mandelbulb | `--cube dx11 --scene mandelbulb` |
| Nebula | `--cube dx11 --scene nebula` |
| Nebula HD | `--cube dx11 --scene nebula2` |
| Showcase | `--cube dx11 --scene showcase` |
| Space | `--cube dx11 --scene space` |
| Desert | `--cube dx11 --scene desert` |
| Cityscape | `--cube dx11 --scene city` |
| Cel Shading | `--cube dx11 --scene cel` |
| Matcap | `--cube dx11 --scene matcap` |
| **Scaling Tests** | |
| Combo Card | `--cube dx11 --scene scaletest_combo` |
| Zone Plate | `--cube dx11 --scene scaletest_zoneplate` |
| Resolution Wedge | `--cube dx11 --scene scaletest_wedge` |
| Lines & Diagonals | `--cube dx11 --scene scaletest_grid` |
| Checkerboard | `--cube dx11 --scene scaletest_checker` |
| Hard Edges | `--cube dx11 --scene scaletest_edges` |
| Banding Test | `--cube dx11 --scene banding` |
| Upscaler Test | `--cube dx11 --scene upscale` (`--motion` for the moving version) |
| NPU Upscaler Test | `--cube dx12 --scene npu` (`--quality quality\|balanced\|performance\|ultra`, `--window`) |
| **Tools** | |
| GPU Info | `--open gpu-info` (`--gpuinfo` writes the text report and exits) |
| Benchmark | `--open benchmark` (`--sweep 15` runs the backends unattended) |
| Disk Speed | `--open disk-speed` |

<details>
<summary><b>▶️ Copy-paste commands: per-API runs and sweeps (tap to open)</b></summary>

Launchers already know which exe to start, so paste **only the arguments** into the game's launch options (see [where to paste](#where-to-paste-the-arguments)). From a Windows command prompt or a Wine terminal, put the exe name in front; those full commands are in the fold-outs. Start the app from its own folder: results go to `AIO Results\Benchmark\` in the folder it is started from. The 32-bit build takes the same arguments. Every box has a copy button.

#### One API at a time (true per-API numbers)
Each run opens that API's own window with a real present, benchmarks for 15 seconds, shows the result window and closes 5 seconds later.

**Vulkan**
```text
--cube vk --bench 15 --autoclose 5
```

**OpenGL**
```text
--cube gl --bench 15 --autoclose 5
```

**Direct3D 12**
```text
--cube dx12 --bench 15 --autoclose 5
```

**Direct3D 11**
```text
--cube dx11 --bench 15 --autoclose 5
```

**Direct3D 10**
```text
--cube dx10 --bench 15 --autoclose 5
```

**Direct3D 9**
```text
--cube dx9 --bench 15 --autoclose 5
```

**Direct3D 8**
```text
--cube dx8 --bench 15 --autoclose 5
```

**DirectDraw / Direct3D 7** (`--cube ddraw` works too)
```text
--cube dx7 --bench 15 --autoclose 5
```

**DirectDraw 2D blit**
```text
--cube ddraw2d --bench 15 --autoclose 5
```

<details>
<summary><b>From a command prompt or Wine terminal (exe + arguments)</b></summary>

**Vulkan**
```text
AIO-Graphics-Test-64bit.exe --cube vk --bench 15 --autoclose 5
```

**OpenGL**
```text
AIO-Graphics-Test-64bit.exe --cube gl --bench 15 --autoclose 5
```

**Direct3D 12**
```text
AIO-Graphics-Test-64bit.exe --cube dx12 --bench 15 --autoclose 5
```

**Direct3D 11**
```text
AIO-Graphics-Test-64bit.exe --cube dx11 --bench 15 --autoclose 5
```

**Direct3D 10**
```text
AIO-Graphics-Test-64bit.exe --cube dx10 --bench 15 --autoclose 5
```

**Direct3D 9**
```text
AIO-Graphics-Test-64bit.exe --cube dx9 --bench 15 --autoclose 5
```

**Direct3D 8**
```text
AIO-Graphics-Test-64bit.exe --cube dx8 --bench 15 --autoclose 5
```

**DirectDraw / Direct3D 7**
```text
AIO-Graphics-Test-64bit.exe --cube dx7 --bench 15 --autoclose 5
```

**DirectDraw 2D blit**
```text
AIO-Graphics-Test-64bit.exe --cube ddraw2d --bench 15 --autoclose 5
```

</details>

Options for `--cube` runs:
- `--bench <sec>`: timed benchmark, then the result window and the report files. Leave it out to just run the cube.
- `--autoclose <sec>`: closes the result window, and with it the app, after `<sec>` seconds. Leave it out to keep the result on screen.
- `--vsync`: present with vsync. The default is uncapped.
- `--scene phong` or `--scene meshshader`: alternative Vulkan scenes.
- DX11 only: `--width <w> --height <h>` (client size), `--fullscreen` (whole Wine desktop), `--nohud` (no FPS bar), `--motion` (Upscaler Test pan/zoom).

Upscaler Test over the whole Wine desktop, static, no FPS bar (for screenshots):

```text
--cube dx11 --scene upscale --fullscreen --nohud
```

The same with the pan/zoom, or at a fixed render size:

```text
--cube dx11 --scene upscale --fullscreen --motion
```

```text
--cube dx11 --scene upscale --width 1280 --height 720
```

Result files in `AIO Results\Benchmark\`:
- `AIO-Graphics-Test_bench.csv`: the latest run only, overwritten each time. Line 3 holds `avg_fps`, `min_fps`, `max_fps` and `low1pct_fps`; per-frame times follow.
- `AIO-Graphics-Test_bench_<API>.txt`: `avg|min|max` FPS, one file per API, kept between runs.

#### All eight APIs, one after another
In a launcher, change the API in the launch options and launch again for each one. From Windows or plain Wine, a `.bat` file next to the exe runs them all as separate launches (not tested in every launcher):

```bat
@echo off
for %%a in (vk gl dx12 dx11 dx10 dx9 dx8 dx7) do start "" /wait AIO-Graphics-Test-64bit.exe --cube %%a --bench 15 --autoclose 5
```

The CSV ends up holding only the last API; each API's `.txt` summary stays.

#### In-app sweep (`--sweep`)
All eight backends, 15 seconds each (default 15, maximum 600), fullscreen, uncapped. It writes the sweep report (also as `AIO-Graphics-Test_bench_report_latest.txt`) and closes. A watchdog ends a backend that stops rendering for 60 s and keeps the rows that finished.

```text
--sweep 15
```

Only the backends you name (`vk gl dx12 dx11 dx10 dx9 dx8 dx7`), always run in that order:

```text
--sweep 15 --apis=gl,dx9,dx11
```

<details>
<summary><b>From a command prompt or Wine terminal (exe + arguments)</b></summary>

```text
AIO-Graphics-Test-64bit.exe --sweep 15
```

```text
AIO-Graphics-Test-64bit.exe --sweep 15 --apis=gl,dx9,dx11
```

</details>

In the sweep (and the app's Benchmark view) every backend except D3D11 renders off-screen and is shown through the app's D3D11 window, so those rows include a GPU→CPU copy and run through DXVK's D3D11. Use the sweep to compare builds or settings of the same setup; use the `--cube` runs above for per-API numbers.

#### Where to paste the arguments
- **DroidDeck:** the game's **Launch options**.
- **Steam** (added as a non-Steam game): **Properties > Launch options**. With an environment variable, use `%command%`:

```text
VAR=value %command% --cube dx11 --bench 15 --autoclose 5
```

- **Winlator / Bannerlator:** the shortcut's **exec arguments**.
- **Plain Wine** (terminal):

```text
wine AIO-Graphics-Test-64bit.exe --cube dx11 --bench 15 --autoclose 5
```

Print the OpenGL and Vulkan adapter info and exit:

```text
--gpuinfo
```

</details>

## Build

CI only (no local builds). Cross-compiled Linux → Windows PE on GitHub Actions
(`.github/workflows/build-windows.yml`) as a **two-arch matrix**: mingw-w64 + Vulkan-Headers + a
cross-built Vulkan-Loader import lib + glslang + `windres` (icon), plus **Dear ImGui** (pinned,
compiled with the Win32 + D3D11 backends) and the two **embedded UI fonts** — producing
`AIO-Graphics-Test-64bit.exe` (**x86_64**) and `AIO-Graphics-Test-32bit.exe` (**i686**). The UI
layer is C++ (`-fcf-protection=none` for FEX/arm64ec compatibility, static libstdc++/libgcc so
there's no runtime DLL dependency); the backends stay C. Releases are the exact CI-built artifacts,
published server-side by `.github/workflows/release.yml` (it takes the successful build of the
tagged commit and attaches its two exes).
Only `vulkan-1` is statically imported (always present in a container); `ddraw` / d3d8/9/10/11/12,
`dxgi`, and `d3dcompiler` are loaded at runtime.

## Layout

```
src/cube.c              forked vkcube + WinMain dispatch (also the Vulkan backend)
src/shell_imgui.cpp     the v2 single-window app: Dear ImGui shell, docked menu (List/Grid),
                        live in-viewport render + backend swapping, HUD/telemetry, fullscreen, resize, theming
src/shell_imgui.h       shell entry point
src/cube_d3d11.c        Direct3D 11 scene framework + scenes (pipeline tests, procedural showcases, interactive flyers)
src/cube_d3d11_scene.h  C accessors that let the shell drive the DX11 scenes on its own device
src/hdr_scene.cpp       HDR test card (Display Tests → HDR): HDR10 swapchain, DXGI + Vulkan probes, patterns, report
src/hdr_scene.h         HDR test card entry points (driven by the shell)
tools/cursor-test/cursortest.c  Cursor Test (built into the main exe for --cursortest; also builds alone as CursorTest.exe)
src/cube_gl.c           OpenGL backend (WGL)
src/cube_ddraw.c        DirectDraw / legacy Direct3D backend (DX7 cube + 2D blit)
src/cube_d3d8.c         Direct3D 8 backend (DXVK d3d8 wrapper)
src/cube_d3d9.c         Direct3D 9 backend (DXVK)
src/cube_d3d10.c        Direct3D 10 backend (DXVK)
src/cube_d3d12.c        Direct3D 12 backend (VKD3D-Proton)
src/cube_phong.frag     native-Vulkan Phong fragment shader (--scene phong)
src/disk.c, disk.h      Disk Speed benchmark (seq/random read+write, cache-buster, storage-class estimate)
src/gpuinfo.c           GL + VK adapter report
src/bench.c             benchmark instrumentation (avg/min/max/1%-low + CSV, vsync flag)
src/hud.c               headless in-window FPS/API overlay (for --cube runs)
src/watchdog.c          render-loop hang watchdog
src/dolphin_assets.h    embedded DolphinVS assets (generated)
src/font_ui.inc, font_mono.inc   embedded UI fonts (Inter + Cascadia Code, base85-compressed)
src/menu.c              legacy v1 Win32 shell (retained during the v2 transition)
src/app.rc, app.ico     app icon (PE resource; also the Winlator shortcut art)
tools/gen_dolphin_assets.py   one-time .x/.bmp/.tga → dolphin_assets.h
tools/gen_icon.sh             regenerate app.ico (ImageMagick)
cmake/                  mingw-w64 cross toolchain file
docs/releases/          release notes (the body of each GitHub release)
```

## Credits

**AIO Graphics Test** is built by [**The412Banner**](https://github.com/The412Banner) with co-author
[**Nick (@Xnick417x)**](https://github.com/Xnick417x) — the **idea, inspiration, and ongoing help**
behind the project. Thank you, Nick. 🙏

It stands on open-source graphics work and was informed by the `3d-tests` reference kit:

- **Khronos `vkcube` / Vulkan-Tools** — `src/cube.c` is a fork of `cube/cube.c` (tag
  `sdk-1.3.239.0`), Apache-2.0. © The Khronos Group, Valve, LunarG.
- **Vulkan-Headers / Vulkan-Loader / glslang** — Khronos, Apache-2.0 (fetched in CI).
- **[Dear ImGui](https://github.com/ocornut/imgui)** — the v2 interface layer, MIT © Omar Cornut.
- **[Cascadia Code](https://github.com/microsoft/cascadia-code)** (SIL OFL, © Microsoft) and
  **[Inter](https://github.com/rsms/inter)** (SIL OFL, © The Inter Project Authors) — the embedded UI
  fonts.
- **DXVK** and **VKD3D-Proton** — the translation layers this tool exercises (not bundled).
- **[AMD FidelityFX API](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK)** — the NPU Upscaler
  Test calls it; its structures are declared from the published API (no AMD files bundled; the
  `amd_fidelityfx_dx12.dll` next to the exe is our own stand-in). The
  [DroidDeck](https://github.com/Droid-Deck/DroidDeck) upscaler bridge (from
  [Winlator-NeuralScale](https://github.com/michaelisomer-cyber/Winlator-NeuralScale)) was the reference for what
  the apps accept.

**DolphinVS assets** — the Dolphin scene embeds the original Microsoft *DolphinVS* DirectX SDK
sample data (dolphin + seafloor meshes, textures, and the 32-frame caustics), parsed into
`src/dolphin_assets.h`. Those assets are **© Microsoft Corporation**, included for the homage scene;
all trademarks belong to their owners. This project is independent and not affiliated with or
endorsed by Microsoft.

Full attribution is in [`CREDITS.md`](CREDITS.md). Everything else is reimplemented natively — no
third-party `.exe` binaries are bundled.

## License

Apache-2.0 (inherited from Vulkan-Tools) — see [`LICENSE`](LICENSE). Bundled components keep their
own licenses: Dear ImGui (MIT), Cascadia Code and Inter (SIL OFL).
