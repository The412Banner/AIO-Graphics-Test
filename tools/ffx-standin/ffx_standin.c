// AIO Graphics Test - stand-in for amd_fidelityfx_dx12.dll (AMD FidelityFX API).
//
// The NPU Upscaler Test (--cube dx12 --scene npu) calls the FidelityFX API. This file
// sits next to the exe so that Bannerlator's and DroidDeck's game scan sees an FSR game;
// when their in-game upscaler is on, their own Wine-builtin bridge with this name is
// loaded instead (override "b,n") and does the upscaling. When it is off, this stand-in
// answers "no provider" and the test falls back to its own plain stretch.
// Own code; only the API's function names and return codes are taken from the
// FidelityFX API (AMD, GPUOpen FidelityFX SDK).
#include <stdint.h>

#define FFX_API_RETURN_OK 0u
#define FFX_API_RETURN_NO_PROVIDER 4u

__declspec(dllexport) uint32_t ffxCreateContext(void *context, void *desc, const void *memCb) {
    (void)desc;
    (void)memCb;
    if (context) *(void **)context = 0;
    return FFX_API_RETURN_NO_PROVIDER;
}

__declspec(dllexport) uint32_t ffxDestroyContext(void *context, const void *memCb) {
    (void)context;
    (void)memCb;
    return FFX_API_RETURN_OK;
}

__declspec(dllexport) uint32_t ffxConfigure(void *context, const void *desc) {
    (void)context;
    (void)desc;
    return FFX_API_RETURN_OK;
}

__declspec(dllexport) uint32_t ffxQuery(void *context, void *desc) {
    (void)context;
    (void)desc;
    return FFX_API_RETURN_NO_PROVIDER;
}

__declspec(dllexport) uint32_t ffxDispatch(void *context, const void *desc) {
    (void)context;
    (void)desc;
    return FFX_API_RETURN_NO_PROVIDER;
}
