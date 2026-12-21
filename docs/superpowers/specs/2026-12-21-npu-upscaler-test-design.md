# NPU Upscaler Test - design (2026-12-21)

## Why
Bannerlator and DroidDeck run FSR 4 on the Qualcomm NPU (NeuralScale port), but only when a
program asks for DLSS, XeSS or FSR 2/3. AIO has no such test, so NPU checks need big games
(Horizon Zero Dawn, Cyberpunk). The user wants a simple, modern 3D cube test inside AIO that
asks for FSR the way a game does, so NPU upscaling can be checked repeatably (NPU on vs off,
speed and picture) in both apps.

## Goals
- New AIO test "NPU Upscaler Test" (Scaling Tests group), opened in its own window like the
  Cursor Test: `--cube dx12 --scene npu`.
- Direct3D 12 (what most NPU test games use; reaches the apps' layer through vkd3d-proton).
- Renders below the window size with camera jitter, depth and motion vectors, then calls the
  AMD FidelityFX API (`ffxCreateContext` / `ffxDispatch`) from `amd_fidelityfx_dx12.dll`.
  With the apps' upscaler on, their bridge DLL answers (Wine builtin, `=b,n`, beats the local
  file) and the NPU/GPU engine picked in the app does the work.
- With no upscaler: plain bilinear stretch, so on vs off is a fair comparison.
- Same `--bench N` timed run and results file as the other tests; on-screen line shows the
  upscaler that answered (or "none"), render size -> output size, FPS, upscale GPU time.

## Non-goals
- No Vulkan, D3D11, DLSS or XeSS paths in this round.
- No AMD prebuilt DLLs bundled (licence unclear); no real FSR on plain Windows.
- AIO cannot tell NPU from GPU engine; the apps' own overlay shows that.

## Approaches
1. Call the FidelityFX API + ship our own tiny `amd_fidelityfx_dx12.dll` stand-in that says
   "no upscaler" (picked). The file makes the apps' Auto mode find FSR; the apps' bridge wins
   over it when the upscaler is on; without it AIO falls back to its own stretch.
2. Ship AMD's real FidelityFX DLL as the off-state (real FSR 3.1 on the GPU). Dropped: licence
   on the SDK repo is not a standard one, and the apps already offer GPU FSR engines.
3. Call DLSS (NGX). Dropped: NVIDIA SDK licence, and DLSS needs the apps' signature hooks.

## Design
- Scene: one large cube with a lit, detailed panel surface (fine lines and small tiles that show
  sharpness and smearing), a few small cubes orbiting it, a fine checker floor and a sky
  gradient; the camera orbits slowly so every pixel moves. All procedural in HLSL.
- Targets at render size: colour R16G16B16A16_FLOAT, motion vectors R16G16_FLOAT (previous minus
  current position in UV, `motionVectorScale` = render size), depth R32_TYPELESS (DSV D32,
  SRV R32_FLOAT). Output R8G8B8A8_UNORM (UAV + RTV) at window size, copied to the back buffer.
- Inputs passed in PIXEL+NON_PIXEL shader-resource state, output in UNORDERED_ACCESS, matching
  what games hand FSR.
- Render size and jitter come from the context's queries (so the apps' Render size setting
  applies); fallback uses the same ratio table and no jitter.
- Quality `--quality quality|balanced|performance|ultra` (default performance, 2x).
- Default borderless full screen over the Wine desktop; `--window` = 1280x720 window.
- Keys: Space pauses the motion, Esc closes.
- 64-bit and 32-bit exes both build it; the stand-in DLL is 64-bit only (bridges are 64-bit),
  so the 32-bit exe always shows "none".

## Left to the builder
Exact cube look, HUD wording, timestamp query details, the stand-in's file layout in CI, and
the follow-ups outside this repo (Bannerlator bake must copy the stand-in DLL next to the exe).
