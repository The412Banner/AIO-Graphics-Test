// AIO Graphics Test - NPU Upscaler Test (Direct3D 12 + AMD FidelityFX API).
// Renders a moving lit cube scene below the window size with camera jitter, depth and
// motion vectors and hands it to the FidelityFX API in amd_fidelityfx_dx12.dll. Inside
// Bannerlator / DroidDeck with their in-game upscaler on, their bridge answers and the
// NPU (or GPU) engine picked in the app upscales; otherwise a plain stretch is used.
#ifndef AIO_CUBE_D3D12_NPU_H
#define AIO_CUBE_D3D12_NPU_H

#include <windows.h>

// quality: 0 = quality (1.5x), 1 = balanced (1.7x), 2 = performance (2x), 3 = ultra (3x).
// windowed: 0 = borderless over the whole screen, 1 = 1280x720 window.
// Honors an active --bench. Returns a process exit code.
int aio_run_d3d12_npu(HINSTANCE hinst, int quality, int windowed);

// "quality" / "q", "balanced" / "b", "performance" / "p", "ultra" / "u" -> 0..3; else -1.
int aio_npu_quality_from_name(const char *name);

#endif  // AIO_CUBE_D3D12_NPU_H
