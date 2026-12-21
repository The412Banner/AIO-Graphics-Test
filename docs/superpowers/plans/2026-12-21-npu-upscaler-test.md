# NPU Upscaler Test Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A Direct3D 12 "NPU Upscaler Test" in AIO that renders a moving lit cube scene below window size and hands it to the FidelityFX API, so Bannerlator / DroidDeck NPU upscaling can be measured on vs off.

**Architecture:** New backend file `src/cube_d3d12_npu.c` (own window, own device, scene, FidelityFX loader, fallback stretch, HUD/bench), routed from `--cube dx12 --scene npu`. A 64-bit stand-in `amd_fidelityfx_dx12.dll` (`tools/ffx-standin/`) answers "no provider" so the apps' Auto scan finds FSR and their builtin bridge replaces it. The ImGui shell lists the test under Scaling Tests and opens it as a second process (Cursor Test pattern).

**Tech Stack:** C11, Direct3D 12 + DXGI via dynamic load, HLSL compiled at run time with D3DCompile (SM 5.0/5.1), mingw-w64 in GitHub Actions (`build-windows.yml`); local syntax checks with `x86_64-w64-mingw32-gcc` when installed.

**Spec:** `docs/superpowers/specs/2026-12-21-npu-upscaler-test-design.md`

## Global Constraints

- FidelityFX ABI values exactly as the DroidDeck bridge uses them (`tools/upscale/bridges/wl_ffx_bridge.c`): create UPSCALE `0x00010000`, BACKEND_DX12 `0x00000002`, dispatch UPSCALE `0x00010001`, query GETRENDERRES `0x00010003`, GETJITTERPHASECOUNT `0x00010004`, GETJITTEROFFSET `0x00010005`, GET_PROVIDER_VERSION `6`; return OK `0`, NO_PROVIDER `4`; surface formats R16G16B16A16_FLOAT `4`, R16G16_FLOAT `18`, R32_FLOAT `28`, R8G8B8A8_UNORM `10`; resource type TEXTURE2D `2`; states PIXEL_COMPUTE_READ `(1<<2)|(1<<3)`, UNORDERED_ACCESS `1<<1`.
- Motion vectors = previous UV minus current UV, `motionVectorScale` = (renderW, renderH); create flags 0 (render-size MVs, not jittered, normal depth, LDR).
- Ratios: quality 1.5, balanced 1.7, performance 2.0 (default), ultra 3.0.
- Compile flags as every other object: `-mno-avx -mno-avx2 -O2 -D_WIN32_WINNT=0x0A00 -DWIN32_LEAN_AND_MEAN`.
- Bench label `D3D12 NPU Upscaler` (the string passed to `aio_bench_finish`).
- No third-party binaries; credit the FidelityFX API (AMD) and the DroidDeck bridge as reference in CREDITS.md.

## Review Focus

- Upscaler present but `ffxDispatch` returns an error mid-run -> test must not freeze or go black; switch to the stretch and say "upscaler failed (code N)" on the line.
- Container without D3D12 (no vkd3d) -> same message box style as the D3D12 cube, exit 1.
- 32-bit exe -> test runs, line says "none (64-bit only)"; no crash from the missing DLL.
- Bench run (`--bench 15`) with no upscaler -> result file still written with label `D3D12 NPU Upscaler`.
- Shell open while the test runs (fullscreen shell is topmost) -> launcher drops shell fullscreen first, like Cursor Test.

---

### Task 1: Stand-in DLL

**Files:** Create `tools/ffx-standin/ffx_standin.c`, `tools/ffx-standin/ffx_standin.def`; Modify `.github/workflows/build-windows.yml`.

**Interfaces:** Produces `amd_fidelityfx_dx12.dll` exporting `ffxCreateContext`, `ffxDestroyContext`, `ffxConfigure`, `ffxQuery`, `ffxDispatch` (all `uint32_t (void*, ...)` per the FFX ABI). Create returns 4, the others 0 except Dispatch 4.

- [ ] Step 1: write the source + .def (five exports, no state).
- [ ] Step 2: local check `x86_64-w64-mingw32-gcc -shared -O2 -s -o amd_fidelityfx_dx12.dll ffx_standin.c ffx_standin.def` then `x86_64-w64-mingw32-objdump -p amd_fidelityfx_dx12.dll | grep -A6 'Ordinal/Name'` lists exactly the five names.
- [ ] Step 3: CI x86_64 leg builds it and adds it to the 64-bit artifact; the check from step 2 runs in CI and fails the job on a mismatch.
- [ ] Step 4: commit.

### Task 2: D3D12 NPU scene + FidelityFX path

**Files:** Create `src/cube_d3d12_npu.c`, `src/cube_d3d12_npu.h`; Modify `src/cube.c` (dx12 branch), `.github/workflows/build-windows.yml` (object + link lists).

**Interfaces:** `int aio_run_d3d12_npu(HINSTANCE hinst, int quality, int windowed);` quality 0..3 = quality/balanced/performance/ultra. cube.c: `--cube dx12 --scene npu [--quality q|b|p|u] [--window]` calls it; plain `--cube dx12` unchanged.

- [ ] Step 1: window (borderless popup over SM_CXSCREEN x SM_CYSCREEN, or 1280x720 with `--window`), device, queue, swapchain (R8G8B8A8_UNORM, flip discard, 2 buffers) reusing the D3D12 cube's dynamic-load pattern and fail boxes.
- [ ] Step 2: FidelityFX loader: `LoadLibraryA("amd_fidelityfx_dx12.dll")`, resolve 5 entry points, create context (UPSCALE desc maxRender = maxUpscale = window size, chained BACKEND_DX12 with the device). On OK: query GET_PROVIDER_VERSION for the name, GETRENDERRES for render size, GETJITTERPHASECOUNT. Otherwise: own ratio, no jitter, name "none".
- [ ] Step 3: render-size targets (colour, MV, depth typeless + DSV + SRV), output texture (UAV + RTV), descriptor heaps.
- [ ] Step 4: scene pass (MRT colour + MV): big cube with panel detail, 6 orbiting cubes, checker floor, sky; per-object current + previous world matrices and previous unjittered view-proj in the constant buffer; jitter added to the projection (2*jx/renderW, -2*jy/renderH).
- [ ] Step 5: upscale: barriers to shader-resource / UAV, `ffxDispatch` with the desc (frameTimeDelta ms, near 0.1, far 100, fov, reset on first frame and after pause toggle, sharpening off); on non-OK return switch to fallback for the rest of the run. Fallback = fullscreen-triangle bilinear pass into the output RTV. Then copy output to back buffer, present.
- [ ] Step 6: timestamps around the upscale (query heap, readback, frequency) -> "upscale x.xx ms" averaged per HUD update; HUD line `NPU Upscaler  <name>  <rw>x<rh> -> <ow>x<oh>  <fps> FPS  upscale <ms> ms`; Space pauses motion; Esc / close quits; `--bench` uses `aio_bench_add` / `aio_bench_set_label("<name> <rw>x<rh>-><ow>x<oh>")` / `aio_bench_finish("D3D12 NPU Upscaler", t)`; watchdog like the cube.
- [ ] Step 7: local compile check (`x86_64-w64-mingw32-gcc -c` with the CI flags, 0 errors) when the compiler is present; CI build green both legs.
- [ ] Step 8: commit.

### Task 3: Shell entry + docs

**Files:** Modify `src/shell_imgui.cpp`, `README.md`, `CREDITS.md`, `AIO_GRAPHICS_TEST_PROGRESS_LOG.md`.

**Interfaces:** Consumes Task 2's CLI. Shell row "NPU Upscaler Test" in `kScaling` as a tool row; `cube_scene_for` returns -1 for it (scale_map stays 8 + guard); `draw_tool_pane` opens `"<exe>" --cube dx12 --scene npu` via a launcher like `launch_cursor_test`, pane text lists the CLI options.

- [ ] Step 1: shell row + pane + launcher.
- [ ] Step 2: README section (how to switch the apps' upscaler on, what the line means), CREDITS line, progress log entry.
- [ ] Step 3: CI green; commit; stage exes + DLL on the Odin for the device test (Bannerlator first, then DroidDeck), result in the progress log.
