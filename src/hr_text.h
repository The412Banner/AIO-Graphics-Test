// AIO Graphics Test - DirectX error codes in failure messages.
// aio_hr_text() writes "0x8876086C (D3DERR_INVALIDCALL)", or only the number when the
// code has no entry here. aio_embed_hr holds the last failing HRESULT of the embedded
// backend being started; the shell clears it before init and shows it in its notice.
#ifndef AIO_HR_TEXT_H
#define AIO_HR_TEXT_H

#include <windows.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif
extern HRESULT aio_embed_hr;  // defined in cube.c
#ifdef __cplusplus
}
#endif

static inline const char *aio_hr_name(HRESULT hr) {
    switch ((unsigned long)hr) {
        // Common
        case 0x80004001ul: return "E_NOTIMPL";
        case 0x80004002ul: return "E_NOINTERFACE";
        case 0x80004005ul: return "E_FAIL";
        case 0x8007000Eul: return "E_OUTOFMEMORY";
        case 0x80070057ul: return "E_INVALIDARG";
        // Direct3D 8 / 9
        case 0x88760827ul: return "D3DERR_DRIVERINTERNALERROR";
        case 0x88760868ul: return "D3DERR_DEVICELOST";
        case 0x88760869ul: return "D3DERR_DEVICENOTRESET";
        case 0x8876086Aul: return "D3DERR_NOTAVAILABLE";
        case 0x8876086Bul: return "D3DERR_INVALIDDEVICE";
        case 0x8876086Cul: return "D3DERR_INVALIDCALL";
        case 0x8876017Cul: return "OUTOFVIDEOMEMORY";  // same value in D3D8/9 and DirectDraw
        // DirectDraw / Direct3D 7
        case 0x88760064ul: return "DDERR_INVALIDCAPS";
        case 0x88760091ul: return "DDERR_INVALIDPIXELFORMAT";
        case 0x887600AAul: return "DDERR_NO3D";
        case 0x88760233ul: return "DDERR_NODIRECTDRAWHW";
        // DXGI (Direct3D 10 / 11 / 12)
        case 0x887A0001ul: return "DXGI_ERROR_INVALID_CALL";
        case 0x887A0002ul: return "DXGI_ERROR_NOT_FOUND";
        case 0x887A0004ul: return "DXGI_ERROR_UNSUPPORTED";
        case 0x887A0005ul: return "DXGI_ERROR_DEVICE_REMOVED";
        case 0x887A0006ul: return "DXGI_ERROR_DEVICE_HUNG";
        case 0x887A0007ul: return "DXGI_ERROR_DEVICE_RESET";
        case 0x887A0020ul: return "DXGI_ERROR_DRIVER_INTERNAL_ERROR";
        case 0x887A0022ul: return "DXGI_ERROR_NOT_CURRENTLY_AVAILABLE";
        default: return NULL;
    }
}

static inline void aio_hr_text(HRESULT hr, char *out, size_t n) {
    const char *name = aio_hr_name(hr);
    if (name) snprintf(out, n, "0x%08lX (%s)", (unsigned long)hr, name);
    else      snprintf(out, n, "0x%08lX", (unsigned long)hr);
}

// msg + a blank line + the error code, in the API's own error box. A call that reported
// success but returned nothing has no code to show.
static inline void aio_fail_box_hr(const char *title, const char *msg, HRESULT hr) {
    char code[64], text[768];
    aio_hr_text(hr, code, sizeof(code));
    if (FAILED(hr)) snprintf(text, sizeof(text), "%s\n\nError code: %s", msg, code);
    else            snprintf(text, sizeof(text), "%s", msg);
    MessageBoxA(NULL, text, title, MB_OK | MB_ICONERROR);
}

// FAILED() for the embedded backends' init: also remembers the failing code.
static inline int aio_embed_failed(HRESULT hr) {
    if (FAILED(hr)) aio_embed_hr = hr;
    return FAILED(hr);
}

#endif  // AIO_HR_TEXT_H
