// AIO Graphics Test - Direct3D 11 test suite.
//
// A set of Direct3D 11 scenes that each exercise a different part of the DXVK
// (d3d11.dll -> Vulkan -> Turnip) path under Winlator:
//   spin       - baseline spinning colored cube (pipeline smoke test)
//   textured   - cube with a generated texture (texture upload + SRV + sampler)
//   instanced  - hundreds of cubes via instanced draw (throughput / benchmark)
//   tess       - tessellated shape (hull/domain shaders)         [stage 2]
//   compute    - compute-shader particle sim                     [stage 3]
//
// Shared scaffolding (window, device, swapchain, depth buffer, HUD overlay,
// benchmark loop) lives in the runner; each scene only provides its shaders,
// resources, and per-frame draw via a small D3D11Scene interface.
//
// HLSL is compiled at runtime via d3dcompiler_47.dll, and d3d11.dll is loaded
// dynamically, so the .exe has NO static dependency on either - it launches
// fine without DXVK and shows a graceful notice instead.
//
// Copyright (c) 2026 The412Banner. Licensed under Apache-2.0 (see LICENSE).

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cube_d3d11.h"
#include "dolphin_assets.h"  // embedded DolphinVS mesh/texture/caustic data
#include "hr_text.h"
#include "hud.h"
#include "bench.h"
#include "watchdog.h"

static int g_w = 640, g_h = 480;
static int g_quit;
// Pending swapchain resize (set from WM_SIZE, applied in the render loop where the
// swapchain/RTV/DSV are in scope). Otherwise maximizing stretches a fixed-size
// image, squashing the aspect ratio (e.g. the Space planet goes oval).
static volatile int g_resize_pending = 0;
static int g_resize_w = 0, g_resize_h = 0;
// Windows runs its own modal loop while the window is sized or moved, so the render
// loop below stops until the mouse is released. This timer draws frames meanwhile
// (WM_ENTERSIZEMOVE .. WM_EXITSIZEMOVE), so the picture follows the new size live
// instead of leaving the new area unpainted.
#define AIO_SIZEMOVE_TIMER 0xA10
static void d3d11_live_frame(void);

// ---- Free Look interactive camera (only the "freelook" scene reads these) ---
// The single wndproc serves every scene, so all camera input is gated behind
// g_freelook (set by planet_init, cleared by planet_cleanup); other scenes
// are completely unaffected. SkyFly style: the scene opens already cruising and
// steering is read from the cursor's position each frame (joystick-like) -- just
// nudge the mouse off-centre to turn. No button-holding, no cursor capture (which
// is the fragile path under Wine/Winlator); the cursor stays visible.
static int   g_freelook = 0;
static HWND  g_free_hwnd = NULL;         // current window, for cursor-position steering
static float g_cam_eye[3] = {0.0f, 8.0f, 0.0f};
static float g_cam_yaw    = 1.5707963f;  // world-yaw, used only by the SkyFly "freelook" scene
// Surface-relative camera: heading is a world-space unit vector kept TANGENT to the
// planet (perpendicular to the local up = normalize(eye)), and pitch is the angle
// above the local horizon. This keeps "up" locked to the planet so the horizon stays
// level as you fly around the globe (no apparent roll/spin).
static float g_cam_head[3] = {1.0f, 0.0f, 0.0f};  // tangent heading (compass dir)
static float g_cam_pitch  = -0.12f;               // angle above local horizon (rad)
// Persistent "up": near a planet it aligns to that planet's radial up; in deep space
// between planets it holds (free flight), so crossing the midpoint doesn't snap.
static float g_cam_up[3]  = {0.0f, 1.0f, 0.0f};
static float g_cam_fwd[3] = {1.0f, 0.0f, 0.0f};   // derived look dir (world)
static float g_cam_rgt[3] = {0.0f, 0.0f, 1.0f};   // derived screen-right (world)
static float g_cam_upv[3] = {0.0f, 1.0f, 0.0f};   // derived screen-up (world)
static float g_cam_speed  = 22.0f;       // world units / second
static unsigned char g_keys[256];        // WM_KEYDOWN/UP state, indexed by VK code
static char  g_scene_hud[64] = "";       // optional per-scene status appended to the HUD (set by interactive scenes)
static int   g_autofwd = 1;              // SkyFly cruise: auto-fly forward (F toggles)
static int   g_mousesteer = 1;           // cursor-position steering on (M toggles)
// Injected steering from the ImGui shell (no wndproc/window of our own there). When
// g_inject_steer is set, the freelook/planet update reads g_inject_nx/ny instead of
// GetCursorPos(g_free_hwnd). Set via aio_d3d11_input_steer().
static int   g_inject_steer = 0;
static float g_inject_nx = 0.0f, g_inject_ny = 0.0f;

static LRESULT CALLBACK d3d11_wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_KEYDOWN:
            if (w == VK_ESCAPE) {
                g_quit = 1;
                PostQuitMessage(0);
            }
            // Toggles fire once per physical press (lparam bit 30 = key was already down).
            if (g_freelook && !(l & 0x40000000)) {
                if (w == 'F') g_autofwd = !g_autofwd;
                else if (w == 'M') g_mousesteer = !g_mousesteer;
            }
            if (w < 256) g_keys[w] = 1;
            return 0;
        case WM_KEYUP:
            if (w < 256) g_keys[w] = 0;
            return 0;
        case WM_MOUSEWHEEL:
            if (g_freelook) {
                short delta = (short)HIWORD(w);
                g_cam_speed *= (delta > 0) ? 1.15f : 0.87f;
                if (g_cam_speed < 1.5f) g_cam_speed = 1.5f;
                if (g_cam_speed > 2500.0f) g_cam_speed = 2500.0f;  // headroom for interplanetary travel
            }
            return 0;
        case WM_SIZE:
            if (w != SIZE_MINIMIZED) {
                int nw = LOWORD(l), nh = HIWORD(l);
                if (nw > 0 && nh > 0) {
                    g_resize_w = nw;
                    g_resize_h = nh;
                    g_resize_pending = 1;
                }
            }
            return 0;
        case WM_ENTERSIZEMOVE:
            SetTimer(h, AIO_SIZEMOVE_TIMER, USER_TIMER_MINIMUM, NULL);
            return 0;
        case WM_EXITSIZEMOVE:
            KillTimer(h, AIO_SIZEMOVE_TIMER);
            return 0;
        case WM_TIMER:
            if (w == AIO_SIZEMOVE_TIMER) {
                d3d11_live_frame();
                return 0;
            }
            break;
        case WM_CLOSE:
            g_quit = 1;
            PostQuitMessage(0);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcA(h, m, w, l);
}

// --- Minimal row-major / row-vector matrix math (v' = v * M), matching the D3D
//     convention used by the row_major cbuffers in the shaders below. ---
typedef struct {
    float m[16];
} Mat4;

static Mat4 mat_identity(void) {
    Mat4 r;
    memset(&r, 0, sizeof(r));
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}

static Mat4 mat_mul(Mat4 a, Mat4 b) {
    Mat4 r;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a.m[i * 4 + k] * b.m[k * 4 + j];
            r.m[i * 4 + j] = s;
        }
    return r;
}

static Mat4 mat_translate(float x, float y, float z) {
    Mat4 r = mat_identity();
    r.m[12] = x;
    r.m[13] = y;
    r.m[14] = z;
    return r;
}

// Row-vector rotation about a unit axis (x,y,z).
static Mat4 mat_rotate(float ax, float ay, float az, float angle_rad) {
    float len = sqrtf(ax * ax + ay * ay + az * az);
    if (len > 0.0f) {
        ax /= len;
        ay /= len;
        az /= len;
    }
    float c = cosf(angle_rad), s = sinf(angle_rad), t = 1.0f - c;
    Mat4 r = mat_identity();
    r.m[0] = c + ax * ax * t;
    r.m[1] = ax * ay * t + az * s;
    r.m[2] = ax * az * t - ay * s;
    r.m[4] = ay * ax * t - az * s;
    r.m[5] = c + ay * ay * t;
    r.m[6] = ay * az * t + ax * s;
    r.m[8] = az * ax * t + ay * s;
    r.m[9] = az * ay * t - ax * s;
    r.m[10] = c + az * az * t;
    return r;
}

static Mat4 mat_scale(float s) {
    Mat4 r = mat_identity();
    r.m[0] = r.m[5] = r.m[10] = s;
    return r;
}

// Right-handed look-at (row-vector world->view), matching the perspective below.
static Mat4 mat_lookat(float ex, float ey, float ez, float ax, float ay, float az, float ux,
                       float uy, float uz) {
    float zx = ex - ax, zy = ey - ay, zz = ez - az;
    float zl = sqrtf(zx * zx + zy * zy + zz * zz);
    zx /= zl; zy /= zl; zz /= zl;
    float xx = uy * zz - uz * zy, xy = uz * zx - ux * zz, xz = ux * zy - uy * zx;
    float xl = sqrtf(xx * xx + xy * xy + xz * xz);
    xx /= xl; xy /= xl; xz /= xl;
    float yx = zy * xz - zz * xy, yy = zz * xx - zx * xz, yz = zx * xy - zy * xx;
    Mat4 r = mat_identity();
    r.m[0] = xx; r.m[1] = yx; r.m[2] = zx;
    r.m[4] = xy; r.m[5] = yy; r.m[6] = zy;
    r.m[8] = xz; r.m[9] = yz; r.m[10] = zz;
    r.m[12] = -(xx * ex + xy * ey + xz * ez);
    r.m[13] = -(yx * ex + yy * ey + yz * ez);
    r.m[14] = -(zx * ex + zy * ey + zz * ez);
    return r;
}

// Right-handed perspective with clip-space z in [0,1] (Direct3D convention).
static Mat4 mat_perspective(float fovy_rad, float aspect, float zn, float zf) {
    float f = 1.0f / tanf(fovy_rad * 0.5f);
    Mat4 r;
    memset(&r, 0, sizeof(r));
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = zf / (zn - zf);
    r.m[11] = -1.0f;
    r.m[14] = zn * zf / (zn - zf);
    return r;
}

// --- Shared shader-compile helper (dynamic d3dcompiler) ---
typedef HRESULT(WINAPI *PFN_D3DCompile)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *,
                                        ID3DInclude *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **,
                                        ID3DBlob **);

// D3D11CreateDeviceAndSwapChain is loaded dynamically (NOT statically linked) so
// the whole .exe has no hard import dependency on d3d11.dll / dxgi.dll.
typedef HRESULT(WINAPI *PFN_D3D11CreateDeviceAndSwapChain)(
    IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT,
    const DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **, ID3D11Device **, D3D_FEATURE_LEVEL *,
    ID3D11DeviceContext **);

static PFN_D3DCompile g_compile;

static void fail_box(const char *msg) {
    MessageBoxA(NULL, msg, "AIO Graphics Test - Direct3D 11", MB_OK | MB_ICONERROR);
}

static void fail_box_hr(const char *msg, HRESULT hr) {
    aio_fail_box_hr("AIO Graphics Test - Direct3D 11", msg, hr);
}

// Compiles one HLSL entry point to a blob. Returns NULL (and shows a box) on error.
static ID3DBlob *compile_hlsl(const char *src, const char *entry, const char *target) {
    ID3DBlob *blob = NULL, *err = NULL;
    HRESULT hr = g_compile(src, strlen(src), "scene.hlsl", NULL, NULL, entry, target, 0, 0, &blob,
                           &err);
    if (FAILED(hr)) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Shader '%s' (%s) failed to compile.\n\n%s", entry, target,
                 err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "");
        fail_box(msg);
        if (err) ID3D10Blob_Release(err);
        return NULL;
    }
    if (err) ID3D10Blob_Release(err);
    return blob;
}

// --- Scene interface ---
// init: build resources (return 0 on success). frame: update + issue draws for
// one frame (RTV+DSV already bound and cleared). cleanup: release resources.
typedef struct {
    const char *name;   // selector ("spin", ...)
    const char *label;  // HUD/title label ("D3D11 Cube", ...)
    int (*init)(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h);
    void (*frame)(ID3D11DeviceContext *ctx, double t, float aspect);
    void (*cleanup)(void);
} D3D11Scene;

// ============================ shared cube geometry ============================
typedef struct {
    float pos[3];
    float col[3];
} ColVertex;

static const float kFace[6][4][3] = {
    {{-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}},      // front
    {{1, -1, -1}, {-1, -1, -1}, {-1, 1, -1}, {1, 1, -1}},  // back
    {{-1, 1, -1}, {-1, 1, 1}, {1, 1, 1}, {1, 1, -1}},      // top
    {{-1, -1, -1}, {1, -1, -1}, {1, -1, 1}, {-1, -1, 1}},  // bottom
    {{1, -1, -1}, {1, 1, -1}, {1, 1, 1}, {1, -1, 1}},      // right
    {{-1, -1, -1}, {-1, -1, 1}, {-1, 1, 1}, {-1, 1, -1}},  // left
};
static const float kFaceCol[6][3] = {
    {0.90f, 0.20f, 0.20f}, {0.20f, 0.80f, 0.30f}, {0.25f, 0.45f, 0.95f},
    {0.95f, 0.80f, 0.20f}, {0.85f, 0.40f, 0.90f}, {0.20f, 0.85f, 0.90f},
};
static const int kQuadIdx[6] = {0, 1, 2, 0, 2, 3};

static void build_color_cube(ColVertex *out) {
    int v = 0;
    for (int face = 0; face < 6; face++)
        for (int k = 0; k < 6; k++) {
            int ci = kQuadIdx[k];
            out[v].pos[0] = kFace[face][ci][0];
            out[v].pos[1] = kFace[face][ci][1];
            out[v].pos[2] = kFace[face][ci][2];
            out[v].col[0] = kFaceCol[face][0];
            out[v].col[1] = kFaceCol[face][1];
            out[v].col[2] = kFaceCol[face][2];
            v++;
        }
}

// Position + normal vertex + procedural mesh builders, shared by the lit scenes
// (cel shading, matcap). Both produce a flat (non-indexed) triangle list.
typedef struct {
    float pos[3];
    float nrm[3];
} PNVertex;

// UV sphere of radius 1 (normal == position). Returns vertex count = rings*sectors*6.
static int build_sphere_pn(PNVertex *out, int rings, int sectors) {
    int n = 0;
    for (int i = 0; i < rings; i++) {
        float t0 = (float)i / rings * 3.14159265f, t1 = (float)(i + 1) / rings * 3.14159265f;
        for (int j = 0; j < sectors; j++) {
            float p0 = (float)j / sectors * 6.2831853f, p1 = (float)(j + 1) / sectors * 6.2831853f;
#define AIO_SPN(t, p, dst)                                                  \
    do {                                                                    \
        float st = sinf(t), ct = cosf(t), cp = cosf(p), sp = sinf(p);       \
        (dst).pos[0] = st * cp; (dst).pos[1] = ct; (dst).pos[2] = st * sp;  \
        (dst).nrm[0] = (dst).pos[0]; (dst).nrm[1] = (dst).pos[1]; (dst).nrm[2] = (dst).pos[2]; \
    } while (0)
            PNVertex a, b, c, d;
            AIO_SPN(t0, p0, a);
            AIO_SPN(t1, p0, b);
            AIO_SPN(t1, p1, c);
            AIO_SPN(t0, p1, d);
#undef AIO_SPN
            out[n++] = a; out[n++] = b; out[n++] = c;
            out[n++] = a; out[n++] = c; out[n++] = d;
        }
    }
    return n;
}

// Torus with analytic normals. Returns vertex count = nring*nside*6.
static int build_torus_pn(PNVertex *out, int nring, int nside, float R, float r) {
    int n = 0;
    for (int i = 0; i < nring; i++) {
        float u0 = (float)i / nring * 6.2831853f, u1 = (float)(i + 1) / nring * 6.2831853f;
        for (int j = 0; j < nside; j++) {
            float v0 = (float)j / nside * 6.2831853f, v1 = (float)(j + 1) / nside * 6.2831853f;
#define AIO_TPN(u, v, dst)                                                       \
    do {                                                                         \
        float cu = cosf(u), su = sinf(u), cv = cosf(v), sv = sinf(v);            \
        (dst).pos[0] = (R + r * cv) * cu; (dst).pos[1] = (R + r * cv) * su;      \
        (dst).pos[2] = r * sv;                                                   \
        (dst).nrm[0] = cv * cu; (dst).nrm[1] = cv * su; (dst).nrm[2] = sv;       \
    } while (0)
            PNVertex a, b, c, d;
            AIO_TPN(u0, v0, a);
            AIO_TPN(u1, v0, b);
            AIO_TPN(u1, v1, c);
            AIO_TPN(u0, v1, d);
#undef AIO_TPN
            out[n++] = a; out[n++] = b; out[n++] = c;
            out[n++] = a; out[n++] = c; out[n++] = d;
        }
    }
    return n;
}

// ================================ SPIN scene =================================
static const char *kSpinHLSL =
    "cbuffer CB : register(b0) { row_major float4x4 mvp; };\n"
    "struct VSIn { float3 pos : POSITION; float3 col : COLOR; };\n"
    "struct VSOut { float4 pos : SV_POSITION; float3 col : COLOR; };\n"
    "VSOut VSMain(VSIn i) { VSOut o; o.pos = mul(float4(i.pos,1.0), mvp); o.col = i.col; return o; }\n"
    "float4 PSMain(VSOut i) : SV_TARGET { return float4(i.col, 1.0); }\n";

static struct {
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11InputLayout *layout;
    ID3D11Buffer *vbo, *cbo;
} g_spin;

static int spin_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    (void)ctx;
    (void)w;
    (void)h;
    ID3DBlob *vsb = compile_hlsl(kSpinHLSL, "VSMain", "vs_4_0");
    ID3DBlob *psb = compile_hlsl(kSpinHLSL, "PSMain", "ps_4_0");
    if (!vsb || !psb) return 1;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &g_spin.vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &g_spin.ps);
    D3D11_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    ID3D11Device_CreateInputLayout(dev, il, 2, ID3D10Blob_GetBufferPointer(vsb),
                                   ID3D10Blob_GetBufferSize(vsb), &g_spin.layout);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);

    ColVertex verts[36];
    build_color_cube(verts);
    D3D11_BUFFER_DESC vbd;
    memset(&vbd, 0, sizeof(vbd));
    vbd.ByteWidth = sizeof(verts);
    vbd.Usage = D3D11_USAGE_IMMUTABLE;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sr;
    memset(&sr, 0, sizeof(sr));
    sr.pSysMem = verts;
    ID3D11Device_CreateBuffer(dev, &vbd, &sr, &g_spin.vbo);

    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.ByteWidth = sizeof(Mat4);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_spin.cbo);
    return 0;
}

static void upload_mat(ID3D11DeviceContext *ctx, ID3D11Buffer *cbo, Mat4 m) {
    D3D11_MAPPED_SUBRESOURCE map;
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)cbo, 0, D3D11_MAP_WRITE_DISCARD, 0,
                                          &map))) {
        memcpy(map.pData, m.m, sizeof(m.m));
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)cbo, 0);
    }
}

static void spin_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    // Turntable: fixed forward tilt + slow spin about the vertical axis, narrow
    // FOV + camera pulled back -> reads as the classic 3-faces-visible cube.
    float a = (float)t * 0.6f;
    Mat4 model = mat_mul(mat_rotate(0, 1, 0, a), mat_rotate(1, 0, 0, 0.5f));
    Mat4 mvp = mat_mul(mat_mul(model, mat_translate(0, 0, -6.5f)),
                       mat_perspective(0.6f, aspect, 0.1f, 100.0f));
    upload_mat(ctx, g_spin.cbo, mvp);

    UINT stride = sizeof(ColVertex), offset = 0;
    ID3D11DeviceContext_IASetInputLayout(ctx, g_spin.layout);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &g_spin.vbo, &stride, &offset);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_spin.vs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &g_spin.cbo);
    ID3D11DeviceContext_PSSetShader(ctx, g_spin.ps, NULL, 0);
    ID3D11DeviceContext_Draw(ctx, 36, 0);
}

static void spin_cleanup(void) {
    if (g_spin.cbo) ID3D11Buffer_Release(g_spin.cbo);
    if (g_spin.vbo) ID3D11Buffer_Release(g_spin.vbo);
    if (g_spin.layout) ID3D11InputLayout_Release(g_spin.layout);
    if (g_spin.ps) ID3D11PixelShader_Release(g_spin.ps);
    if (g_spin.vs) ID3D11VertexShader_Release(g_spin.vs);
    memset(&g_spin, 0, sizeof(g_spin));
}

// ============================== TEXTURED scene ==============================
static const char *kTexHLSL =
    "cbuffer CB : register(b0) { row_major float4x4 mvp; };\n"
    "Texture2D tex : register(t0);\n"
    "SamplerState smp : register(s0);\n"
    "struct VSIn { float3 pos : POSITION; float2 uv : TEXCOORD; };\n"
    "struct VSOut { float4 pos : SV_POSITION; float2 uv : TEXCOORD; };\n"
    "VSOut VSMain(VSIn i) { VSOut o; o.pos = mul(float4(i.pos,1.0), mvp); o.uv = i.uv; return o; }\n"
    "float4 PSMain(VSOut i) : SV_TARGET { return tex.Sample(smp, i.uv); }\n";

typedef struct {
    float pos[3];
    float uv[2];
} TexVertex;

static struct {
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11InputLayout *layout;
    ID3D11Buffer *vbo, *cbo;
    ID3D11Texture2D *tex;
    ID3D11ShaderResourceView *srv;
    ID3D11SamplerState *smp;
} g_tex;

static void build_tex_cube(TexVertex *out) {
    static const float uvq[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    int v = 0;
    for (int face = 0; face < 6; face++)
        for (int k = 0; k < 6; k++) {
            int ci = kQuadIdx[k];
            out[v].pos[0] = kFace[face][ci][0];
            out[v].pos[1] = kFace[face][ci][1];
            out[v].pos[2] = kFace[face][ci][2];
            out[v].uv[0] = uvq[ci][0];
            out[v].uv[1] = uvq[ci][1];
            v++;
        }
}

static int tex_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    (void)ctx;
    (void)w;
    (void)h;
    ID3DBlob *vsb = compile_hlsl(kTexHLSL, "VSMain", "vs_4_0");
    ID3DBlob *psb = compile_hlsl(kTexHLSL, "PSMain", "ps_4_0");
    if (!vsb || !psb) return 1;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &g_tex.vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &g_tex.ps);
    D3D11_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    ID3D11Device_CreateInputLayout(dev, il, 2, ID3D10Blob_GetBufferPointer(vsb),
                                   ID3D10Blob_GetBufferSize(vsb), &g_tex.layout);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);

    TexVertex verts[36];
    build_tex_cube(verts);
    D3D11_BUFFER_DESC vbd;
    memset(&vbd, 0, sizeof(vbd));
    vbd.ByteWidth = sizeof(verts);
    vbd.Usage = D3D11_USAGE_IMMUTABLE;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sr;
    memset(&sr, 0, sizeof(sr));
    sr.pSysMem = verts;
    ID3D11Device_CreateBuffer(dev, &vbd, &sr, &g_tex.vbo);

    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.ByteWidth = sizeof(Mat4);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_tex.cbo);

    // Generate a 256x256 checker + gradient RGBA texture.
    const int TS = 256;
    uint32_t *pix = (uint32_t *)malloc((size_t)TS * TS * 4);
    if (!pix) return 1;
    for (int y = 0; y < TS; y++)
        for (int x = 0; x < TS; x++) {
            int chk = ((x >> 5) ^ (y >> 5)) & 1;
            uint8_t r = (uint8_t)(chk ? 230 : 40 + x / 2);
            uint8_t g = (uint8_t)(chk ? 80 + y / 2 : 200);
            uint8_t b = (uint8_t)(chk ? 60 : 120 + (x ^ y) / 4);
            pix[y * TS + x] = 0xFF000000u | ((uint32_t)b << 16) | ((uint32_t)g << 8) | r;
        }
    D3D11_TEXTURE2D_DESC td;
    memset(&td, 0, sizeof(td));
    td.Width = TS;
    td.Height = TS;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA tsr;
    memset(&tsr, 0, sizeof(tsr));
    tsr.pSysMem = pix;
    tsr.SysMemPitch = TS * 4;
    ID3D11Device_CreateTexture2D(dev, &td, &tsr, &g_tex.tex);
    free(pix);
    ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_tex.tex, NULL, &g_tex.srv);

    D3D11_SAMPLER_DESC sd;
    memset(&sd, 0, sizeof(sd));
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    ID3D11Device_CreateSamplerState(dev, &sd, &g_tex.smp);
    return (g_tex.tex && g_tex.srv && g_tex.smp) ? 0 : 1;
}

static void tex_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    // Turntable view (see spin_frame) so the textured cube reads clearly as a cube.
    float a = (float)t * 0.6f;
    Mat4 model = mat_mul(mat_rotate(0, 1, 0, a), mat_rotate(1, 0, 0, 0.5f));
    Mat4 mvp = mat_mul(mat_mul(model, mat_translate(0, 0, -6.5f)),
                       mat_perspective(0.6f, aspect, 0.1f, 100.0f));
    upload_mat(ctx, g_tex.cbo, mvp);

    UINT stride = sizeof(TexVertex), offset = 0;
    ID3D11DeviceContext_IASetInputLayout(ctx, g_tex.layout);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &g_tex.vbo, &stride, &offset);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_tex.vs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &g_tex.cbo);
    ID3D11DeviceContext_PSSetShader(ctx, g_tex.ps, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &g_tex.srv);
    ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &g_tex.smp);
    ID3D11DeviceContext_Draw(ctx, 36, 0);
}

static void tex_cleanup(void) {
    if (g_tex.smp) ID3D11SamplerState_Release(g_tex.smp);
    if (g_tex.srv) ID3D11ShaderResourceView_Release(g_tex.srv);
    if (g_tex.tex) ID3D11Texture2D_Release(g_tex.tex);
    if (g_tex.cbo) ID3D11Buffer_Release(g_tex.cbo);
    if (g_tex.vbo) ID3D11Buffer_Release(g_tex.vbo);
    if (g_tex.layout) ID3D11InputLayout_Release(g_tex.layout);
    if (g_tex.ps) ID3D11PixelShader_Release(g_tex.ps);
    if (g_tex.vs) ID3D11VertexShader_Release(g_tex.vs);
    memset(&g_tex, 0, sizeof(g_tex));
}

// ============================== INSTANCED scene =============================
// A grid of cubes drawn with one instanced draw call (per-instance offset in a
// second vertex buffer). Good throughput / benchmark load.
#define INST_AXIS 8
#define INST_COUNT (INST_AXIS * INST_AXIS * INST_AXIS)

static const char *kInstHLSL =
    "cbuffer CB : register(b0) { row_major float4x4 viewproj; };\n"
    "struct VSIn { float3 pos : POSITION; float3 col : COLOR; float3 inst : INSTOFF; };\n"
    "struct VSOut { float4 pos : SV_POSITION; float3 col : COLOR; };\n"
    "VSOut VSMain(VSIn i) {\n"
    "  VSOut o; float3 world = i.pos * 0.45 + i.inst;\n"
    "  o.pos = mul(float4(world,1.0), viewproj); o.col = i.col; return o; }\n"
    "float4 PSMain(VSOut i) : SV_TARGET { return float4(i.col, 1.0); }\n";

static struct {
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11InputLayout *layout;
    ID3D11Buffer *vbo, *inst, *cbo;
} g_inst;

static int inst_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    (void)ctx;
    (void)w;
    (void)h;
    ID3DBlob *vsb = compile_hlsl(kInstHLSL, "VSMain", "vs_4_0");
    ID3DBlob *psb = compile_hlsl(kInstHLSL, "PSMain", "ps_4_0");
    if (!vsb || !psb) return 1;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &g_inst.vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &g_inst.ps);
    D3D11_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"INSTOFF", 0, DXGI_FORMAT_R32G32B32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
    };
    ID3D11Device_CreateInputLayout(dev, il, 3, ID3D10Blob_GetBufferPointer(vsb),
                                   ID3D10Blob_GetBufferSize(vsb), &g_inst.layout);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);

    ColVertex verts[36];
    build_color_cube(verts);
    D3D11_BUFFER_DESC vbd;
    memset(&vbd, 0, sizeof(vbd));
    vbd.ByteWidth = sizeof(verts);
    vbd.Usage = D3D11_USAGE_IMMUTABLE;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sr;
    memset(&sr, 0, sizeof(sr));
    sr.pSysMem = verts;
    ID3D11Device_CreateBuffer(dev, &vbd, &sr, &g_inst.vbo);

    // Per-instance offsets: centered grid.
    float(*off)[3] = (float(*)[3])malloc(sizeof(float) * 3 * INST_COUNT);
    if (!off) return 1;
    int n = 0;
    float span = (INST_AXIS - 1) * 1.5f;
    for (int z = 0; z < INST_AXIS; z++)
        for (int y = 0; y < INST_AXIS; y++)
            for (int x = 0; x < INST_AXIS; x++) {
                off[n][0] = x * 1.5f - span * 0.5f;
                off[n][1] = y * 1.5f - span * 0.5f;
                off[n][2] = z * 1.5f - span * 0.5f;
                n++;
            }
    D3D11_BUFFER_DESC ibd;
    memset(&ibd, 0, sizeof(ibd));
    ibd.ByteWidth = (UINT)(sizeof(float) * 3 * INST_COUNT);
    ibd.Usage = D3D11_USAGE_IMMUTABLE;
    ibd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA isr;
    memset(&isr, 0, sizeof(isr));
    isr.pSysMem = off;
    ID3D11Device_CreateBuffer(dev, &ibd, &isr, &g_inst.inst);
    free(off);

    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.ByteWidth = sizeof(Mat4);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_inst.cbo);
    return 0;
}

static void inst_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    float a = (float)t * 0.3f;
    // Pull the camera back far enough to see the whole grid, and spin it.
    Mat4 world = mat_mul(mat_rotate(0, 1, 0, a), mat_rotate(1, 0, 0, a * 0.4f));
    Mat4 vp = mat_mul(mat_mul(world, mat_translate(0, 0, -28)),
                      mat_perspective(0.7854f, aspect, 0.1f, 200.0f));
    upload_mat(ctx, g_inst.cbo, vp);

    UINT strides[2] = {sizeof(ColVertex), sizeof(float) * 3};
    UINT offsets[2] = {0, 0};
    ID3D11Buffer *bufs[2] = {g_inst.vbo, g_inst.inst};
    ID3D11DeviceContext_IASetInputLayout(ctx, g_inst.layout);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 2, bufs, strides, offsets);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_inst.vs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &g_inst.cbo);
    ID3D11DeviceContext_PSSetShader(ctx, g_inst.ps, NULL, 0);
    ID3D11DeviceContext_DrawInstanced(ctx, 36, INST_COUNT, 0, 0);
}

static void inst_cleanup(void) {
    if (g_inst.cbo) ID3D11Buffer_Release(g_inst.cbo);
    if (g_inst.inst) ID3D11Buffer_Release(g_inst.inst);
    if (g_inst.vbo) ID3D11Buffer_Release(g_inst.vbo);
    if (g_inst.layout) ID3D11InputLayout_Release(g_inst.layout);
    if (g_inst.ps) ID3D11PixelShader_Release(g_inst.ps);
    if (g_inst.vs) ID3D11VertexShader_Release(g_inst.vs);
    memset(&g_inst, 0, sizeof(g_inst));
}

// ============================= TESSELLATION scene ===========================
// An icosahedron whose 20 triangle patches are tessellated (hull/domain shaders,
// SM5 / feature level 11) and displaced onto a sphere; the tess factor animates
// 1..16 so you watch it refine from faceted to smooth.
#define PIF 3.14159265f

static const char *kTessHLSL =
    "cbuffer CB : register(b0) { row_major float4x4 mvp; float tessf; float3 pad; };\n"
    "struct VSOut { float3 pos : POSITION; };\n"
    "VSOut VSMain(float3 pos : POSITION) { VSOut o; o.pos = normalize(pos); return o; }\n"
    "struct PatchConst { float edges[3] : SV_TessFactor; float inside : SV_InsideTessFactor; };\n"
    "PatchConst HSConst(InputPatch<VSOut,3> ip) {\n"
    "  PatchConst p; p.edges[0]=p.edges[1]=p.edges[2]=tessf; p.inside=tessf; return p; }\n"
    "[domain(\"tri\")][partitioning(\"fractional_odd\")][outputtopology(\"triangle_cw\")]\n"
    "[outputcontrolpoints(3)][patchconstantfunc(\"HSConst\")]\n"
    "VSOut HSMain(InputPatch<VSOut,3> ip, uint id : SV_OutputControlPointID) { return ip[id]; }\n"
    "struct DSOut { float4 pos : SV_POSITION; float3 col : COLOR; };\n"
    "[domain(\"tri\")]\n"
    "DSOut DSMain(PatchConst pc, float3 bary : SV_DomainLocation, const OutputPatch<VSOut,3> patch) {\n"
    "  float3 p = patch[0].pos*bary.x + patch[1].pos*bary.y + patch[2].pos*bary.z;\n"
    "  p = normalize(p); DSOut o; o.pos = mul(float4(p*1.6,1.0), mvp); o.col = p*0.5+0.5; return o; }\n"
    "float4 PSMain(DSOut i) : SV_TARGET { return float4(i.col, 1.0); }\n";

typedef struct {
    Mat4 mvp;
    float tessf;
    float pad[3];
} TessCB;

static struct {
    ID3D11VertexShader *vs;
    ID3D11HullShader *hs;
    ID3D11DomainShader *ds;
    ID3D11PixelShader *ps;
    ID3D11InputLayout *layout;
    ID3D11Buffer *vbo, *cbo;
} g_tess;

static int tess_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    (void)ctx;
    (void)w;
    (void)h;
    ID3DBlob *vsb = compile_hlsl(kTessHLSL, "VSMain", "vs_5_0");
    ID3DBlob *hsb = compile_hlsl(kTessHLSL, "HSMain", "hs_5_0");
    ID3DBlob *dsb = compile_hlsl(kTessHLSL, "DSMain", "ds_5_0");
    ID3DBlob *psb = compile_hlsl(kTessHLSL, "PSMain", "ps_5_0");
    if (!vsb || !hsb || !dsb || !psb) return 1;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &g_tess.vs);
    ID3D11Device_CreateHullShader(dev, ID3D10Blob_GetBufferPointer(hsb),
                                  ID3D10Blob_GetBufferSize(hsb), NULL, &g_tess.hs);
    ID3D11Device_CreateDomainShader(dev, ID3D10Blob_GetBufferPointer(dsb),
                                    ID3D10Blob_GetBufferSize(dsb), NULL, &g_tess.ds);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &g_tess.ps);
    D3D11_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    ID3D11Device_CreateInputLayout(dev, il, 1, ID3D10Blob_GetBufferPointer(vsb),
                                   ID3D10Blob_GetBufferSize(vsb), &g_tess.layout);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(hsb);
    ID3D10Blob_Release(dsb);
    ID3D10Blob_Release(psb);
    if (!g_tess.hs || !g_tess.ds) {
        fail_box(
            "Tessellation needs Direct3D 11 feature level 11.\n\n"
            "This container's device doesn't support hull/domain shaders.");
        return 1;
    }

    const float t = 1.618034f;
    const float ico[12][3] = {
        {-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t},  {0, 1, t},
        {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1},
    };
    const int faces[20][3] = {
        {0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4},
        {11, 10, 2}, {10, 7, 6}, {7, 1, 8}, {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8},
        {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1},
    };
    float cp[60][3];
    int n = 0;
    for (int f = 0; f < 20; f++)
        for (int k = 0; k < 3; k++) {
            cp[n][0] = ico[faces[f][k]][0];
            cp[n][1] = ico[faces[f][k]][1];
            cp[n][2] = ico[faces[f][k]][2];
            n++;
        }
    D3D11_BUFFER_DESC vbd;
    memset(&vbd, 0, sizeof(vbd));
    vbd.ByteWidth = sizeof(cp);
    vbd.Usage = D3D11_USAGE_IMMUTABLE;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sr;
    memset(&sr, 0, sizeof(sr));
    sr.pSysMem = cp;
    ID3D11Device_CreateBuffer(dev, &vbd, &sr, &g_tess.vbo);

    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.ByteWidth = sizeof(TessCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_tess.cbo);
    return 0;
}

static void tess_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    float a = (float)t * 0.6f;
    Mat4 model = mat_mul(mat_rotate(0, 1, 0, a), mat_rotate(1, 0, 0, a * 0.4f));
    TessCB cb;
    cb.mvp = mat_mul(mat_mul(model, mat_translate(0, 0, -5)),
                     mat_perspective(0.7854f, aspect, 0.1f, 100.0f));
    cb.tessf = 1.0f + (sinf((float)t * 0.8f) * 0.5f + 0.5f) * 15.0f;  // 1..16

    D3D11_MAPPED_SUBRESOURCE map;
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_tess.cbo, 0,
                                          D3D11_MAP_WRITE_DISCARD, 0, &map))) {
        memcpy(map.pData, &cb, sizeof(cb));
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_tess.cbo, 0);
    }

    UINT stride = sizeof(float) * 3, offset = 0;
    ID3D11DeviceContext_IASetInputLayout(ctx, g_tess.layout);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &g_tess.vbo, &stride, &offset);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_tess.vs, NULL, 0);
    ID3D11DeviceContext_HSSetShader(ctx, g_tess.hs, NULL, 0);
    ID3D11DeviceContext_DSSetShader(ctx, g_tess.ds, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, g_tess.ps, NULL, 0);
    ID3D11DeviceContext_HSSetConstantBuffers(ctx, 0, 1, &g_tess.cbo);
    ID3D11DeviceContext_DSSetConstantBuffers(ctx, 0, 1, &g_tess.cbo);
    ID3D11DeviceContext_Draw(ctx, 60, 0);
}

static void tess_cleanup(void) {
    if (g_tess.cbo) ID3D11Buffer_Release(g_tess.cbo);
    if (g_tess.vbo) ID3D11Buffer_Release(g_tess.vbo);
    if (g_tess.layout) ID3D11InputLayout_Release(g_tess.layout);
    if (g_tess.ps) ID3D11PixelShader_Release(g_tess.ps);
    if (g_tess.ds) ID3D11DomainShader_Release(g_tess.ds);
    if (g_tess.hs) ID3D11HullShader_Release(g_tess.hs);
    if (g_tess.vs) ID3D11VertexShader_Release(g_tess.vs);
    memset(&g_tess, 0, sizeof(g_tess));
}

// ============================== COMPUTE scene ===============================
// A compute shader (cs_5_0) advances a swirling particle cloud in a structured
// buffer each frame; the vertex shader reads it back by SV_VertexID and draws
// the particles as points. Exercises the entire D3D11 compute path + UAV/SRV.
#define PART_COUNT 131072  // 512 * 256
#define PART_GROUPS (PART_COUNT / 256)

static const char *kCompCS =
    "struct Particle { float3 pos; float3 vel; };\n"
    "RWStructuredBuffer<Particle> parts : register(u0);\n"
    "cbuffer CB : register(b0) { float dt; float time; float2 pad; };\n"
    "[numthreads(256,1,1)]\n"
    "void CSMain(uint3 id : SV_DispatchThreadID) {\n"
    "  Particle p = parts[id.x];\n"
    "  float3 toC = -p.pos; float d = length(toC) + 0.001;\n"
    "  float3 grav = toC/d * (3.0/(d*d+0.5));\n"
    "  float3 tang = cross(float3(0,1,0), p.pos);\n"
    "  p.vel += (grav + tang*0.25) * dt; p.vel *= 0.999;\n"
    "  p.pos += p.vel * dt;\n"
    "  if (length(p.pos) > 32.0) { p.pos *= 0.03; p.vel *= 0.2; }\n"
    "  parts[id.x] = p; }\n";

static const char *kCompVS =
    "struct Particle { float3 pos; float3 vel; };\n"
    "StructuredBuffer<Particle> parts : register(t0);\n"
    "cbuffer CB : register(b0) { row_major float4x4 mvp; };\n"
    "struct VSOut { float4 pos : SV_POSITION; float3 col : COLOR; };\n"
    "VSOut VSMain(uint vid : SV_VertexID) {\n"
    "  Particle p = parts[vid]; VSOut o; o.pos = mul(float4(p.pos,1.0), mvp);\n"
    "  float sp = saturate(length(p.vel) * 0.25);\n"
    "  o.col = lerp(float3(0.15,0.35,1.0), float3(1.0,0.55,0.1), sp); return o; }\n"
    "float4 PSMain(VSOut i) : SV_TARGET { return float4(i.col, 1.0); }\n";

typedef struct {
    float pos[3];
    float vel[3];
} Particle;

typedef struct {
    float dt, time, pad[2];
} CompCB;

static struct {
    ID3D11ComputeShader *cs;
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11Buffer *buf, *cscb, *vscb;
    ID3D11UnorderedAccessView *uav;
    ID3D11ShaderResourceView *srv;
} g_comp;

static float frand(void) { return (float)rand() / (float)RAND_MAX; }

static int comp_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    (void)ctx;
    (void)w;
    (void)h;
    ID3DBlob *csb = compile_hlsl(kCompCS, "CSMain", "cs_5_0");
    ID3DBlob *vsb = compile_hlsl(kCompVS, "VSMain", "vs_5_0");
    ID3DBlob *psb = compile_hlsl(kCompVS, "PSMain", "ps_5_0");
    if (!csb || !vsb || !psb) return 1;
    ID3D11Device_CreateComputeShader(dev, ID3D10Blob_GetBufferPointer(csb),
                                     ID3D10Blob_GetBufferSize(csb), NULL, &g_comp.cs);
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &g_comp.vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &g_comp.ps);
    ID3D10Blob_Release(csb);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);
    if (!g_comp.cs) {
        fail_box("Compute shaders (cs_5_0) are not available on this D3D11 device.");
        return 1;
    }

    Particle *init = (Particle *)malloc(sizeof(Particle) * PART_COUNT);
    if (!init) return 1;
    srand(1234);
    for (int i = 0; i < PART_COUNT; i++) {
        float r = 4.0f + frand() * 8.0f;
        float th = frand() * 2.0f * PIF, ph = (frand() - 0.5f) * PIF;
        init[i].pos[0] = r * cosf(ph) * cosf(th);
        init[i].pos[1] = r * sinf(ph);
        init[i].pos[2] = r * cosf(ph) * sinf(th);
        // tangential initial velocity (swirl)
        init[i].vel[0] = -init[i].pos[2] * 0.15f;
        init[i].vel[1] = (frand() - 0.5f) * 0.4f;
        init[i].vel[2] = init[i].pos[0] * 0.15f;
    }
    D3D11_BUFFER_DESC bd;
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = sizeof(Particle) * PART_COUNT;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = sizeof(Particle);
    D3D11_SUBRESOURCE_DATA sr;
    memset(&sr, 0, sizeof(sr));
    sr.pSysMem = init;
    ID3D11Device_CreateBuffer(dev, &bd, &sr, &g_comp.buf);
    free(init);

    D3D11_UNORDERED_ACCESS_VIEW_DESC ud;
    memset(&ud, 0, sizeof(ud));
    ud.Format = DXGI_FORMAT_UNKNOWN;
    ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    ud.Buffer.NumElements = PART_COUNT;
    ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)g_comp.buf, &ud, &g_comp.uav);

    D3D11_SHADER_RESOURCE_VIEW_DESC sd;
    memset(&sd, 0, sizeof(sd));
    sd.Format = DXGI_FORMAT_UNKNOWN;
    sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    sd.Buffer.NumElements = PART_COUNT;
    ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_comp.buf, &sd, &g_comp.srv);

    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    cbd.ByteWidth = sizeof(CompCB);
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_comp.cscb);
    cbd.ByteWidth = sizeof(Mat4);
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_comp.vscb);
    return (g_comp.uav && g_comp.srv) ? 0 : 1;
}

static void comp_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    // Advance the simulation (fixed dt for stability).
    CompCB cb = {0.016f, (float)t, {0, 0}};
    D3D11_MAPPED_SUBRESOURCE map;
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_comp.cscb, 0,
                                          D3D11_MAP_WRITE_DISCARD, 0, &map))) {
        memcpy(map.pData, &cb, sizeof(cb));
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_comp.cscb, 0);
    }
    ID3D11DeviceContext_CSSetShader(ctx, g_comp.cs, NULL, 0);
    ID3D11DeviceContext_CSSetConstantBuffers(ctx, 0, 1, &g_comp.cscb);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &g_comp.uav, NULL);
    ID3D11DeviceContext_Dispatch(ctx, PART_GROUPS, 1, 1);
    // Unbind UAV + compute shader before reading the buffer as an SRV.
    ID3D11UnorderedAccessView *nuav = NULL;
    ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &nuav, NULL);
    ID3D11DeviceContext_CSSetShader(ctx, NULL, NULL, 0);

    Mat4 world = mat_mul(mat_rotate(0, 1, 0, (float)t * 0.2f), mat_rotate(1, 0, 0, 0.35f));
    Mat4 mvp = mat_mul(mat_mul(world, mat_translate(0, 0, -70)),
                       mat_perspective(0.9f, aspect, 0.1f, 300.0f));
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_comp.vscb, 0,
                                          D3D11_MAP_WRITE_DISCARD, 0, &map))) {
        memcpy(map.pData, mvp.m, sizeof(mvp.m));
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_comp.vscb, 0);
    }
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_comp.vs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &g_comp.vscb);
    ID3D11DeviceContext_VSSetShaderResources(ctx, 0, 1, &g_comp.srv);
    ID3D11DeviceContext_PSSetShader(ctx, g_comp.ps, NULL, 0);
    ID3D11DeviceContext_Draw(ctx, PART_COUNT, 0);
    // Unbind the SRV so next frame's compute can take the UAV.
    ID3D11ShaderResourceView *nsrv = NULL;
    ID3D11DeviceContext_VSSetShaderResources(ctx, 0, 1, &nsrv);
}

static void comp_cleanup(void) {
    if (g_comp.vscb) ID3D11Buffer_Release(g_comp.vscb);
    if (g_comp.cscb) ID3D11Buffer_Release(g_comp.cscb);
    if (g_comp.srv) ID3D11ShaderResourceView_Release(g_comp.srv);
    if (g_comp.uav) ID3D11UnorderedAccessView_Release(g_comp.uav);
    if (g_comp.buf) ID3D11Buffer_Release(g_comp.buf);
    if (g_comp.ps) ID3D11PixelShader_Release(g_comp.ps);
    if (g_comp.vs) ID3D11VertexShader_Release(g_comp.vs);
    if (g_comp.cs) ID3D11ComputeShader_Release(g_comp.cs);
    memset(&g_comp, 0, sizeof(g_comp));
}

// ============================== DOLPHIN scene ===============================
// The classic DolphinVS underwater scene, reproduced from the original Microsoft
// DirectX SDK assets (embedded in dolphin_assets.h): the real 284-vertex dolphin
// mesh tweened between its 3 keyframe poses (Dolphin1/2/3.x) for the swim, its
// skin texture, the seafloor mesh + texture, and the 32-frame animated caustics,
// with underwater fog. The 3-keyframe position+normal tween reproduces the
// original DolphinTween.vsh technique.
static const char *kDolBodyHLSL =
    "cbuffer CB:register(b0){row_major float4x4 mvp;float4 weights;float4 lightdir;float4 fog;};\n"
    "Texture2D dtex:register(t0); SamplerState smp:register(s0);\n"
    "struct VSIn{float3 p0:POSITION0;float3 p1:POSITION1;float3 p2:POSITION2;"
    "float3 n0:NORMAL0;float3 n1:NORMAL1;float3 n2:NORMAL2;float2 uv:TEXCOORD0;};\n"
    "struct VSOut{float4 pos:SV_POSITION;float2 uv:TEXCOORD0;float3 nrm:NORMAL;float fog:FOG;};\n"
    "VSOut VSMain(VSIn i){\n"
    "  float3 p = i.p0*weights.x + i.p1*weights.y + i.p2*weights.z;\n"
    "  float3 n = i.n0*weights.x + i.n1*weights.y + i.n2*weights.z;\n"
    "  VSOut o; o.pos = mul(float4(p,1.0),mvp); o.uv=i.uv; o.nrm=n;\n"
    "  o.fog = saturate((o.pos.w - fog.x)/(fog.y - fog.x)); return o; }\n"
    "float4 PSMain(VSOut i):SV_TARGET{\n"
    "  float3 N=normalize(i.nrm); float3 L=normalize(lightdir.xyz);\n"
    "  float d = saturate(dot(N,L))*0.75 + 0.45;\n"
    "  float3 c = dtex.Sample(smp,i.uv).rgb * d;\n"
    "  c = lerp(c, float3(0.10,0.32,0.45), i.fog); return float4(c,1.0); }\n";

static const char *kSeaHLSL =
    "cbuffer CB:register(b0){row_major float4x4 mvp;float4 weights;float4 lightdir;float4 fog;};\n"
    "Texture2D stex:register(t0); Texture2DArray ctex:register(t1); SamplerState smp:register(s0);\n"
    "struct VSIn{float3 pos:POSITION0;float3 nrm:NORMAL0;float2 uv:TEXCOORD0;};\n"
    "struct VSOut{float4 pos:SV_POSITION;float2 uv:TEXCOORD0;float fog:FOG;};\n"
    "VSOut VSMain(VSIn i){VSOut o; o.pos=mul(float4(i.pos,1.0),mvp); o.uv=i.uv;\n"
    "  o.fog=saturate((o.pos.w - fog.x)/(fog.y - fog.x)); return o; }\n"
    "float4 PSMain(VSOut i):SV_TARGET{\n"
    "  float3 base = stex.Sample(smp,i.uv).rgb;\n"
    "  float caus = ctex.Sample(smp, float3(i.uv*3.0, fog.z)).r;\n"
    "  float3 c = base*(0.55 + caus*1.1);\n"
    "  c = lerp(c, float3(0.10,0.32,0.45), i.fog); return float4(c,1.0); }\n";

typedef struct {
    Mat4 mvp;
    float weights[4];
    float light[4];
    float fog[4];  // x=start y=end z=caust-frame w=time
} DolSceneCB;

static struct {
    ID3D11VertexShader *dvs, *svs;
    ID3D11PixelShader *dps, *sps;
    ID3D11InputLayout *dlayout, *slayout;
    ID3D11Buffer *dvbo, *dibo, *svbo, *sibo, *cbo;
    ID3D11Texture2D *dtex, *stex, *ctex;
    ID3D11ShaderResourceView *dsrv, *ssrv, *csrv;
    ID3D11SamplerState *smp;
    ID3D11RasterizerState *rs;
} g_dol;

static void dol_upload(ID3D11DeviceContext *ctx, const DolSceneCB *cb) {
    D3D11_MAPPED_SUBRESOURCE map;
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_dol.cbo, 0,
                                          D3D11_MAP_WRITE_DISCARD, 0, &map))) {
        memcpy(map.pData, cb, sizeof(*cb));
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_dol.cbo, 0);
    }
}

static int dol_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    (void)ctx;
    (void)w;
    (void)h;
    ID3DBlob *dvb = compile_hlsl(kDolBodyHLSL, "VSMain", "vs_4_0");
    ID3DBlob *dpb = compile_hlsl(kDolBodyHLSL, "PSMain", "ps_4_0");
    ID3DBlob *svb = compile_hlsl(kSeaHLSL, "VSMain", "vs_4_0");
    ID3DBlob *spb = compile_hlsl(kSeaHLSL, "PSMain", "ps_4_0");
    if (!dvb || !dpb || !svb || !spb) return 1;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(dvb),
                                    ID3D10Blob_GetBufferSize(dvb), NULL, &g_dol.dvs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(dpb),
                                   ID3D10Blob_GetBufferSize(dpb), NULL, &g_dol.dps);
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(svb),
                                    ID3D10Blob_GetBufferSize(svb), NULL, &g_dol.svs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(spb),
                                   ID3D10Blob_GetBufferSize(spb), NULL, &g_dol.sps);

    D3D11_INPUT_ELEMENT_DESC dil[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"POSITION", 1, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"POSITION", 2, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 1, DXGI_FORMAT_R32G32B32_FLOAT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 2, DXGI_FORMAT_R32G32B32_FLOAT, 0, 60, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 72, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    ID3D11Device_CreateInputLayout(dev, dil, 7, ID3D10Blob_GetBufferPointer(dvb),
                                   ID3D10Blob_GetBufferSize(dvb), &g_dol.dlayout);
    D3D11_INPUT_ELEMENT_DESC sil[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    ID3D11Device_CreateInputLayout(dev, sil, 3, ID3D10Blob_GetBufferPointer(svb),
                                   ID3D10Blob_GetBufferSize(svb), &g_dol.slayout);
    ID3D10Blob_Release(dvb);
    ID3D10Blob_Release(dpb);
    ID3D10Blob_Release(svb);
    ID3D10Blob_Release(spb);

    // Interleave dolphin vertex buffer: 3 positions + 3 normals + uv = 20 floats.
    float *dv = (float *)malloc(sizeof(float) * 20 * DOLPHIN_NVERTS);
    if (!dv) return 1;
    for (int i = 0; i < DOLPHIN_NVERTS; i++) {
        float *o = &dv[i * 20];
        memcpy(o + 0, &dolphin_pos1[i * 3], 12);
        memcpy(o + 3, &dolphin_pos2[i * 3], 12);
        memcpy(o + 6, &dolphin_pos3[i * 3], 12);
        memcpy(o + 9, &dolphin_nrm1[i * 3], 12);
        memcpy(o + 12, &dolphin_nrm2[i * 3], 12);
        memcpy(o + 15, &dolphin_nrm3[i * 3], 12);
        memcpy(o + 18, &dolphin_uv[i * 2], 8);
    }
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA sr;
    memset(&bd, 0, sizeof(bd));
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.ByteWidth = (UINT)(sizeof(float) * 20 * DOLPHIN_NVERTS);
    memset(&sr, 0, sizeof(sr));
    sr.pSysMem = dv;
    ID3D11Device_CreateBuffer(dev, &bd, &sr, &g_dol.dvbo);
    free(dv);

    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    bd.ByteWidth = sizeof(dolphin_idx);
    sr.pSysMem = dolphin_idx;
    ID3D11Device_CreateBuffer(dev, &bd, &sr, &g_dol.dibo);

    // Seafloor vertex buffer: pos + normal + uv = 8 floats.
    float *sv = (float *)malloc(sizeof(float) * 8 * SEAFLOOR_NVERTS);
    if (!sv) return 1;
    for (int i = 0; i < SEAFLOOR_NVERTS; i++) {
        float *o = &sv[i * 8];
        memcpy(o + 0, &seafloor_pos[i * 3], 12);
        memcpy(o + 3, &seafloor_nrm[i * 3], 12);
        memcpy(o + 6, &seafloor_uv[i * 2], 8);
    }
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.ByteWidth = (UINT)(sizeof(float) * 8 * SEAFLOOR_NVERTS);
    sr.pSysMem = sv;
    ID3D11Device_CreateBuffer(dev, &bd, &sr, &g_dol.svbo);
    free(sv);

    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    bd.ByteWidth = sizeof(seafloor_idx);
    sr.pSysMem = seafloor_idx;
    ID3D11Device_CreateBuffer(dev, &bd, &sr, &g_dol.sibo);

    // Constant buffer.
    memset(&bd, 0, sizeof(bd));
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.ByteWidth = sizeof(DolSceneCB);
    ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_dol.cbo);

    // Dolphin + seafloor textures (RGBA8).
    D3D11_TEXTURE2D_DESC td;
    D3D11_SUBRESOURCE_DATA tsr;
    memset(&td, 0, sizeof(td));
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    td.Width = DOLTEX_W;
    td.Height = DOLTEX_H;
    memset(&tsr, 0, sizeof(tsr));
    tsr.pSysMem = dolphin_tex;
    tsr.SysMemPitch = DOLTEX_W * 4;
    ID3D11Device_CreateTexture2D(dev, &td, &tsr, &g_dol.dtex);
    ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_dol.dtex, NULL, &g_dol.dsrv);
    td.Width = SEATEX_W;
    td.Height = SEATEX_H;
    tsr.pSysMem = seafloor_tex;
    tsr.SysMemPitch = SEATEX_W * 4;
    ID3D11Device_CreateTexture2D(dev, &td, &tsr, &g_dol.stex);
    ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_dol.stex, NULL, &g_dol.ssrv);

    // Caustic texture array: 32 single-channel (R8) frames.
    D3D11_TEXTURE2D_DESC cd;
    memset(&cd, 0, sizeof(cd));
    cd.Width = CAUST_W;
    cd.Height = CAUST_H;
    cd.MipLevels = 1;
    cd.ArraySize = CAUST_FRAMES;
    cd.Format = DXGI_FORMAT_R8_UNORM;
    cd.SampleDesc.Count = 1;
    cd.Usage = D3D11_USAGE_IMMUTABLE;
    cd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA csr[CAUST_FRAMES];
    for (int i = 0; i < CAUST_FRAMES; i++) {
        csr[i].pSysMem = &caust_tex[i * CAUST_W * CAUST_H];
        csr[i].SysMemPitch = CAUST_W;
        csr[i].SysMemSlicePitch = 0;
    }
    ID3D11Device_CreateTexture2D(dev, &cd, csr, &g_dol.ctex);
    D3D11_SHADER_RESOURCE_VIEW_DESC cv;
    memset(&cv, 0, sizeof(cv));
    cv.Format = DXGI_FORMAT_R8_UNORM;
    cv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
    cv.Texture2DArray.MipLevels = 1;
    cv.Texture2DArray.ArraySize = CAUST_FRAMES;
    ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_dol.ctex, &cv, &g_dol.csrv);

    D3D11_SAMPLER_DESC sd;
    memset(&sd, 0, sizeof(sd));
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    ID3D11Device_CreateSamplerState(dev, &sd, &g_dol.smp);

    D3D11_RASTERIZER_DESC rd;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;  // mesh winding not guaranteed; show both sides
    rd.DepthClipEnable = TRUE;
    ID3D11Device_CreateRasterizerState(dev, &rd, &g_dol.rs);
    return (g_dol.dsrv && g_dol.ssrv && g_dol.csrv) ? 0 : 1;
}

static void dol_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    // Orbiting camera (object fixed in world -> lighting stays put).
    float ang = (float)t * 0.3f, R = 7.0f;
    Mat4 view = mat_lookat(R * sinf(ang), 2.0f, R * cosf(ang), 0.0f, -0.4f, 0.0f, 0, 1, 0);
    Mat4 vp = mat_mul(view, mat_perspective(0.85f, aspect, 0.1f, 100.0f));

    DolSceneCB cb;
    cb.light[0] = 0.3f; cb.light[1] = 1.0f; cb.light[2] = 0.4f; cb.light[3] = 0.0f;
    cb.fog[0] = 6.0f; cb.fog[1] = 16.0f;
    cb.fog[2] = (float)(((int)(t * 15.0)) % CAUST_FRAMES);
    cb.fog[3] = (float)t;

    ID3D11DeviceContext_RSSetState(ctx, g_dol.rs);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // --- Seafloor ---
    Mat4 m_sea = mat_mul(mat_scale(0.04f), mat_translate(0.0f, -2.5f, 0.0f));
    cb.mvp = mat_mul(m_sea, vp);
    cb.weights[0] = cb.weights[1] = cb.weights[2] = cb.weights[3] = 0.0f;
    dol_upload(ctx, &cb);
    UINT ss = sizeof(float) * 8, so = 0;
    ID3D11DeviceContext_IASetInputLayout(ctx, g_dol.slayout);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &g_dol.svbo, &ss, &so);
    ID3D11DeviceContext_IASetIndexBuffer(ctx, g_dol.sibo, DXGI_FORMAT_R16_UINT, 0);
    ID3D11DeviceContext_VSSetShader(ctx, g_dol.svs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &g_dol.cbo);
    ID3D11DeviceContext_PSSetShader(ctx, g_dol.sps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &g_dol.cbo);
    ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &g_dol.smp);
    ID3D11ShaderResourceView *seasrv[2] = {g_dol.ssrv, g_dol.csrv};
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 2, seasrv);
    ID3D11DeviceContext_DrawIndexed(ctx, SEAFLOOR_NINDICES, 0, 0);

    // --- Dolphin (3-keyframe swim tween) ---
    Mat4 m_dol = mat_mul(mat_scale(0.01f), mat_translate(-0.25f, 0.27f, 0.0f));
    cb.mvp = mat_mul(m_dol, vp);
    float phase = fmodf((float)t * 1.6f, 3.0f);
    int seg = (int)phase;
    float frac = phase - (float)seg;
    cb.weights[0] = cb.weights[1] = cb.weights[2] = 0.0f;
    cb.weights[seg] = 1.0f - frac;
    cb.weights[(seg + 1) % 3] = frac;
    dol_upload(ctx, &cb);
    UINT ds = sizeof(float) * 20, dofs = 0;
    ID3D11DeviceContext_IASetInputLayout(ctx, g_dol.dlayout);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &g_dol.dvbo, &ds, &dofs);
    ID3D11DeviceContext_IASetIndexBuffer(ctx, g_dol.dibo, DXGI_FORMAT_R16_UINT, 0);
    ID3D11DeviceContext_VSSetShader(ctx, g_dol.dvs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, g_dol.dps, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &g_dol.dsrv);
    ID3D11DeviceContext_DrawIndexed(ctx, DOLPHIN_NINDICES, 0, 0);
}

static void dol_cleanup(void) {
    if (g_dol.rs) ID3D11RasterizerState_Release(g_dol.rs);
    if (g_dol.smp) ID3D11SamplerState_Release(g_dol.smp);
    if (g_dol.csrv) ID3D11ShaderResourceView_Release(g_dol.csrv);
    if (g_dol.ssrv) ID3D11ShaderResourceView_Release(g_dol.ssrv);
    if (g_dol.dsrv) ID3D11ShaderResourceView_Release(g_dol.dsrv);
    if (g_dol.ctex) ID3D11Texture2D_Release(g_dol.ctex);
    if (g_dol.stex) ID3D11Texture2D_Release(g_dol.stex);
    if (g_dol.dtex) ID3D11Texture2D_Release(g_dol.dtex);
    if (g_dol.cbo) ID3D11Buffer_Release(g_dol.cbo);
    if (g_dol.sibo) ID3D11Buffer_Release(g_dol.sibo);
    if (g_dol.svbo) ID3D11Buffer_Release(g_dol.svbo);
    if (g_dol.dibo) ID3D11Buffer_Release(g_dol.dibo);
    if (g_dol.dvbo) ID3D11Buffer_Release(g_dol.dvbo);
    if (g_dol.slayout) ID3D11InputLayout_Release(g_dol.slayout);
    if (g_dol.dlayout) ID3D11InputLayout_Release(g_dol.dlayout);
    if (g_dol.sps) ID3D11PixelShader_Release(g_dol.sps);
    if (g_dol.svs) ID3D11VertexShader_Release(g_dol.svs);
    if (g_dol.dps) ID3D11PixelShader_Release(g_dol.dps);
    if (g_dol.dvs) ID3D11VertexShader_Release(g_dol.dvs);
    memset(&g_dol, 0, sizeof(g_dol));
}

// ============================== RAYMARCH scene ==============================
// An original signed-distance-field scene ray-marched entirely in the pixel
// shader over a single fullscreen triangle (no vertex/index buffers). A rotating
// torus and four orbiting spheres are blended with a smooth-min onto a ground
// plane, then lit with a key light + soft ray-marched shadows + cheap AO + fog.
// All procedural / original content -- this doubles as a fragment-shader (ALU)
// stress test. The VS builds the fullscreen triangle from SV_VertexID and passes
// clip-space xy; the PS does all the work. Only iTime + aspect feed in, so it is
// resolution-independent.
static const char *kRaymarchHLSL =
    "cbuffer CB : register(b0) { float iTime; float iAspect; float2 pad; };\n"
    "struct VSOut { float4 pos : SV_POSITION; float2 ndc : TEXCOORD0; };\n"
    "VSOut VSMain(uint vid : SV_VertexID) {\n"
    "  VSOut o; float2 p = float2((vid << 1) & 2, vid & 2);\n"
    "  o.pos = float4(p * 2.0 - 1.0, 0.0, 1.0); o.ndc = o.pos.xy; return o;\n"
    "}\n"
    "float2 rot(float2 v, float a){ float s=sin(a),c=cos(a); return float2(v.x*c-v.y*s, v.x*s+v.y*c); }\n"
    "float sdSphere(float3 p, float r){ return length(p)-r; }\n"
    "float sdTorus(float3 p, float2 t){ float2 q=float2(length(p.xz)-t.x, p.y); return length(q)-t.y; }\n"
    "float smin(float a, float b, float k){ float h=saturate(0.5+0.5*(b-a)/k); return lerp(b,a,h)-k*h*(1.0-h); }\n"
    "float map(float3 p){\n"
    "  float3 q = p; q.xz = rot(q.xz, iTime*0.5);\n"
    "  float obj = sdTorus(q, float2(1.5, 0.45));\n"
    "  [unroll] for (int i=0;i<4;i++){ float a=iTime*0.8 + i*1.5707963;\n"
    "    float3 c=float3(cos(a)*1.9, sin(iTime+i)*0.6, sin(a)*1.9);\n"
    "    obj = smin(obj, sdSphere(p-c, 0.55), 0.55); }\n"
    "  float ground = p.y + 1.3;\n"
    "  return min(obj, ground);\n"
    "}\n"
    "float3 calcN(float3 p){ float2 e=float2(0.0012,0.0);\n"
    "  return normalize(float3(map(p+e.xyy)-map(p-e.xyy), map(p+e.yxy)-map(p-e.yxy), map(p+e.yyx)-map(p-e.yyx))); }\n"
    "float shadow(float3 ro, float3 rd){ float res=1.0, t=0.05;\n"
    "  [loop] for(int i=0;i<32;i++){ float h=map(ro+rd*t); if(h<0.001) return 0.0;\n"
    "    res=min(res, 8.0*h/t); t+=clamp(h,0.02,0.3); if(t>20.0) break; } return saturate(res); }\n"
    "float4 PSMain(VSOut inp) : SV_TARGET {\n"
    "  float2 uv = inp.ndc; uv.x *= iAspect;\n"
    "  float3 ro = float3(0.0, 1.6, 5.6);\n"
    "  float3 fw = normalize(float3(0.0,-0.2,0.0) - ro);\n"
    "  float3 rt = normalize(cross(float3(0.0,1.0,0.0), fw)); float3 up = cross(fw, rt);\n"
    "  float3 rd = normalize(uv.x*rt + uv.y*up + 1.7*fw);\n"
    "  float t = 0.0; int steps = 0;\n"
    "  [loop] for(int i=0;i<96;i++){ steps=i; float d=map(ro+rd*t); if(d<0.001) break; t+=d; if(t>40.0) break; }\n"
    "  float3 col;\n"
    "  if (t < 40.0) {\n"
    "    float3 p = ro+rd*t; float3 n = calcN(p);\n"
    "    float3 lp = normalize(float3(0.7,0.85,0.35));\n"
    "    float dif = saturate(dot(n, lp)); float sh = shadow(p+n*0.02, lp);\n"
    "    float ao = 1.0 - (float)steps/96.0;\n"
    "    float3 base = 0.5 + 0.5*cos(float3(0.0,2.0,4.0) + p.y*0.6 + iTime*0.2);\n"
    "    col = base*(0.22 + dif*sh);\n"
    "    float3 hv = normalize(lp - rd); col += pow(saturate(dot(n,hv)), 32.0)*sh*0.7;\n"
    "    col *= 0.55 + 0.45*ao;\n"
    "    col = lerp(col, float3(0.5,0.65,0.85), 1.0 - exp(-0.0008*t*t*t));\n"
    "  } else {\n"
    "    col = lerp(float3(0.55,0.70,0.95), float3(0.12,0.18,0.32), saturate(rd.y + 0.25));\n"
    "  }\n"
    "  col = pow(saturate(col), 1.0/2.2);\n"
    "  return float4(col, 1.0);\n"
    "}\n";

typedef struct {
    float iTime;
    float iAspect;
    float pad0, pad1;
} RayCB;

static struct {
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11Buffer *cbo;
    ID3D11RasterizerState *rs;
} g_ray;

static int ray_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    (void)ctx;
    (void)w;
    (void)h;
    ID3DBlob *vsb = compile_hlsl(kRaymarchHLSL, "VSMain", "vs_4_0");
    ID3DBlob *psb = compile_hlsl(kRaymarchHLSL, "PSMain", "ps_4_0");
    if (!vsb || !psb) return 1;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &g_ray.vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &g_ray.ps);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);

    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.ByteWidth = sizeof(RayCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_ray.cbo);

    // The fullscreen triangle covers the screen regardless of winding; disable
    // culling so it is never back-face culled (the runner sets no rasterizer
    // state, so the default CULL_BACK would otherwise discard a CCW triangle).
    D3D11_RASTERIZER_DESC rd;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    ID3D11Device_CreateRasterizerState(dev, &rd, &g_ray.rs);
    return (g_ray.vs && g_ray.ps && g_ray.cbo && g_ray.rs) ? 0 : 1;
}

static void ray_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_ray.cbo, 0,
                                          D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        RayCB *cb = (RayCB *)m.pData;
        cb->iTime = (float)t;
        cb->iAspect = aspect;
        cb->pad0 = cb->pad1 = 0.0f;
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_ray.cbo, 0);
    }
    ID3D11DeviceContext_RSSetState(ctx, g_ray.rs);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_ray.vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, g_ray.ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &g_ray.cbo);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
}

static void ray_cleanup(void) {
    if (g_ray.rs) ID3D11RasterizerState_Release(g_ray.rs);
    if (g_ray.cbo) ID3D11Buffer_Release(g_ray.cbo);
    if (g_ray.ps) ID3D11PixelShader_Release(g_ray.ps);
    if (g_ray.vs) ID3D11VertexShader_Release(g_ray.vs);
    memset(&g_ray, 0, sizeof(g_ray));
}

// ===================== procedural "shader scene" framework ==================
// Original Shadertoy-style fragment scenes: a fullscreen triangle (no vertex
// buffer) + a heavy pixel shader. All scenes share the same VS (builds the
// triangle from SV_VertexID) and a {iTime, iAspect} constant buffer; each scene
// supplies only its PS. CULL_NONE so the CCW triangle is never culled. 100%
// original / standard-math content (clean-room; nothing from any third party).
#define AIO_STOY_HEADER                                                        \
    "cbuffer CB:register(b0){float iTime;float iAspect;float2 pad;}\n"         \
    "struct VSOut{float4 pos:SV_POSITION;float2 ndc:TEXCOORD0;};\n"            \
    "VSOut VSMain(uint vid:SV_VertexID){VSOut o;float2 p=float2((vid<<1)&2,vid&2);" \
    "o.pos=float4(p*2.0-1.0,0.0,1.0);o.ndc=o.pos.xy;return o;}\n"

typedef struct {
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11Buffer *cbo;
    ID3D11RasterizerState *rs;
} StoyState;

static int stoy_init(ID3D11Device *dev, StoyState *s, const char *hlsl) {
    ID3DBlob *vsb = compile_hlsl(hlsl, "VSMain", "vs_4_0");
    ID3DBlob *psb = compile_hlsl(hlsl, "PSMain", "ps_4_0");
    if (!vsb || !psb) return 1;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &s->vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &s->ps);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);
    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.ByteWidth = sizeof(RayCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &s->cbo);
    D3D11_RASTERIZER_DESC rd;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    ID3D11Device_CreateRasterizerState(dev, &rd, &s->rs);
    return (s->vs && s->ps && s->cbo && s->rs) ? 0 : 1;
}

static void stoy_frame(ID3D11DeviceContext *ctx, StoyState *s, double t, float aspect) {
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)s->cbo, 0, D3D11_MAP_WRITE_DISCARD, 0,
                                          &m))) {
        RayCB *cb = (RayCB *)m.pData;
        cb->iTime = (float)t;
        cb->iAspect = aspect;
        cb->pad0 = cb->pad1 = 0.0f;
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)s->cbo, 0);
    }
    ID3D11DeviceContext_RSSetState(ctx, s->rs);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, s->vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, s->ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &s->cbo);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
}

static void stoy_cleanup(StoyState *s) {
    if (s->rs) ID3D11RasterizerState_Release(s->rs);
    if (s->cbo) ID3D11Buffer_Release(s->cbo);
    if (s->ps) ID3D11PixelShader_Release(s->ps);
    if (s->vs) ID3D11VertexShader_Release(s->vs);
    memset(s, 0, sizeof(*s));
}

// ------------------------------- OCEAN scene --------------------------------
// A procedural sea: directional swell waves + fbm chop, ray-marched as a height
// field, with sky reflection (fresnel), a sharp sun glint, and horizon fog.
static const char *kOceanHLSL =
    AIO_STOY_HEADER
    "float h11(float2 p){p=frac(p*float2(123.34,456.21));p+=dot(p,p+45.32);return frac(p.x*p.y);}\n"
    "float vn(float2 p){float2 i=floor(p),f=frac(p);f=f*f*(3.0-2.0*f);\n"
    "  float a=h11(i),b=h11(i+float2(1,0)),c=h11(i+float2(0,1)),d=h11(i+float2(1,1));\n"
    "  return lerp(lerp(a,b,f.x),lerp(c,d,f.x),f.y);}\n"
    "float fbm(float2 p){float s=0.0,a=0.5;[unroll]for(int i=0;i<5;i++){s+=a*vn(p);p*=2.02;a*=0.5;}return s;}\n"
    "float wave(float2 xz){float t=iTime;\n"
    "  float h=sin(xz.x*0.6+t*1.1)*0.22+sin(xz.y*0.5-t*0.9)*0.18+sin((xz.x+xz.y)*0.35+t*0.7)*0.15;\n"
    "  h+=(fbm(xz*0.7+t*0.15)-0.5)*0.4; return h;}\n"
    "float3 wnormal(float3 p){float e=0.10;float h=wave(p.xz);\n"
    "  return normalize(float3(h-wave(p.xz+float2(e,0)), e, h-wave(p.xz+float2(0,e))));}\n"
    "float4 PSMain(VSOut inp):SV_TARGET{\n"
    "  float2 uv=inp.ndc; uv.x*=iAspect;\n"
    "  float3 ro=float3(0.0,2.4,4.0-iTime*0.7);\n"
    "  float3 ta=ro+float3(0.0,-0.55,-1.0);\n"
    "  float3 fw=normalize(ta-ro),rt=normalize(cross(float3(0,1,0),fw)),up=cross(fw,rt);\n"
    "  float3 rd=normalize(uv.x*rt+uv.y*up+1.5*fw);\n"
    "  float3 sun=normalize(float3(0.4,0.5,-0.75));\n"
    "  float t=0.0; bool hit=false; float3 p=ro;\n"
    "  [loop]for(int i=0;i<80;i++){p=ro+rd*t;float hh=wave(p.xz);if(p.y<hh+0.02){hit=true;break;}t+=max(0.12,(p.y-hh)*0.45);if(t>70.0)break;}\n"
    "  float3 col;\n"
    "  if(hit){float3 n=wnormal(p);\n"
    "    float fres=pow(1.0-saturate(dot(n,-rd)),4.0);\n"
    "    float3 water=lerp(float3(0.02,0.10,0.18),float3(0.10,0.36,0.42),saturate(n.y));\n"
    "    float3 sky=lerp(float3(0.55,0.72,0.95),float3(0.85,0.9,1.0),saturate(rd.y*0.5+0.5));\n"
    "    float dif=saturate(dot(n,sun));\n"
    "    float3 hv=normalize(sun-rd);float spec=pow(saturate(dot(n,hv)),120.0);\n"
    "    col=lerp(water*(0.3+0.7*dif),sky,fres*0.6)+spec*2.0;\n"
    "    col=lerp(col,float3(0.72,0.82,0.96),1.0-exp(-0.00009*t*t*t));\n"
    "  }else{float sd=pow(saturate(dot(rd,sun)),500.0);\n"
    "    col=lerp(float3(0.5,0.68,0.95),float3(0.86,0.91,1.0),saturate(rd.y*1.2));\n"
    "    col+=sd*float3(1.0,0.9,0.7)*2.0;}\n"
    "  col=pow(saturate(col),1.0/2.2); return float4(col,1.0);}\n";

static StoyState g_ocean;
static int ocean_init(ID3D11Device *d, ID3D11DeviceContext *c, int w, int h) {
    (void)c; (void)w; (void)h; return stoy_init(d, &g_ocean, kOceanHLSL);
}
static void ocean_frame(ID3D11DeviceContext *c, double t, float a) { stoy_frame(c, &g_ocean, t, a); }
static void ocean_cleanup(void) { stoy_cleanup(&g_ocean); }

// ----------------------------- OCEAN v2 scene ------------------------------
// Professional sea surface (the proven "Seascape" technique): summed choppy
// wave octaves with per-octave domain rotation, height-map BINARY-SEARCH ray
// trace (few samples, exact surface), Fresnel sky-reflection vs deep-water
// refraction, subsurface crest glow, sharp sun specular, sky + sun disk,
// distance fog to the horizon. 3 wave octaves for tracing, 5 for the normal.
static const char *kOcean2HLSL =
    AIO_STOY_HEADER
    "float hash(float2 p){float h=dot(p,float2(127.1,311.7));return frac(sin(h)*43758.5453123);}\n"
    "float noise(float2 p){float2 i=floor(p),f=frac(p);float2 u=f*f*(3.0-2.0*f);\n"
    "  return -1.0+2.0*lerp(lerp(hash(i),hash(i+float2(1,0)),u.x),lerp(hash(i+float2(0,1)),hash(i+float2(1,1)),u.x),u.y);}\n"
    "float diffuse(float3 n,float3 l,float p){return pow(max(dot(n,l)*0.4+0.6,0.0),p);}\n"
    "float specular(float3 n,float3 l,float3 e,float s){float nrm=(s+8.0)/(3.14159*8.0);return pow(max(dot(reflect(e,n),l),0.0),s)*nrm;}\n"
    "float3 skyCol(float3 e){e.y=(max(e.y,0.0)*0.8+0.2)*0.8;return float3(pow(1.0-e.y,2.0),1.0-e.y,0.6+(1.0-e.y)*0.4)*1.1;}\n"
    "float seaOct(float2 uv,float choppy){uv+=noise(uv);float2 wv=1.0-abs(sin(uv));float2 swv=abs(cos(uv));wv=lerp(wv,swv,wv);return pow(1.0-pow(wv.x*wv.y,0.65),choppy);}\n"
    "float seaTime(){return 1.0+iTime*0.8;}\n"
    "float mapSea(float3 p,int iter){float freq=0.16,amp=0.6,choppy=4.0;float2 uv=p.xz;uv.x*=0.75;float h=0.0;\n"
    "  float2x2 m=float2x2(1.6,1.2,-1.2,1.6);\n"
    "  [loop]for(int i=0;i<iter;i++){float d=seaOct((uv+seaTime())*freq,choppy)+seaOct((uv-seaTime())*freq,choppy);\n"
    "    h+=d*amp;uv=mul(uv,m);freq*=1.9;amp*=0.22;choppy=lerp(choppy,1.0,0.2);}\n"
    "  return p.y-h;}\n"
    "float3 seaNormal(float3 p,float eps){float h=mapSea(p,5);float3 n;n.x=mapSea(float3(p.x+eps,p.y,p.z),5)-h;n.z=mapSea(float3(p.x,p.y,p.z+eps),5)-h;n.y=eps;return normalize(n);}\n"
    "float3 seaColor(float3 p,float3 n,float3 l,float3 eye,float3 dist){\n"
    "  float fres=saturate(1.0-dot(n,-eye));fres=pow(fres,3.0)*0.5;\n"
    "  float3 reflected=skyCol(reflect(eye,n));\n"
    "  float3 refracted=float3(0.0,0.09,0.18)+diffuse(n,l,80.0)*float3(0.48,0.54,0.36)*0.12;\n"
    "  float3 color=lerp(refracted,reflected,fres);\n"
    "  float atten=max(1.0-dot(dist,dist)*0.001,0.0);\n"
    "  color+=float3(0.48,0.54,0.36)*(p.y-0.6)*0.18*atten;\n"  // subsurface crest glow
    "  color+=specular(n,l,eye,60.0);return color;}\n"
    "float heightTrace(float3 ro,float3 rd,out float3 p){float tm=0.0,tx=1000.0;float hx=mapSea(ro+rd*tx,3);\n"
    "  if(hx>0.0){p=ro+rd*tx;return tx;}float hm=mapSea(ro+rd*tm,3);float tmid=0.0;\n"
    "  [loop]for(int i=0;i<8;i++){tmid=lerp(tm,tx,hm/(hm-hx));p=ro+rd*tmid;float hmid=mapSea(p,3);if(hmid<0.0){tx=tmid;hx=hmid;}else{tm=tmid;hm=hmid;}}return tmid;}\n"
    "float4 PSMain(VSOut inp):SV_TARGET{float2 uv=inp.ndc;uv.x*=iAspect;\n"
    "  float3 ro=float3(0.0,3.5,iTime*0.9);\n"  // glide forward over the sea
    "  float3 ta=ro+float3(sin(iTime*0.05)*0.3,-0.42,1.0);\n"
    "  float3 fw=normalize(ta-ro),rt=normalize(cross(float3(0,1,0),fw)),up=cross(fw,rt);\n"
    "  float3 rd=normalize(uv.x*rt+uv.y*up+1.5*fw);\n"
    "  float3 l=normalize(float3(0.0,0.5,0.85));\n"  // sun ahead + up
    "  float3 sky=skyCol(rd);sky+=float3(1.0,0.85,0.55)*pow(saturate(dot(rd,l)),900.0)*1.5;\n"  // sun disk
    "  float3 col=sky;\n"
    "  if(rd.y<0.0){float3 p;float dist=heightTrace(ro,rd,p);float3 distv=p-ro;\n"
    "    float eps=0.001+0.0008*dist;float3 n=seaNormal(p,eps);\n"
    "    float3 sea=seaColor(p,n,l,rd,distv);\n"
    "    sea=lerp(sea,sky,saturate(pow(dist*0.012,3.0)));\n"  // aerial fog to horizon
    "    col=lerp(sky,sea,smoothstep(0.0,-0.03,rd.y));}\n"  // smooth horizon blend
    "  col=pow(saturate(col),0.65);return float4(col,1.0);}\n";  // seascape display curve
static StoyState g_ocean2;
static int ocean2_init(ID3D11Device *d, ID3D11DeviceContext *c, int w, int h) {
    (void)c; (void)w; (void)h; return stoy_init(d, &g_ocean2, kOcean2HLSL);
}
static void ocean2_frame(ID3D11DeviceContext *c, double t, float a) { stoy_frame(c, &g_ocean2, t, a); }
static void ocean2_cleanup(void) { stoy_cleanup(&g_ocean2); }

// ----------------------------- MANDELBULB scene -----------------------------
// The power-8 Mandelbulb (standard distance estimator) ray-marched, with
// orbit-trap coloring + AO. A heavy fragment-ALU workload.
static const char *kBulbHLSL =
    AIO_STOY_HEADER
    "float demb(float3 pos,out float trap){float3 z=pos;float dr=1.0,r=0.0;trap=1e10;\n"
    "  [loop]for(int i=0;i<7;i++){r=length(z);if(r>2.0)break;\n"
    "    float th=acos(clamp(z.z/r,-1.0,1.0)),ph=atan2(z.y,z.x);float pw=8.0;\n"
    "    dr=pow(r,pw-1.0)*pw*dr+1.0;float zr=pow(r,pw);th*=pw;ph*=pw;\n"
    "    z=zr*float3(sin(th)*cos(ph),sin(ph)*sin(th),cos(th))+pos;trap=min(trap,r);}\n"
    "  return 0.5*log(max(r,1e-6))*r/max(dr,1e-6);}\n"
    "float3 calcN(float3 p){float2 e=float2(0.0009,0.0);float tr;\n"
    "  return normalize(float3(demb(p+e.xyy,tr)-demb(p-e.xyy,tr),demb(p+e.yxy,tr)-demb(p-e.yxy,tr),demb(p+e.yyx,tr)-demb(p-e.yyx,tr)));}\n"
    "float4 PSMain(VSOut inp):SV_TARGET{\n"
    "  float2 uv=inp.ndc; uv.x*=iAspect;\n"
    "  float a=iTime*0.25;float3 ro=float3(sin(a)*2.6,0.55,cos(a)*2.6);\n"
    "  float3 fw=normalize(-ro),rt=normalize(cross(float3(0,1,0),fw)),up=cross(fw,rt);\n"
    "  float3 rd=normalize(uv.x*rt+uv.y*up+1.9*fw);\n"
    "  float t=0.0,trap=0.0;bool hit=false;int steps=0;\n"
    "  [loop]for(int i=0;i<96;i++){steps=i;float tr;float d=demb(ro+rd*t,tr);trap=tr;if(d<0.0008){hit=true;break;}t+=d;if(t>6.0)break;}\n"
    "  float3 col;\n"
    "  if(hit){float3 p=ro+rd*t;float3 n=calcN(p);float3 L=normalize(float3(0.6,0.7,0.4));\n"
    "    float dif=saturate(dot(n,L));float ao=1.0-(float)steps/96.0;\n"
    "    float3 base=0.5+0.5*cos(float3(0.0,1.0,2.0)*2.0+trap*9.0+iTime*0.2);\n"
    "    col=base*(0.2+0.8*dif)*ao;float3 hv=normalize(L-rd);col+=pow(saturate(dot(n,hv)),32.0)*0.5;\n"
    "  }else{col=float3(0.02,0.02,0.05)+max(0.0,rd.y)*0.03;}\n"
    "  col=pow(saturate(col),1.0/2.2); return float4(col,1.0);}\n";

static StoyState g_bulb;
static int bulb_init(ID3D11Device *d, ID3D11DeviceContext *c, int w, int h) {
    (void)c; (void)w; (void)h; return stoy_init(d, &g_bulb, kBulbHLSL);
}
static void bulb_frame(ID3D11DeviceContext *c, double t, float a) { stoy_frame(c, &g_bulb, t, a); }
static void bulb_cleanup(void) { stoy_cleanup(&g_bulb); }

// ------------------------------ NEBULA scene --------------------------------
// A volumetric nebula: ray-marched 3D fbm noise accumulated with emission +
// absorption, a slowly rotating colorful cloud. Heavy (volume march x 3D fbm).
static const char *kNebulaHLSL =
    AIO_STOY_HEADER
    "float h13(float3 p){p=frac(p*0.3183099+0.1);p*=17.0;return frac(p.x*p.y*p.z*(p.x+p.y+p.z));}\n"
    "float vn3(float3 p){float3 i=floor(p),f=frac(p);f=f*f*(3.0-2.0*f);\n"
    "  return lerp(lerp(lerp(h13(i+float3(0,0,0)),h13(i+float3(1,0,0)),f.x),lerp(h13(i+float3(0,1,0)),h13(i+float3(1,1,0)),f.x),f.y),\n"
    "              lerp(lerp(h13(i+float3(0,0,1)),h13(i+float3(1,0,1)),f.x),lerp(h13(i+float3(0,1,1)),h13(i+float3(1,1,1)),f.x),f.y),f.z);}\n"
    "float fbm3(float3 p){float s=0.0,a=0.5;[unroll]for(int i=0;i<5;i++){s+=a*vn3(p);p=p*2.03+0.13;a*=0.5;}return s;}\n"
    "float4 PSMain(VSOut inp):SV_TARGET{\n"
    "  float2 uv=inp.ndc; uv.x*=iAspect;\n"
    "  float a=iTime*0.06;float3 ro=float3(0,0,-3.0);float3 rd=normalize(float3(uv,1.6));\n"
    "  float c=cos(a),s=sin(a);rd.xz=mul(rd.xz,float2x2(c,-s,s,c));\n"
    "  float3 acc=float3(0,0,0);float trans=1.0;float t=0.5;\n"
    "  [loop]for(int i=0;i<48;i++){float3 p=ro+rd*t;\n"
    "    float den=fbm3(p*0.9+float3(0,0,iTime*0.1))-0.52;den=saturate(den)*1.5;\n"
    "    if(den>0.001){float3 emit=0.5+0.5*cos(float3(0.0,1.5,2.5)+length(p)*0.6+iTime*0.1);\n"
    "      acc+=trans*emit*den*0.5;trans*=exp(-den*0.4);}\n"
    "    t+=0.16;if(trans<0.02||t>9.0)break;}\n"
    "  float3 col=acc+float3(0.02,0.01,0.04)*(1.0-trans);\n"
    "  col=pow(saturate(col),1.0/2.2); return float4(col,1.0);}\n";

static StoyState g_nebula;
static int nebula_init(ID3D11Device *d, ID3D11DeviceContext *c, int w, int h) {
    (void)c; (void)w; (void)h; return stoy_init(d, &g_nebula, kNebulaHLSL);
}
static void nebula_frame(ID3D11DeviceContext *c, double t, float a) { stoy_frame(c, &g_nebula, t, a); }
static void nebula_cleanup(void) { stoy_cleanup(&g_nebula); }

// ------------------------- DETAILED NEBULA scene ---------------------------
// Showcase-grade volumetric emission/absorption nebula. Two-component medium:
// glowing GAS (emits, colored by a temperature field: H-alpha red -> magenta ->
// reflection blue) and dark DUST (absorbs strongly, no emission -> silhouetted
// lanes). Three embedded stars light the surrounding gas from within (in-scatter
// approximation) and bloom through it. Front-to-back march with per-pixel dither
// to kill banding, a confining shell so empty space is skipped, real background
// starfield, ACES tonemap. All heavy noise is in the volume march (unavoidable
// for volumetrics) but octave-budgeted + shell-skipped + transmittance early-out.
static const char *kNebula2HLSL =
    AIO_STOY_HEADER
    "float h13(float3 p){p=frac(p*0.3183099+0.1);p*=17.0;return frac(p.x*p.y*p.z*(p.x+p.y+p.z));}\n"
    "float h21(float2 p){p=frac(p*float2(127.1,311.7));p+=dot(p,p+34.5);return frac(p.x*p.y);}\n"
    "float vn3(float3 p){float3 i=floor(p),f=frac(p);f=f*f*(3.0-2.0*f);\n"
    "  return lerp(lerp(lerp(h13(i),h13(i+float3(1,0,0)),f.x),lerp(h13(i+float3(0,1,0)),h13(i+float3(1,1,0)),f.x),f.y),\n"
    "              lerp(lerp(h13(i+float3(0,0,1)),h13(i+float3(1,0,1)),f.x),lerp(h13(i+float3(0,1,1)),h13(i+float3(1,1,1)),f.x),f.y),f.z);}\n"
    "float fbm5(float3 p){float s=0.0,a=0.5;[unroll]for(int i=0;i<4;i++){s+=a*vn3(p);p=p*2.02+0.15;a*=0.5;}return s;}\n"
    "float fbm3(float3 p){float s=0.0,a=0.5;[unroll]for(int i=0;i<3;i++){s+=a*vn3(p);p=p*2.05+0.27;a*=0.5;}return s;}\n"
    "float ridged4(float3 p){float s=0.0,a=0.5;[unroll]for(int i=0;i<3;i++){float n=1.0-abs(2.0*vn3(p)-1.0);s+=a*n*n;p=p*2.03+0.21;a*=0.5;}return s;}\n"
    "float3 starP(int i){if(i==0)return float3(1.8,0.8,-0.5);if(i==1)return float3(-2.1,-0.4,1.0);return float3(0.3,1.6,1.7);}\n"
    "float3 starC(int i){if(i==0)return float3(1.0,0.55,0.30);if(i==1)return float3(0.45,0.65,1.0);return float3(0.95,0.9,1.0);}\n"
    "void medium(float3 p,out float gas,out float dust,out float temp){gas=0.0;dust=0.0;temp=0.5;\n"
    "  float r=length(p);float shell=1.0-smoothstep(2.6,5.8,r);if(shell<=0.0)return;\n"  // confine to a region (skip empty space cheaply)
    "  float3 q=p+0.22*sin(p.yzx*0.55+iTime*0.04);\n"
    "  float base=fbm5(q*0.34+float3(0,0,iTime*0.015));temp=base;\n"  // big puffy structure + temperature field
    "  float fil=ridged4(q*0.72+3.1);\n"  // filaments / wisps
    "  float g=(base*0.60+fil*0.74)-0.62;gas=pow(saturate(g),1.35)*shell*3.0;\n"  // ridged filaments + contrast curve
    "  float dn=fbm3(q*0.55+11.0);dust=saturate(dn-0.50)*shell*4.2*smoothstep(0.0,0.30,gas+0.1);}\n"  // stronger / more dust lanes
    "float3 emitCol(float temp){float3 c=lerp(float3(1.0,0.22,0.34),float3(0.66,0.28,0.95),smoothstep(0.30,0.52,temp));\n"  // red -> magenta
    "  return lerp(c,float3(0.22,0.5,1.0),smoothstep(0.52,0.8,temp));}\n"  // -> reflection blue
    "float3 starLight(float3 p){float3 L=float3(0,0,0);[unroll]for(int i=0;i<3;i++){float3 d=p-starP(i);L+=starC(i)/(1.0+4.0*dot(d,d));}return L;}\n"  // gas lit from within
    "float3 bg(float3 rd){float3 col=float3(0.010,0.012,0.022);\n"  // deep space + background starfield
    "  float3 g=floor(rd*230.0);float hh=h13(g);float st=(hh>0.984)?pow((hh-0.984)/0.016,3.5):0.0;\n"
    "  col+=st*lerp(float3(0.7,0.8,1.0),float3(1.0,0.82,0.6),h13(g+1.7))*2.2;return col;}\n"
    "float4 PSMain(VSOut inp):SV_TARGET{float2 uv=inp.ndc;uv.x*=iAspect;\n"
    "  float ct=iTime*0.045;float3 ro=float3(sin(ct)*1.3,cos(ct*0.7)*0.7,-5.4);\n"  // slow drift around the cloud
    "  float3 fw=normalize(-ro),rt=normalize(cross(float3(0,1,0),fw)),up=cross(fw,rt);\n"
    "  float3 rd=normalize(uv.x*rt+uv.y*up+1.7*fw);\n"
    "  float3 acc=float3(0,0,0);float trans=1.0;\n"
    "  float jit=h21(uv*float2(813.0,477.0)+frac(iTime*0.7));float t=1.2+jit*0.2;\n"  // dither start -> no slice banding
    "  [loop]for(int i=0;i<62;i++){float3 p=ro+rd*t;float gas,dust,temp;medium(p,gas,dust,temp);\n"
    "    if(gas>0.002||dust>0.002){float3 lit=starLight(p);\n"
    "      float core=saturate(gas*0.55+dot(lit,float3(0.5,0.5,0.5))*1.3);\n"  // dense + star-lit = hot core
    "      float3 c=lerp(float3(0.26,0.5,1.0),float3(1.0,0.40,0.72),smoothstep(0.16,0.5,core));\n"  // blue edge -> pink
    "      c=lerp(c,float3(1.0,0.42,0.26),smoothstep(0.5,0.9,core));\n"  // -> hot red/orange core (H-alpha)
    "      c*=0.7+0.5*temp;\n"  // patch-to-patch variation
    "      float3 em=(c*0.6+lit*1.3)*gas*(1.0-saturate(dust*0.5));\n"  // dust carves dark lanes out of the glow
    "      acc+=trans*em*0.21;float ab=gas*0.28+dust*1.7;trans*=exp(-ab*0.205);}\n"  // dust absorbs hard (per-step scaled)
    "    t+=0.205;if(trans<0.02||t>13.5)break;}\n"
    "  float3 col=bg(rd)*trans+acc;\n"
    "  [unroll]for(int i=0;i<3;i++){float3 sp=starP(i);float pj=dot(sp-ro,rd);\n"  // embedded stars: core + bloom
    "    if(pj>0.0){float r=length(ro+rd*pj-sp);col+=starC(i)*(exp(-r*r*10.0)*3.0+exp(-r*7.0)*0.5)*trans;}}\n"
    "  col*=1.1;col=(col*(2.51*col+0.03))/(col*(2.43*col+0.59)+0.14);col=pow(saturate(col),1.0/2.2);return float4(col,1.0);}\n";  // ACES
static StoyState g_nebula2;
static int nebula2_init(ID3D11Device *d, ID3D11DeviceContext *c, int w, int h) {
    (void)c; (void)w; (void)h; return stoy_init(d, &g_nebula2, kNebula2HLSL);
}
static void nebula2_frame(ID3D11DeviceContext *c, double t, float a) { stoy_frame(c, &g_nebula2, t, a); }
static void nebula2_cleanup(void) { stoy_cleanup(&g_nebula2); }

// ----------------------------- SHOWCASE scene -------------------------------
// A full lit/shadowed/reflective scene: three animated SDF objects (a bouncing
// sphere, an orbiting sphere, a spinning rounded box) on a reflective checkered
// floor, with Phong lighting, soft ray-marched shadows, and a fresnel floor
// reflection (one bounce), under a slowly orbiting camera. Reflections + shadows
// fall out of ray-marching for free (extra rays) - no render targets needed.
static const char *kShowcaseHLSL =
    AIO_STOY_HEADER
    "float2 rot2(float2 v,float a){float s=sin(a),c=cos(a);return float2(v.x*c-v.y*s,v.x*s+v.y*c);}\n"
    "float sdSph(float3 p,float r){return length(p)-r;}\n"
    "float sdBox(float3 p,float3 b){float3 q=abs(p)-b;return length(max(q,0.0))+min(max(q.x,max(q.y,q.z)),0.0);}\n"
    "float2 mapS(float3 p){float t=iTime;\n"
    "  float2 res=float2(p.y+1.0,0.0);\n"
    "  float3 a=float3(sin(t*0.9)*1.6,abs(sin(t*1.6))*1.3-0.45,cos(t*0.7)*1.6);\n"
    "  float d=sdSph(p-a,0.5);if(d<res.x)res=float2(d,1.0);\n"
    "  float3 b=float3(cos(t*1.1)*2.2,sin(t*0.9)*0.4+0.1,sin(t*1.1)*2.2);\n"
    "  d=sdSph(p-b,0.4);if(d<res.x)res=float2(d,2.0);\n"
    "  float3 q=p;q.xz=rot2(q.xz,t*0.6);\n"
    "  d=sdBox(q,float3(0.45,0.45,0.45))-0.08;if(d<res.x)res=float2(d,3.0);\n"
    "  return res;}\n"
    "float3 nrm(float3 p){float2 e=float2(0.0015,0.0);\n"
    "  return normalize(float3(mapS(p+e.xyy).x-mapS(p-e.xyy).x,mapS(p+e.yxy).x-mapS(p-e.yxy).x,mapS(p+e.yyx).x-mapS(p-e.yyx).x));}\n"
    "float shadow(float3 ro,float3 rd){float res=1.0,t=0.04;\n"
    "  [loop]for(int i=0;i<36;i++){float h=mapS(ro+rd*t).x;if(h<0.001)return 0.0;res=min(res,12.0*h/t);t+=clamp(h,0.02,0.4);if(t>22.0)break;}return saturate(res);}\n"
    "float march(float3 ro,float3 rd,out float mid){float t=0.0;mid=-1.0;\n"
    "  [loop]for(int i=0;i<100;i++){float2 r=mapS(ro+rd*t);if(r.x<0.001){mid=r.y;return t;}t+=r.x;if(t>50.0)break;}return -1.0;}\n"
    "float3 matc(float mid,float3 p){if(mid<0.5){float c=fmod(floor(p.x)+floor(p.z),2.0);return lerp(float3(0.18,0.18,0.20),float3(0.55,0.55,0.58),c);}\n"
    "  if(mid<1.5)return float3(0.90,0.25,0.18);if(mid<2.5)return float3(0.20,0.55,0.92);return float3(0.95,0.78,0.20);}\n"
    "float3 sky(float3 rd){return lerp(float3(0.5,0.62,0.85),float3(0.12,0.16,0.30),saturate(rd.y*1.2+0.1));}\n"
    "float3 shade(float3 p,float3 rd,float mid){float3 n=nrm(p);float3 L=normalize(float3(4.0,6.5,3.0)-p);\n"
    "  float dif=saturate(dot(n,L));float sh=shadow(p+n*0.02,L);float3 base=matc(mid,p);\n"
    "  float3 H=normalize(L-rd);float spec=pow(saturate(dot(n,H)),48.0)*sh;\n"
    "  float3 amb=base*0.18*(0.5+0.5*n.y);return base*dif*sh+amb+spec*0.6;}\n"
    "float4 PSMain(VSOut inp):SV_TARGET{float2 uv=inp.ndc;uv.x*=iAspect;\n"
    "  float a=iTime*0.18;float3 ro=float3(sin(a)*5.0,2.6,cos(a)*5.0);float3 ta=float3(0,0.2,0);\n"
    "  float3 fw=normalize(ta-ro),rt=normalize(cross(float3(0,1,0),fw)),up=cross(fw,rt);\n"
    "  float3 rd=normalize(uv.x*rt+uv.y*up+1.8*fw);\n"
    "  float mid;float t=march(ro,rd,mid);float3 col;\n"
    "  if(t>0.0){float3 p=ro+rd*t;col=shade(p,rd,mid);\n"
    "    if(mid<0.5){float3 n=nrm(p);float3 r=reflect(rd,n);float mid2;float t2=march(p+n*0.03,r,mid2);\n"
    "      float3 refl=(t2>0.0)?shade(p+r*t2,r,mid2):sky(r);\n"
    "      float fres=0.04+0.5*pow(1.0-saturate(dot(n,-rd)),5.0);col=lerp(col,refl,saturate(fres*1.4));}\n"
    "    col=lerp(col,sky(rd),1.0-exp(-0.0009*t*t*t));\n"
    "  }else col=sky(rd);\n"
    "  col=pow(saturate(col),1.0/2.2);return float4(col,1.0);}\n";

static StoyState g_show;
static int show_init(ID3D11Device *d, ID3D11DeviceContext *c, int w, int h) {
    (void)c; (void)w; (void)h; return stoy_init(d, &g_show, kShowcaseHLSL);
}
static void show_frame(ID3D11DeviceContext *c, double t, float a) { stoy_frame(c, &g_show, t, a); }
static void show_cleanup(void) { stoy_cleanup(&g_show); }

// ------------------------------- SPACE scene --------------------------------
// A procedural planet (ocean/land/snow + a fresnel atmosphere rim-glow), three
// orbiting noise-displaced asteroids, and a chrome sphere that reflects the
// scene, sun-lit with soft shadows over a starfield + faint nebula. Reflections,
// shadows, lighting and moving (orbiting) objects, space-themed.
static const char *kSpaceHLSL =
    AIO_STOY_HEADER
    "float h31(float3 p){p=frac(p*0.3183099+0.1);p*=17.0;return frac(p.x*p.y*p.z*(p.x+p.y+p.z));}\n"
    "float n3(float3 p){float3 i=floor(p),f=frac(p);f=f*f*(3.0-2.0*f);\n"
    "  return lerp(lerp(lerp(h31(i),h31(i+float3(1,0,0)),f.x),lerp(h31(i+float3(0,1,0)),h31(i+float3(1,1,0)),f.x),f.y),\n"
    "              lerp(lerp(h31(i+float3(0,0,1)),h31(i+float3(1,0,1)),f.x),lerp(h31(i+float3(0,1,1)),h31(i+float3(1,1,1)),f.x),f.y),f.z);}\n"
    // 6-octave fbm - only ever evaluated at the hit point / background, never in the SDF.
    "float fbm(float3 p){float s=0.0,a=0.5;[unroll]for(int i=0;i<6;i++){s+=a*n3(p);p=p*2.03+0.1;a*=0.5;}return s;}\n"
    "float3 astP(int i){float t=iTime*0.25+i*2.094;float r=3.6+i*0.7;return float3(cos(t)*r,sin(t*0.6+i)*1.0,sin(t)*r);}\n"
    // SMOOTH spheres only -> fast marching; all realism is in the shading below.
    "float2 mapSp(float3 p){float2 res=float2(length(p)-2.0,0.0);\n"
    "  [unroll]for(int i=0;i<3;i++){float d=length(p-astP(i))-0.4;if(d<res.x)res=float2(d,1.0);}\n"
    "  float3 cp=float3(cos(iTime*0.4)*3.0,1.3,sin(iTime*0.4)*3.0);float d=length(p-cp)-0.55;if(d<res.x)res=float2(d,2.0);\n"
    "  return res;}\n"
    "float3 nrmSp(float3 p){float2 e=float2(0.004,0.0);return normalize(float3(mapSp(p+e.xyy).x-mapSp(p-e.xyy).x,mapSp(p+e.yxy).x-mapSp(p-e.yxy).x,mapSp(p+e.yyx).x-mapSp(p-e.yyx).x));}\n"
    "float shSp(float3 ro,float3 rd){float res=1.0,t=0.1;[loop]for(int i=0;i<22;i++){float h=mapSp(ro+rd*t).x;if(h<0.003)return 0.0;res=min(res,14.0*h/t);t+=clamp(h,0.06,0.8);if(t>11.0)break;}return saturate(res);}\n"
    "float marchSp(float3 ro,float3 rd,out float mid){float t=0.0;mid=-1.0;[loop]for(int i=0;i<90;i++){float2 r=mapSp(ro+rd*t);if(r.x<0.002){mid=r.y;return t;}t+=r.x;if(t>40.0)break;}return -1.0;}\n"
    "float3 sunDir(){return normalize(float3(0.85,0.32,-0.42));}\n"
    "float elev(float3 d){float e=fbm(d*3.1+11.0);return 0.5+(e-0.5)*1.4;}\n"
    "float3 biome(float h,float lat){float ice=smoothstep(0.60,0.80,lat);\n"
    "  float3 ocean=lerp(float3(0.01,0.04,0.16),float3(0.03,0.28,0.42),smoothstep(0.30,0.485,h));\n"
    "  float3 land=lerp(float3(0.62,0.57,0.40),float3(0.13,0.34,0.11),smoothstep(0.495,0.54,h));\n"
    "  land=lerp(land,float3(0.06,0.20,0.05),smoothstep(0.55,0.62,h));\n"
    "  land=lerp(land,float3(0.33,0.29,0.25),smoothstep(0.66,0.74,h));\n"
    "  land=lerp(land,float3(0.92,0.94,0.97),smoothstep(0.78,0.86,h));\n"
    "  float3 c=lerp(ocean,land,smoothstep(0.496,0.504,h));return lerp(c,float3(0.93,0.95,0.99),ice);}\n"
    "float clouds(float3 d){return smoothstep(0.52,0.74,fbm(d*3.4+float3(iTime*0.012,0.0,iTime*0.008)));}\n"
    "float3 surfCol(float3 p,float3 n,float3 rd,float3 L){float dif0=dot(n,L);float sh=shSp(p+n*0.04,L);\n"
    "  float3 d=normalize(p);float h=elev(d);float lat=abs(d.y);float isOcean=1.0-smoothstep(0.496,0.504,h);\n"
    "  float e=0.013;float3 gr=float3(elev(d+float3(e,0,0)),elev(d+float3(0,e,0)),elev(d+float3(0,0,e)))-h;\n"
    "  float3 tang=gr-n*dot(gr,n);float3 nn=normalize(n-tang*(1.0-isOcean)*7.0);\n"
    "  float dif=saturate(dot(nn,L));float3 base=biome(h,lat);\n"
    "  float coast=1.0-smoothstep(0.0,0.009,abs(h-0.5));base=lerp(base,float3(0.80,0.80,0.70),coast*0.45);\n"
    "  float cl=clouds(d);base=lerp(base,float3(1.0,1.0,1.0),cl*0.85)*(1.0-cl*0.45);\n"
    "  float3 col=base*(0.05+1.15*dif*sh);\n"
    "  float3 H=normalize(L-rd);float glint=pow(saturate(dot(nn,H)),250.0)*sh*isOcean*(1.0-cl);col+=float3(1.0,0.95,0.8)*glint*3.0;\n"
    "  float term=saturate(smoothstep(-0.3,0.1,dif0)-smoothstep(0.1,0.45,dif0));col+=float3(1.0,0.45,0.15)*term*0.30;\n"
    "  float fres=pow(1.0-saturate(dot(n,-rd)),3.0);col+=float3(0.30,0.55,1.0)*fres*saturate(dif0+0.2)*1.3;\n"
    "  float night=smoothstep(0.05,-0.18,dif0);float city=step(0.975,h31(floor(d*55.0)))*(1.0-isOcean)*(1.0-cl);\n"
    "  col+=float3(1.0,0.8,0.4)*city*night*1.6+float3(0.01,0.02,0.05)*night;return col;}\n"
    "float3 astCol(float3 p,float3 n,float3 rd,float3 L){float dif=saturate(dot(n,L));float sh=shSp(p+n*0.05,L);\n"
    "  float3 base=float3(0.28,0.25,0.22)*(0.45+0.7*fbm(p*5.0));float3 H=normalize(L-rd);float spec=pow(saturate(dot(n,H)),14.0)*sh;\n"
    "  return base*(0.04+1.1*dif*sh)+spec*0.25;}\n"
    "float3 bg(float3 ro,float3 rd,float3 L){float3 g=floor(rd*180.0);float hh=h31(g);float st=(hh>0.99)?pow((hh-0.99)/0.01,3.0):0.0;\n"
    "  float3 col=float3(0.008,0.007,0.018)+st*float3(0.9,0.95,1.0);\n"
    "  float sn=dot(rd,L);col+=float3(1.0,0.96,0.85)*(smoothstep(0.9994,0.9999,sn)*12.0+pow(saturate(sn),140.0)*0.7);\n"
    "  float tc=-dot(ro,rd);float3 cp=ro+rd*max(tc,0.0);float cd=length(cp);\n"
    "  float halo=smoothstep(2.55,2.02,cd)*smoothstep(1.98,2.05,cd);float lit=saturate(dot(normalize(cp),L)*0.6+0.4);\n"
    "  col+=float3(0.20,0.40,0.95)*halo*lit*1.4;return col;}\n"
    "float4 PSMain(VSOut inp):SV_TARGET{float2 uv=inp.ndc;uv.x*=iAspect;\n"
    "  float a=iTime*0.1;float3 ro=float3(sin(a)*6.5,1.5,cos(a)*6.5);\n"
    "  float3 fw=normalize(-ro),rt=normalize(cross(float3(0,1,0),fw)),up=cross(fw,rt);float3 rd=normalize(uv.x*rt+uv.y*up+1.8*fw);\n"
    "  float3 L=sunDir();float mid;float t=marchSp(ro,rd,mid);float3 col;\n"
    "  if(t>0.0){float3 p=ro+rd*t;float3 n=nrmSp(p);\n"
    "    if(mid<0.5)col=surfCol(p,n,rd,L);\n"
    "    else if(mid<1.5)col=astCol(p,n,rd,L);\n"
    "    else{float3 r=reflect(rd,n);float m2;float t2=marchSp(p+n*0.05,r,m2);float3 refl;\n"
    "      if(t2>0.0){float3 pr=p+r*t2;float3 nr=nrmSp(pr);refl=(m2<0.5)?surfCol(pr,nr,r,L):astCol(pr,nr,r,L);}else refl=bg(p,r,L);\n"
    "      float3 H=normalize(L-rd);float gl=pow(saturate(dot(n,H)),350.0)*6.0;col=refl*0.9+float3(1.0,0.96,0.85)*gl;}\n"
    "  }else col=bg(ro,rd,L);\n"
    "  col*=1.15;col=(col*(2.51*col+0.03))/(col*(2.43*col+0.59)+0.14);\n"
    "  col=pow(saturate(col),1.0/2.2);return float4(col,1.0);}\n";

static StoyState g_space;
static int space_init(ID3D11Device *d, ID3D11DeviceContext *c, int w, int h) {
    (void)c; (void)w; (void)h; return stoy_init(d, &g_space, kSpaceHLSL);
}
static void space_frame(ID3D11DeviceContext *c, double t, float a) { stoy_frame(c, &g_space, t, a); }
static void space_cleanup(void) { stoy_cleanup(&g_space); }

// ----------------------------- DESERT scene --------------------------------
// Photoreal-leaning dune sea at NIGHT (same recipe as the planet: cheap
// smooth-ish heightfield marched, ALL realism in the shading). Rolling dunes
// (directional ridges + a few value-noise octaves), cool moonlight + soft
// terrain shadows, fine wind ripples as normal-only detail at the hit point,
// night sky with stars + a craters moon, aerial haze. Camera glides over the sand.
static const char *kDesertHLSL =
    AIO_STOY_HEADER
    "float h21(float2 p){p=frac(p*float2(127.1,311.7));p+=dot(p,p+34.5);return frac(p.x*p.y);}\n"
    "float vn(float2 p){float2 i=floor(p),f=frac(p);f=f*f*(3.0-2.0*f);float a=h21(i),b=h21(i+float2(1,0)),c=h21(i+float2(0,1)),d=h21(i+float2(1,1));return lerp(lerp(a,b,f.x),lerp(c,d,f.x),f.y);}\n"
    "float dunes(float2 p){float h=sin(p.x*0.10+sin(p.y*0.055)*2.3)*1.8;h+=vn(p*0.07)*3.2;h+=vn(p*0.19)*0.9;h+=vn(p*0.46)*0.25;return h;}\n"  // cheap marched heightfield (no fbm-in-march blowup)
    "float3 moonDir(){return normalize(float3(0.25,0.5,1.0));}\n"  // moon ahead + high -> sits in the forward view
    "float marchT(float3 ro,float3 rd,out float tt){float lh=1.0,lt=0.1,t=0.1;[loop]for(int i=0;i<140;i++){float3 p=ro+rd*t;float h=p.y-dunes(p.xz);if(h<0.002*t){tt=lt+lh/(lh-h)*(t-lt);return tt;}lh=h;lt=t;t+=max(0.25,t*0.02);if(t>320.0)break;}tt=t;return -1.0;}\n"  // fixed-stride heightfield walk + linear refine
    "float3 nrmT(float3 p){float e=0.05+0.0012*length(p.xz);float h=dunes(p.xz);return normalize(float3(h-dunes(p.xz+float2(e,0.0)),e,h-dunes(p.xz+float2(0.0,e))));}\n"
    "float shT(float3 ro,float3 rd){float res=1.0,t=0.5;[loop]for(int i=0;i<28;i++){float3 p=ro+rd*t;float h=p.y-dunes(p.xz);if(h<0.002)return 0.0;res=min(res,13.0*h/t);t+=clamp(h,0.6,5.0);if(t>120.0)break;}return saturate(res);}\n"
    "float3 sky(float3 rd,float3 L){float h=saturate(rd.y);float3 zen=float3(0.010,0.020,0.055),hor=float3(0.06,0.09,0.16);\n"  // night gradient
    "  float3 col=lerp(hor,zen,pow(h,0.5));\n"
    "  float3 g=floor(rd*260.0);float hh=h21(g.xy+g.z*1.7);float star=(hh>0.992)?pow((hh-0.992)/0.008,8.0):0.0;\n"  // stars
    "  col+=star*float3(0.9,0.95,1.0)*saturate(rd.y*3.0)*1.7;\n"
    "  float md=distance(normalize(rd),L);float crat=0.80+0.20*vn(rd.xy*40.0+5.0);\n"  // moon (at light dir) + craters
    "  col=lerp(col,float3(1.0,0.98,0.92)*crat,smoothstep(0.15,0.135,md));\n"  // big bright moon disc
    "  col+=float3(0.6,0.7,0.95)*smoothstep(0.5,0.135,md)*0.7;return col;}\n"  // soft moon halo
    "float3 sandCol(float3 p,float3 n,float3 rd,float3 L){\n"
    "  float rip=sin((p.x*0.7+p.z*0.35)*3.0+vn(p.xz*0.5)*5.0);n=normalize(n+float3(rip,0.0,rip*0.4)*0.05);\n"  // wind ripples (normal-only)
    "  float dif=saturate(dot(n,L));float sh=shT(p+n*0.12,L);\n"
    "  float3 alb=lerp(float3(0.34,0.30,0.24),float3(0.44,0.39,0.31),vn(p.xz*0.04));alb*=0.92+0.08*vn(p.xz*1.8);\n"  // muted moonlit SAND (was reading as snow)
    "  float3 amb=float3(0.05,0.07,0.13);float3 moonlit=float3(0.5,0.58,0.82);\n"  // dim night-sky fill + cool (not white) moonlight
    "  float3 col=alb*(amb+0.95*dif*sh*moonlit);\n"
    "  float3 H=normalize(L-rd);col+=moonlit*pow(saturate(dot(n,H)),24.0)*sh*0.18;\n"  // cool sheen
    "  col+=float3(0.4,0.5,0.8)*pow(1.0-saturate(dot(n,-rd)),4.0)*0.10;return col;}\n"  // cool grazing rim
    "float4 PSMain(VSOut inp):SV_TARGET{float2 uv=inp.ndc;uv.x*=iAspect;float3 L=moonDir();\n"
    "  float cz=iTime*2.4;float cx=sin(cz*0.025)*5.0;float gh=dunes(float2(cx,cz));\n"  // glide forward, gentle sway, ride the dune tops
    "  float3 ro=float3(cx,gh+2.7,cz);float yaw=sin(iTime*0.05)*0.22;\n"
    "  float3 fw=normalize(float3(sin(yaw),-0.13,cos(yaw)));float3 rt=normalize(cross(float3(0,1,0),fw)),up=cross(fw,rt);\n"
    "  float3 rd=normalize(uv.x*rt+uv.y*up+1.6*fw);\n"
    "  float tt;float t=marchT(ro,rd,tt);float3 col;\n"
    "  if(t>0.0){float3 p=ro+rd*tt;float3 n=nrmT(p);col=sandCol(p,n,rd,L);\n"
    "    float fog=1.0-exp(-tt*0.0055);col=lerp(col,sky(rd,L),fog);}\n"  // aerial haze
    "  else col=sky(rd,L);\n"
    "  col*=0.95;col=(col*(2.51*col+0.03))/(col*(2.43*col+0.59)+0.14);col=pow(saturate(col),1.0/2.2);return float4(col,1.0);}\n";  // ACES
static StoyState g_desert;
static int desert_init(ID3D11Device *d, ID3D11DeviceContext *c, int w, int h) {
    (void)c; (void)w; (void)h; return stoy_init(d, &g_desert, kDesertHLSL);
}
static void desert_frame(ID3D11DeviceContext *c, double t, float a) { stoy_frame(c, &g_desert, t, a); }
static void desert_cleanup(void) { stoy_cleanup(&g_desert); }

// ----------------------------- CITYSCAPE scene ------------------------------
// A night Blade-Runner city: a domain-repeated grid of towers (hashed heights)
// with emissive window grids + neon, a WET REFLECTIVE STREET that mirrors the
// lights, volumetric night haze, and a camera gliding down the avenue. Reflections
// (wet road), shadows (towers occlude), lighting (windows + sky), moving (forward
// camera), city-themed.
static const char *kCityHLSL =
    AIO_STOY_HEADER
    "float h21(float2 p){p=frac(p*float2(127.1,311.7));p+=dot(p,p+34.5);return frac(p.x*p.y);}\n"
    "float h11(float n){return frac(sin(n)*43758.5453);}\n"
    "float n2(float2 p){float2 i=floor(p),f=frac(p);f=f*f*(3.0-2.0*f);float a=h21(i),b=h21(i+float2(1,0)),c=h21(i+float2(0,1)),d=h21(i+float2(1,1));return lerp(lerp(a,b,f.x),lerp(c,d,f.x),f.y);}\n"
    "float sdBox(float3 p,float3 b){float3 q=abs(p)-b;return length(max(q,0.0))+min(max(q.x,max(q.y,q.z)),0.0);}\n"
    "float sdCyl(float3 p,float h,float r){float2 d=float2(length(p.xz)-r,abs(p.y)-h);return min(max(d.x,d.y),0.0)+length(max(d,0.0));}\n"
    "float2 mapCity(float3 p){float ax=abs(p.x);float2 res=float2(p.y,0.0);\n"  // road = ground
    "  float sw=sdBox(float3(ax-5.4,p.y-0.07,0.0),float3(1.6,0.07,2000.0));if(sw<res.x)res=float2(sw,1.0);\n"  // sidewalk
    "  float side=(p.x>=0.0)?1.0:-1.0;float L=15.0;float k=floor(p.z/L+0.5);\n"  // distinct buildings: domain-repeat blocks along z, per side
    "  float sd=h11(k*1.93+side*57.1);float H=11.0+frac(sd*7.0)*30.0;float setb=6.2+frac(sd*13.0)*3.2;float wdep=12.0+frac(sd*5.0)*4.0;\n"  // hashed height/setback/depth
    "  float zc=k*L;float zh=L*0.5;float xc=side*(setb+wdep);\n"  // buildings TOUCH in z (no gap) -> nearest-block is exact, no sliver lines, cheap
    "  float bw=sdBox(float3(p.x-xc,p.y-H*0.5,p.z-zc),float3(wdep,H*0.5,zh));if(bw<res.x)res=float2(bw,2.0);\n"  // the building box
    "  if(frac(sd*3.0)>0.45){float tank=sdCyl(float3(p.x-(xc-side*wdep*0.4),p.y-(H+1.3),p.z-(zc+zh*0.35)),1.3,1.5);if(tank<res.x)res=float2(tank,6.0);}\n"  // rooftop water tank (NYC)
    "  if(frac(sd*9.0)>0.5){float ac=sdBox(float3(p.x-(xc+side*wdep*0.45),p.y-(H+0.5),p.z-(zc-zh*0.35)),float3(0.9,0.5,0.9));if(ac<res.x)res=float2(ac,6.0);}\n"  // rooftop AC unit
    "  float3 lp=float3(ax-5.3,p.y,fmod(p.z+6.0,12.0)-6.0);\n"  // street-lamp repeat every 12m, x=+/-5.3
    "  float pole=sdCyl(lp-float3(0.0,2.5,0.0),2.5,0.07);if(pole<res.x)res=float2(pole,3.0);\n"
    "  float head=length(lp-float3(0.0,5.1,0.0))-0.25;if(head<res.x)res=float2(head,4.0);\n"  // emissive lamp
    "  float lane=(p.x>0.0?1.0:-1.0);float3 cq=float3(ax-2.1,p.y-0.46,fmod(p.z-iTime*6.0+lane*9.0,18.0)-9.0);\n"  // yellow taxis (both lanes, moving)
    "  float body=sdBox(cq,float3(0.78,0.3,1.85))-0.08;\n"  // lower body
    "  float cab=sdBox(cq-float3(0.0,0.4,0.05),float3(0.64,0.28,1.0))-0.06;\n"  // cabin (set back, narrower)
    "  float carb=min(body,cab);\n"
    "  float2 wd2=float2(length(float2(cq.y+0.34,abs(cq.z)-1.25))-0.32,abs(abs(cq.x)-0.74)-0.13);\n"  // 4 wheels (axle along x)
    "  float wheel=min(max(wd2.x,wd2.y),0.0)+length(max(wd2,0.0));carb=min(carb,wheel);\n"
    "  if(carb<res.x)res=float2(carb,5.0);\n"
    "  return res;}\n"
    "float3 nrmCity(float3 p){float2 e=float2(0.008,0.0);return normalize(float3(mapCity(p+e.xyy).x-mapCity(p-e.xyy).x,mapCity(p+e.yxy).x-mapCity(p-e.yxy).x,mapCity(p+e.yyx).x-mapCity(p-e.yyx).x));}\n"
    "float marchCity(float3 ro,float3 rd,out float mid){float t=0.02;mid=-1.0;[loop]for(int i=0;i<180;i++){float2 r=mapCity(ro+rd*t);if(r.x<0.003*t+0.0018){mid=r.y;return t;}t+=r.x*0.92;if(t>160.0)break;}return -1.0;}\n"
    "float3 lampP(float3 p){float k=floor((p.z+6.0)/12.0+0.5);return float3((p.x>0.0?1.0:-1.0)*5.3,5.1,12.0*k-6.0);}\n"
    "float mapOcc(float3 p){float side=(p.x>=0.0)?1.0:-1.0;float L=15.0;float k=floor(p.z/L+0.5);\n"  // shadow occluders ONLY: buildings + ground (no lamp/taxi/props -> no ringing at the light, faster)
    "  float sd=h11(k*1.93+side*57.1);float H=11.0+frac(sd*7.0)*30.0;float setb=6.2+frac(sd*13.0)*3.2;float wdep=12.0+frac(sd*5.0)*4.0;\n"
    "  float bw=sdBox(float3(p.x-side*(setb+wdep),p.y-H*0.5,p.z-k*L),float3(wdep,H*0.5,L*0.5));return min(p.y,bw);}\n"
    "float shad(float3 ro,float3 rd,float mx){float res=1.0,t=0.12;[loop]for(int i=0;i<20;i++){float h=mapOcc(ro+rd*t);if(h<0.004)return 0.0;res=min(res,11.0*h/t);t+=clamp(h,0.1,0.6);if(t>mx)break;}return saturate(res);}\n"
    "float3 cityShade(float3 p,float3 n,float3 rd,float mid){\n"
    "  if(mid>3.5&&mid<4.5)return float3(1.0,0.78,0.48)*8.0;\n"  // lamp head emissive
    "  float3 amb=float3(0.018,0.022,0.038);\n"
    "  float3 lp=lampP(p);float3 ld=lp-p;float dist=length(ld);float3 L=ld/max(dist,0.01);\n"
    "  float atten=1.0/(1.0+0.12*dist+0.035*dist*dist);\n"
    "  float ndl=saturate(dot(n,L));float sh=shad(p+n*0.04,L,dist-0.4);\n"
    "  float3 lit=float3(1.0,0.74,0.42)*10.0*atten*ndl*sh;\n"
    "  if(mid>5.5){float3 base=float3(0.16,0.17,0.185);base*=(0.7+0.3*n2(p.xy*6.0+p.z));\n"  // rooftop props (water tank / AC) - dull metal
    "    float spec=pow(saturate(dot(reflect(-L,n),-rd)),16.0)*sh*atten*3.0;return base*(amb*2.0+lit)+spec;}\n"
    "  if(mid>4.5){float lane=(p.x>0.0?1.0:-1.0);float lz=fmod(p.z-iTime*6.0+lane*9.0,18.0)-9.0;float lxw=abs(p.x)-2.1;\n"  // TAXI
    "    float tire=step(p.y,0.34)*step(abs(abs(lxw)-0.74),0.22)*step(abs(abs(lz)-1.25),0.45);\n"  // black tires at wheel positions
    "    if(tire>0.5)return float3(0.02,0.02,0.024)*(amb*3.0+lit)+float3(0.2,0.2,0.22)*pow(saturate(dot(reflect(-L,n),-rd)),24.0)*sh*atten*2.0;\n"
    "    float3 body=float3(0.96,0.74,0.04);\n"  // cab yellow
    "    float win=step(0.7,p.y)*smoothstep(1.1,0.95,abs(lz))*smoothstep(0.72,0.62,abs(lxw));body=lerp(body,float3(0.02,0.03,0.045),win);\n"  // glass (cabin)
    "    float3 cem=float3(0,0,0);\n"
    "    cem+=float3(1.0,0.04,0.02)*step(1.7,lz)*step(abs(lxw),0.7)*step(0.24,p.y)*step(p.y,0.48)*4.0;\n"  // taillights
    "    cem+=float3(1.0,0.95,0.82)*step(lz,-1.7)*step(abs(lxw),0.7)*step(0.2,p.y)*step(p.y,0.44)*3.0;\n"  // headlights
    "    cem+=float3(1.0,0.7,0.1)*step(1.05,p.y)*smoothstep(0.4,0.2,abs(lz))*smoothstep(0.3,0.15,abs(lxw))*2.0;\n"  // roof medallion
    "    float spec=pow(saturate(dot(reflect(-L,n),-rd)),32.0)*sh*atten*8.0;\n"
    "    return body*(amb*3.0+lit)+float3(1.0,0.9,0.7)*spec+cem;}\n"
    "  if(mid<0.5){float cx=abs(p.x);float3 base=float3(0.022,0.022,0.028);\n"  // ROAD + markings + litter
    "    float center=(cx<0.14)?step(0.55,frac(p.z*0.3)):0.0;float side=smoothstep(0.07,0.0,abs(cx-3.6));\n"
    "    base+=float3(0.7,0.62,0.32)*saturate(center+side)*0.4;base*=(0.8+0.2*n2(p.xz*3.0));\n"
    "    float2 lc=floor(p.xz*0.7);if(h21(lc+7.3)>0.9){float2 lf=frac(p.xz*0.7)-0.5;\n"  // scattered paper litter
    "      float pap=smoothstep(0.34,0.12,length(lf*float2(1.0,1.7))+0.18*(n2(p.xz*9.0)-0.5));\n"
    "      base=lerp(base,float3(0.55,0.53,0.46)*(0.55+0.45*n2(p.xz*22.0)),pap*0.85);}\n"
    "    return base*(amb+lit);}\n"
    "  if(mid<1.5){float3 base=float3(0.085,0.085,0.095);\n"  // SIDEWALK + paving cracks
    "    float2 g=p.xz*1.1;float cr=smoothstep(0.05,0.0,abs(frac(g.x)-0.5))+smoothstep(0.05,0.0,abs(frac(g.y)-0.5));\n"
    "    base*=(1.0-0.55*saturate(cr));base*=(0.8+0.2*n2(p.xz*7.0));return base*(amb+lit);}\n"
    "  if(mid<2.5){\n"  // BUILDING
    "    if(n.y>0.5){float3 rb=float3(0.045,0.045,0.05)*(0.7+0.3*n2(p.xz*3.0));rb+=0.025*step(0.72,n2(p.xz*16.0));return rb*(amb+lit);}\n"  // dark gravel rooftop
    "    float fx=(p.x>0.0?p.z:-p.z);float2 wuv=float2(fx,p.y);float3 emit=float3(0,0,0);\n"  // (per-segment facade style)
    "    float bid=floor(fx*0.11);float bh=h11(bid);float bh2=h11(bid+0.5);float bh3=h11(bid+1.7);\n"
    "    float seam=smoothstep(0.04,0.0,abs(frac(fx*0.11)-0.5));float3 base;\n"
    "    float glass=0.0;\n"
    "    if(bh<0.4){float3 bc=lerp(float3(0.20,0.17,0.13),float3(0.30,0.26,0.19),bh2);\n"  // LIMESTONE ashlar
    "      float2 bp=wuv*float2(1.1,2.1);float row=floor(bp.y);bp.x+=0.5*step(1.0,fmod(row,2.0));\n"
    "      float2 cell=floor(bp);float2 bf=frac(bp);\n"
    "      float mortar=smoothstep(0.0,0.06,bf.x)*smoothstep(1.0,0.94,bf.x)*smoothstep(0.0,0.1,bf.y)*smoothstep(1.0,0.9,bf.y);\n"
    "      base=lerp(float3(0.10,0.09,0.08),bc*(0.8+0.35*h21(cell)),mortar);}\n"
    "    else if(bh<0.72){float3 cc=lerp(float3(0.03,0.05,0.08),float3(0.05,0.09,0.13),bh2);\n"  // BLUE-GLASS curtain wall
    "      float2 gp=wuv*float2(1.6,1.4);float2 gf=frac(gp);\n"
    "      float mull=step(0.92,gf.x)+step(0.9,gf.y);base=cc+float3(0.04,0.05,0.06)*saturate(mull);\n"  // mullion grid
    "      base+=float3(0.02,0.03,0.05)*n2(wuv*0.7);glass=1.0;}\n"  // faint sky/glow in glass
    "    else{float3 pc=lerp(float3(0.14,0.13,0.12),float3(0.20,0.19,0.18),bh2);base=pc*(0.85+0.18*n2(wuv*2.2));\n"  // CLASSIC STONE
    "      base*=(1.0-0.18*smoothstep(0.04,0.0,abs(frac(p.y*0.5)-0.5)));}\n"  // cornice courses
    "    base*=(1.0-0.5*seam);\n"
    "    base*=(1.0-n2(float2(fx*3.0,5.0))*saturate(1.0-p.y/26.0)*0.4);\n"  // weather streaks
    "    base*=(1.0-0.4*smoothstep(0.04,0.0,abs(n2(wuv*4.0+bid)*2.0-1.0)));\n"  // random cracks
    "    if(p.y<7.0&&bh3>0.5){float2 gc=floor(wuv*float2(0.2,0.28)+bid);float gg=h11(dot(gc,float2(5.0,9.0)));\n"  // graffiti tag (strokes+drips)
    "      if(gg>0.72){float2 gf=frac(wuv*float2(0.2,0.28)+bid)-float2(0.5,0.4);\n"
    "        float s1=smoothstep(0.09,0.035,abs(gf.x+0.18*sin(gf.y*9.0+gg*20.0)));\n"
    "        float s2=smoothstep(0.09,0.035,abs(gf.x-0.22+0.15*cos(gf.y*7.0+gg*8.0)));\n"
    "        float tag=(s1+s2)*step(abs(gf.y),0.3);\n"
    "        float drip=smoothstep(0.04,0.0,abs(gf.x-0.2+0.4))*step(gf.y,0.0)*smoothstep(-0.4,0.0,gf.y)*0.5;\n"
    "        float3 gcol=0.55+0.45*cos(float3(0.0,2.1,4.2)+gg*40.0);base=lerp(base,gcol*0.7,saturate(tag+drip));}}\n"
    "    if(p.y>2.6){float wd=0.40+0.20*bh;float2 g=floor(float2(fx*wd,p.y*0.40));float2 f=frac(float2(fx*wd,p.y*0.40));\n"  // windows (per-building density)
    "      float winrect=step(0.12,f.x)*step(f.x,0.88)*step(0.12,f.y)*step(f.y,0.88);\n"  // window opening (frame+glass)
    "      float mull=step(0.46,f.x)*step(f.x,0.54)+step(0.46,f.y)*step(f.y,0.54);\n"  // mullion cross
    "      float pane=step(0.18,f.x)*step(f.x,0.82)*step(0.20,f.y)*step(f.y,0.84)*(1.0-saturate(mull));\n"  // glass minus bars
    "      float frame=saturate(winrect-pane);\n"  // dark frame ring + bars
    "      float rnd=h11(dot(g,float2(3.0,9.0)));float onw=step(lerp(0.52,0.30,glass),h11(dot(g,float2(11.0,7.0))));\n"  // lit?
    "      float3 warm=lerp(float3(1.0,0.62,0.24),float3(1.0,0.84,0.56),rnd);\n"  // interior warm light
    "      float3 cool=lerp(float3(0.10,0.16,0.28),float3(0.20,0.30,0.46),rnd);\n"  // unlit = dark cool glass
    "      float curtm=step(0.5,h11(dot(g,float2(7.0,13.0))))*smoothstep(0.86,0.40+0.4*rnd,f.y);\n"  // curtain drawn from top
    "      float3 inside=lerp(warm,warm*0.5+float3(0.06,0.05,0.04),curtm*0.85);\n"
    "      float sil=step(0.82,h11(dot(g,float2(5.0,17.0))))*step(abs(f.x-0.5),0.15)*step(0.2,f.y)*step(f.y,0.6);\n"  // occupant silhouette
    "      inside=lerp(inside,float3(0.02,0.015,0.02),sil*(1.0-curtm));\n"
    "      base=lerp(base,float3(0.045,0.045,0.055),frame);\n"  // dark window frame + mullions
    "      base=lerp(base,cool,pane*(1.0-onw));\n"  // unlit panes = dark glass
    "      emit=inside*pane*onw*lerp(1.7,2.5,glass);\n"  // lit panes glow
    "      if(bh3>0.86&&p.y>3.2&&p.y<5.8){float2 bb=frac(float2(fx*0.42,p.y*0.5));\n"  // NEON SIGN (rare, smaller, bordered)
    "        float panel=step(0.1,bb.x)*step(bb.x,0.9)*step(0.18,bb.y)*step(bb.y,0.82);\n"
    "        float border=panel-step(0.16,bb.x)*step(bb.x,0.84)*step(0.26,bb.y)*step(bb.y,0.74);\n"  // tube outline
    "        float txt=step(0.55,frac(bb.x*8.0+sin(bb.y*16.0+bid*3.0)))*step(0.34,bb.y)*step(bb.y,0.66);\n"  // faux lettering
    "        float3 ncol=0.65+0.35*cos(float3(0.0,2.1,4.2)+bid*4.3);\n"
    "        emit=lerp(emit,ncol*3.2,saturate(border+txt)*panel);}}\n"
    "    else{float lx=frac(fx*0.11);float dw=0.10+0.05*bh2;\n"  // DOOR per building (centered, unique color, optional window)
    "      float door=smoothstep(0.5-dw,0.5-dw+0.02,lx)*smoothstep(0.5+dw,0.5+dw-0.02,lx)*smoothstep(0.12,0.15,p.y)*smoothstep(2.1,2.05,p.y);\n"
    "      float outer=smoothstep(0.5-dw-0.03,0.5-dw-0.01,lx)*smoothstep(0.5+dw+0.03,0.5+dw+0.01,lx)*smoothstep(0.08,0.11,p.y)*smoothstep(2.2,2.16,p.y);\n"
    "      float3 dcol=0.10+0.20*frac(float3(bh2*5.0,bh2*11.0,bh2*17.0));\n"
    "      base=lerp(base,dcol,door);base=lerp(base,float3(0.14,0.10,0.07),saturate(outer-door));\n"
    "      float dwin=step(1.55,p.y)*step(p.y,1.95)*step(0.5-dw*0.6,lx)*step(lx,0.5+dw*0.6)*step(0.5,bh3);emit+=float3(0.95,0.88,0.62)*dwin*0.5;\n"  // lit transom on some doors
    "      float sgn=step(0.87,frac(fx*0.12+bid))*step(2.3,p.y)*step(p.y,2.85);emit+=lerp(float3(1.0,0.25,0.2),float3(0.25,0.6,1.0),bh)*sgn*2.2;}\n"
    "    return base*(amb+lit)+emit;}\n"
    "  return float3(0.04,0.04,0.045)*(amb+lit*0.6);}\n"  // lamp pole (dark metal)
    "float3 sky(float3 rd){float3 col=float3(0.012,0.016,0.034)+float3(0.02,0.02,0.05)*pow(saturate(rd.y+0.2),2.0);\n"
    "  float2 su=rd.xz/(abs(rd.y)+0.55);float2 sc=floor(su*55.0);float sh=h21(sc);\n"  // stars
    "  float star=step(0.984,sh)*pow(h21(sc+3.1),16.0)*saturate(rd.y*4.0);col+=star*float3(0.9,0.95,1.0)*2.2;\n"
    "  float3 mdir=normalize(float3(0.4,0.55,1.0));float md=distance(normalize(rd),mdir);\n"  // moon + craters + glow
    "  float crat=0.65+0.35*n2(rd.xy*38.0+5.0);col+=smoothstep(0.075,0.06,md)*float3(0.92,0.92,0.84)*crat;\n"
    "  col+=smoothstep(0.3,0.06,md)*float3(0.12,0.14,0.2)*0.6;\n"
    "  float prof=0.015+h21(floor(su*7.0))*0.05+h21(floor(su*23.0))*0.02;\n"  // distant skyline silhouette
    "  float sil=smoothstep(prof+0.004,prof-0.004,rd.y)*step(0.0,rd.y);col=lerp(col,float3(0.018,0.022,0.045),sil*0.9);\n"
    "  return col;}\n"
    "float4 PSMain(VSOut inp):SV_TARGET{float2 uv=inp.ndc;uv.x*=iAspect;\n"
    "  float3 ro=float3(sin(iTime*0.4)*0.4,1.7+sin(iTime*1.7)*0.04,iTime*1.7);\n"  // walk down the street (eye height + bob)
    "  float3 ta=ro+float3(sin(iTime*0.2)*0.25,-0.04,1.0);\n"
    "  float3 fw=normalize(ta-ro),rt=normalize(cross(float3(0,1,0),fw)),up=cross(fw,rt);float3 rd=normalize(uv.x*rt+uv.y*up+1.7*fw);\n"
    "  float mid;float t=marchCity(ro,rd,mid);float3 col;\n"
    "  if(t>0.0){float3 p=ro+rd*t;float3 n=nrmCity(p);col=cityShade(p,n,rd,mid);\n"
    "    if(mid<0.5){float pud=n2(p.xz*0.45)*0.6+n2(p.xz*1.1+9.0)*0.4;float wet=smoothstep(0.52,0.66,pud);\n"  // distinct random puddles
    "      float3 rn=n;rn.xz+=0.045*wet*(float2(n2(p.xz*8.0+iTime*0.6),n2(p.xz*8.0+5.0+iTime*0.6))-0.5);rn=normalize(rn);\n"  // ripples only in water
    "      float3 r=reflect(rd,rn);float m2;float t2=marchCity(p+n*0.03,r,m2);\n"
    "      float3 refl=(t2>0.0)?cityShade(p+r*t2,nrmCity(p+r*t2),r,m2):sky(r);\n"
    "      float fres=0.02+0.98*pow(1.0-saturate(dot(n,-rd)),4.0);col=lerp(col,refl,fres*wet*0.95);}\n"  // only puddles mirror; dry asphalt matte
    "    float3 fogc=float3(0.025,0.035,0.075);col=lerp(col,fogc+sky(rd)*0.4,1.0-exp(-0.02*t));}\n"  // denser deep-blue haze (neon glows through)
    "  else col=sky(rd);\n"
    "  float2 ruv=float2(uv.x,inp.ndc.y);ruv.x+=ruv.y*0.12;\n"  // STYLIZED: animated rain streaks (slight wind slant)
    "  [unroll]for(int ri=0;ri<3;ri++){float2 q=ruv*float2(80.0,10.0)+float2(ri*37.0,iTime*(20.0+ri*10.0));\n"  // +iTime => falls DOWN
    "    float2 ci=floor(q);float2 cf=frac(q);\n"
    "    float st=smoothstep(0.45,0.0,abs(cf.x-0.5))*smoothstep(0.7,0.05,cf.y)*step(0.93,h21(ci+ri*7.0));\n"
    "    col+=st*0.13*float3(0.65,0.78,1.0);}\n"
    "  float lum=dot(col,float3(0.299,0.587,0.114));col=lerp(float3(lum,lum,lum),col,1.28);\n"  // saturation boost
    "  col=lerp(col,col*float3(0.78,0.93,1.25),saturate(0.35-lum)*1.1);\n"  // teal/blue shadows
    "  col=lerp(col,col*float3(1.16,1.02,0.82),saturate(lum-0.45)*0.6);\n"  // warm highlights
    "  col=col/(col+0.62);\n"  // reinhard tonemap
    "  float vig=smoothstep(1.55,0.45,length(inp.ndc));col*=lerp(0.5,1.0,vig);\n"  // cinematic vignette
    "  col=pow(saturate(col),1.0/2.2);return float4(col,1.0);}\n";

static StoyState g_city;
static int city_init(ID3D11Device *d, ID3D11DeviceContext *c, int w, int h) {
    (void)c; (void)w; (void)h; return stoy_init(d, &g_city, kCityHLSL);
}
static void city_frame(ID3D11DeviceContext *c, double t, float a) { stoy_frame(c, &g_city, t, a); }
static void city_cleanup(void) { stoy_cleanup(&g_city); }

// ========================= GEOMETRY-SHADER scene ===========================
// A mesh exploder: the geometry shader receives each triangle, computes its face
// normal, pushes the whole triangle outward along that normal by a time-varying
// amount, flat-shades it (diffuse + specular from the face normal) and emits it.
// This is the only scene that exercises the geometry-shader STAGE (DXVK implements
// GS on top of Vulkan; on Turnip/Adreno it is emulated, so this doubles as a GS
// capability + perf probe). Source mesh = a procedurally built UV-sphere triangle
// list. CULL_NONE so exploded shards render from both sides.
static const char *kGSHLSL =
    "cbuffer CB : register(b0) { row_major float4x4 world; row_major float4x4 viewProj; float4 misc; };\n"
    "struct VSOut { float3 wpos : TEXCOORD0; };\n"
    "VSOut VSMain(float3 pos : POSITION) { VSOut o; o.wpos = mul(float4(pos,1.0), world).xyz; return o; }\n"
    "struct GSOut { float4 pos : SV_POSITION; float3 col : COLOR; };\n"
    "[maxvertexcount(3)]\n"
    "void GSMain(triangle VSOut i[3], inout TriangleStream<GSOut> stream) {\n"
    "  float3 n = normalize(cross(i[1].wpos - i[0].wpos, i[2].wpos - i[0].wpos));\n"
    "  float3 L = normalize(float3(0.5,0.8,0.6));\n"
    "  float3 base = 0.5 + 0.5*cos(float3(0.0,2.0,4.0) + misc.y*0.3);\n"
    "  float dif = saturate(dot(n,L));\n"
    "  [unroll] for (int k=0;k<3;k++){\n"
    "    GSOut o; float3 wp = i[k].wpos + n*misc.x;\n"
    "    o.pos = mul(float4(wp,1.0), viewProj);\n"
    "    float3 V = normalize(float3(0.0,0.0,7.0) - wp); float3 H = normalize(L+V);\n"
    "    float spec = pow(saturate(dot(n,H)), 40.0);\n"
    "    o.col = base*(0.25 + dif) + spec*0.6; stream.Append(o);\n"
    "  }\n"
    "}\n"
    "float4 PSMain(GSOut i) : SV_TARGET { return float4(i.col, 1.0); }\n";

typedef struct {
    float pos[3];
} PosVtx;

typedef struct {
    float world[16];
    float viewProj[16];
    float misc[4];
} GSCB;

static struct {
    ID3D11VertexShader *vs;
    ID3D11GeometryShader *gs;
    ID3D11PixelShader *ps;
    ID3D11InputLayout *layout;
    ID3D11Buffer *vbo, *cbo;
    ID3D11RasterizerState *rs;
    int vcount;
} g_gs;

static int gs_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    (void)ctx;
    (void)w;
    (void)h;
    ID3DBlob *vsb = compile_hlsl(kGSHLSL, "VSMain", "vs_4_0");
    ID3DBlob *gsb = compile_hlsl(kGSHLSL, "GSMain", "gs_4_0");
    ID3DBlob *psb = compile_hlsl(kGSHLSL, "PSMain", "ps_4_0");
    if (!vsb || !gsb || !psb) return 1;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &g_gs.vs);
    HRESULT hg = ID3D11Device_CreateGeometryShader(dev, ID3D10Blob_GetBufferPointer(gsb),
                                                   ID3D10Blob_GetBufferSize(gsb), NULL, &g_gs.gs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &g_gs.ps);
    D3D11_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    ID3D11Device_CreateInputLayout(dev, il, 1, ID3D10Blob_GetBufferPointer(vsb),
                                   ID3D10Blob_GetBufferSize(vsb), &g_gs.layout);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(gsb);
    ID3D10Blob_Release(psb);
    if (FAILED(hg) || !g_gs.gs) {
        fail_box_hr("Geometry shaders (gs_4_0) are not available on this Direct3D 11 device.", hg);
        return 1;
    }

    // Build a UV-sphere triangle list (positions only; the GS derives face normals).
    const int rings = 16, sectors = 32;
    const int vc = rings * sectors * 6;
    PosVtx *verts = (PosVtx *)malloc((size_t)vc * sizeof(PosVtx));
    if (!verts) return 1;
    int n = 0;
    for (int ri = 0; ri < rings; ri++) {
        float t0 = (float)ri / rings * 3.14159265f;
        float t1 = (float)(ri + 1) / rings * 3.14159265f;
        for (int si = 0; si < sectors; si++) {
            float p0 = (float)si / sectors * 6.2831853f;
            float p1 = (float)(si + 1) / sectors * 6.2831853f;
#define AIO_SP(th, ph, dst) \
    do { (dst)[0] = sinf(th) * cosf(ph); (dst)[1] = cosf(th); (dst)[2] = sinf(th) * sinf(ph); } while (0)
            float a[3], b[3], c[3], d[3];
            AIO_SP(t0, p0, a);
            AIO_SP(t1, p0, b);
            AIO_SP(t1, p1, c);
            AIO_SP(t0, p1, d);
#undef AIO_SP
            memcpy(verts[n++].pos, a, 12);
            memcpy(verts[n++].pos, b, 12);
            memcpy(verts[n++].pos, c, 12);
            memcpy(verts[n++].pos, a, 12);
            memcpy(verts[n++].pos, c, 12);
            memcpy(verts[n++].pos, d, 12);
        }
    }
    g_gs.vcount = n;
    D3D11_BUFFER_DESC vbd;
    memset(&vbd, 0, sizeof(vbd));
    vbd.ByteWidth = (UINT)(n * sizeof(PosVtx));
    vbd.Usage = D3D11_USAGE_IMMUTABLE;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sr;
    memset(&sr, 0, sizeof(sr));
    sr.pSysMem = verts;
    ID3D11Device_CreateBuffer(dev, &vbd, &sr, &g_gs.vbo);
    free(verts);

    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.ByteWidth = sizeof(GSCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_gs.cbo);

    D3D11_RASTERIZER_DESC rd;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;  // shards seen from behind must still render
    rd.DepthClipEnable = TRUE;
    ID3D11Device_CreateRasterizerState(dev, &rd, &g_gs.rs);
    return (g_gs.vs && g_gs.gs && g_gs.ps && g_gs.layout && g_gs.vbo && g_gs.cbo && g_gs.rs) ? 0 : 1;
}

static void gs_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    Mat4 world = mat_rotate(0.3f, 1.0f, 0.2f, (float)t * 0.6f);
    Mat4 viewProj = mat_mul(mat_translate(0.0f, 0.0f, -7.0f),
                            mat_perspective(0.6f, aspect, 0.1f, 100.0f));
    float explode = (sinf((float)t * 1.2f) * 0.5f + 0.5f) * 1.8f;
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_gs.cbo, 0,
                                          D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        GSCB *cb = (GSCB *)m.pData;
        memcpy(cb->world, world.m, sizeof(world.m));
        memcpy(cb->viewProj, viewProj.m, sizeof(viewProj.m));
        cb->misc[0] = explode;
        cb->misc[1] = (float)t;
        cb->misc[2] = cb->misc[3] = 0.0f;
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_gs.cbo, 0);
    }
    UINT stride = sizeof(PosVtx), offset = 0;
    ID3D11DeviceContext_RSSetState(ctx, g_gs.rs);
    ID3D11DeviceContext_IASetInputLayout(ctx, g_gs.layout);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &g_gs.vbo, &stride, &offset);
    ID3D11DeviceContext_VSSetShader(ctx, g_gs.vs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &g_gs.cbo);
    ID3D11DeviceContext_GSSetShader(ctx, g_gs.gs, NULL, 0);
    ID3D11DeviceContext_GSSetConstantBuffers(ctx, 0, 1, &g_gs.cbo);
    ID3D11DeviceContext_PSSetShader(ctx, g_gs.ps, NULL, 0);
    ID3D11DeviceContext_Draw(ctx, (UINT)g_gs.vcount, 0);
    ID3D11DeviceContext_GSSetShader(ctx, NULL, NULL, 0);  // unbind GS after the draw
}

static void gs_cleanup(void) {
    if (g_gs.rs) ID3D11RasterizerState_Release(g_gs.rs);
    if (g_gs.cbo) ID3D11Buffer_Release(g_gs.cbo);
    if (g_gs.vbo) ID3D11Buffer_Release(g_gs.vbo);
    if (g_gs.layout) ID3D11InputLayout_Release(g_gs.layout);
    if (g_gs.ps) ID3D11PixelShader_Release(g_gs.ps);
    if (g_gs.gs) ID3D11GeometryShader_Release(g_gs.gs);
    if (g_gs.vs) ID3D11VertexShader_Release(g_gs.vs);
    memset(&g_gs, 0, sizeof(g_gs));
}

// Shared 144-byte constant buffer for the lit PN scenes: an MVP matrix, a second
// matrix (world for cel, world-view for matcap), and a spare float4.
typedef struct {
    float mvp[16];
    float m2[16];
    float v4[4];
} PNCB;

// Creates the POSITION+NORMAL input layout from a VS blob (offsets 0 and 12).
static void make_pn_layout(ID3D11Device *dev, ID3DBlob *vsb, ID3D11InputLayout **out) {
    D3D11_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    ID3D11Device_CreateInputLayout(dev, il, 2, ID3D10Blob_GetBufferPointer(vsb),
                                   ID3D10Blob_GetBufferSize(vsb), out);
}

// Creates a CULL_NONE solid rasterizer state (shared default for the lit scenes).
static void make_cullnone_rs(ID3D11Device *dev, ID3D11RasterizerState **out) {
    D3D11_RASTERIZER_DESC rd;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    ID3D11Device_CreateRasterizerState(dev, &rd, out);
}

// ============================== CEL-SHADING scene ===========================
// Toon shading: the diffuse term dot(N,L) is quantised into a few flat bands and
// a dark silhouette outline is drawn where the surface turns away from the camera.
// A classic non-photoreal look; tests banded lighting + a rim/outline test. Mesh
// = a torus (the bands read clearly on its curvature).
static const char *kCelHLSL =
    "cbuffer CB : register(b0){ row_major float4x4 mvp; row_major float4x4 world; float4 eye; };\n"
    "struct VSIn{ float3 pos:POSITION; float3 nrm:NORMAL; };\n"
    "struct VSOut{ float4 pos:SV_POSITION; float3 wn:TEXCOORD0; float3 wp:TEXCOORD1; };\n"
    "VSOut VSMain(VSIn i){ VSOut o; o.pos=mul(float4(i.pos,1.0),mvp);\n"
    "  o.wn=mul(float4(i.nrm,0.0),world).xyz; o.wp=mul(float4(i.pos,1.0),world).xyz; return o; }\n"
    "float4 PSMain(VSOut i):SV_TARGET{\n"
    "  float3 N=normalize(i.wn); float3 L=normalize(float3(0.6,0.8,0.5));\n"
    "  float d=saturate(dot(N,L));\n"
    "  float3 c1=float3(0.10,0.16,0.40), c2=float3(0.16,0.42,0.80);\n"
    "  float3 c3=float3(0.45,0.72,0.95), c4=float3(0.92,0.97,1.0);\n"
    "  float3 col = d<0.25?c1 : (d<0.5?c2 : (d<0.78?c3 : c4));\n"
    "  float3 V=normalize(eye.xyz - i.wp);\n"
    "  if (dot(N,V) < 0.3) col=float3(0.02,0.02,0.05);\n"
    "  return float4(col,1.0);\n"
    "}\n";

static struct {
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11InputLayout *layout;
    ID3D11Buffer *vbo, *cbo;
    ID3D11RasterizerState *rs;
    int vcount;
} g_cel;

static int cel_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    (void)ctx;
    (void)w;
    (void)h;
    ID3DBlob *vsb = compile_hlsl(kCelHLSL, "VSMain", "vs_4_0");
    ID3DBlob *psb = compile_hlsl(kCelHLSL, "PSMain", "ps_4_0");
    if (!vsb || !psb) return 1;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &g_cel.vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &g_cel.ps);
    make_pn_layout(dev, vsb, &g_cel.layout);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);

    const int nring = 48, nside = 24;
    int vc = nring * nside * 6;
    PNVertex *verts = (PNVertex *)malloc((size_t)vc * sizeof(PNVertex));
    if (!verts) return 1;
    g_cel.vcount = build_torus_pn(verts, nring, nside, 1.15f, 0.45f);
    D3D11_BUFFER_DESC vbd;
    memset(&vbd, 0, sizeof(vbd));
    vbd.ByteWidth = (UINT)(g_cel.vcount * sizeof(PNVertex));
    vbd.Usage = D3D11_USAGE_IMMUTABLE;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sr;
    memset(&sr, 0, sizeof(sr));
    sr.pSysMem = verts;
    ID3D11Device_CreateBuffer(dev, &vbd, &sr, &g_cel.vbo);
    free(verts);

    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.ByteWidth = sizeof(PNCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_cel.cbo);
    make_cullnone_rs(dev, &g_cel.rs);
    return (g_cel.vs && g_cel.ps && g_cel.layout && g_cel.vbo && g_cel.cbo && g_cel.rs) ? 0 : 1;
}

static void cel_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    Mat4 world = mat_rotate(0.4f, 1.0f, 0.25f, (float)t * 0.6f);
    Mat4 mvp = mat_mul(mat_mul(world, mat_translate(0.0f, 0.0f, -4.0f)),
                       mat_perspective(0.7f, aspect, 0.1f, 100.0f));
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_cel.cbo, 0,
                                          D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        PNCB *cb = (PNCB *)m.pData;
        memcpy(cb->mvp, mvp.m, sizeof(mvp.m));
        memcpy(cb->m2, world.m, sizeof(world.m));
        cb->v4[0] = 0.0f;
        cb->v4[1] = 0.0f;
        cb->v4[2] = 4.0f;  // eye at +z (camera pulled back via -z translate)
        cb->v4[3] = 0.0f;
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_cel.cbo, 0);
    }
    UINT stride = sizeof(PNVertex), offset = 0;
    ID3D11DeviceContext_RSSetState(ctx, g_cel.rs);
    ID3D11DeviceContext_IASetInputLayout(ctx, g_cel.layout);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &g_cel.vbo, &stride, &offset);
    ID3D11DeviceContext_VSSetShader(ctx, g_cel.vs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &g_cel.cbo);
    ID3D11DeviceContext_PSSetShader(ctx, g_cel.ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &g_cel.cbo);
    ID3D11DeviceContext_Draw(ctx, (UINT)g_cel.vcount, 0);
}

static void cel_cleanup(void) {
    if (g_cel.rs) ID3D11RasterizerState_Release(g_cel.rs);
    if (g_cel.cbo) ID3D11Buffer_Release(g_cel.cbo);
    if (g_cel.vbo) ID3D11Buffer_Release(g_cel.vbo);
    if (g_cel.layout) ID3D11InputLayout_Release(g_cel.layout);
    if (g_cel.ps) ID3D11PixelShader_Release(g_cel.ps);
    if (g_cel.vs) ID3D11VertexShader_Release(g_cel.vs);
    memset(&g_cel, 0, sizeof(g_cel));
}

// ============================ MATCAP / ENV-MAP scene ========================
// Material-capture (matcap) shading: the view-space surface normal indexes a
// lit-sphere image to fake reflections/lighting that stay locked to the camera.
// Here the matcap is generated PROCEDURALLY in the shader (a chrome-ball look:
// bright centre, an offset specular hotspot, a rim) so there is NO texture asset.
// Mesh = a sphere; as it spins the matcap gives a reflective-metal illusion.
static const char *kMatcapHLSL =
    "cbuffer CB : register(b0){ row_major float4x4 mvp; row_major float4x4 worldView; float4 pad; };\n"
    "struct VSIn{ float3 pos:POSITION; float3 nrm:NORMAL; };\n"
    "struct VSOut{ float4 pos:SV_POSITION; float3 vn:TEXCOORD0; };\n"
    "VSOut VSMain(VSIn i){ VSOut o; o.pos=mul(float4(i.pos,1.0),mvp);\n"
    "  o.vn=normalize(mul(float4(i.nrm,0.0),worldView).xyz); return o; }\n"
    "float3 matcap(float2 n){ float r=length(n);\n"
    "  float3 base=lerp(float3(0.75,0.82,0.95), float3(0.12,0.16,0.26), saturate(r));\n"
    "  float2 hp=n-float2(0.32,0.42); float spec=exp(-dot(hp,hp)*7.0);\n"
    "  float rim=smoothstep(0.7,1.0,r);\n"
    "  return base + spec*1.3 + rim*float3(0.10,0.16,0.30); }\n"
    "float4 PSMain(VSOut i):SV_TARGET{ float3 n=normalize(i.vn); return float4(matcap(n.xy),1.0); }\n";

static struct {
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11InputLayout *layout;
    ID3D11Buffer *vbo, *cbo;
    ID3D11RasterizerState *rs;
    int vcount;
} g_mat;

static int mat_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    (void)ctx;
    (void)w;
    (void)h;
    ID3DBlob *vsb = compile_hlsl(kMatcapHLSL, "VSMain", "vs_4_0");
    ID3DBlob *psb = compile_hlsl(kMatcapHLSL, "PSMain", "ps_4_0");
    if (!vsb || !psb) return 1;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &g_mat.vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &g_mat.ps);
    make_pn_layout(dev, vsb, &g_mat.layout);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);

    const int rings = 32, sectors = 64;
    int vc = rings * sectors * 6;
    PNVertex *verts = (PNVertex *)malloc((size_t)vc * sizeof(PNVertex));
    if (!verts) return 1;
    g_mat.vcount = build_sphere_pn(verts, rings, sectors);
    D3D11_BUFFER_DESC vbd;
    memset(&vbd, 0, sizeof(vbd));
    vbd.ByteWidth = (UINT)(g_mat.vcount * sizeof(PNVertex));
    vbd.Usage = D3D11_USAGE_IMMUTABLE;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sr;
    memset(&sr, 0, sizeof(sr));
    sr.pSysMem = verts;
    ID3D11Device_CreateBuffer(dev, &vbd, &sr, &g_mat.vbo);
    free(verts);

    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.ByteWidth = sizeof(PNCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_mat.cbo);
    make_cullnone_rs(dev, &g_mat.rs);
    return (g_mat.vs && g_mat.ps && g_mat.layout && g_mat.vbo && g_mat.cbo && g_mat.rs) ? 0 : 1;
}

static void mat_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    Mat4 world = mat_rotate(0.3f, 1.0f, 0.15f, (float)t * 0.5f);
    Mat4 view = mat_translate(0.0f, 0.0f, -3.2f);
    Mat4 worldView = mat_mul(world, view);
    Mat4 mvp = mat_mul(worldView, mat_perspective(0.7f, aspect, 0.1f, 100.0f));
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_mat.cbo, 0,
                                          D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        PNCB *cb = (PNCB *)m.pData;
        memcpy(cb->mvp, mvp.m, sizeof(mvp.m));
        memcpy(cb->m2, worldView.m, sizeof(worldView.m));
        cb->v4[0] = cb->v4[1] = cb->v4[2] = cb->v4[3] = 0.0f;
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_mat.cbo, 0);
    }
    UINT stride = sizeof(PNVertex), offset = 0;
    ID3D11DeviceContext_RSSetState(ctx, g_mat.rs);
    ID3D11DeviceContext_IASetInputLayout(ctx, g_mat.layout);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &g_mat.vbo, &stride, &offset);
    ID3D11DeviceContext_VSSetShader(ctx, g_mat.vs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &g_mat.cbo);
    ID3D11DeviceContext_PSSetShader(ctx, g_mat.ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &g_mat.cbo);
    ID3D11DeviceContext_Draw(ctx, (UINT)g_mat.vcount, 0);
}

static void mat_cleanup(void) {
    if (g_mat.rs) ID3D11RasterizerState_Release(g_mat.rs);
    if (g_mat.cbo) ID3D11Buffer_Release(g_mat.cbo);
    if (g_mat.vbo) ID3D11Buffer_Release(g_mat.vbo);
    if (g_mat.layout) ID3D11InputLayout_Release(g_mat.layout);
    if (g_mat.ps) ID3D11PixelShader_Release(g_mat.ps);
    if (g_mat.vs) ID3D11VertexShader_Release(g_mat.vs);
    memset(&g_mat, 0, sizeof(g_mat));
}

// ============================= DRAW-STRESS scene ============================
// An NxN grid of small cubes, each issued as its OWN draw call (NOT instanced)
// with its own per-object constant-buffer update. The bottleneck is CPU/driver
// submission overhead, not the GPU - a different axis from every other scene
// (which are GPU-bound). N cbuffer updates + N draws per frame (N = --draws, the
// grid is sized to fill the view at any count). Reuses
// the spin shader (POSITION+COLOR cube).
static int g_ds_draws = 1024;  // draw count for the draw-stress scene (--draws N)

void aio_d3d11_set_draws(int n) {
    if (n < 1) n = 1;
    if (n > 8192) n = 8192;
    g_ds_draws = n;
}

static struct {
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11InputLayout *layout;
    ID3D11Buffer *vbo, *cbo;
} g_ds;

static int ds_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    (void)ctx;
    (void)w;
    (void)h;
    // Per-count benchmark label so each draw count records its own result.
    char lbl[40];
    snprintf(lbl, sizeof(lbl), "D3D11 Draw %d", g_ds_draws);
    aio_bench_set_label(lbl);
    ID3DBlob *vsb = compile_hlsl(kSpinHLSL, "VSMain", "vs_4_0");
    ID3DBlob *psb = compile_hlsl(kSpinHLSL, "PSMain", "ps_4_0");
    if (!vsb || !psb) return 1;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &g_ds.vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &g_ds.ps);
    D3D11_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    ID3D11Device_CreateInputLayout(dev, il, 2, ID3D10Blob_GetBufferPointer(vsb),
                                   ID3D10Blob_GetBufferSize(vsb), &g_ds.layout);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);

    ColVertex verts[36];
    build_color_cube(verts);
    D3D11_BUFFER_DESC vbd;
    memset(&vbd, 0, sizeof(vbd));
    vbd.ByteWidth = sizeof(verts);
    vbd.Usage = D3D11_USAGE_IMMUTABLE;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sr;
    memset(&sr, 0, sizeof(sr));
    sr.pSysMem = verts;
    ID3D11Device_CreateBuffer(dev, &vbd, &sr, &g_ds.vbo);

    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.ByteWidth = sizeof(Mat4);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_ds.cbo);
    return (g_ds.vs && g_ds.ps && g_ds.layout && g_ds.vbo && g_ds.cbo) ? 0 : 1;
}

static void ds_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    int count = g_ds_draws;
    int cols = (int)ceilf(sqrtf((float)count));
    if (cols < 1) cols = 1;
    int rows = (count + cols - 1) / cols;
    // Keep the grid filling the view at any count: spacing shrinks as count grows.
    const float spread = 9.0f;
    float sx = (cols > 1) ? (2.0f * spread) / (cols - 1) : 2.0f * spread;
    float sy = (rows > 1) ? (2.0f * spread) / (rows - 1) : 2.0f * spread;
    float step = (sx < sy) ? sx : sy;
    float scale = step * 0.42f;
    float ox = -((cols - 1) * step) * 0.5f, oy = -((rows - 1) * step) * 0.5f;
    Mat4 vp = mat_mul(mat_translate(0.0f, 0.0f, -18.0f), mat_perspective(1.0f, aspect, 0.1f, 100.0f));

    UINT stride = sizeof(ColVertex), offset = 0;
    ID3D11DeviceContext_IASetInputLayout(ctx, g_ds.layout);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &g_ds.vbo, &stride, &offset);
    ID3D11DeviceContext_VSSetShader(ctx, g_ds.vs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &g_ds.cbo);
    ID3D11DeviceContext_PSSetShader(ctx, g_ds.ps, NULL, 0);

    for (int i = 0; i < count; i++) {
        int gx = i % cols, gy = i / cols;
        float fx = ox + gx * step, fy = oy + gy * step;
        float ang = (float)t * 0.8f + (gx + gy) * 0.20f;
        Mat4 model = mat_mul(mat_mul(mat_scale(scale), mat_rotate(0.5f, 1.0f, 0.3f, ang)),
                             mat_translate(fx, fy, 0.0f));
        Mat4 mvp = mat_mul(model, vp);
        upload_mat(ctx, g_ds.cbo, mvp);            // one cbuffer update per object
        ID3D11DeviceContext_Draw(ctx, 36, 0);      // ...and one draw call per object
    }
}

static void ds_cleanup(void) {
    if (g_ds.cbo) ID3D11Buffer_Release(g_ds.cbo);
    if (g_ds.vbo) ID3D11Buffer_Release(g_ds.vbo);
    if (g_ds.layout) ID3D11InputLayout_Release(g_ds.layout);
    if (g_ds.ps) ID3D11PixelShader_Release(g_ds.ps);
    if (g_ds.vs) ID3D11VertexShader_Release(g_ds.vs);
    memset(&g_ds, 0, sizeof(g_ds));
}

// =============================== ATOMICS scene ==============================
// A histogram built entirely with GPU atomics: a compute shader scatters tens of
// thousands of threads into N bins via InterlockedAdd, then the bins are drawn as
// animated bars (read back as an SRV in the vertex shader, one instanced draw, no
// vertex buffer). Tests UAV atomics (InterlockedAdd), ClearUnorderedAccessViewUint
// and a structured-buffer SRV in the VS - things a translation layer (DXVK->Turnip)
// can mishandle, so it is a correctness probe as much as a perf one.
#define ATOM_BINS 64
#define ATOM_THREADS 65536
#define ATOM_GROUPS (ATOM_THREADS / 64)

static const char *kAtomHLSL =
    "cbuffer CB : register(b0){ float time; uint nthreads; uint nbins; float maxcount; };\n"
    "RWStructuredBuffer<uint> bins : register(u0);\n"
    "[numthreads(64,1,1)]\n"
    "void CSMain(uint3 id : SV_DispatchThreadID){\n"
    "  uint i = id.x; if (i >= nthreads) return;\n"
    "  float v = sin(i*0.0131 + time)*0.5 + 0.5;\n"
    "  v = frac(v + sin(i*0.00071 + time*0.6)*0.25 + 0.5);\n"
    "  uint b = (uint)(v * nbins); if (b >= nbins) b = nbins - 1;\n"
    "  InterlockedAdd(bins[b], 1);\n"
    "}\n"
    "StructuredBuffer<uint> binsR : register(t0);\n"
    "struct VSOut { float4 pos:SV_POSITION; float3 col:COLOR; };\n"
    "VSOut VSMain(uint vid:SV_VertexID, uint iid:SV_InstanceID){\n"
    "  float2 quad[6] = {float2(0,0),float2(1,0),float2(1,1),float2(0,0),float2(1,1),float2(0,1)};\n"
    "  float2 q = quad[vid];\n"
    "  float h = saturate((float)binsR[iid] / maxcount);\n"
    "  float bw = (2.0/nbins) * 0.82;\n"
    "  float cx = -1.0 + (iid + 0.5) * (2.0/nbins);\n"
    "  float x = cx + (q.x - 0.5)*bw;\n"
    "  float y = -0.92 + q.y * (h*1.7 + 0.02);\n"
    "  VSOut o; o.pos = float4(x, y, 0.0, 1.0);\n"
    "  o.col = 0.5 + 0.5*cos(float3(0.0,2.0,4.0) + h*3.0 + iid*0.05);\n"
    "  return o;\n"
    "}\n"
    "float4 PSMain(VSOut i):SV_TARGET { return float4(i.col, 1.0); }\n";

typedef struct {
    float time;
    unsigned nthreads, nbins;
    float maxcount;
} AtomCB;

static struct {
    ID3D11ComputeShader *cs;
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11Buffer *bins, *cb;
    ID3D11UnorderedAccessView *uav;
    ID3D11ShaderResourceView *srv;
    ID3D11RasterizerState *rs;
} g_atom;

static int atom_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    (void)ctx;
    (void)w;
    (void)h;
    ID3DBlob *csb = compile_hlsl(kAtomHLSL, "CSMain", "cs_5_0");
    ID3DBlob *vsb = compile_hlsl(kAtomHLSL, "VSMain", "vs_5_0");
    ID3DBlob *psb = compile_hlsl(kAtomHLSL, "PSMain", "ps_5_0");
    if (!csb || !vsb || !psb) return 1;
    HRESULT hc = ID3D11Device_CreateComputeShader(dev, ID3D10Blob_GetBufferPointer(csb),
                                                  ID3D10Blob_GetBufferSize(csb), NULL, &g_atom.cs);
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &g_atom.vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &g_atom.ps);
    ID3D10Blob_Release(csb);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);
    if (FAILED(hc) || !g_atom.cs) {
        fail_box_hr("Compute shaders (cs_5_0) are not available on this Direct3D 11 device.", hc);
        return 1;
    }

    D3D11_BUFFER_DESC bd;
    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = sizeof(unsigned) * ATOM_BINS;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = sizeof(unsigned);
    ID3D11Device_CreateBuffer(dev, &bd, NULL, &g_atom.bins);

    D3D11_UNORDERED_ACCESS_VIEW_DESC ud;
    memset(&ud, 0, sizeof(ud));
    ud.Format = DXGI_FORMAT_UNKNOWN;
    ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    ud.Buffer.NumElements = ATOM_BINS;
    ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)g_atom.bins, &ud, &g_atom.uav);

    D3D11_SHADER_RESOURCE_VIEW_DESC sd;
    memset(&sd, 0, sizeof(sd));
    sd.Format = DXGI_FORMAT_UNKNOWN;
    sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    sd.Buffer.NumElements = ATOM_BINS;
    ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)g_atom.bins, &sd, &g_atom.srv);

    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.ByteWidth = sizeof(AtomCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_atom.cb);

    D3D11_RASTERIZER_DESC rd;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;  // the bar quads are CCW; don't cull them
    rd.DepthClipEnable = TRUE;
    ID3D11Device_CreateRasterizerState(dev, &rd, &g_atom.rs);
    return (g_atom.cs && g_atom.vs && g_atom.ps && g_atom.bins && g_atom.uav && g_atom.srv &&
            g_atom.cb && g_atom.rs)
               ? 0
               : 1;
}

static void atom_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    (void)aspect;
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_atom.cb, 0, D3D11_MAP_WRITE_DISCARD,
                                          0, &m))) {
        AtomCB *c = (AtomCB *)m.pData;
        c->time = (float)t;
        c->nthreads = ATOM_THREADS;
        c->nbins = ATOM_BINS;
        c->maxcount = (float)ATOM_THREADS / ATOM_BINS * 2.6f;
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_atom.cb, 0);
    }

    // Clear the bins, then scatter into them with atomics.
    UINT zero[4] = {0, 0, 0, 0};
    ID3D11DeviceContext_ClearUnorderedAccessViewUint(ctx, g_atom.uav, zero);
    UINT initc = 0;
    ID3D11DeviceContext_CSSetShader(ctx, g_atom.cs, NULL, 0);
    ID3D11DeviceContext_CSSetConstantBuffers(ctx, 0, 1, &g_atom.cb);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &g_atom.uav, &initc);
    ID3D11DeviceContext_Dispatch(ctx, ATOM_GROUPS, 1, 1);

    // Unbind the UAV + compute shader before reading the bins as an SRV.
    ID3D11UnorderedAccessView *nu = NULL;
    ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 1, &nu, &initc);
    ID3D11DeviceContext_CSSetShader(ctx, NULL, NULL, 0);

    // Draw the bins as bars (one instanced draw, no vertex buffer).
    ID3D11DeviceContext_RSSetState(ctx, g_atom.rs);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_atom.vs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &g_atom.cb);
    ID3D11DeviceContext_VSSetShaderResources(ctx, 0, 1, &g_atom.srv);
    ID3D11DeviceContext_PSSetShader(ctx, g_atom.ps, NULL, 0);
    ID3D11DeviceContext_DrawInstanced(ctx, 6, ATOM_BINS, 0, 0);

    ID3D11ShaderResourceView *ns = NULL;
    ID3D11DeviceContext_VSSetShaderResources(ctx, 0, 1, &ns);
}

static void atom_cleanup(void) {
    if (g_atom.rs) ID3D11RasterizerState_Release(g_atom.rs);
    if (g_atom.cb) ID3D11Buffer_Release(g_atom.cb);
    if (g_atom.srv) ID3D11ShaderResourceView_Release(g_atom.srv);
    if (g_atom.uav) ID3D11UnorderedAccessView_Release(g_atom.uav);
    if (g_atom.bins) ID3D11Buffer_Release(g_atom.bins);
    if (g_atom.ps) ID3D11PixelShader_Release(g_atom.ps);
    if (g_atom.vs) ID3D11VertexShader_Release(g_atom.vs);
    if (g_atom.cs) ID3D11ComputeShader_Release(g_atom.cs);
    memset(&g_atom, 0, sizeof(g_atom));
}

// ============================ Free Look scene ===============================
// Interactive SkyFly homage: a fullscreen-triangle heightfield raymarcher whose
// camera (eye + yaw/pitch) is driven by the keyboard/mouse instead of iTime, so
// the user flies the view around procedural fog terrain. 100% original content.
//   WASD / arrows : move        drag (left button) : look
//   arrows        : also look   mouse wheel        : speed
//   E/Space, Q/Ctrl : up/down   Shift : boost       ESC : quit
typedef struct {
    float eye[3]; float pad0;
    float fwd[3]; float pad1;
    float rgt[3]; float pad2;
    float upv[3]; float aspect;
    float iTime;  float pad3[3];
} PlanetCB;  // 5 x float4 = 80 bytes, std cbuffer layout

// Free Look is a true *curved planet* system: terrain is a height field displaced onto
// a sphere, so flying straight up curves the horizon and shows the whole globe from
// orbit (seamless, one world). TWO planets: Earth (home, origin, blue/ocean) and Mars
// (offset, rusty/dry, CO2 ice caps, thin atmosphere). Fly off one, cross space, land on
// the other. Kind 0 = Earth (sea level == radius), kind 1 = Mars (no ocean).
static const char kPlanetHLSL[] =
    "cbuffer CB:register(b0){float3 eye;float pad0;float3 fwd;float pad1;float3 rgt;float pad2;float3 upv;float aspect;float iTime;float3 pad3;}\n"
    "struct VSOut{float4 pos:SV_POSITION;float2 ndc:TEXCOORD0;};\n"
    "VSOut VSMain(uint vid:SV_VertexID){VSOut o;float2 p=float2((vid<<1)&2,vid&2);"
    "o.pos=float4(p*2.0-1.0,0.0,1.0);o.ndc=o.pos.xy;return o;}\n"
    "static const float3 CA=float3(0.0,0.0,0.0);\n"     // Earth centre
    "static const float RA=200.0;\n"                    // Earth radius (sea level)
    "static const float3 CB=float3(2500.0,0.0,0.0);\n"  // Mars centre (far out in space)
    "static const float RB=150.0;\n"                    // Mars radius
    "#define PMAX 60.0\n"  // bounding-shell margin (>= max terrain height on either)
    "#define CL0 16.0\n"   // Earth cloud shell base altitude
    "#define CL1 30.0\n"   // Earth cloud shell top altitude
    "float h21(float2 p){p=frac(p*float2(123.34,456.21));p+=dot(p,p+45.32);return frac(p.x*p.y);}\n"
    "float h31(float3 p){p=frac(p*0.1031);p+=dot(p,p.yzx+33.33);return frac((p.x+p.y)*p.z);}\n"
    "float n3(float3 p){float3 i=floor(p),f=frac(p);f=f*f*(3.0-2.0*f);float2 e=float2(0,1);\n"
    "  float x00=lerp(h31(i+e.xxx),h31(i+e.yxx),f.x),x10=lerp(h31(i+e.xyx),h31(i+e.yyx),f.x);\n"
    "  float x01=lerp(h31(i+e.xxy),h31(i+e.yxy),f.x),x11=lerp(h31(i+e.xyy),h31(i+e.yyy),f.x);\n"
    "  return lerp(lerp(x00,x10,f.y),lerp(x01,x11,f.y),f.z);}\n"
    "float fbm3(float3 p,int oct){float s=0.0,a=0.5;\n"
    "  [loop] for(int i=0;i<oct;i++){s+=a*n3(p);p*=2.03;a*=0.5;}return s;}\n"
    "float rdg3(float3 p,int oct){float s=0.0,a=0.5;\n"
    "  [loop] for(int i=0;i<oct;i++){float v=1.0-abs(n3(p)*2.0-1.0);s+=a*v*v;p*=2.04;a*=0.5;}return s;}\n"
    // terrain height for a unit direction; kind 0 = Earth (fbm continents + ridged
    // mountains on land), kind 1 = Mars (rolling relief + ridges, no ocean). fo/ro =
    // octave-count LOD: full near the surface, coarser when far.
    "float terrH(int kind,float3 d,int fo,int ro){\n"
    "  if(kind==0){float cont=fbm3(d*2.1,fo);\n"
    "    float land=smoothstep(0.59,0.66,cont);float base=(cont-0.60)*70.0;\n"
    "    float m=rdg3(d*4.6+9.0,ro);float mt=m*m*30.0*land;\n"
    "    return clamp(base+mt,-44.0,58.0);}\n"
    "  float cont=fbm3(d*2.6+41.0,fo);float roll=(cont-0.5)*40.0;\n"
    "  float r1=rdg3(d*5.4+13.0,ro);float ridge=(r1*r1-0.25)*16.0;\n"
    "  return clamp(roll+ridge,-38.0,46.0);}\n"
    // per-planet SDF with gap-based octave LOD; Earth fills water to RA, Mars is dry.
    "float mapPl(int kind,float3 C,float R,float3 p){float3 q=p-C;float r=length(q);\n"
    "  float3 d=q/max(r,1e-4);float gap=r-R;\n"
    "  int fo=gap<10.0?5:(gap<60.0?4:3);int ro=gap<10.0?4:(gap<60.0?3:2);\n"
    "  float h=terrH(kind,d,fo,ro);if(kind==0)h=max(h,0.0);return r-(R+h);}\n"
    "float mapP(float3 p){return min(mapPl(0,CA,RA,p),mapPl(1,CB,RB,p));}\n"
    "float3 nrm(float3 p){float2 k=float2(1.0,-1.0);float e=0.06;\n"
    "  return normalize(k.xyy*mapP(p+k.xyy*e)+k.yyx*mapP(p+k.yyx*e)+\n"
    "                   k.yxy*mapP(p+k.yxy*e)+k.xxx*mapP(p+k.xxx*e));}\n"
    // ray vs sphere (pass ro already relative to the centre); miss returns y<0.
    "float2 iSph(float3 ro,float3 rd,float ra){float b=dot(ro,rd);float c=dot(ro,ro)-ra*ra;\n"
    "  float h=b*b-c;if(h<0.0)return float2(1.0,-1.0);h=sqrt(h);return float2(-b-h,-b+h);}\n"
    "float starf(float3 rd){\n"
    "  float2 a=float2(atan2(rd.z,rd.x)*0.1591,acos(clamp(rd.y,-1.0,1.0))*0.3183);\n"
    "  float2 uv=a*float2(220.0,150.0);float2 id=floor(uv),f=frac(uv);\n"
    "  float pr=h21(id);if(pr<0.86) return 0.0;\n"
    "  float2 c=float2(h21(id+3.1),h21(id+7.7));\n"
    "  float d=length(f-c);float s=smoothstep(0.16,0.0,d);\n"
    "  float tw=0.65+0.35*sin(iTime*2.5+pr*43.0);\n"
    "  return s*(0.55+0.6*pr)*tw;}\n"
    // sky tint depends on which planet we're near (kind) + spaceness; up is radial to
    // that planet's centre. Earth = blue, Mars = butterscotch.
    "float3 skyc(int kind,float3 cen,float3 ro,float3 rd,float3 sun,float sp){\n"
    "  float3 up=normalize(ro-cen);float upd=dot(rd,up);\n"
    "  float3 hor=(kind==0)?float3(0.55,0.72,0.97):float3(0.80,0.55,0.40);\n"
    "  float3 zen=(kind==0)?float3(0.10,0.26,0.60):float3(0.42,0.27,0.21);\n"
    "  float3 day=lerp(hor,zen,saturate(upd));\n"
    "  float3 haze=(kind==0)?float3(0.85,0.89,0.96):float3(0.86,0.66,0.50);\n"
    "  day=lerp(day,haze,pow(1.0-saturate(abs(upd)),8.0)*(1.0-sp));\n"
    "  float3 col=lerp(day,float3(0.006,0.008,0.02),sp);\n"
    "  col+=starf(rd)*sp*1.3;\n"
    "  float s=saturate(dot(rd,sun));\n"
    "  col+=pow(s,3000.0)*float3(1.0,0.97,0.9)*5.0;\n"
    "  col+=pow(s,120.0)*float3(1.0,0.8,0.55)*(1.0-sp*0.7);\n"
    "  return col;}\n"
    // Earth volumetric cloud shell (centred at CA); fly into and through it.
    "float cden(float3 p,float tm){float3 q0=p-CA;float r=length(q0);float alt=r-RA;\n"
    "  float3 d=q0/max(r,1e-4);float3 q=d*7.0+float3(tm*0.012,tm*0.008,0.0);float dd=fbm3(q,3);\n"
    "  float hb=saturate((alt-CL0)/(CL1-CL0));\n"
    "  float shp=smoothstep(0.0,0.3,hb)*smoothstep(1.0,0.6,hb);\n"
    "  return saturate(dd-0.52)*shp*2.4;}\n"
    "float3 clouds(float3 ro,float3 rd,float tmax,float3 sun,float3 bg,float sp,float tm){\n"
    "  float2 so=iSph(ro-CA,rd,RA+CL1+2.0);\n"
    "  if(so.y<0.0) return bg;\n"
    "  float t0=max(so.x,0.0),t1=min(so.y,tmax);t1=min(t1,t0+800.0);\n"
    "  if(t1<=t0) return bg;\n"
    "  float dt=(t1-t0)/16.0;float T=1.0;float3 acc=float3(0,0,0);\n"
    "  [loop] for(int i=0;i<16;i++){float t=t0+(float(i)+0.5)*dt;float3 p=ro+rd*t;\n"
    "    float den=cden(p,tm);\n"
    "    if(den>0.01){float ls=cden(p+sun*5.0,tm);float lit=saturate(den-ls)*1.6+0.3;\n"
    "      float3 c=lerp(float3(0.42,0.47,0.58),float3(1.0,1.0,1.02),lit)*(1.0-sp*0.4);\n"
    "      float a=saturate(den*dt*0.25);acc+=T*a*c;T*=(1.0-a);if(T<0.02)break;}}\n"
    "  return bg*T+acc;}\n"
    // thin glowing atmosphere rim around a planet's limb (for rays that miss it).
    "float3 rimGlow(float3 ro,float3 rd,float3 C,float R,float3 sun,float3 tint,float w,float amp,float sp){\n"
    "  float tc=dot(C-ro,rd);float3 cp=ro+rd*max(tc,0.0);float cd=length(cp-C);\n"
    "  float rim=smoothstep(R+w,R+2.0,cd)*smoothstep(R-4.0,R+6.0,cd);\n"
    "  float lit=saturate(dot(normalize(cp-C),sun)*0.6+0.45);\n"
    "  return tint*rim*lit*amp*saturate(sp+0.2);}\n"
    "float4 PSMain(VSOut i):SV_Target{\n"
    "  float2 uv=i.ndc;uv.x*=aspect;\n"
    "  float3 rd=normalize(fwd+uv.x*rgt*0.72+uv.y*upv*0.72);\n"
    "  float3 ro=eye;float tm=iTime;\n"
    "  float3 sun=normalize(float3(-0.45,0.5,0.4));\n"
    // which planet are we nearest? -> drives local up, spaceness, sky tint.
    "  float caA=length(ro-CA)-RA,caB=length(ro-CB)-RB;\n"
    "  int nk;float3 nC;float nR;\n"
    "  if(caB<caA){nk=1;nC=CB;nR=RB;}else{nk=0;nC=CA;nR=RA;}\n"
    "  float alt=length(ro-nC)-nR;float sp=smoothstep(40.0,240.0,alt);\n"
    // march inside whichever bounding shells the ray crosses; gap between is skipped fast.
    "  float2 bA=iSph(ro-CA,rd,RA+PMAX);float2 bB=iSph(ro-CB,rd,RB+PMAX);\n"
    "  float t0=1e9,te=-1.0;\n"
    "  if(bA.y>0.0){t0=min(t0,max(bA.x,0.0));te=max(te,bA.y);}\n"
    "  if(bB.y>0.0){t0=min(t0,max(bB.x,0.0));te=max(te,bB.y);}\n"
    "  float hit=-1.0;\n"
    "  if(te>0.0){float t=t0;\n"
    "    [loop] for(int s=0;s<160;s++){float3 p=ro+rd*t;float d=mapP(p);\n"
    "      if(d<0.0015*t+0.02){hit=t;break;}t+=max(d*0.62,0.4);if(t>te)break;}}\n"
    "  float3 col;float tmax;\n"
    "  if(hit>0.0){float3 p=ro+rd*hit;\n"
    // which planet did we hit?
    "    float sdA=length(p-CA)-RA,sdB=length(p-CB)-RB;\n"
    "    int hk;float3 hC;float hR;if(sdB<sdA){hk=1;hC=CB;hR=RB;}else{hk=0;hC=CA;hR=RA;}\n"
    "    float3 d=normalize(p-hC);float3 n=nrm(p);float realh=terrH(hk,d,5,4);\n"
    "    float slope=saturate(1.0-dot(n,d));float lat=abs(d.y);\n"
    "    float3 sky=skyc(hk,hC,ro,rd,sun,sp);\n"
    "    if(hk==0 && realh<0.05){float3 wn=d;\n"          // Earth ocean
    "      float fr=pow(1.0-saturate(dot(-rd,wn)),4.0);\n"
    "      float3 rfl=skyc(0,CA,ro,reflect(rd,wn),sun,sp);\n"
    "      col=lerp(float3(0.02,0.08,0.13),rfl,0.35+0.65*fr);\n"
    "      col+=pow(saturate(dot(reflect(rd,wn),sun)),250.0)*1.6;\n"
    "    }else if(hk==0){float diff=saturate(dot(n,sun))*0.9+0.12;\n"  // Earth land
    "      float3 amb=float3(0.35,0.45,0.6)*0.35;\n"
    "      float3 grass=float3(0.17,0.38,0.14),rock=float3(0.33,0.29,0.25),snow=float3(0.95,0.97,1.0),sand=float3(0.74,0.68,0.47);\n"
    "      float3 alb=grass;alb=lerp(alb,sand,smoothstep(2.5,0.0,realh));\n"
    "      alb=lerp(alb,rock,smoothstep(0.30,0.6,slope));\n"
    "      alb=lerp(alb,snow,smoothstep(30.0,40.0,realh)*saturate(1.0-slope*1.3));\n"
    "      alb=lerp(alb,snow,smoothstep(0.82,0.92,lat));\n"
    "      col=alb*(diff*float3(1.0,0.96,0.9)+amb);\n"
    "    }else{float diff=saturate(dot(n,sun))*0.95+0.10;\n"           // Mars
    "      float3 amb=float3(0.5,0.32,0.24)*0.30;\n"
    "      float3 lo=float3(0.34,0.16,0.09),mid=float3(0.62,0.30,0.16),hi=float3(0.78,0.52,0.34);\n"
    "      float3 alb=lerp(lo,mid,smoothstep(-20.0,5.0,realh));\n"
    "      alb=lerp(alb,hi,smoothstep(10.0,30.0,realh));\n"
    "      alb=lerp(alb,float3(0.30,0.20,0.15),smoothstep(0.42,0.7,slope)*0.6);\n"
    "      alb=lerp(alb,float3(0.92,0.92,0.96),smoothstep(0.80,0.90,lat));\n"  // CO2 ice caps
    "      col=alb*(diff*float3(1.0,0.92,0.82)+amb);}\n"
    "    float fk=(hk==0)?1.0:0.45;\n"  // Mars: thinner aerial haze
    "    float fog=(1.0-sp)*saturate(hit/1600.0)*fk;col=lerp(col,sky,fog);tmax=hit;\n"
    "  }else{col=skyc(nk,nC,ro,rd,sun,sp);tmax=6000.0;\n"
    "    col+=rimGlow(ro,rd,CA,RA,sun,float3(0.30,0.55,1.0),46.0,1.5,sp);\n"   // Earth rim
    "    col+=rimGlow(ro,rd,CB,RB,sun,float3(0.75,0.42,0.26),22.0,0.7,sp);}\n" // Mars rim
    "  col=clouds(ro,rd,tmax,sun,col,sp,tm);\n"
    "  col=pow(saturate(col),1.0/2.2);\n"
    "  return float4(col,1.0);\n"
    "}\n";

static struct {
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11Buffer *cbo;
    ID3D11RasterizerState *rs;
} g_planet;

// --- CPU mirror of the shader's terrain height, used only for camera collision so
//     we ride just above the real ground. Keep in sync with terrH / mapP in
//     kPlanetHLSL above. Two planets: Earth (kind 0) at origin, Mars (kind 1) at FL_CB.
#define FL_RA 200.0f
#define FL_RB 150.0f
static const float FL_CB[3] = {2500.0f, 0.0f, 0.0f};
static float fl_fr1(float x) { return x - floorf(x); }
static float fl_h31(float x, float y, float z) {
    float px = fl_fr1(x * 0.1031f), py = fl_fr1(y * 0.1031f), pz = fl_fr1(z * 0.1031f);
    float d = px * (py + 33.33f) + py * (pz + 33.33f) + pz * (px + 33.33f);
    px += d; py += d; pz += d;
    return fl_fr1((px + py) * pz);
}
static float fl_n3(float x, float y, float z) {
    float ix = floorf(x), iy = floorf(y), iz = floorf(z);
    float fx = x - ix, fy = y - iy, fz = z - iz;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    fz = fz * fz * (3.0f - 2.0f * fz);
    float x00 = fl_h31(ix, iy, iz) + (fl_h31(ix + 1, iy, iz) - fl_h31(ix, iy, iz)) * fx;
    float x10 = fl_h31(ix, iy + 1, iz) + (fl_h31(ix + 1, iy + 1, iz) - fl_h31(ix, iy + 1, iz)) * fx;
    float x01 = fl_h31(ix, iy, iz + 1) + (fl_h31(ix + 1, iy, iz + 1) - fl_h31(ix, iy, iz + 1)) * fx;
    float x11 = fl_h31(ix, iy + 1, iz + 1) + (fl_h31(ix + 1, iy + 1, iz + 1) - fl_h31(ix, iy + 1, iz + 1)) * fx;
    float y0 = x00 + (x10 - x00) * fy, y1 = x01 + (x11 - x01) * fy;
    return y0 + (y1 - y0) * fz;
}
static float fl_fbm3(float x, float y, float z) {
    float s = 0.0f, a = 0.5f;
    for (int i = 0; i < 5; i++) { s += a * fl_n3(x, y, z); x *= 2.03f; y *= 2.03f; z *= 2.03f; a *= 0.5f; }
    return s;
}
static float fl_rdg3(float x, float y, float z) {
    float s = 0.0f, a = 0.5f;
    for (int i = 0; i < 4; i++) {
        float v = 1.0f - fabsf(fl_n3(x, y, z) * 2.0f - 1.0f);
        s += a * v * v; x *= 2.04f; y *= 2.04f; z *= 2.04f; a *= 0.5f;
    }
    return s;
}
// terrain height for a unit direction (x,y,z); mirrors terrH() in the shader.
// kind 0 = Earth, kind 1 = Mars.
static float fl_terrH(int kind, float x, float y, float z) {
    if (kind == 0) {
        float cont = fl_fbm3(x * 2.1f, y * 2.1f, z * 2.1f);
        float land = (cont - 0.59f) / (0.66f - 0.59f);
        land = land < 0.0f ? 0.0f : (land > 1.0f ? 1.0f : land);
        land = land * land * (3.0f - 2.0f * land);
        float base = (cont - 0.60f) * 70.0f;
        float m = fl_rdg3(x * 4.6f + 9.0f, y * 4.6f + 9.0f, z * 4.6f + 9.0f);
        float mt = m * m * 30.0f * land;
        float h = base + mt;
        return h < -44.0f ? -44.0f : (h > 58.0f ? 58.0f : h);
    }
    // Mars: rolling relief + ridges, no ocean.
    float cont = fl_fbm3(x * 2.6f + 41.0f, y * 2.6f + 41.0f, z * 2.6f + 41.0f);
    float roll = (cont - 0.5f) * 40.0f;
    float r1 = fl_rdg3(x * 5.4f + 13.0f, y * 5.4f + 13.0f, z * 5.4f + 13.0f);
    float ridge = (r1 * r1 - 0.25f) * 16.0f;
    float h = roll + ridge;
    return h < -38.0f ? -38.0f : (h > 46.0f ? 46.0f : h);
}

// Rotate unit vector v about unit axis ax by angle (c=cos, s=sin) — Rodrigues.
static void fl_rot(float *v, const float *ax, float c, float s) {
    float d = ax[0] * v[0] + ax[1] * v[1] + ax[2] * v[2];
    float cx = ax[1] * v[2] - ax[2] * v[1];
    float cy = ax[2] * v[0] - ax[0] * v[2];
    float cz = ax[0] * v[1] - ax[1] * v[0];
    v[0] = v[0] * c + cx * s + ax[0] * d * (1.0f - c);
    v[1] = v[1] * c + cy * s + ax[1] * d * (1.0f - c);
    v[2] = v[2] * c + cz * s + ax[2] * d * (1.0f - c);
}

// --- Gamepad (XInput), loaded dynamically so the app still runs without it. We declare
//     the minimal structs ourselves to avoid an xinput.h dependency / extra link lib. ---
typedef struct { unsigned short wButtons; unsigned char bLeftTrigger, bRightTrigger;
                 short sThumbLX, sThumbLY, sThumbRX, sThumbRY; } FL_XPAD;
typedef struct { DWORD dwPacketNumber; FL_XPAD Gamepad; } FL_XSTATE;
typedef DWORD(WINAPI *FL_XGetState)(DWORD, FL_XSTATE *);
static FL_XGetState g_xinput = NULL;
static int g_xinput_tried = 0;
#define FL_XB_LB 0x0100
#define FL_XB_RB 0x0200
static void fl_xinput_load(void) {
    if (g_xinput_tried) return;
    g_xinput_tried = 1;
    const char *dlls[] = {"xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll"};
    for (int i = 0; i < 3; i++) {
        HMODULE h = LoadLibraryA(dlls[i]);
        if (h) {
            g_xinput = (FL_XGetState)GetProcAddress(h, "XInputGetState");
            if (g_xinput) return;
        }
    }
}
// stick axis -> [-1,1] with a dead-zone, rescaled so motion starts smoothly at the edge.
static float fl_axis(short v, short dz) {
    float f = (float)v;
    if (f > -dz && f < dz) return 0.0f;
    f = (f - (f > 0 ? dz : -dz)) / (32767.0f - dz);
    return f < -1.0f ? -1.0f : (f > 1.0f ? 1.0f : f);
}

static void planet_update(double t) {
    // scene->frame() doesn't pass dt, so derive it from the monotonic elapsed t.
    static double last = -1.0;
    if (last < 0.0) last = t;
    float dt = (float)(t - last);
    last = t;
    if (dt > 0.05f) dt = 0.05f;  // clamp first-frame / hitch spikes
    if (dt < 0.0f) dt = 0.0f;

    // Pick the nearest planet -> local up, ground collision and ascend/descend are all
    // relative to it (so flying off Earth and landing on Mars both feel right).
    float dxA = g_cam_eye[0], dyA = g_cam_eye[1], dzA = g_cam_eye[2];  // Earth at origin
    float dxB = g_cam_eye[0] - FL_CB[0], dyB = g_cam_eye[1] - FL_CB[1], dzB = g_cam_eye[2] - FL_CB[2];
    float distA = sqrtf(dxA * dxA + dyA * dyA + dzA * dzA) - FL_RA;
    float distB = sqrtf(dxB * dxB + dyB * dyB + dzB * dzB) - FL_RB;
    int pkind; float Cn[3]; float Rn;
    if (distB < distA) { pkind = 1; Cn[0] = FL_CB[0]; Cn[1] = FL_CB[1]; Cn[2] = FL_CB[2]; Rn = FL_RB; }
    else               { pkind = 0; Cn[0] = 0.0f;     Cn[1] = 0.0f;     Cn[2] = 0.0f;     Rn = FL_RA; }

    // Radial up toward the nearest planet's centre + altitude above it.
    float rx0 = g_cam_eye[0] - Cn[0], ry0 = g_cam_eye[1] - Cn[1], rz0 = g_cam_eye[2] - Cn[2];
    float er = sqrtf(rx0 * rx0 + ry0 * ry0 + rz0 * rz0);
    if (er < 1e-4f) er = 1e-4f;
    float radUp[3] = {rx0 / er, ry0 / er, rz0 / er};

    // Engage radial "gravity" only when near a planet; in deep space hold the current
    // up so flying between planets is free 6DOF (no snap at the midpoint). When it does
    // engage, rotate the WHOLE frame (up AND heading) by the same rotation so the camera
    // keeps facing where it was -- re-deriving heading from a ~180-flipped up scrambles it.
    float alt = er - Rn;
    float eng = (260.0f - alt) / (260.0f - 25.0f);
    eng = eng < 0.0f ? 0.0f : (eng > 1.0f ? 1.0f : eng);
    eng = eng * eng * (3.0f - 2.0f * eng);
    float dotur = g_cam_up[0] * radUp[0] + g_cam_up[1] * radUp[1] + g_cam_up[2] * radUp[2];
    if (dotur > 1.0f) dotur = 1.0f; else if (dotur < -1.0f) dotur = -1.0f;
    float ang = acosf(dotur);                 // angle from current up to target up
    float step = 2.5f * dt * eng;             // how far we turn toward it this frame
    if (step > ang) step = ang;
    if (step > 1e-5f) {
        // rotation axis = current_up x target_up; degenerate (antipodal) -> use heading.
        float ax[3] = {g_cam_up[1] * radUp[2] - g_cam_up[2] * radUp[1],
                       g_cam_up[2] * radUp[0] - g_cam_up[0] * radUp[2],
                       g_cam_up[0] * radUp[1] - g_cam_up[1] * radUp[0]};
        float axl = sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
        if (axl < 1e-5f) { ax[0] = g_cam_head[0]; ax[1] = g_cam_head[1]; ax[2] = g_cam_head[2];
                           axl = sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]); }
        if (axl > 1e-6f) {
            ax[0] /= axl; ax[1] /= axl; ax[2] /= axl;
            float c = cosf(step), s = sinf(step);
            fl_rot(g_cam_up, ax, c, s);
            fl_rot(g_cam_head, ax, c, s);  // carry the heading along -> no scramble
        }
    }
    float ul = sqrtf(g_cam_up[0] * g_cam_up[0] + g_cam_up[1] * g_cam_up[1] + g_cam_up[2] * g_cam_up[2]);
    if (ul < 1e-4f) { g_cam_up[0] = radUp[0]; g_cam_up[1] = radUp[1]; g_cam_up[2] = radUp[2]; ul = 1.0f; }
    float up[3] = {g_cam_up[0] / ul, g_cam_up[1] / ul, g_cam_up[2] / ul};
    g_cam_up[0] = up[0]; g_cam_up[1] = up[1]; g_cam_up[2] = up[2];

    // Re-project the heading to stay tangent to the surface: the local up rotates as
    // we fly around the curved planet, so strip the up-component and renormalize.
    // This is what keeps the horizon level (no apparent roll / spin).
    float hu = g_cam_head[0] * up[0] + g_cam_head[1] * up[1] + g_cam_head[2] * up[2];
    g_cam_head[0] -= up[0] * hu; g_cam_head[1] -= up[1] * hu; g_cam_head[2] -= up[2] * hu;
    float hl = sqrtf(g_cam_head[0] * g_cam_head[0] + g_cam_head[1] * g_cam_head[1] +
                     g_cam_head[2] * g_cam_head[2]);
    if (hl < 1e-4f) {  // heading collapsed onto up (rare) -> rebuild any tangent
        float ref[3] = {0.0f, 1.0f, 0.0f};
        if (fabsf(up[1]) > 0.95f) { ref[0] = 1.0f; ref[1] = 0.0f; }
        float d = ref[0] * up[0] + ref[1] * up[1] + ref[2] * up[2];
        g_cam_head[0] = ref[0] - up[0] * d;
        g_cam_head[1] = ref[1] - up[1] * d;
        g_cam_head[2] = ref[2] - up[2] * d;
        hl = sqrtf(g_cam_head[0] * g_cam_head[0] + g_cam_head[1] * g_cam_head[1] +
                   g_cam_head[2] * g_cam_head[2]);
    }
    g_cam_head[0] /= hl; g_cam_head[1] /= hl; g_cam_head[2] /= hl;

    // --- steering: yaw turns the heading around local up, pitch tilts toward up ---
    float look = 1.7f * dt;
    float yaw_d = 0.0f, pitch_d = 0.0f;
    if (g_keys[VK_LEFT]) yaw_d -= look;
    if (g_keys[VK_RIGHT]) yaw_d += look;
    if (g_keys[VK_UP]) pitch_d += look;
    if (g_keys[VK_DOWN]) pitch_d -= look;

    // Gamepad (XInput): right stick looks, left stick moves, triggers throttle speed,
    // RB/LB ascend/descend. padFwd/padStrafe/padUp feed the movement step below.
    float padFwd = 0.0f, padStrafe = 0.0f, padUp = 0.0f;
    if (g_xinput) {
        FL_XSTATE st;
        if (g_xinput(0, &st) == 0) {  // ERROR_SUCCESS -> a controller is connected
            FL_XPAD gp = st.Gamepad;
            float rx = fl_axis(gp.sThumbRX, 8689), ry = fl_axis(gp.sThumbRY, 8689);
            float lx = fl_axis(gp.sThumbLX, 7849), ly = fl_axis(gp.sThumbLY, 7849);
            yaw_d += rx * 2.4f * dt;    // right stick = look
            pitch_d += ry * 2.0f * dt;
            padFwd = ly; padStrafe = lx;  // left stick = move
            float rt = gp.bRightTrigger / 255.0f, lt = gp.bLeftTrigger / 255.0f;
            if (rt > 0.06f || lt > 0.06f) {  // triggers throttle the cruise speed (RT up / LT down)
                g_cam_speed *= 1.0f + (rt - lt) * 1.6f * dt;
                if (g_cam_speed < 1.5f) g_cam_speed = 1.5f;
                if (g_cam_speed > 2500.0f) g_cam_speed = 2500.0f;
            }
            if (gp.wButtons & FL_XB_RB) padUp += 1.0f;  // RB ascend
            if (gp.wButtons & FL_XB_LB) padUp -= 1.0f;  // LB descend
        }
    }

    // Joystick steering from the cursor's offset from the window centre (only while
    // the cursor is over the window) -- steer just by moving the mouse, no buttons.
    if (g_mousesteer) {
        float nx = 0.0f, ny = 0.0f;
        int have = 0;
        if (g_inject_steer) {
            nx = g_inject_nx; ny = g_inject_ny; have = 1;
        } else if (g_free_hwnd && g_w > 0 && g_h > 0) {
            POINT cur;
            if (GetCursorPos(&cur) && ScreenToClient(g_free_hwnd, &cur) && cur.x >= 0 &&
                cur.y >= 0 && cur.x < g_w && cur.y < g_h) {
                nx = (cur.x - g_w * 0.5f) / (g_w * 0.5f);
                ny = (cur.y - g_h * 0.5f) / (g_h * 0.5f);
                have = 1;
            }
        }
        if (have) {
            const float dz = 0.10f;  // centre dead-zone so a parked cursor doesn't drift
            nx = (nx > dz) ? (nx - dz) / (1.0f - dz) : (nx < -dz ? (nx + dz) / (1.0f - dz) : 0.0f);
            ny = (ny > dz) ? (ny - dz) / (1.0f - dz) : (ny < -dz ? (ny + dz) / (1.0f - dz) : 0.0f);
            float steer = 2.0f * dt;
            yaw_d += nx * steer;
            pitch_d -= ny * steer;
        }
    }
    // Yaw: rotate heading around up (head is perpendicular to up, so the Rodrigues
    // rotation reduces to v' = v*cos + (up x v)*sin).
    if (yaw_d != 0.0f) {
        float c = cosf(yaw_d), s = sinf(yaw_d);
        float cx = up[1] * g_cam_head[2] - up[2] * g_cam_head[1];
        float cy = up[2] * g_cam_head[0] - up[0] * g_cam_head[2];
        float cz = up[0] * g_cam_head[1] - up[1] * g_cam_head[0];
        g_cam_head[0] = g_cam_head[0] * c + cx * s;
        g_cam_head[1] = g_cam_head[1] * c + cy * s;
        g_cam_head[2] = g_cam_head[2] * c + cz * s;
        float n = sqrtf(g_cam_head[0] * g_cam_head[0] + g_cam_head[1] * g_cam_head[1] +
                        g_cam_head[2] * g_cam_head[2]);
        g_cam_head[0] /= n; g_cam_head[1] /= n; g_cam_head[2] /= n;
    }
    g_cam_pitch += pitch_d;
    if (g_cam_pitch > 1.4f) g_cam_pitch = 1.4f;
    if (g_cam_pitch < -1.4f) g_cam_pitch = -1.4f;

    // Look dir = heading tilted toward/away from local up by pitch.
    float cpz = cosf(g_cam_pitch), spz = sinf(g_cam_pitch);
    float fwd[3] = {g_cam_head[0] * cpz + up[0] * spz,
                    g_cam_head[1] * cpz + up[1] * spz,
                    g_cam_head[2] * cpz + up[2] * spz};
    // Camera basis: right = normalize(cross(up, fwd)), screen-up = cross(fwd, right).
    float rgt[3] = {up[1] * fwd[2] - up[2] * fwd[1],
                    up[2] * fwd[0] - up[0] * fwd[2],
                    up[0] * fwd[1] - up[1] * fwd[0]};
    float rl = sqrtf(rgt[0] * rgt[0] + rgt[1] * rgt[1] + rgt[2] * rgt[2]);
    if (rl < 1e-5f) rl = 1e-5f;
    rgt[0] /= rl; rgt[1] /= rl; rgt[2] /= rl;
    float upv[3] = {fwd[1] * rgt[2] - fwd[2] * rgt[1],
                    fwd[2] * rgt[0] - fwd[0] * rgt[2],
                    fwd[0] * rgt[1] - fwd[1] * rgt[0]};
    for (int k = 0; k < 3; k++) { g_cam_fwd[k] = fwd[k]; g_cam_rgt[k] = rgt[k]; g_cam_upv[k] = upv[k]; }

    // --- movement ---
    float spd = g_cam_speed * dt * (g_keys[VK_SHIFT] ? 3.0f : 1.0f);
    if (g_keys['W']) {
        g_cam_eye[0] += fwd[0] * spd; g_cam_eye[1] += fwd[1] * spd; g_cam_eye[2] += fwd[2] * spd;
    }
    if (g_keys['S']) {
        g_cam_eye[0] -= fwd[0] * spd; g_cam_eye[1] -= fwd[1] * spd; g_cam_eye[2] -= fwd[2] * spd;
    }
    if (g_keys['D']) {
        g_cam_eye[0] += rgt[0] * spd; g_cam_eye[1] += rgt[1] * spd; g_cam_eye[2] += rgt[2] * spd;
    }
    if (g_keys['A']) {
        g_cam_eye[0] -= rgt[0] * spd; g_cam_eye[1] -= rgt[1] * spd; g_cam_eye[2] -= rgt[2] * spd;
    }
    // Ascend / descend are radial (away from / toward the planet centre).
    if (g_keys['E'] || g_keys[VK_SPACE]) {
        g_cam_eye[0] += up[0] * spd; g_cam_eye[1] += up[1] * spd; g_cam_eye[2] += up[2] * spd;
    }
    if (g_keys['Q'] || g_keys[VK_CONTROL]) {
        g_cam_eye[0] -= up[0] * spd; g_cam_eye[1] -= up[1] * spd; g_cam_eye[2] -= up[2] * spd;
    }
    // Gamepad analog movement (left stick = forward/strafe, RB/LB = up/down).
    if (padFwd != 0.0f || padStrafe != 0.0f || padUp != 0.0f) {
        g_cam_eye[0] += (fwd[0] * padFwd + rgt[0] * padStrafe + up[0] * padUp) * spd;
        g_cam_eye[1] += (fwd[1] * padFwd + rgt[1] * padStrafe + up[1] * padUp) * spd;
        g_cam_eye[2] += (fwd[2] * padFwd + rgt[2] * padStrafe + up[2] * padUp) * spd;
    }
    // Continuous SkyFly-style forward cruise (on by default; F toggles it).
    if (g_autofwd) {
        g_cam_eye[0] += fwd[0] * spd; g_cam_eye[1] += fwd[1] * spd; g_cam_eye[2] += fwd[2] * spd;
    }
    // Soft floor: stay just above the nearest planet's displaced surface.
    float frx = g_cam_eye[0] - Cn[0], fry = g_cam_eye[1] - Cn[1], frz = g_cam_eye[2] - Cn[2];
    er = sqrtf(frx * frx + fry * fry + frz * frz);
    if (er < 1e-4f) er = 1e-4f;
    float fux = frx / er, fuy = fry / er, fuz = frz / er;
    float gh = fl_terrH(pkind, fux, fuy, fuz);
    if (pkind == 0 && gh < 0.0f) gh = 0.0f;  // Earth water surface sits at sea level
    float minr = Rn + gh + 1.6f;
    if (er < minr) {
        g_cam_eye[0] = Cn[0] + fux * minr;
        g_cam_eye[1] = Cn[1] + fuy * minr;
        g_cam_eye[2] = Cn[2] + fuz * minr;
    }
}

static int planet_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    (void)ctx;
    (void)w;
    (void)h;
    ID3DBlob *vsb = compile_hlsl(kPlanetHLSL, "VSMain", "vs_4_0");
    ID3DBlob *psb = compile_hlsl(kPlanetHLSL, "PSMain", "ps_4_0");
    if (!vsb || !psb) return 1;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &g_planet.vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &g_planet.ps);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);

    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.ByteWidth = sizeof(PlanetCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_planet.cbo);

    D3D11_RASTERIZER_DESC rd;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    ID3D11Device_CreateRasterizerState(dev, &rd, &g_planet.rs);

    // Reset the camera + input to a known state and arm the wndproc input path.
    // Start standing on the globe's surface at a scenic spot, looking along the
    // terrain toward the horizon.
    {
        float dx = 0.743f, dy = 0.210f, dz = 0.635f;
        float dl = sqrtf(dx * dx + dy * dy + dz * dz);
        dx /= dl; dy /= dl; dz /= dl;
        float gh = fl_terrH(0, dx, dy, dz);  // start on Earth
        if (gh < 0.0f) gh = 0.0f;
        float sr = FL_RA + gh + 6.0f;
        g_cam_eye[0] = dx * sr;
        g_cam_eye[1] = dy * sr;
        g_cam_eye[2] = dz * sr;
        g_cam_up[0] = dx; g_cam_up[1] = dy; g_cam_up[2] = dz;  // start aligned to Earth up
        // heading = a surface tangent (perpendicular to up); start looking slightly
        // down toward the horizon via a small negative pitch.
        float tx = dz, ty = 0.0f, tz = -dx;  // cross(up,(0,1,0)) -> a tangent direction
        float td = tx * dx + ty * dy + tz * dz;
        tx -= dx * td; ty -= dy * td; tz -= dz * td;
        float tl = sqrtf(tx * tx + ty * ty + tz * tz);
        if (tl < 1e-4f) { tx = 1.0f; ty = 0.0f; tz = 0.0f; tl = 1.0f; }
        g_cam_head[0] = tx / tl; g_cam_head[1] = ty / tl; g_cam_head[2] = tz / tl;
        g_cam_pitch = -0.12f;
    }
    g_cam_speed = 22.0f;
    g_autofwd = 1;
    g_mousesteer = 1;
    memset(g_keys, 0, sizeof(g_keys));
    fl_xinput_load();  // arm controller support (no-op if no XInput / no pad)
    g_freelook = 1;
    return (g_planet.vs && g_planet.ps && g_planet.cbo && g_planet.rs) ? 0 : 1;
}

static void planet_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    planet_update(t);
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_planet.cbo, 0,
                                          D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        PlanetCB *cb = (PlanetCB *)m.pData;
        cb->eye[0] = g_cam_eye[0];
        cb->eye[1] = g_cam_eye[1];
        cb->eye[2] = g_cam_eye[2];
        cb->fwd[0] = g_cam_fwd[0]; cb->fwd[1] = g_cam_fwd[1]; cb->fwd[2] = g_cam_fwd[2];
        cb->rgt[0] = g_cam_rgt[0]; cb->rgt[1] = g_cam_rgt[1]; cb->rgt[2] = g_cam_rgt[2];
        cb->upv[0] = g_cam_upv[0]; cb->upv[1] = g_cam_upv[1]; cb->upv[2] = g_cam_upv[2];
        cb->aspect = aspect;
        cb->iTime = (float)t;
        cb->pad0 = cb->pad1 = cb->pad2 = 0.0f;
        cb->pad3[0] = cb->pad3[1] = cb->pad3[2] = 0.0f;
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_planet.cbo, 0);
    }
    ID3D11DeviceContext_RSSetState(ctx, g_planet.rs);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_planet.vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, g_planet.ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &g_planet.cbo);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
}

static void planet_cleanup(void) {
    g_freelook = 0;
    g_autofwd = 0;
    g_free_hwnd = NULL;
    if (g_planet.rs) ID3D11RasterizerState_Release(g_planet.rs);
    if (g_planet.cbo) ID3D11Buffer_Release(g_planet.cbo);
    if (g_planet.ps) ID3D11PixelShader_Release(g_planet.ps);
    if (g_planet.vs) ID3D11VertexShader_Release(g_planet.vs);
    memset(&g_planet, 0, sizeof(g_planet));
}

// ==================== SkyFly Free Look scene (original) ====================

// ============================ Free Look scene ===============================
// Interactive SkyFly homage: a fullscreen-triangle heightfield raymarcher whose
// camera (eye + yaw/pitch) is driven by the keyboard/mouse instead of iTime, so
// the user flies the view around procedural fog terrain. 100% original content.
//   WASD / arrows : move        drag (left button) : look
//   arrows        : also look   mouse wheel        : speed
//   E/Space, Q/Ctrl : up/down   Shift : boost       ESC : quit
typedef struct {
    float eye[3];
    float yaw;
    float pitch;
    float aspect;
    float iTime;
    float pad;
} FreeCB;

static const char kFreeLookHLSL[] =
    "cbuffer CB:register(b0){float3 eye;float yaw;float pitch;float aspect;float iTime;float pad;}\n"
    "struct VSOut{float4 pos:SV_POSITION;float2 ndc:TEXCOORD0;};\n"
    "VSOut VSMain(uint vid:SV_VertexID){VSOut o;float2 p=float2((vid<<1)&2,vid&2);"
    "o.pos=float4(p*2.0-1.0,0.0,1.0);o.ndc=o.pos.xy;return o;}\n"
    "#define SEA 0.0\n"
    "#define CL0 55.0\n"
    "#define CL1 92.0\n"
    "float h21(float2 p){p=frac(p*float2(123.34,456.21));p+=dot(p,p+45.32);return frac(p.x*p.y);}\n"
    "float h31(float3 p){p=frac(p*0.1031);p+=dot(p,p.yzx+33.33);return frac((p.x+p.y)*p.z);}\n"
    "float n2(float2 p){float2 i=floor(p),f=frac(p);float2 u=f*f*(3.0-2.0*f);\n"
    "  float a=h21(i),b=h21(i+float2(1,0)),c=h21(i+float2(0,1)),d=h21(i+float2(1,1));\n"
    "  return lerp(lerp(a,b,u.x),lerp(c,d,u.x),u.y);}\n"
    "float n3(float3 p){float3 i=floor(p),f=frac(p);f=f*f*(3.0-2.0*f);float2 e=float2(0,1);\n"
    "  float x00=lerp(h31(i+e.xxx),h31(i+e.yxx),f.x),x10=lerp(h31(i+e.xyx),h31(i+e.yyx),f.x);\n"
    "  float x01=lerp(h31(i+e.xxy),h31(i+e.yxy),f.x),x11=lerp(h31(i+e.xyy),h31(i+e.yyy),f.x);\n"
    "  return lerp(lerp(x00,x10,f.y),lerp(x01,x11,f.y),f.z);}\n"
    "float fbm2(float2 p){float s=0.0,a=0.5;float2x2 m=float2x2(1.6,1.2,-1.2,1.6);\n"
    "  [unroll] for(int i=0;i<5;i++){s+=a*n2(p);p=mul(m,p);a*=0.5;}return s;}\n"
    "float rdg(float2 p){float s=0.0,a=0.5;float2x2 m=float2x2(1.6,1.2,-1.2,1.6);\n"
    "  [unroll] for(int i=0;i<3;i++){float v=1.0-abs(n2(p)*2.0-1.0);s+=a*v*v;p=mul(m,p);a*=0.5;}return s;}\n"
    "float fbm3(float3 p){float s=0.0,a=0.5;\n"
    "  [unroll] for(int i=0;i<4;i++){s+=a*n3(p);p*=2.03;a*=0.5;}return s;}\n"
    "float terr(float2 p){return fbm2(p*0.045)*20.0+rdg(p*0.03)*14.0-7.0;}\n"
    "float starf(float3 rd){\n"
    "  float2 a=float2(atan2(rd.z,rd.x)*0.1591,acos(clamp(rd.y,-1.0,1.0))*0.3183);\n"
    "  float2 uv=a*float2(220.0,150.0);float2 id=floor(uv),f=frac(uv);\n"
    "  float pr=h21(id);if(pr<0.86) return 0.0;\n"
    "  float2 c=float2(h21(id+3.1),h21(id+7.7));\n"
    "  float d=length(f-c);float s=smoothstep(0.16,0.0,d);\n"
    "  float tw=0.65+0.35*sin(iTime*2.5+pr*43.0);\n"
    "  return s*(0.55+0.6*pr)*tw;}\n"
    "float3 skyc(float3 rd,float3 sun,float sp){\n"
    "  float3 day=lerp(float3(0.55,0.72,0.97),float3(0.10,0.26,0.60),saturate(rd.y));\n"
    "  day=lerp(day,float3(0.85,0.89,0.96),pow(1.0-saturate(abs(rd.y)),8.0)*(1.0-sp));\n"
    "  float3 col=lerp(day,float3(0.008,0.01,0.025),sp);\n"
    "  col+=starf(rd)*sp*1.3;\n"
    "  float s=saturate(dot(rd,sun));\n"
    "  col+=pow(s,3000.0)*float3(1.0,0.97,0.9)*4.0;\n"
    "  col+=pow(s,120.0)*float3(1.0,0.8,0.55)*(1.0-sp*0.7);\n"
    "  return col;}\n"
    "float cden(float3 p,float tm){float3 q=p*0.016+float3(tm*0.02,0.0,tm*0.013);\n"
    "  float d=fbm3(q);float hb=saturate((p.y-CL0)/(CL1-CL0));\n"
    "  float shp=smoothstep(0.0,0.3,hb)*smoothstep(1.0,0.65,hb);\n"
    "  return saturate(d-0.5)*shp*2.2;}\n"
    "float3 clouds(float3 ro,float3 rd,float tmax,float3 sun,float3 bg,float sp,float tm){\n"
    "  if(abs(rd.y)<1e-4 && (ro.y<CL0||ro.y>CL1)) return bg;\n"
    "  float ta=(CL0-ro.y)/rd.y,tb=(CL1-ro.y)/rd.y;\n"
    "  float t0=max(min(ta,tb),0.0),t1=min(max(ta,tb),tmax);\n"
    "  if(abs(rd.y)<1e-4){t0=0.0;t1=min(tmax,700.0);}\n"
    "  if(t1<=t0) return bg;\n"
    "  t1=min(t1,t0+700.0);float dt=(t1-t0)/18.0;float T=1.0;float3 acc=float3(0,0,0);\n"
    "  [loop] for(int i=0;i<18;i++){float t=t0+(float(i)+0.5)*dt;float3 p=ro+rd*t;\n"
    "    float den=cden(p,tm);\n"
    "    if(den>0.01){float ls=cden(p+sun*7.0,tm);float lit=saturate(den-ls)*1.6+0.3;\n"
    "      float3 c=lerp(float3(0.42,0.47,0.58),float3(1.0,1.0,1.02),lit)*(1.0-sp*0.5);\n"
    "      float a=saturate(den*dt*0.22);acc+=T*a*c;T*=(1.0-a);if(T<0.02)break;}}\n"
    "  return bg*T+acc;}\n"
    "float4 PSMain(VSOut i):SV_Target{\n"
    "  float cp=cos(pitch),spp=sin(pitch),cy=cos(yaw),sy=sin(yaw);\n"
    "  float3 fwd=float3(cy*cp,spp,sy*cp);\n"
    "  float3 rgt=normalize(cross(float3(0,1,0),fwd));\n"
    "  float3 upv=cross(fwd,rgt);\n"
    "  float2 uv=i.ndc;uv.x*=aspect;\n"
    "  float3 rd=normalize(fwd+uv.x*rgt*0.72+uv.y*upv*0.72);\n"
    "  float3 ro=eye;float tm=iTime;\n"
    "  float3 sun=normalize(float3(-0.45,0.5,0.4));\n"
    "  float sp=smoothstep(120.0,340.0,ro.y);\n"
    "  float t=0.4,hit=-1.0;bool can=!(rd.y>0.0 && ro.y>42.0);\n"
    "  if(can){[loop] for(int s=0;s<150;s++){float3 p=ro+rd*t;\n"
    "    float sf=max(terr(p.xz),SEA);float d=p.y-sf;\n"
    "    if(d<0.003*t+0.02){hit=t;break;}t+=max(d*0.5,0.5);if(t>3000.0)break;}}\n"
    "  float3 col;float tmax;\n"
    "  if(hit>0.0){float3 p=ro+rd*hit;float e=0.6;\n"
    "    float hl=max(terr(p.xz-float2(e,0)),SEA),hr=max(terr(p.xz+float2(e,0)),SEA);\n"
    "    float hb=max(terr(p.xz-float2(0,e)),SEA),hf=max(terr(p.xz+float2(0,e)),SEA);\n"
    "    float3 n=normalize(float3(hl-hr,2.0*e,hb-hf));float realh=terr(p.xz);\n"
    "    float3 sky=skyc(rd,sun,sp);\n"
    "    if(realh<SEA-0.05){float3 wn=float3(0,1,0);\n"
    "      float fr=pow(1.0-saturate(dot(-rd,wn)),4.0);\n"
    "      float3 rfl=skyc(reflect(rd,wn),sun,sp);\n"
    "      col=lerp(float3(0.02,0.08,0.13),rfl,0.35+0.65*fr);\n"
    "      col+=pow(saturate(dot(reflect(rd,wn),sun)),250.0)*1.6;\n"
    "    }else{float diff=saturate(dot(n,sun))*0.9+0.12;\n"
    "      float3 amb=float3(0.35,0.45,0.6)*0.35;float slope=saturate(1.0-n.y);\n"
    "      float3 grass=float3(0.17,0.38,0.14),rock=float3(0.33,0.29,0.25),snow=float3(0.95,0.97,1.0),sand=float3(0.74,0.68,0.47);\n"
    "      float3 alb=grass;alb=lerp(alb,sand,smoothstep(0.6,0.0,realh));\n"
    "      alb=lerp(alb,rock,smoothstep(0.32,0.6,slope));\n"
    "      alb=lerp(alb,snow,smoothstep(13.0,21.0,realh)*saturate(1.0-slope*1.3));\n"
    "      col=alb*(diff*float3(1.0,0.96,0.9)+amb);}\n"
    "    float fog=1.0-exp(-hit*hit*(1.6e-7+sp*1.2e-6));col=lerp(col,sky,fog);tmax=hit;\n"
    "  }else{col=skyc(rd,sun,sp);tmax=4000.0;}\n"
    "  col=clouds(ro,rd,tmax,sun,col,sp,tm);\n"
    "  col=pow(saturate(col),1.0/2.2);\n"
    "  return float4(col,1.0);\n"
    "}\n";

static struct {
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11Buffer *cbo;
    ID3D11RasterizerState *rs;
} g_free;

static void freelook_update(double t) {
    // scene->frame() doesn't pass dt, so derive it from the monotonic elapsed t.
    static double last = -1.0;
    if (last < 0.0) last = t;
    float dt = (float)(t - last);
    last = t;
    if (dt > 0.05f) dt = 0.05f;  // clamp first-frame / hitch spikes
    if (dt < 0.0f) dt = 0.0f;

    float look = 1.7f * dt;
    if (g_keys[VK_LEFT]) g_cam_yaw -= look;
    if (g_keys[VK_RIGHT]) g_cam_yaw += look;
    if (g_keys[VK_UP]) g_cam_pitch += look;
    if (g_keys[VK_DOWN]) g_cam_pitch -= look;

    // Joystick steering from the cursor's offset from the window centre (only while
    // the cursor is over the window) -- steer just by moving the mouse, no buttons.
    // Injected path (ImGui shell) wins when active; else read the real cursor.
    if (g_mousesteer) {
        float nx = 0.0f, ny = 0.0f;
        int have = 0;
        if (g_inject_steer) {
            nx = g_inject_nx; ny = g_inject_ny; have = 1;
        } else if (g_free_hwnd && g_w > 0 && g_h > 0) {
            POINT cur;
            if (GetCursorPos(&cur) && ScreenToClient(g_free_hwnd, &cur) && cur.x >= 0 &&
                cur.y >= 0 && cur.x < g_w && cur.y < g_h) {
                nx = (cur.x - g_w * 0.5f) / (g_w * 0.5f);
                ny = (cur.y - g_h * 0.5f) / (g_h * 0.5f);
                have = 1;
            }
        }
        if (have) {
            const float dz = 0.10f;  // centre dead-zone so a parked cursor doesn't drift
            nx = (nx > dz) ? (nx - dz) / (1.0f - dz) : (nx < -dz ? (nx + dz) / (1.0f - dz) : 0.0f);
            ny = (ny > dz) ? (ny - dz) / (1.0f - dz) : (ny < -dz ? (ny + dz) / (1.0f - dz) : 0.0f);
            float steer = 2.0f * dt;
            g_cam_yaw += nx * steer;
            g_cam_pitch -= ny * steer;
        }
    }
    if (g_cam_pitch > 1.5f) g_cam_pitch = 1.5f;
    if (g_cam_pitch < -1.5f) g_cam_pitch = -1.5f;

    float cp = cosf(g_cam_pitch), sp = sinf(g_cam_pitch);
    float cy = cosf(g_cam_yaw), sy = sinf(g_cam_yaw);
    float fwd[3] = {cy * cp, sp, sy * cp};
    // right = normalize(cross((0,1,0), fwd)) = normalize(fwd.z, 0, -fwd.x)
    float rx = fwd[2], rz = -fwd[0];
    float rl = sqrtf(rx * rx + rz * rz);
    if (rl > 1e-5f) {
        rx /= rl;
        rz /= rl;
    }

    float spd = g_cam_speed * dt * (g_keys[VK_SHIFT] ? 3.0f : 1.0f);
    if (g_keys['W']) {
        g_cam_eye[0] += fwd[0] * spd;
        g_cam_eye[1] += fwd[1] * spd;
        g_cam_eye[2] += fwd[2] * spd;
    }
    if (g_keys['S']) {
        g_cam_eye[0] -= fwd[0] * spd;
        g_cam_eye[1] -= fwd[1] * spd;
        g_cam_eye[2] -= fwd[2] * spd;
    }
    if (g_keys['D']) {
        g_cam_eye[0] += rx * spd;
        g_cam_eye[2] += rz * spd;
    }
    if (g_keys['A']) {
        g_cam_eye[0] -= rx * spd;
        g_cam_eye[2] -= rz * spd;
    }
    if (g_keys['E'] || g_keys[VK_SPACE]) g_cam_eye[1] += spd;
    if (g_keys['Q'] || g_keys[VK_CONTROL]) g_cam_eye[1] -= spd;
    // Continuous SkyFly-style forward cruise (on by default; F toggles it).
    if (g_autofwd) {
        g_cam_eye[0] += fwd[0] * spd;
        g_cam_eye[1] += fwd[1] * spd;
        g_cam_eye[2] += fwd[2] * spd;
    }
    if (g_cam_eye[1] < 0.5f) g_cam_eye[1] = 0.5f;  // soft floor so we don't dive far underground
}

static int freelook_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    (void)ctx;
    (void)w;
    (void)h;
    ID3DBlob *vsb = compile_hlsl(kFreeLookHLSL, "VSMain", "vs_4_0");
    ID3DBlob *psb = compile_hlsl(kFreeLookHLSL, "PSMain", "ps_4_0");
    if (!vsb || !psb) return 1;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &g_free.vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &g_free.ps);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);

    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.ByteWidth = sizeof(FreeCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_free.cbo);

    D3D11_RASTERIZER_DESC rd;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    ID3D11Device_CreateRasterizerState(dev, &rd, &g_free.rs);

    // Reset the camera + input to a known state and arm the wndproc input path.
    g_cam_eye[0] = 0.0f;
    g_cam_eye[1] = 8.0f;
    g_cam_eye[2] = 0.0f;
    g_cam_yaw = 1.5707963f;
    g_cam_pitch = -0.12f;
    g_cam_speed = 22.0f;
    g_autofwd = 1;
    g_mousesteer = 1;
    memset(g_keys, 0, sizeof(g_keys));
    g_freelook = 1;
    return (g_free.vs && g_free.ps && g_free.cbo && g_free.rs) ? 0 : 1;
}

static void freelook_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    freelook_update(t);
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_free.cbo, 0,
                                          D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        FreeCB *cb = (FreeCB *)m.pData;
        cb->eye[0] = g_cam_eye[0];
        cb->eye[1] = g_cam_eye[1];
        cb->eye[2] = g_cam_eye[2];
        cb->yaw = g_cam_yaw;
        cb->pitch = g_cam_pitch;
        cb->aspect = aspect;
        cb->iTime = (float)t;
        cb->pad = 0.0f;
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_free.cbo, 0);
    }
    ID3D11DeviceContext_RSSetState(ctx, g_free.rs);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_free.vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, g_free.ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &g_free.cbo);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
}

static void freelook_cleanup(void) {
    g_freelook = 0;
    g_autofwd = 0;
    g_free_hwnd = NULL;
    if (g_free.rs) ID3D11RasterizerState_Release(g_free.rs);
    if (g_free.cbo) ID3D11Buffer_Release(g_free.cbo);
    if (g_free.ps) ID3D11PixelShader_Release(g_free.ps);
    if (g_free.vs) ID3D11VertexShader_Release(g_free.vs);
    memset(&g_free, 0, sizeof(g_free));
}

// ------------------------------ BANDING test --------------------------------
// A deliberate colour-banding torture card for testing debanding/dithering in
// the host compositor (and as a reference for what "fixed" looks like).
//
// The pixel shader writes smooth float gradients which the 8-bit R8G8B8A8_UNORM
// swapchain quantises to 256 levels -> visible Mach-band steps. Several strips
// stress different cases; the dark ramp (0..16/255) shows the worst banding.
//
//   D = toggle in-app dither ON/OFF   (OFF = raw banding "before";
//                                       ON  = sub-LSB dither "after")
//   M = cycle dither pattern: IGN (interleaved-gradient noise) / white noise /
//       Bayer 8x8 ordered
//
// When dither is ON the shader adds +/-0.5 LSB before the hardware rounds to
// 8-bit, which breaks the bands the same way a debander does. Static (no time
// animation) so frozen-frame A/B captures compare cleanly.
static const char *kBandingHLSL =
    "cbuffer CB:register(b0){float iTime;float iAspect;float iDither;float iMethod;}\n"
    "struct VSOut{float4 pos:SV_POSITION;float2 ndc:TEXCOORD0;};\n"
    "VSOut VSMain(uint vid:SV_VertexID){VSOut o;float2 p=float2((vid<<1)&2,vid&2);"
    "o.pos=float4(p*2.0-1.0,0.0,1.0);o.ndc=o.pos.xy;return o;}\n"
    "float3 hsv2rgb(float3 c){float3 q=abs(frac(c.xxx+float3(1.0,2.0/3.0,1.0/3.0))*6.0-3.0);"
    "return c.z*lerp(float3(1.0,1.0,1.0),saturate(q-1.0),c.y);}\n"
    // Interleaved-gradient noise (Jimenez) in [0,1) -- a cheap ordered dither.
    "float ign(float2 p){return frac(52.9829189*frac(dot(p,float2(0.06711056,0.00583715))));}\n"
    // White-noise hash in [0,1).
    "float hash21(float2 p){p=frac(p*float2(123.34,456.21));p+=dot(p,p+45.32);return frac(p.x*p.y);}\n"
    // Recursive Bayer 8x8 ordered matrix in [0,1).
    "float bayer2(float2 a){a=floor(a);return frac(a.x*0.5+a.y*a.y*0.75);}\n"
    "float bayer4(float2 a){return bayer2(0.5*a)*0.25+bayer2(a);}\n"
    "float bayer8(float2 a){return bayer4(0.5*a)*0.25+bayer2(a);}\n"
    "float4 PSMain(VSOut inp):SV_TARGET{\n"
    "  float u=inp.ndc.x*0.5+0.5;\n"             // 0 left .. 1 right
    "  float v=1.0-(inp.ndc.y*0.5+0.5);\n"       // 0 top .. 1 bottom
    "  int strip=(int)(v*6.0);\n"
    "  float3 col;\n"
    "  if(strip==0)      col=float3(u,u,u);\n"            // full grayscale 0..1
    "  else if(strip==1) col=float3(u,u,u)*0.0625;\n"     // dark ramp 0..16/255 (worst bands)
    "  else if(strip==2) col=float3(u,0.0,0.0);\n"        // red ramp
    "  else if(strip==3) col=float3(0.0,u,0.0);\n"        // green ramp
    "  else if(strip==4) col=float3(0.0,0.0,u);\n"        // blue ramp
    "  else              col=hsv2rgb(float3(u,0.55,0.45));\n"  // dark hue sweep (chroma bands)
    "  if(iDither>0.5){\n"
    "    float d=(iMethod<0.5)?ign(inp.pos.xy):(iMethod<1.5)?hash21(inp.pos.xy):bayer8(inp.pos.xy);\n"
    "    col+=(d-0.5)/255.0;\n"                  // +/-0.5 LSB before the 8-bit round
    "  }\n"
    "  return float4(col,1.0);\n"
    "}\n";

typedef struct {
    float iTime;
    float iAspect;
    float iDither;
    float iMethod;
} BandCB;

static struct {
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11Buffer *cbo;
    ID3D11RasterizerState *rs;
} g_band;

static int band_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    (void)ctx;
    (void)w;
    (void)h;
    ID3DBlob *vsb = compile_hlsl(kBandingHLSL, "VSMain", "vs_4_0");
    ID3DBlob *psb = compile_hlsl(kBandingHLSL, "PSMain", "ps_4_0");
    if (!vsb || !psb) return 1;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &g_band.vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &g_band.ps);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);
    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.ByteWidth = sizeof(BandCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_band.cbo);
    D3D11_RASTERIZER_DESC rd;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    ID3D11Device_CreateRasterizerState(dev, &rd, &g_band.rs);
    g_scene_hud[0] = '\0';
    return (g_band.vs && g_band.ps && g_band.cbo && g_band.rs) ? 0 : 1;
}

static void band_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    // Edge-detected key toggles (g_keys is held-state; track the previous frame).
    static int prev_d = 0, prev_m = 0;
    static int dither = 0, method = 0;
    int d_now = g_keys['D'] ? 1 : 0, m_now = g_keys['M'] ? 1 : 0;
    if (d_now && !prev_d) dither = !dither;
    if (m_now && !prev_m) method = (method + 1) % 3;
    prev_d = d_now;
    prev_m = m_now;

    const char *mn = (method == 0) ? "IGN" : (method == 1) ? "Noise" : "Bayer8";
    snprintf(g_scene_hud, sizeof(g_scene_hud), "Dither %s (%s)  [D/M]",
             dither ? "ON" : "OFF", mn);

    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_band.cbo, 0,
                                          D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        BandCB *cb = (BandCB *)m.pData;
        cb->iTime = (float)t;
        cb->iAspect = aspect;
        cb->iDither = dither ? 1.0f : 0.0f;
        cb->iMethod = (float)method;
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_band.cbo, 0);
    }
    ID3D11DeviceContext_RSSetState(ctx, g_band.rs);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_band.vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, g_band.ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &g_band.cbo);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
}

static void band_cleanup(void) {
    if (g_band.rs) ID3D11RasterizerState_Release(g_band.rs);
    if (g_band.cbo) ID3D11Buffer_Release(g_band.cbo);
    if (g_band.ps) ID3D11PixelShader_Release(g_band.ps);
    if (g_band.vs) ID3D11VertexShader_Release(g_band.vs);
    memset(&g_band, 0, sizeof(g_band));
    g_scene_hud[0] = '\0';
}

// ====================== Scaling Tests (compositor torture) ==================
// A set of static, no-AA, pixel-exact, high-frequency cards. THIS APP DOES NOT
// SCALE -- it only renders crisp content at the swapchain (= container render-)
// resolution; the Bannerlator host compositor upscales to the panel and the
// user A/Bs scaling modes (None/Linear/Nearest/SGSR/FSR/FSR-Fit/Sharpen/NIS)
// in the in-game drawer. High-frequency 1px detail is what makes the upscalers
// diverge (a smooth scene looks identical under every mode).
//
// One unified pixel shader switches on iCard (0..5):
//   0 combo       4 tiled quadrants: zone TL / grid TR / checker BL / wedge BR
//   1 zoneplate   full-screen 0.5+0.5*cos(k*r^2), k tuned so rings hit Nyquist
//   2 wedge       full-screen ~64-spoke siemens star + top freq-sweep bar
//   3 grid        1px lines on a 4px pitch + thin diagonals at several slopes
//   4 checker     1/2/4px checkerboard zones (left/middle/right thirds)
//   5 edges       4x4 grid of hard-edged shapes at many orientations (halos)
//
// Rules: no AA / no MSAA / no smoothstep; static (iTime plumbed but unused);
// pixel-exact via int2 p = (int2)inp.pos.xy; fullscreen triangle; CULL_NONE;
// 8-bit R8G8B8A8_UNORM, no post. Keys: C cycle card, K toggle color, A aspect.
static const char *kScaleHLSL =
    "cbuffer CB:register(b0){float iTime;float iAspect;float2 iResolution;"
    "float iCard;float iColor;float iAspectMode;float pad;}\n"
    "struct VSOut{float4 pos:SV_POSITION;float2 ndc:TEXCOORD0;};\n"
    "VSOut VSMain(uint vid:SV_VertexID){VSOut o;float2 q=float2((vid<<1)&2,vid&2);"
    "o.pos=float4(q*2.0-1.0,0.0,1.0);o.ndc=o.pos.xy;return o;}\n"
    "float4 PSMain(VSOut inp):SV_TARGET{\n"
    "  int2  p   = (int2)inp.pos.xy;\n"          // exact device pixel at render-res
    "  float2 res = iResolution;\n"
    "  const float PI = 3.14159265;\n"
    // Optional 4:3 letterbox: render content into a centered res.y*4/3 region so
    // the render-res aspect != panel aspect (exercises FSR fill vs FSR-Fit).
    "  if(iAspectMode>0.5){\n"
    "    float target=res.y*(4.0/3.0);\n"
    "    float x0=(res.x-target)*0.5;\n"
    "    if(inp.pos.x<x0||inp.pos.x>x0+target) return float4(0,0,0,1);\n"
    "  }\n"
    "  int card=(int)(iCard+0.5);\n"
    "  float v=0.0;\n"
    "  if(card==0){\n"                            // ---- 0: COMBO (4 quadrants) ----
    "    bool right =inp.pos.x>res.x*0.5;\n"
    "    bool bottom=inp.pos.y>res.y*0.5;\n"
    "    if(!right&&!bottom){\n"                  // TL: zone plate (rings -> Nyquist at quad corner)
    "      float2 c=inp.pos.xy-res*0.25;\n"
    "      float r2=dot(c,c);\n"
    "      float Rq=length(res*0.25);\n"
    "      float k=1.5708/max(Rq,1.0);\n"
    "      v=0.5+0.5*cos(k*r2);\n"
    "    } else if(right&&!bottom){\n"            // TR: 1px grid + diagonals
    "      v=((p.x%4)==0||(p.y%4)==0)?1.0:0.0;\n"
    "      if(((p.x+p.y)%8)==0)   v=1.0;\n"        // 45 deg
    "      if(((p.x-p.y)%8)==0)   v=1.0;\n"        // -45 deg
    "      if(((p.x+2*p.y)%12)==0)v=1.0;\n"        // ~26.5 deg
    "    } else if(!right&&bottom){\n"            // BL: 1px/2px checkerboard
    "      int cell=(inp.pos.x<res.x*0.25)?1:2;\n"
    "      v=(((p.x/cell)^(p.y/cell))&1)?1.0:0.0;\n"
    "    } else {\n"                              // BR: resolution wedge (period shrinks toward right)
    "      float lx=inp.pos.x-res.x*0.5;\n"
    "      float period=lerp(16.0,2.0,saturate(lx/(res.x*0.5)));\n"
    "      v=(frac(inp.pos.x/period)<0.5)?1.0:0.0;\n"
    "    }\n"
    "  } else if(card==1){\n"                     // ---- 1: ZONE PLATE (full) ----
    "    float2 c=inp.pos.xy-res*0.5;\n"
    "    float r2=dot(c,c);\n"
    "    float R=length(res*0.5);\n"              // center -> corner distance
    "    float k=1.5708/max(R,1.0);\n"            // rings approach ~1px (Nyquist) at the corners
    "    v=0.5+0.5*cos(k*r2);\n"
    "  } else if(card==2){\n"                     // ---- 2: RESOLUTION WEDGE / SIEMENS ----
    "    if(inp.pos.y<res.y*0.12){\n"             // top ~12%: horizontal frequency sweep (16px -> ~1.5px)
    "      float period=lerp(16.0,1.5,saturate(inp.pos.x/res.x));\n"
    "      v=(frac(inp.pos.x/period)<0.5)?1.0:0.0;\n"
    "    } else {\n"                              // siemens star: spokes converge sub-pixel toward center
    "      float cx=res.x*0.5, cy=res.y*0.5;\n"
    "      float ang=atan2(inp.pos.y-cy,inp.pos.x-cx);\n"
    "      v=(frac(ang/(2.0*PI)*64.0)<0.5)?1.0:0.0;\n"
    "    }\n"
    "  } else if(card==3){\n"                     // ---- 3: LINES & DIAGONALS (1px) ----
    "    v=((p.x%4)==0||(p.y%4)==0)?1.0:0.0;\n"   // 1px lines on a 4px pitch
    "    if(((p.x+p.y)%8)==0)   v=1.0;\n"          // 45 deg
    "    if(((p.x-p.y)%8)==0)   v=1.0;\n"          // -45 deg
    "    if(((p.x+2*p.y)%12)==0)v=1.0;\n"          // ~26.5 deg
    "    if(((2*p.x+p.y)%12)==0)v=1.0;\n"          // ~63.4 deg
    "  } else if(card==4){\n"                     // ---- 4: CHECKERBOARD (1/2/4px zones) ----
    "    int t1=(int)(res.x/3.0), t2=(int)(res.x*2.0/3.0);\n"
    "    int cell=(p.x<t1)?1:((p.x<t2)?2:4);\n"   // 1px left third, 2px middle, 4px right
    "    v=(((p.x/cell)^(p.y/cell))&1)?1.0:0.0;\n"
    "  } else {\n"                                // ---- 5: HARD EDGES (overshoot/halo torture) ----
    "    float2 csz=res/4.0;\n"                   // 4x4 grid of cells
    "    int cxi=(int)(inp.pos.x/csz.x), cyi=(int)(inp.pos.y/csz.y);\n"
    "    float2 lc=frac(inp.pos.xy/csz)-0.5;\n"   // -0.5..0.5 within the cell
    "    float a=(float)((cxi+2*cyi)&7)*(PI/8.0);\n" // per-cell orientation (multiples of 22.5 deg)
    "    float s=sin(a), co=cos(a);\n"
    "    float2 r=float2(lc.x*co-lc.y*s, lc.x*s+lc.y*co);\n"
    "    int shape=(cxi+cyi)&3;\n"
    "    if(shape==0)      v=step(length(lc),0.36);\n"               // circle (rotation-invariant)
    "    else if(shape==1) v=step(max(abs(r.x),abs(r.y)),0.34);\n"   // square (rotated)
    "    else if(shape==2) v=(r.y>-0.4 && abs(r.x)<(r.y+0.4)*0.45)?1.0:0.0;\n" // triangle (rotated)
    "    else              v=step(abs(r.x)+abs(r.y),0.40);\n"        // diamond (rotated)
    "  }\n"
    "  float3 col=(iColor>0.5)? v*float3(1.0,0.15,0.5) : v.xxx;\n"   // grayscale vs saturated chroma edges
    "  return float4(col,1.0);\n"
    "}\n";

typedef struct {
    float iTime, iAspect;
    float resx, resy;
    float iCard, iColor, iAspectMode, pad;
} ScaleCB;

static struct {
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11Buffer *cbo;
    ID3D11RasterizerState *rs;
    int w, h;
    int card, color, aspectMode;
    unsigned char prevC, prevK, prevA;
} g_scale;

// Shared init: compiles the unified shader, builds the dynamic cbuffer + a
// solid CULL_NONE rasterizer, stashes the render-res (w,h) for iResolution,
// and opens on startcard. The six scz_*_init wrappers below just pick the card.
static int scale_init_card(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h, int startcard) {
    (void)ctx;
    ID3DBlob *vsb = compile_hlsl(kScaleHLSL, "VSMain", "vs_4_0");
    ID3DBlob *psb = compile_hlsl(kScaleHLSL, "PSMain", "ps_4_0");
    if (!vsb || !psb) return 1;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &g_scale.vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &g_scale.ps);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);
    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.ByteWidth = sizeof(ScaleCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_scale.cbo);
    D3D11_RASTERIZER_DESC rd;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    ID3D11Device_CreateRasterizerState(dev, &rd, &g_scale.rs);
    g_scale.w = w;
    g_scale.h = h;
    g_scale.card = startcard;
    g_scale.color = 0;
    g_scale.aspectMode = 0;
    g_scale.prevC = g_scale.prevK = g_scale.prevA = 0;
    g_scene_hud[0] = '\0';
    return (g_scale.vs && g_scale.ps && g_scale.cbo && g_scale.rs) ? 0 : 1;
}

static int scz_combo_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    return scale_init_card(dev, ctx, w, h, 0);
}
static int scz_zone_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    return scale_init_card(dev, ctx, w, h, 1);
}
static int scz_wedge_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    return scale_init_card(dev, ctx, w, h, 2);
}
static int scz_grid_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    return scale_init_card(dev, ctx, w, h, 3);
}
static int scz_checker_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    return scale_init_card(dev, ctx, w, h, 4);
}
static int scz_edges_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    return scale_init_card(dev, ctx, w, h, 5);
}

static void scale_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    // Edge-detected key toggles (g_keys is held-state; track the previous frame).
    unsigned char c_now = g_keys['C'] ? 1 : 0;
    unsigned char k_now = g_keys['K'] ? 1 : 0;
    unsigned char a_now = g_keys['A'] ? 1 : 0;
    if (c_now && !g_scale.prevC) g_scale.card = (g_scale.card + 1) % 6;
    if (k_now && !g_scale.prevK) g_scale.color = !g_scale.color;
    if (a_now && !g_scale.prevA) g_scale.aspectMode = !g_scale.aspectMode;
    g_scale.prevC = c_now;
    g_scale.prevK = k_now;
    g_scale.prevA = a_now;

    snprintf(g_scene_hud, sizeof(g_scene_hud), "Card %d  color:%s  aspect:%s  [C/K/A]",
             g_scale.card, g_scale.color ? "on" : "off",
             g_scale.aspectMode ? "4:3" : "fill");

    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_scale.cbo, 0,
                                          D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        ScaleCB *cb = (ScaleCB *)m.pData;
        cb->iTime = (float)t;          // plumbed but unused (static scene)
        cb->iAspect = aspect;
        // Use the LIVE backbuffer size (the resize handler updates g_w/g_h before
        // each frame), NOT the size stashed at init -- otherwise every
        // resolution-dependent pattern (combo split, zone-plate center, wedge,
        // siemens, checker zones, hard-edge tiling, 4:3 letterbox) would be
        // misplaced after the window is maximized / resized to fullscreen.
        cb->resx = (float)g_w;
        cb->resy = (float)g_h;
        cb->iCard = (float)g_scale.card;
        cb->iColor = g_scale.color ? 1.0f : 0.0f;
        cb->iAspectMode = g_scale.aspectMode ? 1.0f : 0.0f;
        cb->pad = 0.0f;
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_scale.cbo, 0);
    }
    ID3D11DeviceContext_RSSetState(ctx, g_scale.rs);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_scale.vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, g_scale.ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &g_scale.cbo);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
}

static void scale_cleanup(void) {
    if (g_scale.rs) ID3D11RasterizerState_Release(g_scale.rs);
    if (g_scale.cbo) ID3D11Buffer_Release(g_scale.cbo);
    if (g_scale.ps) ID3D11PixelShader_Release(g_scale.ps);
    if (g_scale.vs) ID3D11VertexShader_Release(g_scale.vs);
    memset(&g_scale, 0, sizeof(g_scale));
    g_scene_hud[0] = '\0';
}

// ============================ UPSCALER TEST chart ===========================
// One static chart with labelled regions for comparing the host compositor's
// spatial upscalers (SGSR, FSR 1 EASU+RCAS, NIS, RCAS, CAS): a 1 px line fan,
// zone plate, Siemens star, 1/2/4 px checkerboards, 1 px bitmap text, line
// pairs, hard grey edges, saturated colour edges, grey/dark/colour ramps and
// soft noise + grain. Layout is in device pixels so 1 px detail stays 1 px at
// any render size. The output depends only on the pixel position and the
// back-buffer size, so frames are identical until the size or mode changes.
// M (or --motion) toggles a slow pan/zoom of the chart below the header.
//
// Text uses a 5x7 bitmap font. The font, the strings and their ids are written
// into the HLSL source at init (see up_build_hlsl).
typedef struct {
    char c;
    const char *row[7];
} UpGlyph;

// '0'..'9' must stay at indices 0..9 (the shader draws digit d as glyph d).
static const UpGlyph kUpFont[] = {
    {'0', {".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."}},
    {'1', {"..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."}},
    {'2', {".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"}},
    {'3', {"#####", "...#.", "..#..", "...#.", "....#", "#...#", ".###."}},
    {'4', {"...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."}},
    {'5', {"#####", "#....", "####.", "....#", "....#", "#...#", ".###."}},
    {'6', {"..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###."}},
    {'7', {"#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."}},
    {'8', {".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."}},
    {'9', {".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."}},
    {' ', {".....", ".....", ".....", ".....", ".....", ".....", "....."}},
    {'A', {".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}},
    {'B', {"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."}},
    {'C', {".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."}},
    {'D', {"###..", "#..#.", "#...#", "#...#", "#...#", "#..#.", "###.."}},
    {'E', {"#####", "#....", "#....", "####.", "#....", "#....", "#####"}},
    {'F', {"#####", "#....", "#....", "####.", "#....", "#....", "#...."}},
    {'G', {".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".####"}},
    {'H', {"#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}},
    {'I', {".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."}},
    {'J', {"..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."}},
    {'K', {"#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"}},
    {'L', {"#....", "#....", "#....", "#....", "#....", "#....", "#####"}},
    {'M', {"#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"}},
    {'N', {"#...#", "#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#"}},
    {'O', {".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}},
    {'P', {"####.", "#...#", "#...#", "####.", "#....", "#....", "#...."}},
    {'Q', {".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"}},
    {'R', {"####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"}},
    {'S', {".####", "#....", "#....", ".###.", "....#", "....#", "####."}},
    {'T', {"#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."}},
    {'U', {"#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}},
    {'V', {"#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."}},
    {'W', {"#...#", "#...#", "#...#", "#.#.#", "#.#.#", "#.#.#", ".#.#."}},
    {'X', {"#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"}},
    {'Y', {"#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."}},
    {'Z', {"#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"}},
    {'-', {".....", ".....", ".....", "#####", ".....", ".....", "....."}},
    {'/', {".....", "....#", "...#.", "..#..", ".#...", "#....", "....."}},
    {'.', {".....", ".....", ".....", ".....", ".....", ".##..", ".##.."}},
    {':', {".....", ".##..", ".##..", ".....", ".##..", ".##..", "....."}},
    {'+', {".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."}},
};
#define UP_NGLYPH ((int)(sizeof(kUpFont) / sizeof(kUpFont[0])))

// Strings the shader draws, by id. S_T0..S_T9 (tile labels) and S_R0..S_R6
// (ramp labels) and S_TX0..S_TX8 must stay consecutive: the shader adds an index.
typedef struct {
    const char *id, *text;
} UpString;
static const UpString kUpStrings[] = {
    {"S_T0", "LINE FAN 1PX 5 DEG"},
    {"S_T1", "ZONE PLATE"},
    {"S_T2", "SIEMENS STAR 48"},
    {"S_T3", "CHECKER 1/2/4 PX"},
    {"S_T4", "TEXT 1PX STROKES"},
    {"S_T5", "LINE PAIRS 2/3/4/6"},
    {"S_T6", "HARD EDGES"},
    {"S_T7", "COLOUR EDGES"},
    {"S_T8", "RAMPS: GREY  DARK 0-32  R G B  HUE  DARK HUE"},
    {"S_T9", "SOFT NOISE / GRAIN"},
    {"S_R0", "GREY"},
    {"S_R1", "DARK"},
    {"S_R2", "RED"},
    {"S_R3", "GREEN"},
    {"S_R4", "BLUE"},
    {"S_R5", "HUE"},
    {"S_R6", "DHUE"},
    {"S_TX0", "ABCDEFGHIJKLM"},
    {"S_TX1", "NOPQRSTUVWXYZ"},
    {"S_TX2", "0123456789 +-/:."},
    {"S_TX3", "SHARPEN HALO"},
    {"S_TX4", "RINGING TEST"},
    {"S_TX5", "0123456789"},
    {"S_TX6", "FSR NIS CAS"},
    {"S_TX7", "SGSR EASU RCAS"},
    {"S_TX8", "LOW CONTRAST"},
    {"S_TITLE", "AIO UPSCALER TEST"},
    {"S_STATIC", "STATIC"},
    {"S_MOTION", "MOTION"},
};
#define UP_NSTR ((int)(sizeof(kUpStrings) / sizeof(kUpStrings[0])))

// Shader body. Expects kFont[] (5 bits per row, bit 4 = left column), kChr[]
// (glyph index per character), kStr[] ((offset << 8) | length), GLYPH_X and the
// S_* ids, all generated in front of it.
static const char *kUpscaleHLSL =
    "cbuffer CB:register(b0){float iTime;float iMT;float2 iRes;float iMotion;float3 pad;}\n"
    "struct VSOut{float4 pos:SV_POSITION;float2 ndc:TEXCOORD0;};\n"
    "VSOut VSMain(uint vid:SV_VertexID){VSOut o;float2 q=float2((vid<<1)&2,vid&2);"
    "o.pos=float4(q*2.0-1.0,0.0,1.0);o.ndc=o.pos.xy;return o;}\n"
    "static const float PI=3.14159265;\n"
    "static const uint kPow10[5]={1u,10u,100u,1000u,10000u};\n"
    // 1 if pixel a is a set pixel of glyph g drawn at o with integer scale s.
    "float glyph(int2 a,int2 o,int s,uint g){\n"
    "  int2 l=a-o;\n"
    "  if(l.x<0||l.y<0) return 0.0;\n"
    "  int2 c=l/s;\n"
    "  if(c.x>4||c.y>6) return 0.0;\n"
    "  return (float)((kFont[g*7u+(uint)c.y]>>(uint)(4-c.x))&1u);\n"
    "}\n"
    "float str(int2 a,int2 o,int s,uint id){\n"
    "  int2 l=a-o;\n"
    "  if(l.x<0||l.y<0||l.y>=7*s) return 0.0;\n"
    "  int ci=l.x/(6*s);\n"
    "  uint e=kStr[id];\n"
    "  if(ci>=(int)(e&255u)) return 0.0;\n"
    "  return glyph(a,o+int2(ci*6*s,0),s,kChr[(e>>8)+(uint)ci]);\n"
    "}\n"
    "int ndig(uint n){return n>=10000u?5:(n>=1000u?4:(n>=100u?3:(n>=10u?2:1)));}\n"
    "float num(int2 a,int2 o,int s,uint n){\n"
    "  int2 l=a-o;\n"
    "  int nd=ndig(n);\n"
    "  if(l.x<0||l.y<0||l.y>=7*s) return 0.0;\n"
    "  int ci=l.x/(6*s);\n"
    "  if(ci>=nd) return 0.0;\n"
    "  uint d=(n/kPow10[nd-1-ci])%10u;\n"
    "  return glyph(a,o+int2(ci*6*s,0),s,d);\n"
    "}\n"
    "float3 hsv(float h,float s,float v){"
    "float3 q=saturate(abs(frac(h+float3(1.0,2.0/3.0,1.0/3.0))*6.0-3.0)-1.0);"
    "return v*lerp(float3(1.0,1.0,1.0),q,s);}\n"
    "uint hashu(uint2 p){uint h=(p.x*0x8da6b343u)^(p.y*0xd8163841u);h^=h>>15;h*=0x2c1b3c6du;"
    "h^=h>>12;h*=0x297a2d39u;h^=h>>15;return h;}\n"
    "float hash01(int2 p){return (float)(hashu((uint2)p)&65535u)/65535.0;}\n"
    "float vnoise(float2 x){float2 i=floor(x);float2 f=x-i;f=f*f*(3.0-2.0*f);int2 k=(int2)i;"
    "return lerp(lerp(hash01(k),hash01(k+int2(1,0)),f.x),"
    "lerp(hash01(k+int2(0,1)),hash01(k+int2(1,1)),f.x),f.y);}\n"
    // Each tile function gets the pixel a inside the tile's pattern area of size sz.
    // Line fan: 37 aliased 1 px rays from the bottom centre, 0..180 deg in 5 deg
    // steps (one pixel per column or row, Bresenham style).
    "float3 tFan(int2 a,int2 sz){\n"
    "  int ox=sz.x/2,oy=sz.y-1;\n"
    "  int dx=a.x-ox,dy=oy-a.y;\n"
    "  int R=min(ox,oy);\n"
    "  int r2=dx*dx+dy*dy;\n"
    "  if(dy<0||r2>R*R||r2<4) return float3(0.0,0.0,0.0);\n"
    "  float st=PI/36.0;\n"
    "  int k0=(int)round(atan2((float)dy,(float)dx)/st);\n"
    "  float v=0.0;\n"
    "  [unroll] for(int j=-1;j<=1;j++){\n"
    "    float th=(float)clamp(k0+j,0,36)*st;\n"
    "    float c=cos(th),sn=sin(th);\n"
    "    if(abs(c)>=abs(sn)){ if(dy==(int)round((float)dx*sn/c)) v=1.0; }\n"
    "    else { if(dx==(int)round((float)dy*c/sn)) v=1.0; }\n"
    "  }\n"
    "  return float3(v,v,v);\n"
    "}\n"
    // Zone plate: rings reach Nyquist (2 px period) at the corners.
    "float3 tZone(int2 a,int2 sz){\n"
    "  float2 c=(float2)sz*0.5;\n"
    "  float2 d=(float2)a+0.5-c;\n"
    "  float k=PI/(2.0*length(c));\n"
    "  float v=0.5+0.5*cos(k*dot(d,d));\n"
    "  return float3(v,v,v);\n"
    "}\n"
    // Siemens star, 48 black/white cycles; spokes reach 2 px apart at r ~ 15 px.
    "float3 tStar(int2 a,int2 sz){\n"
    "  float2 c=(float2)sz*0.5;\n"
    "  float2 d=(float2)a+0.5-c;\n"
    "  float r=length(d);\n"
    "  if(r>min(c.x,c.y)-1.0||r<1.5) return float3(0.5,0.5,0.5);\n"
    "  float v=(frac(atan2(d.y,d.x)/(2.0*PI)*48.0)<0.5)?1.0:0.0;\n"
    "  return float3(v,v,v);\n"
    "}\n"
    // Three panels: 1, 2 and 4 px cells.
    "float3 tChecker(int2 a,int2 sz){\n"
    "  int pw=(sz.x-4)/3;\n"
    "  int j=a.x/(pw+2);\n"
    "  int lx=a.x-j*(pw+2);\n"
    "  if(j>2||lx>=pw) return float3(0.5,0.5,0.5);\n"
    "  int cell=1<<j;\n"
    "  float v=(float)(((lx/cell)^(a.y/cell))&1);\n"
    "  return float3(v,v,v);\n"
    "}\n"
    // Text block (88*s px tall): white on black, black on white, double size,
    // yellow on blue, low contrast. The tile shows it at scale 1, plus a scale 2
    // copy below when that fits.
    "float3 tTextBlock(int2 a,int s){\n"
    "  int L=9*s;\n"
    "  float v;\n"
    "  if(a.y<3*L){ int r=a.y/L; v=str(a,int2(2*s,r*L+s),s,S_TX0+r); return float3(v,v,v); }\n"
    "  if(a.y<6*L){ int r=(a.y-3*L)/L; v=1.0-str(a,int2(2*s,(3+r)*L+s),s,S_TX3+r); return float3(v,v,v); }\n"
    "  if(a.y<6*L+16*s){ v=str(a,int2(2*s,6*L+s),2*s,S_TX6); return float3(v,v,v); }\n"
    "  if(a.y<7*L+16*s){ v=str(a,int2(2*s,6*L+17*s),s,S_TX7);"
    " return lerp(float3(0.0,0.0,0.55),float3(1.0,1.0,0.0),v); }\n"
    "  if(a.y<8*L+16*s){ v=0.4+0.2*str(a,int2(2*s,7*L+17*s),s,S_TX8); return float3(v,v,v); }\n"
    "  return float3(0.0,0.0,0.0);\n"
    "}\n"
    "float3 tText(int2 a,int2 sz){\n"
    "  if(a.y<92) return tTextBlock(a,1);\n"
    "  if(sz.y>=92+176) return tTextBlock(a-int2(0,92),2);\n"
    "  return float3(0.0,0.0,0.0);\n"
    "}\n"
    // Line pairs: bands of vertical, horizontal and 45 deg bars; groups with
    // period 2/3/4/6 px (1/1/2/3 px on).
    "float3 tPairs(int2 a,int2 sz){\n"
    "  int bh=(sz.y-4)/3;\n"
    "  int b=a.y/(bh+2);\n"
    "  int ly=a.y-b*(bh+2);\n"
    "  int gw=(sz.x-6)/4;\n"
    "  int g=a.x/(gw+2);\n"
    "  int lx=a.x-g*(gw+2);\n"
    "  if(b>2||ly>=bh||g>3||lx>=gw) return float3(0.5,0.5,0.5);\n"
    "  int per=(g==0)?2:((g==1)?3:((g==2)?4:6));\n"
    "  int on=(g<2)?1:((g==2)?2:3);\n"
    "  int t=(b==0)?lx:((b==1)?ly:(lx+ly));\n"
    "  float v=((t%per)<on)?1.0:0.0;\n"
    "  return float3(v,v,v);\n"
    "}\n"
    // Hard grey edges: white disc on black, black square (22.5 deg) on white,
    // 8-step grey wedge along the bottom third.
    "float3 tEdges(int2 a,int2 sz){\n"
    "  int top=(sz.y*2)/3;\n"
    "  float v;\n"
    "  if(a.y>=top){ v=(float)((a.x*8)/max(sz.x,1))/7.0; return float3(v,v,v); }\n"
    "  int hw=sz.x/2;\n"
    "  bool right=a.x>=hw;\n"
    "  float2 qs=float2(right?sz.x-hw:hw,top);\n"
    "  float2 d=float2(right?a.x-hw:a.x,a.y)+0.5-qs*0.5;\n"
    "  float r=min(qs.x,qs.y)*0.36;\n"
    "  if(!right){ v=(length(d)<r)?1.0:0.0; return float3(v,v,v); }\n"
    "  float2 q=float2(d.x*0.92387953-d.y*0.38268343,d.x*0.38268343+d.y*0.92387953);\n"
    "  v=(max(abs(q.x),abs(q.y))<r*0.8)?0.0:1.0;\n"
    "  return float3(v,v,v);\n"
    "}\n"
    // Colour edges: six saturated pairs, each a slanted A|B edge (left half) and
    // 2 px A/B stripes (right half).
    "static const float3 kCA[6]={float3(1,0,0),float3(0,0,1),float3(1,0,0),"
    "float3(1,0,1),float3(1,1,0),float3(0,1,1)};\n"
    "static const float3 kCB[6]={float3(0,1,0),float3(0,1,0),float3(0,0,1),"
    "float3(0,1,0),float3(0,0,1),float3(1,0,0)};\n"
    "float3 tColour(int2 a,int2 sz){\n"
    "  int rh=max(sz.y/6,1);\n"
    "  int r=a.y/rh;\n"
    "  if(r>5) return float3(0.0,0.0,0.0);\n"
    "  int ly=a.y-r*rh;\n"
    "  int hw=sz.x/2;\n"
    "  float3 A=kCA[r],B=kCB[r];\n"
    "  if(a.x<hw){ float e=(float)hw*0.5+((float)ly-(float)rh*0.5)*0.5;"
    " return ((float)a.x+0.5<e)?A:B; }\n"
    "  return ((((a.x-hw)/2)&1)!=0)?A:B;\n"
    "}\n"
    // Ramps (spans three columns): label column, then 0..1 left to right.
    "float3 tRamps(int2 a,int2 sz,int s){\n"
    "  int lw=32*s;\n"
    "  int sh=max(sz.y/7,1);\n"
    "  int r=a.y/sh;\n"
    "  if(r>6) return float3(0.0,0.0,0.0);\n"
    "  if(a.x<lw){ float v=str(a,int2(s,r*sh+(sh-7*s)/2),s,S_R0+r); return float3(v,v,v); }\n"
    "  float u=(float)(a.x-lw)/(float)max(sz.x-lw-1,1);\n"
    "  if(r==0) return float3(u,u,u);\n"
    "  if(r==1) return float3(u,u,u)*(32.0/255.0);\n"
    "  if(r==2) return float3(u,0.0,0.0);\n"
    "  if(r==3) return float3(0.0,u,0.0);\n"
    "  if(r==4) return float3(0.0,0.0,u);\n"
    "  if(r==5) return hsv(u,1.0,1.0);\n"
    "  return hsv(u,1.0,0.25);\n"
    "}\n"
    // Soft value noise (8 px cells, 3 octaves) on top, 1 px grain below.
    "float3 tNoise(int2 a,int2 sz){\n"
    "  float v;\n"
    "  if(a.y<sz.y/2){ float2 x=(float2)a/8.0;"
    " float n=0.5*vnoise(x)+0.3*vnoise(x*2.0+17.0)+0.2*vnoise(x*4.0+41.0);"
    " v=0.15+0.7*n; return float3(v,v,v); }\n"
    "  v=0.5+(hash01(a+int2(7919,1543))-0.5)*0.3;\n"
    "  return float3(v,v,v);\n"
    "}\n"
    "float4 PSMain(VSOut inp):SV_TARGET{\n"
    "  int W=(int)iRes.x,H=(int)iRes.y;\n"
    "  int2 p=(int2)inp.pos.xy;\n"
    "  int s=max(1,H/480);\n"              // text scale
    "  int hh=min(44,H/5);\n"              // header; keeps the FPS bar off the tiles
    "  if(p.x==0||p.y==0||p.x==W-1||p.y==H-1) return float4(1.0,1.0,1.0,1.0);\n"
    "  if(p.y<hh){\n"
    "    int ty=(hh-7*s)/2;\n"
    "    int nw=ndig((uint)W),nh=ndig((uint)H);\n"
    "    int cw=6*s;\n"
    "    int x0=W-8-((28+nw+nh)*cw-s);\n"   // right-aligned "TITLE  WxH  MODE"
    "    float v=str(p,int2(x0,ty),s,S_TITLE);\n"
    "    v+=num(p,int2(x0+19*cw,ty),s,(uint)W);\n"
    "    v+=glyph(p,int2(x0+(19+nw)*cw,ty),s,GLYPH_X);\n"
    "    v+=num(p,int2(x0+(20+nw)*cw,ty),s,(uint)H);\n"
    "    v+=str(p,int2(x0+(22+nw+nh)*cw,ty),s,(iMotion>0.5)?S_MOTION:S_STATIC);\n"
    "    v=saturate(v);\n"
    "    return float4(v,v,v,1.0);\n"
    "  }\n"
    "  float2 f=inp.pos.xy;\n"
    "  if(iMotion>0.5){\n"                  // slow pan + zoom of everything below the header
    "    float2 c=float2((float)W*0.5,(float)(hh+H)*0.5);\n"
    "    float z=1.0+0.15*(0.5-0.5*cos(iMT*(2.0*PI/20.0)));\n"
    "    float2 pan=float2(10.0*sin(iMT*(2.0*PI/14.0)),6.0*sin(iMT*(2.0*PI/11.0)));\n"
    "    f=c+(f-c)/z+pan;\n"
    "  }\n"
    "  int2 q=(int2)floor(f);\n"
    "  float4 bg=float4(0.1,0.1,0.1,1.0);\n"
    "  int gap=4*s;\n"
    "  int colw=(W-5*gap)/4,rowh=(H-hh-3*gap)/3;\n"
    "  if(colw<8||rowh<8) return bg;\n"
    "  int2 g=q-int2(gap,hh);\n"
    "  if(g.x<0||g.y<0) return bg;\n"
    "  int cx=g.x/(colw+gap),cy=g.y/(rowh+gap);\n"
    "  int2 l=int2(g.x-cx*(colw+gap),g.y-cy*(rowh+gap));\n"
    "  if(cy>2||cx>3||l.y>=rowh) return bg;\n"
    "  int tile=cy*4+cx;\n"
    "  int tw=colw;\n"
    "  if(cy==2){ if(cx<3){ tile=8; l.x=g.x; tw=3*colw+2*gap; } else tile=9; }\n"
    "  if(l.x>=tw) return bg;\n"
    "  int lh=9*s+1;\n"                    // label strip height
    "  if(l.x==0||l.y==0||l.x==tw-1||l.y==rowh-1||l.y==lh) return float4(0.5,0.5,0.5,1.0);\n"
    "  if(l.y<lh){ float v=str(l,int2(1+2*s,1+s),s,S_T0+tile); return float4(v,v,v,1.0); }\n"
    "  int2 a=l-int2(1,lh+1);\n"
    "  int2 sz=int2(tw-2,rowh-lh-2);\n"
    "  float3 col;\n"
    "  if(tile==0) col=tFan(a,sz);\n"
    "  else if(tile==1) col=tZone(a,sz);\n"
    "  else if(tile==2) col=tStar(a,sz);\n"
    "  else if(tile==3) col=tChecker(a,sz);\n"
    "  else if(tile==4) col=tText(a,sz);\n"
    "  else if(tile==5) col=tPairs(a,sz);\n"
    "  else if(tile==6) col=tEdges(a,sz);\n"
    "  else if(tile==7) col=tColour(a,sz);\n"
    "  else if(tile==8) col=tRamps(a,sz,s);\n"
    "  else col=tNoise(a,sz);\n"
    "  return float4(col,1.0);\n"
    "}\n";

static int up_glyph_index(char c) {
    for (int i = 0; i < UP_NGLYPH; i++)
        if (kUpFont[i].c == c) return i;
    return 10;  // space
}

// Font + string tables as HLSL, followed by kUpscaleHLSL. Caller frees.
static char *up_build_hlsl(void) {
    size_t cap = strlen(kUpscaleHLSL) + 24576;
    char *s = (char *)malloc(cap);
    if (!s) return NULL;
    size_t n = 0;
#define UP_PUT(...)                                                    \
    do {                                                               \
        if (n < cap) n += (size_t)snprintf(s + n, cap - n, __VA_ARGS__); \
    } while (0)
    UP_PUT("static const uint kFont[%d]={", UP_NGLYPH * 7);
    for (int g = 0; g < UP_NGLYPH; g++)
        for (int r = 0; r < 7; r++) {
            unsigned bits = 0;
            for (int c = 0; c < 5; c++)
                if (kUpFont[g].row[r][c] == '#') bits |= 16u >> c;
            UP_PUT("%s%uu", (g || r) ? "," : "", bits);
        }
    UP_PUT("};\n");
    int total = 0;
    for (int i = 0; i < UP_NSTR; i++) total += (int)strlen(kUpStrings[i].text);
    UP_PUT("static const uint kChr[%d]={", total);
    int k = 0;
    for (int i = 0; i < UP_NSTR; i++)
        for (const char *c = kUpStrings[i].text; *c; c++, k++)
            UP_PUT("%s%du", k ? "," : "", up_glyph_index(*c));
    UP_PUT("};\n");
    UP_PUT("static const uint kStr[%d]={", UP_NSTR);
    int off = 0;
    for (int i = 0; i < UP_NSTR; i++) {
        int len = (int)strlen(kUpStrings[i].text);
        UP_PUT("%s%uu", i ? "," : "", ((unsigned)off << 8) | (unsigned)len);
        off += len;
    }
    UP_PUT("};\n");
    for (int i = 0; i < UP_NSTR; i++) UP_PUT("#define %s %d\n", kUpStrings[i].id, i);
    UP_PUT("#define GLYPH_X %du\n", up_glyph_index('X'));
    UP_PUT("%s", kUpscaleHLSL);
#undef UP_PUT
    if (n >= cap) {
        free(s);
        return NULL;
    }
    return s;
}

typedef struct {
    float iTime, iMT;
    float resx, resy;
    float iMotion, pad0, pad1, pad2;
} UpCB;

static int g_up_motion_start = 0;  // --motion
void aio_d3d11_set_motion(int on) { g_up_motion_start = on ? 1 : 0; }

static struct {
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11Buffer *cbo;
    ID3D11RasterizerState *rs;
    int motion;
    double mt, last_t;  // motion clock: runs only while motion is on
    unsigned char prevM;
} g_up;

static int up_init(ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    (void)ctx;
    (void)w;
    (void)h;
    char *src = up_build_hlsl();
    if (!src) return 1;
    ID3DBlob *vsb = compile_hlsl(src, "VSMain", "vs_4_0");
    ID3DBlob *psb = vsb ? compile_hlsl(src, "PSMain", "ps_4_0") : NULL;
    free(src);
    if (!vsb || !psb) {
        if (vsb) ID3D10Blob_Release(vsb);
        return 1;
    }
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb),
                                    ID3D10Blob_GetBufferSize(vsb), NULL, &g_up.vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb),
                                   ID3D10Blob_GetBufferSize(psb), NULL, &g_up.ps);
    ID3D10Blob_Release(vsb);
    ID3D10Blob_Release(psb);
    D3D11_BUFFER_DESC cbd;
    memset(&cbd, 0, sizeof(cbd));
    cbd.ByteWidth = sizeof(UpCB);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    ID3D11Device_CreateBuffer(dev, &cbd, NULL, &g_up.cbo);
    D3D11_RASTERIZER_DESC rd;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    ID3D11Device_CreateRasterizerState(dev, &rd, &g_up.rs);
    g_up.motion = g_up_motion_start;
    g_up.mt = 0.0;
    g_up.last_t = 0.0;
    g_up.prevM = 0;
    g_scene_hud[0] = '\0';
    return (g_up.vs && g_up.ps && g_up.cbo && g_up.rs) ? 0 : 1;
}

static void up_frame(ID3D11DeviceContext *ctx, double t, float aspect) {
    (void)aspect;
    unsigned char m_now = g_keys['M'] ? 1 : 0;
    if (m_now && !g_up.prevM) {
        g_up.motion = !g_up.motion;
        g_up.mt = 0.0;  // each motion run starts from the static layout
    }
    g_up.prevM = m_now;
    double dt = t - g_up.last_t;
    g_up.last_t = t;
    if (g_up.motion && dt > 0.0 && dt < 0.25) g_up.mt += dt;

    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)g_up.cbo, 0,
                                          D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        UpCB *cb = (UpCB *)m.pData;
        cb->iTime = (float)t;
        cb->iMT = (float)g_up.mt;
        // Live back-buffer size (the runner and the shell update g_w/g_h on resize).
        cb->resx = (float)g_w;
        cb->resy = (float)g_h;
        cb->iMotion = g_up.motion ? 1.0f : 0.0f;
        cb->pad0 = cb->pad1 = cb->pad2 = 0.0f;
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)g_up.cbo, 0);
    }
    ID3D11DeviceContext_RSSetState(ctx, g_up.rs);
    ID3D11DeviceContext_IASetInputLayout(ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, g_up.vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, g_up.ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &g_up.cbo);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
}

static void up_cleanup(void) {
    if (g_up.rs) ID3D11RasterizerState_Release(g_up.rs);
    if (g_up.cbo) ID3D11Buffer_Release(g_up.cbo);
    if (g_up.ps) ID3D11PixelShader_Release(g_up.ps);
    if (g_up.vs) ID3D11VertexShader_Release(g_up.vs);
    memset(&g_up, 0, sizeof(g_up));
    g_scene_hud[0] = '\0';
}

// ============================== scene registry ==============================
static const D3D11Scene kScenes[] = {
    {"spin", "D3D11 Cube", spin_init, spin_frame, spin_cleanup},
    {"textured", "D3D11 Textured", tex_init, tex_frame, tex_cleanup},
    {"instanced", "D3D11 Instanced", inst_init, inst_frame, inst_cleanup},
    {"tess", "D3D11 Tessellation", tess_init, tess_frame, tess_cleanup},
    {"compute", "D3D11 Compute Particles", comp_init, comp_frame, comp_cleanup},
    {"dolphin", "D3D11 Dolphin", dol_init, dol_frame, dol_cleanup},
    {"raymarch", "D3D11 Raymarch SDF", ray_init, ray_frame, ray_cleanup},
    {"ocean", "D3D11 Ocean", ocean_init, ocean_frame, ocean_cleanup},
    {"ocean2", "D3D11 Ocean v2", ocean2_init, ocean2_frame, ocean2_cleanup},
    {"mandelbulb", "D3D11 Mandelbulb", bulb_init, bulb_frame, bulb_cleanup},
    {"nebula", "D3D11 Nebula", nebula_init, nebula_frame, nebula_cleanup},
    {"nebula2", "D3D11 Nebula (detailed)", nebula2_init, nebula2_frame, nebula2_cleanup},
    {"showcase", "D3D11 Showcase", show_init, show_frame, show_cleanup},
    {"space", "D3D11 Space", space_init, space_frame, space_cleanup},
    {"desert", "D3D11 Desert", desert_init, desert_frame, desert_cleanup},
    {"city", "D3D11 Cityscape", city_init, city_frame, city_cleanup},
    {"gsexplode", "D3D11 GS Exploder", gs_init, gs_frame, gs_cleanup},
    {"cel", "D3D11 Cel Shading", cel_init, cel_frame, cel_cleanup},
    {"matcap", "D3D11 Matcap", mat_init, mat_frame, mat_cleanup},
    {"atomics", "D3D11 Atomics", atom_init, atom_frame, atom_cleanup},
    {"drawstress", "D3D11 Draw Stress", ds_init, ds_frame, ds_cleanup},
    {"banding", "D3D11 Banding Test", band_init, band_frame, band_cleanup},
    {"scaletest_combo", "D3D11 Scaling: Combo Card", scz_combo_init, scale_frame, scale_cleanup},
    {"scaletest_zoneplate", "D3D11 Scaling: Zone Plate", scz_zone_init, scale_frame, scale_cleanup},
    {"scaletest_wedge", "D3D11 Scaling: Resolution Wedge", scz_wedge_init, scale_frame, scale_cleanup},
    {"scaletest_grid", "D3D11 Scaling: Lines & Diagonals", scz_grid_init, scale_frame, scale_cleanup},
    {"scaletest_checker", "D3D11 Scaling: Checkerboard", scz_checker_init, scale_frame, scale_cleanup},
    {"scaletest_edges", "D3D11 Scaling: Hard Edges", scz_edges_init, scale_frame, scale_cleanup},
    {"freelook", "D3D11 Free Look", freelook_init, freelook_frame, freelook_cleanup},
    {"planet", "D3D11 Planet Fly", planet_init, planet_frame, planet_cleanup},
    // Keep new scenes at the end: shell_imgui.cpp maps its list rows to these indices.
    {"upscale", "D3D11 Upscaler Test", up_init, up_frame, up_cleanup},
};

static const D3D11Scene *pick_scene(const char *name) {
    if (name)
        for (size_t i = 0; i < sizeof(kScenes) / sizeof(kScenes[0]); i++)
            if (strcmp(kScenes[i].name, name) == 0) return &kScenes[i];
    return &kScenes[0];  // default: spin
}

// ===================== embedded scene accessors (ImGui shell) =====================
// Let an external caller (shell_imgui.cpp) drive kScenes[] against ITS OWN device
// and context, with no window / swapchain / loop of its own. See cube_d3d11_scene.h.
// The standalone aio_run_d3d11_cube path above is unchanged.
#include "cube_d3d11_scene.h"

// Lazily resolve D3DCompile into g_compile (the runner does this too, before init).
static int aio_scene_ensure_compiler(void) {
    if (g_compile) return 1;
    HMODULE d3dc = LoadLibraryA("d3dcompiler_47.dll");
    if (!d3dc) d3dc = LoadLibraryA("d3dcompiler_43.dll");
    g_compile = d3dc ? (PFN_D3DCompile)GetProcAddress(d3dc, "D3DCompile") : NULL;
    return g_compile != NULL;
}

int aio_d3d11_scene_count(void) { return (int)(sizeof(kScenes) / sizeof(kScenes[0])); }

const char *aio_d3d11_scene_name(int i) {
    return (i >= 0 && i < aio_d3d11_scene_count()) ? kScenes[i].name : "";
}
const char *aio_d3d11_scene_label(int i) {
    return (i >= 0 && i < aio_d3d11_scene_count()) ? kScenes[i].label : "";
}

void aio_d3d11_scene_set_size(int w, int h) {
    if (w > 0) g_w = w;
    if (h > 0) g_h = h;
}

int aio_d3d11_scene_init(int i, ID3D11Device *dev, ID3D11DeviceContext *ctx, int w, int h) {
    if (i < 0 || i >= aio_d3d11_scene_count()) return 1;
    if (!aio_scene_ensure_compiler()) {
        fail_box(
            "Could not load d3dcompiler (D3DCompile) in this container.\n\n"
            "The HLSL shaders for the Direct3D 11 scene can't be compiled.");
        return 1;
    }
    if (w > 0) g_w = w;
    if (h > 0) g_h = h;
    g_scene_hud[0] = '\0';
    return kScenes[i].init(dev, ctx, w, h);
}

void aio_d3d11_scene_frame(int i, ID3D11DeviceContext *ctx, double t, float aspect) {
    if (i < 0 || i >= aio_d3d11_scene_count()) return;
    kScenes[i].frame(ctx, t, aspect);
}

void aio_d3d11_scene_cleanup(int i) {
    if (i < 0 || i >= aio_d3d11_scene_count()) return;
    kScenes[i].cleanup();
}

// ---- shell input injection (see cube_d3d11_scene.h) ----
void aio_d3d11_input_key(int vk, int down) {
    if (vk < 0 || vk > 255) return;
    int was = g_keys[vk];
    g_keys[vk] = down ? 1 : 0;
    // Edge toggles (once per physical press), mirroring d3d11_wndproc.
    if (g_freelook && down && !was) {
        if (vk == 'F') g_autofwd = !g_autofwd;
        else if (vk == 'M') g_mousesteer = !g_mousesteer;
    }
}

void aio_d3d11_input_wheel(float ticks) {
    if (!g_freelook || ticks == 0.0f) return;
    int steps = (int)(ticks < 0.0f ? -ticks : ticks);
    if (steps < 1) steps = 1;
    float f = (ticks > 0.0f) ? 1.15f : 0.87f;
    for (int i = 0; i < steps; i++) g_cam_speed *= f;
    if (g_cam_speed < 1.5f) g_cam_speed = 1.5f;
    if (g_cam_speed > 2500.0f) g_cam_speed = 2500.0f;
}

void aio_d3d11_input_steer(int active, float nx, float ny) {
    g_inject_steer = active ? 1 : 0;
    g_inject_nx = nx;
    g_inject_ny = ny;
}

void aio_d3d11_input_reset(void) {
    memset(g_keys, 0, sizeof(g_keys));
    g_inject_steer = 0;
    g_inject_nx = g_inject_ny = 0.0f;
}

// ================================ the runner ================================
// Window options for the standalone runner (--width / --height / --fullscreen /
// --nohud). Defaults keep the original 640x480 framed window with the FPS bar.
static int g_win_cw = 0, g_win_ch = 0;  // requested client size, 0 = default
static int g_win_fullscreen = 0;
static int g_win_hud = 1;

void aio_d3d11_set_window(int client_w, int client_h, int fullscreen) {
    g_win_cw = client_w > 0 ? client_w : 0;
    g_win_ch = client_h > 0 ? client_h : 0;
    g_win_fullscreen = fullscreen ? 1 : 0;
}

void aio_d3d11_set_hud(int on) { g_win_hud = on ? 1 : 0; }

// What one frame needs; shared by the render loop and the size/move timer.
typedef struct {
    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    IDXGISwapChain *swap;
    ID3D11RenderTargetView **rtv;
    ID3D11Texture2D **backbuf;
    ID3D11DepthStencilView **dsv;
    ID3D11Texture2D **depth_tex;
    D3D11_TEXTURE2D_DESC *dd;
    D3D11_VIEWPORT *vp;
    const D3D11Scene *scene;
    const float *clear;
    float *aspect;
    LARGE_INTEGER start, qpf;
    uint64_t *frames;
} D3D11Frame;
static D3D11Frame *g_live;  // set while aio_run_d3d11_cube's loop runs

// Apply a pending window resize, then draw and present one frame. Returns the scene time.
static double d3d11_frame(D3D11Frame *f, LARGE_INTEGER *now_out) {
    ID3D11DeviceContext *ctx = f->ctx;
    // Apply a pending window resize: resize the swapchain + recreate RTV/DSV +
    // viewport, and refresh the aspect ratio (so circles stay round, not oval).
    if (g_resize_pending) {
        g_resize_pending = 0;
        int nw = g_resize_w, nh = g_resize_h;
        if (nw > 0 && nh > 0 && (nw != g_w || nh != g_h)) {
            ID3D11DeviceContext_OMSetRenderTargets(ctx, 0, NULL, NULL);
            if (*f->rtv) { ID3D11RenderTargetView_Release(*f->rtv); *f->rtv = NULL; }
            if (*f->backbuf) { ID3D11Texture2D_Release(*f->backbuf); *f->backbuf = NULL; }
            if (*f->dsv) { ID3D11DepthStencilView_Release(*f->dsv); *f->dsv = NULL; }
            if (*f->depth_tex) { ID3D11Texture2D_Release(*f->depth_tex); *f->depth_tex = NULL; }
            if (SUCCEEDED(IDXGISwapChain_ResizeBuffers(f->swap, 0, nw, nh, DXGI_FORMAT_UNKNOWN, 0))) {
                g_w = nw;
                g_h = nh;
                IDXGISwapChain_GetBuffer(f->swap, 0, &IID_ID3D11Texture2D, (void **)f->backbuf);
                ID3D11Device_CreateRenderTargetView(f->dev, (ID3D11Resource *)*f->backbuf, NULL, f->rtv);
                f->dd->Width = g_w;
                f->dd->Height = g_h;
                ID3D11Device_CreateTexture2D(f->dev, f->dd, NULL, f->depth_tex);
                ID3D11Device_CreateDepthStencilView(f->dev, (ID3D11Resource *)*f->depth_tex, NULL, f->dsv);
                ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, f->rtv, *f->dsv);
                f->vp->Width = (float)g_w;
                f->vp->Height = (float)g_h;
                ID3D11DeviceContext_RSSetViewports(ctx, 1, f->vp);
                *f->aspect = (g_h > 0) ? (float)g_w / (float)g_h : 1.0f;
            }
        }
    }

    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    double t = (double)(now.QuadPart - f->start.QuadPart) / (double)f->qpf.QuadPart;

    ID3D11DeviceContext_ClearRenderTargetView(ctx, *f->rtv, f->clear);
    ID3D11DeviceContext_ClearDepthStencilView(ctx, *f->dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
    f->scene->frame(ctx, t, *f->aspect);
    IDXGISwapChain_Present(f->swap, aio_vsync ? 1 : 0, 0);
    (*f->frames)++;
    if (now_out) *now_out = now;
    return t;
}

static void d3d11_live_frame(void) {
    if (g_live) d3d11_frame(g_live, NULL);
}

int aio_run_d3d11_cube(HINSTANCE hinst, const char *scene_name) {
    const D3D11Scene *scene = pick_scene(scene_name);
    const char *api = scene->label;
    const char *cls = "AIOD3D11Cube";

    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = d3d11_wndproc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    // Black, not undefined pixels, where the window grows before the next frame.
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.hIcon = LoadIconA(hinst, MAKEINTRESOURCEA(1));
    wc.lpszClassName = cls;
    RegisterClassA(&wc);

    char wtitle[160];
    if (strcmp(scene->name, "freelook") == 0 || strcmp(scene->name, "planet") == 0)
        snprintf(wtitle, sizeof(wtitle),
                 "AIO Graphics Test  -  %s   [move mouse to steer - WASD - F=stop/go - "
                 "M=mouse off - wheel=speed - ESC]",
                 api);
    else
        snprintf(wtitle, sizeof(wtitle), "AIO Graphics Test  -  %s", api);
    DWORD style = WS_OVERLAPPEDWINDOW | WS_VISIBLE, exstyle = 0;
    int wx = CW_USEDEFAULT, wy = CW_USEDEFAULT, ww = 640, wh = 480;
    if (g_win_fullscreen) {
        // Borderless topmost popup over the primary monitor (= the Wine desktop),
        // the same window state the shell's fullscreen uses.
        MONITORINFO mi;
        memset(&mi, 0, sizeof(mi));
        mi.cbSize = sizeof(mi);
        POINT origin = {0, 0};
        if (GetMonitorInfoA(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            style = WS_POPUP | WS_VISIBLE;
            exstyle = WS_EX_TOPMOST;
            wx = mi.rcMonitor.left;
            wy = mi.rcMonitor.top;
            ww = mi.rcMonitor.right - mi.rcMonitor.left;
            wh = mi.rcMonitor.bottom - mi.rcMonitor.top;
        }
    } else if (g_win_cw > 0 || g_win_ch > 0) {
        RECT wr = {0, 0, g_win_cw > 0 ? g_win_cw : 640, g_win_ch > 0 ? g_win_ch : 480};
        AdjustWindowRectEx(&wr, WS_OVERLAPPEDWINDOW, FALSE, 0);
        ww = wr.right - wr.left;
        wh = wr.bottom - wr.top;
    }
    HWND hwnd = CreateWindowExA(exstyle, cls, wtitle, style, wx, wy, ww, wh, NULL, NULL, hinst, NULL);
    if (!hwnd) return 1;
    g_free_hwnd = hwnd;  // for the Free Look scene's cursor-position steering

    RECT rc;
    GetClientRect(hwnd, &rc);
    g_w = rc.right - rc.left;
    g_h = rc.bottom - rc.top;
    if (g_w <= 0) g_w = 640;
    if (g_h <= 0) g_h = 480;

    HMODULE d3d11lib = LoadLibraryA("d3d11.dll");
    PFN_D3D11CreateDeviceAndSwapChain p_create =
        d3d11lib ? (PFN_D3D11CreateDeviceAndSwapChain)GetProcAddress(d3d11lib,
                                                                     "D3D11CreateDeviceAndSwapChain")
                 : NULL;
    if (!p_create) {
        fail_box(
            "Direct3D 11 is not available in this container.\n\n"
            "Could not load d3d11.dll (is DXVK installed?).");
        DestroyWindow(hwnd);
        return 1;
    }

    DXGI_SWAP_CHAIN_DESC scd;
    memset(&scd, 0, sizeof(scd));
    scd.BufferCount = 1;
    scd.BufferDesc.Width = g_w;
    scd.BufferDesc.Height = g_h;
    scd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.OutputWindow = hwnd;
    scd.SampleDesc.Count = 1;
    scd.Windowed = TRUE;

    const D3D_FEATURE_LEVEL want[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                      D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL got;
    ID3D11Device *dev = NULL;
    ID3D11DeviceContext *ctx = NULL;
    IDXGISwapChain *swap = NULL;
    HRESULT hr = p_create(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, want,
                          (UINT)(sizeof(want) / sizeof(want[0])), D3D11_SDK_VERSION, &scd, &swap,
                          &dev, &got, &ctx);
    if (FAILED(hr)) {
        fail_box_hr(
            "Could not create a Direct3D 11 device + swapchain.\n\n"
            "d3d11.dll loaded, but refused the request.",
            hr);
        DestroyWindow(hwnd);
        return 1;
    }

    ID3D11Texture2D *backbuf = NULL;
    ID3D11RenderTargetView *rtv = NULL;
    IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&backbuf);
    ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)backbuf, NULL, &rtv);

    D3D11_TEXTURE2D_DESC dd;
    memset(&dd, 0, sizeof(dd));
    dd.Width = g_w;
    dd.Height = g_h;
    dd.MipLevels = 1;
    dd.ArraySize = 1;
    dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    dd.SampleDesc.Count = 1;
    dd.Usage = D3D11_USAGE_DEFAULT;
    dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    ID3D11Texture2D *depth_tex = NULL;
    ID3D11DepthStencilView *dsv = NULL;
    ID3D11Device_CreateTexture2D(dev, &dd, NULL, &depth_tex);
    ID3D11Device_CreateDepthStencilView(dev, (ID3D11Resource *)depth_tex, NULL, &dsv);

    D3D11_DEPTH_STENCIL_DESC dsd;
    memset(&dsd, 0, sizeof(dsd));
    dsd.DepthEnable = TRUE;
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dsd.DepthFunc = D3D11_COMPARISON_LESS;
    ID3D11DepthStencilState *dss = NULL;
    ID3D11Device_CreateDepthStencilState(dev, &dsd, &dss);
    ID3D11DeviceContext_OMSetDepthStencilState(ctx, dss, 1);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, dsv);

    // Default rasterizer = CULL_NONE so the depth buffer alone decides visibility,
    // matching the GL/Vulkan cubes (which never enable face culling). Our cube
    // geometry is wound CCW-front (GL convention); D3D's factory default rasterizer
    // is CULL_BACK + CW-front, which would cull the outward faces of any scene that
    // doesn't set its own state (spin, grid) and render the cube inside-out.
    D3D11_RASTERIZER_DESC rsd;
    memset(&rsd, 0, sizeof(rsd));
    rsd.FillMode = D3D11_FILL_SOLID;
    rsd.CullMode = D3D11_CULL_NONE;
    rsd.DepthClipEnable = TRUE;
    ID3D11RasterizerState *rs_default = NULL;
    ID3D11Device_CreateRasterizerState(dev, &rsd, &rs_default);
    ID3D11DeviceContext_RSSetState(ctx, rs_default);

    D3D11_VIEWPORT vp;
    memset(&vp, 0, sizeof(vp));
    vp.Width = (float)g_w;
    vp.Height = (float)g_h;
    vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);

    // Shader compiler (runtime, dynamic).
    HMODULE d3dc = LoadLibraryA("d3dcompiler_47.dll");
    if (!d3dc) d3dc = LoadLibraryA("d3dcompiler_43.dll");
    g_compile = d3dc ? (PFN_D3DCompile)GetProcAddress(d3dc, "D3DCompile") : NULL;
    if (!g_compile) {
        fail_box(
            "Could not load d3dcompiler (D3DCompile) in this container.\n\n"
            "The HLSL shaders for the Direct3D 11 scene can't be compiled.");
        DestroyWindow(hwnd);
        return 1;
    }

    if (scene->init(dev, ctx, g_w, g_h) != 0) {
        DestroyWindow(hwnd);
        return 1;
    }

    if (g_win_hud) aio_hud_create(hinst);  // without it aio_hud_update is a no-op
    char hud0[96];
    snprintf(hud0, sizeof(hud0), "%s  -  measuring...", api);
    aio_hud_update(hwnd, hud0);

    int bench_on = aio_bench_active();
    LARGE_INTEGER qpf, start, prev;
    QueryPerformanceFrequency(&qpf);
    QueryPerformanceCounter(&start);
    prev = start;

    ULONGLONG last_ms = GetTickCount64();
    uint64_t frames = 0, last_frame = 0;
    const float clear[4] = {0.10f, 0.10f, 0.12f, 1.0f};
    float aspect = (g_h > 0) ? (float)g_w / (float)g_h : 1.0f;

    D3D11Frame fr = {dev, ctx, swap, &rtv, &backbuf, &dsv, &depth_tex, &dd, &vp,
                     scene, clear, &aspect, start, qpf, &frames};
    g_live = &fr;

    MSG msg;
    aio_watchdog_start(&frames, 12);
    g_quit = 0;
    while (!g_quit) {
        while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                g_quit = 1;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        if (g_quit) break;

        LARGE_INTEGER now;
        double t = d3d11_frame(&fr, &now);

        if (bench_on) {
            double dt_ms = (double)(now.QuadPart - prev.QuadPart) * 1000.0 / (double)qpf.QuadPart;
            aio_bench_add(dt_ms);
            prev = now;
            if (t >= (double)aio_bench_seconds()) g_quit = 1;
        }

        ULONGLONG now_ms = GetTickCount64();
        if (now_ms - last_ms >= 500) {
            double secs = (double)(now_ms - last_ms) / 1000.0;
            double fps = (secs > 0.0) ? (double)(frames - last_frame) / secs : 0.0;
            char hud[96], title[160];
            snprintf(hud, sizeof(hud), "%s   %.0f FPS%s%s", api, fps,
                     g_scene_hud[0] ? "    " : "", g_scene_hud);
            aio_hud_update(hwnd, hud);
            if (strcmp(scene->name, "freelook") == 0 || strcmp(scene->name, "planet") == 0)
                snprintf(title, sizeof(title),
                         "AIO  -  %s  -  %.0f FPS   [mouse=steer - WASD - F=stop/go - ESC]",
                         api, fps);
            else
                snprintf(title, sizeof(title), "AIO Graphics Test  -  %s  -  %.0f FPS", api, fps);
            SetWindowTextA(hwnd, title);
            last_ms = now_ms;
            last_frame = frames;
        }
    }

    g_live = NULL;
    aio_watchdog_stop();

    if (bench_on) {
        QueryPerformanceCounter(&prev);
        double total = (double)(prev.QuadPart - start.QuadPart) / (double)qpf.QuadPart;
        // Keyed by the per-scene label so each DX11 scene gets its own result file.
        char *res = aio_bench_finish(api, total);
        if (res) {
            aio_bench_show_result(res);
            free(res);
        }
    }

    aio_hud_destroy();
    scene->cleanup();

    if (rs_default) ID3D11RasterizerState_Release(rs_default);
    if (dss) ID3D11DepthStencilState_Release(dss);
    if (dsv) ID3D11DepthStencilView_Release(dsv);
    if (depth_tex) ID3D11Texture2D_Release(depth_tex);
    if (rtv) ID3D11RenderTargetView_Release(rtv);
    if (backbuf) ID3D11Texture2D_Release(backbuf);
    if (swap) IDXGISwapChain_Release(swap);
    if (ctx) ID3D11DeviceContext_Release(ctx);
    if (dev) ID3D11Device_Release(dev);

    DestroyWindow(hwnd);
    return 0;
}
