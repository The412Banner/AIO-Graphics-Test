// AIO Graphics Test - NPU Upscaler Test (Direct3D 12 + AMD FidelityFX API).
//
// What it does each frame:
//   1. draws a lit cube scene at the render size (below the window size) into a colour
//      target and a motion-vector target, with a depth buffer and sub-pixel camera jitter;
//   2. hands colour + depth + motion vectors to ffxDispatch(UPSCALE) from
//      amd_fidelityfx_dx12.dll, which writes the window-size output; when no upscaler
//      answers it stretches the colour target instead (bilinear);
//   3. copies the output to the back buffer and presents.
//
// Inside Bannerlator / DroidDeck with the in-game upscaler on, their Wine-builtin bridge
// named amd_fidelityfx_dx12.dll is loaded and the NPU (or GPU) engine picked in the app
// does step 2. AIO ships a stand-in with that name (tools/ffx-standin) that answers
// "no provider", so the apps' game scan finds an FSR game and the test still runs alone.
//
// The FidelityFX API structures below are declared here from the API's published layout
// (AMD GPUOpen FidelityFX SDK), matching the DroidDeck bridge (tools/upscale/bridges/
// wl_ffx_bridge.c). Motion vectors: previous minus current position in UV, scaled to
// pixels by motionVectorScale = render size.

#define COBJMACROS
#define INITGUID
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <d3dcompiler.h>

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cube_d3d12_npu.h"

#include "bench.h"
#include "hr_text.h"
#include "hud.h"
#include "watchdog.h"

#define FRAME_COUNT 2
#define DRAWS_PER_FRAME 8
#define CB_STRIDE 512

// ---------------------------------------------------------------- FidelityFX API ABI
typedef struct FfxHeader {
    uint64_t type;
    struct FfxHeader *pNext;
} FfxHeader;
typedef struct { uint32_t width, height; } FfxDim2D;
typedef struct { float x, y; } FfxFloat2D;
typedef struct {
    uint32_t type, format, width, height, depth, mipCount, flags, usage;
} FfxResDesc;
typedef struct {
    void *resource;
    FfxResDesc description;
    uint32_t state;
} FfxRes;

#define FFX_RETURN_OK 0u
#define FFX_QUERY_GET_PROVIDER_VERSION 6u
#define FFX_CREATE_BACKEND_DX12 0x00000002u
#define FFX_CREATE_UPSCALE 0x00010000u
#define FFX_DISPATCH_UPSCALE 0x00010001u
#define FFX_QUERY_UPSCALE_GETRENDERRES 0x00010003u
#define FFX_QUERY_UPSCALE_GETJITTERPHASECOUNT 0x00010004u
#define FFX_QUERY_UPSCALE_GETJITTEROFFSET 0x00010005u

#define FFX_RES_TYPE_TEXTURE2D 2u
#define FFX_FMT_R16G16B16A16_FLOAT 4u
#define FFX_FMT_R8G8B8A8_UNORM 10u
#define FFX_FMT_R16G16_FLOAT 18u
#define FFX_FMT_R32_FLOAT 28u
#define FFX_USAGE_RENDERTARGET (1u << 0)
#define FFX_USAGE_UAV (1u << 1)
#define FFX_USAGE_DEPTHTARGET (1u << 2)
#define FFX_STATE_UNORDERED_ACCESS (1u << 1)
#define FFX_STATE_PIXEL_COMPUTE_READ ((1u << 2) | (1u << 3))

typedef struct {
    FfxHeader header;
    uint32_t flags;
    FfxDim2D maxRenderSize;
    FfxDim2D maxUpscaleSize;
    void *fpMessage;
} FfxCreateUpscale;
typedef struct {
    FfxHeader header;
    void *device;
} FfxCreateBackendDX12;
typedef struct {
    FfxHeader header;
    uint64_t versionId;
    const char *versionName;
} FfxQueryProviderVersion;
typedef struct {
    FfxHeader header;
    uint32_t displayWidth, displayHeight, qualityMode;
    uint32_t *pOutRenderWidth, *pOutRenderHeight;
} FfxQueryRenderRes;
typedef struct {
    FfxHeader header;
    uint32_t renderWidth, displayWidth;
    int32_t *pOutPhaseCount;
} FfxQueryJitterPhaseCount;
typedef struct {
    FfxHeader header;
    int32_t index, phaseCount;
    float *pOutX, *pOutY;
} FfxQueryJitterOffset;
typedef struct {
    FfxHeader header;
    void *commandList;
    FfxRes color, depth, motionVectors, exposure, reactive, transparencyAndComposition, output;
    FfxFloat2D jitterOffset;
    FfxFloat2D motionVectorScale;
    FfxDim2D renderSize;
    FfxDim2D upscaleSize;
    bool enableSharpening;
    float sharpness;
    float frameTimeDelta;
    float preExposure;
    bool reset;
    float cameraNear;
    float cameraFar;
    float cameraFovAngleVertical;
    float viewSpaceToMetersFactor;
    uint32_t flags;
} FfxDispatchUpscale;

typedef uint32_t (*PFN_ffxCreateContext)(void **context, FfxHeader *desc, const void *memCb);
typedef uint32_t (*PFN_ffxDestroyContext)(void **context, const void *memCb);
typedef uint32_t (*PFN_ffxQuery)(void **context, FfxHeader *desc);
typedef uint32_t (*PFN_ffxDispatch)(void **context, const FfxHeader *desc);

// FidelityFX quality modes 1..4 and their scale factors (the API's own table).
static const float kRatio[4] = {1.5f, 1.7f, 2.0f, 3.0f};
static const char *kQualityName[4] = {"Quality", "Balanced", "Performance", "Ultra performance"};

int aio_npu_quality_from_name(const char *n) {
    if (!n) return -1;
    if (!strcmp(n, "quality") || !strcmp(n, "q")) return 0;
    if (!strcmp(n, "balanced") || !strcmp(n, "b")) return 1;
    if (!strcmp(n, "performance") || !strcmp(n, "p")) return 2;
    if (!strcmp(n, "ultra") || !strcmp(n, "u")) return 3;
    return -1;
}

// ---------------------------------------------------------------- window
static volatile int g_quit;
static volatile int g_pause_toggle;

static LRESULT CALLBACK npu_wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_KEYDOWN:
            if (w == VK_ESCAPE) {
                g_quit = 1;
                PostQuitMessage(0);
            } else if (w == VK_SPACE) {
                g_pause_toggle = 1;
            }
            return 0;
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

// ---------------------------------------------------------------- math (row-major, row vectors)
typedef struct { float m[16]; } Mat4;
typedef struct { float x, y, z; } Vec3;

static Mat4 m4_identity(void) {
    Mat4 r;
    memset(&r, 0, sizeof(r));
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}
static Mat4 m4_mul(Mat4 a, Mat4 b) {  // a then b
    Mat4 r;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            float s = 0.0f;
            for (int k = 0; k < 4; k++) s += a.m[i * 4 + k] * b.m[k * 4 + j];
            r.m[i * 4 + j] = s;
        }
    return r;
}
static Mat4 m4_scale(float s) {
    Mat4 r = m4_identity();
    r.m[0] = r.m[5] = r.m[10] = s;
    return r;
}
static Mat4 m4_translate(float x, float y, float z) {
    Mat4 r = m4_identity();
    r.m[12] = x;
    r.m[13] = y;
    r.m[14] = z;
    return r;
}
static Mat4 m4_rot_y(float a) {
    Mat4 r = m4_identity();
    float c = cosf(a), s = sinf(a);
    r.m[0] = c;
    r.m[2] = -s;
    r.m[8] = s;
    r.m[10] = c;
    return r;
}
static Mat4 m4_rot_x(float a) {
    Mat4 r = m4_identity();
    float c = cosf(a), s = sinf(a);
    r.m[5] = c;
    r.m[6] = s;
    r.m[9] = -s;
    r.m[10] = c;
    return r;
}
static Vec3 v3(float x, float y, float z) {
    Vec3 v = {x, y, z};
    return v;
}
static Vec3 v3_sub(Vec3 a, Vec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static float v3_dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static Vec3 v3_cross(Vec3 a, Vec3 b) {
    return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static Vec3 v3_norm(Vec3 a) {
    float l = sqrtf(v3_dot(a, a));
    return (l > 0.0f) ? v3(a.x / l, a.y / l, a.z / l) : a;
}
static Mat4 m4_look_at_rh(Vec3 eye, Vec3 at, Vec3 up) {
    Vec3 z = v3_norm(v3_sub(eye, at));
    Vec3 x = v3_norm(v3_cross(up, z));
    Vec3 y = v3_cross(z, x);
    Mat4 r = m4_identity();
    r.m[0] = x.x; r.m[1] = y.x; r.m[2] = z.x;
    r.m[4] = x.y; r.m[5] = y.y; r.m[6] = z.y;
    r.m[8] = x.z; r.m[9] = y.z; r.m[10] = z.z;
    r.m[12] = -v3_dot(x, eye);
    r.m[13] = -v3_dot(y, eye);
    r.m[14] = -v3_dot(z, eye);
    return r;
}
static Mat4 m4_perspective_rh(float fovy, float aspect, float zn, float zf) {
    Mat4 r;
    memset(&r, 0, sizeof(r));
    float ys = 1.0f / tanf(fovy * 0.5f);
    r.m[0] = ys / aspect;
    r.m[5] = ys;
    r.m[10] = zf / (zn - zf);
    r.m[11] = -1.0f;
    r.m[14] = zn * zf / (zn - zf);
    return r;
}

// ---------------------------------------------------------------- scene
typedef struct {
    float pos[3], nrm[3], uv[2];
} Vtx;

// 36 cube vertices (unit cube -1..1, per-face normals + 0..1 uv) then a 6-vertex floor
// quad in the XZ plane (-1..1, scaled by its world matrix).
static void build_geometry(Vtx *v) {
    static const float n[6][3] = {{0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
    static const float u[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {1, 0, 0}};
    int k = 0;
    for (int f = 0; f < 6; f++) {
        float N[3] = {n[f][0], n[f][1], n[f][2]};
        float U[3] = {u[f][0], u[f][1], u[f][2]};
        float V[3] = {N[1] * U[2] - N[2] * U[1], N[2] * U[0] - N[0] * U[2], N[0] * U[1] - N[1] * U[0]};
        static const float c[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
        for (int i = 0; i < 6; i++) {
            Vtx *o = &v[k++];
            for (int a = 0; a < 3; a++) {
                o->pos[a] = N[a] + U[a] * c[i][0] + V[a] * c[i][1];
                o->nrm[a] = N[a];
            }
            o->uv[0] = c[i][0] * 0.5f + 0.5f;
            o->uv[1] = 1.0f - (c[i][1] * 0.5f + 0.5f);
        }
    }
    static const float q[6][2] = {{-1, -1}, {1, 1}, {1, -1}, {-1, -1}, {-1, 1}, {1, 1}};
    for (int i = 0; i < 6; i++) {
        Vtx *o = &v[k++];
        o->pos[0] = q[i][0];
        o->pos[1] = 0.0f;
        o->pos[2] = q[i][1];
        o->nrm[0] = 0.0f;
        o->nrm[1] = 1.0f;
        o->nrm[2] = 0.0f;
        o->uv[0] = q[i][0] * 0.5f + 0.5f;
        o->uv[1] = q[i][1] * 0.5f + 0.5f;
    }
}

typedef struct {
    Mat4 world, prevWorld, viewProj, prevViewProj;
    float jitter[4];  // xy = jitter in NDC
    float camPos[4];
    float params[4];  // x = kind (0 hero cube, 1 small cube, 2 floor), y = time, z = hue
} DrawCB;

static const char *kSceneHLSL =
    "cbuffer CB : register(b0) {\n"
    "  row_major float4x4 world; row_major float4x4 prevWorld;\n"
    "  row_major float4x4 viewProj; row_major float4x4 prevViewProj;\n"
    "  float4 jitter; float4 camPos; float4 params; };\n"
    "struct VSIn { float3 pos : POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0; };\n"
    "struct VSOut { float4 pos : SV_POSITION; float3 wpos : TEXCOORD0; float3 nrm : TEXCOORD1;\n"
    "  float2 uv : TEXCOORD2; float4 cur : TEXCOORD3; float4 prev : TEXCOORD4; };\n"
    "VSOut VSMain(VSIn i) {\n"
    "  VSOut o; float4 wp = mul(float4(i.pos, 1.0), world);\n"
    "  float4 pwp = mul(float4(i.pos, 1.0), prevWorld);\n"
    "  float4 c = mul(wp, viewProj); o.cur = c; o.prev = mul(pwp, prevViewProj);\n"
    "  o.pos = c + float4(jitter.xy * c.w, 0.0, 0.0);\n"
    "  o.wpos = wp.xyz; o.nrm = normalize(mul(float4(i.nrm, 0.0), world).xyz); o.uv = i.uv;\n"
    "  return o; }\n"
    "float aaLine(float2 p, float width) {\n"
    "  float2 d = abs(frac(p - 0.5) - 0.5) / max(fwidth(p), 1e-5);\n"
    "  return 1.0 - saturate(min(d.x, d.y) - width); }\n"
    "float3 hueColor(float h) { return saturate(abs(frac(h + float3(0.0, 0.666, 0.333)) * 6.0 - 3.0) - 1.0); }\n"
    "float3 light(float3 albedo, float3 n, float3 wpos, float rough) {\n"
    "  float3 L = normalize(float3(0.55, 0.85, 0.35)); float3 V = normalize(camPos.xyz - wpos);\n"
    "  float3 H = normalize(L + V); float ndl = saturate(dot(n, L));\n"
    "  float spec = pow(saturate(dot(n, H)), rough) * (rough * 0.04 + 1.0) * 0.25;\n"
    "  float fres = pow(1.0 - saturate(dot(n, V)), 4.0);\n"
    "  float3 sky = lerp(float3(0.05, 0.06, 0.09), float3(0.20, 0.26, 0.36), n.y * 0.5 + 0.5);\n"
    "  return albedo * (ndl * float3(1.0, 0.96, 0.90) * 1.4 + sky) + spec * ndl + fres * float3(0.10, 0.35, 0.45); }\n"
    "struct PSOut { float4 col : SV_Target0; float2 mv : SV_Target1; };\n"
    "PSOut PSMain(VSOut i) {\n"
    "  float3 n = normalize(i.nrm); float3 c;\n"
    "  if (params.x < 0.5) {\n"
    "    float2 uv = i.uv; float2 e = min(uv, 1.0 - uv); float edge = min(e.x, e.y);\n"
    "    float panel = aaLine(uv * 4.0, 0.6); float micro = aaLine(uv * 32.0, 0.0);\n"
    "    float2 q = uv - 0.5; float r = length(q);\n"
    "    float ring = saturate(1.0 - abs(r - 0.28) / max(fwidth(r) * 1.5, 1e-5));\n"
    "    float ticks = step(0.5, frac(atan2(q.y, q.x) * 9.549)) * step(abs(r - 0.36), 0.025);\n"
    "    float3 base = float3(0.075, 0.085, 0.10) * (1.0 - 0.6 * panel) + micro * 0.035;\n"
    "    c = light(base, n, i.wpos, 96.0);\n"
    "    float3 neon = float3(0.18, 0.84, 0.76);\n"
    "    c += neon * (ring * 1.6 + ticks * 0.9 + saturate(1.0 - edge * 28.0) * 1.2);\n"
    "    c += float3(0.95, 0.30, 0.65) * aaLine(uv * 2.0, 0.2) * 0.35;\n"
    "  } else if (params.x < 1.5) {\n"
    "    float3 base = hueColor(params.z) * 0.85 + 0.05;\n"
    "    float stripes = step(0.5, frac((i.uv.x + i.uv.y) * 6.0));\n"
    "    c = light(base * (0.55 + 0.45 * stripes), n, i.wpos, 48.0);\n"
    "    float2 e = min(i.uv, 1.0 - i.uv); c += hueColor(params.z) * saturate(1.0 - min(e.x, e.y) * 18.0) * 1.3;\n"
    "  } else {\n"
    "    float2 p = i.wpos.xz; float chk = fmod(floor(p.x * 2.0) + floor(p.y * 2.0), 2.0);\n"
    "    chk = abs(chk);\n"
    "    float3 base = lerp(float3(0.05, 0.055, 0.065), float3(0.11, 0.12, 0.14), chk);\n"
    "    base += aaLine(p, 0.3) * float3(0.10, 0.35, 0.33);\n"
    "    float glow = exp(-dot(p, p) * 0.18);\n"
    "    c = light(base, n, i.wpos, 32.0) + glow * float3(0.05, 0.20, 0.19);\n"
    "    float dist = length(i.wpos - camPos.xyz);\n"
    "    c = lerp(c, float3(0.04, 0.05, 0.08), saturate((dist - 10.0) / 22.0));\n"
    "  }\n"
    "  c = 1.0 - exp(-c * 1.1); c = pow(saturate(c), 1.0 / 2.2);\n"
    "  PSOut o; o.col = float4(c, 1.0);\n"
    "  float2 cu = (i.cur.xy / i.cur.w) * float2(0.5, -0.5) + 0.5;\n"
    "  float2 pu = (i.prev.xy / i.prev.w) * float2(0.5, -0.5) + 0.5;\n"
    "  o.mv = pu - cu; return o; }\n";

static const char *kStretchHLSL =
    "Texture2D tex : register(t0); SamplerState smp : register(s0);\n"
    "struct VO { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };\n"
    "VO VSFull(uint id : SV_VertexID) { VO o; float2 uv = float2((id << 1) & 2, id & 2);\n"
    "  o.uv = uv; o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0); return o; }\n"
    "float4 PSFull(VO i) : SV_Target { return float4(tex.SampleLevel(smp, i.uv, 0).rgb, 1.0); }\n";

// ---------------------------------------------------------------- D3D12 helpers
typedef HRESULT(WINAPI *PFN_D3DCompile_)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *,
                                         ID3DInclude *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **,
                                         ID3DBlob **);
typedef HRESULT(WINAPI *PFN_D3D12CreateDevice_)(IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);
typedef HRESULT(WINAPI *PFN_D3D12SerializeRootSignature_)(const D3D12_ROOT_SIGNATURE_DESC *,
                                                          D3D_ROOT_SIGNATURE_VERSION, ID3DBlob **,
                                                          ID3DBlob **);
typedef HRESULT(WINAPI *PFN_CreateDXGIFactory2_)(UINT, REFIID, void **);

static void npu_fail_box(const char *msg) {
    MessageBoxA(NULL, msg, "AIO Graphics Test - NPU Upscaler Test", MB_OK | MB_ICONERROR);
}

static void npu_fail_box_hr(const char *msg, HRESULT hr) {
    aio_fail_box_hr("AIO Graphics Test - NPU Upscaler Test", msg, hr);
}

// mingw-w64's COBJMACROs for the descriptor-heap start handles use the aggregate-return
// form, so call the vtable directly (same as cube_d3d12.c).
static D3D12_CPU_DESCRIPTOR_HANDLE cpu_start(ID3D12DescriptorHeap *h) {
    D3D12_CPU_DESCRIPTOR_HANDLE out;
    h->lpVtbl->GetCPUDescriptorHandleForHeapStart(h, &out);
    return out;
}
static D3D12_GPU_DESCRIPTOR_HANDLE gpu_start(ID3D12DescriptorHeap *h) {
    D3D12_GPU_DESCRIPTOR_HANDLE out;
    h->lpVtbl->GetGPUDescriptorHandleForHeapStart(h, &out);
    return out;
}
static D3D12_HEAP_PROPERTIES heap_of(D3D12_HEAP_TYPE type) {
    D3D12_HEAP_PROPERTIES hp;
    memset(&hp, 0, sizeof(hp));
    hp.Type = type;
    hp.CreationNodeMask = 1;
    hp.VisibleNodeMask = 1;
    return hp;
}
static void transition(ID3D12GraphicsCommandList *cl, ID3D12Resource *res, D3D12_RESOURCE_STATES *cur,
                       D3D12_RESOURCE_STATES next) {
    if (*cur == next) return;
    D3D12_RESOURCE_BARRIER b;
    memset(&b, 0, sizeof(b));
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = res;
    b.Transition.StateBefore = *cur;
    b.Transition.StateAfter = next;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    ID3D12GraphicsCommandList_ResourceBarrier(cl, 1, &b);
    *cur = next;
}
static ID3D12Resource *make_texture(ID3D12Device *dev, int w, int h, DXGI_FORMAT fmt,
                                    D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state,
                                    const D3D12_CLEAR_VALUE *clear) {
    D3D12_HEAP_PROPERTIES hp = heap_of(D3D12_HEAP_TYPE_DEFAULT);
    D3D12_RESOURCE_DESC rd;
    memset(&rd, 0, sizeof(rd));
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = (UINT64)w;
    rd.Height = (UINT)h;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.Format = fmt;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    rd.Flags = flags;
    ID3D12Resource *r = NULL;
    if (FAILED(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, state, clear,
                                                    &IID_ID3D12Resource, (void **)&r)))
        return NULL;
    return r;
}
static ID3D12Resource *make_buffer(ID3D12Device *dev, D3D12_HEAP_TYPE type, UINT64 size,
                                   D3D12_RESOURCE_STATES state) {
    D3D12_HEAP_PROPERTIES hp = heap_of(type);
    D3D12_RESOURCE_DESC rd;
    memset(&rd, 0, sizeof(rd));
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = size;
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Resource *r = NULL;
    if (FAILED(ID3D12Device_CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, state, NULL,
                                                    &IID_ID3D12Resource, (void **)&r)))
        return NULL;
    return r;
}
static FfxRes ffx_res(ID3D12Resource *r, uint32_t fmt, int w, int h, uint32_t usage, uint32_t state) {
    FfxRes o;
    memset(&o, 0, sizeof(o));
    o.resource = r;
    o.description.type = FFX_RES_TYPE_TEXTURE2D;
    o.description.format = fmt;
    o.description.width = (uint32_t)w;
    o.description.height = (uint32_t)h;
    o.description.depth = 1;
    o.description.mipCount = 1;
    o.description.usage = usage;
    o.state = state;
    return o;
}

// Diagnostics, switched on with environment variables (all "1" = on):
//   AIO_NPU_PROBE    log a hash of one row of the upscaler input and output per frame to
//                    AIO Results\Benchmark\AIO-Graphics-Test_npu_probe.log
//   AIO_NPU_RESET    ask the upscaler to reset its history every frame
//   AIO_NPU_NOJITTER no camera jitter
//   AIO_NPU_SPLIT    submit the upscale on its own, then copy to the screen in a second submission
//   AIO_NPU_NOHUD    no on-screen status window (the line at the top is a separate window)
static int env_on(const char *name) {
    char b[8];
    DWORD r = GetEnvironmentVariableA(name, b, sizeof(b));
    return r > 0 && r < sizeof(b) && b[0] == '1';
}
static uint32_t fnv1a(const unsigned char *p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}
static UINT align_up(UINT v, UINT a) { return (v + a - 1u) / a * a; }

// ---------------------------------------------------------------- the test
typedef struct {
    HMODULE lib;
    PFN_ffxCreateContext create;
    PFN_ffxDestroyContext destroy;
    PFN_ffxQuery query;
    PFN_ffxDispatch dispatch;
    void *ctx;
    int phases;
    char name[96];
} Upscaler;

static void upscaler_open(Upscaler *u, ID3D12Device *dev, int ow, int oh, int quality, int *rw,
                          int *rh) {
    memset(u, 0, sizeof(*u));
    *rw = (int)floorf((float)ow / kRatio[quality] + 0.5f);
    *rh = (int)floorf((float)oh / kRatio[quality] + 0.5f);
    if (sizeof(void *) == 4) {
        snprintf(u->name, sizeof(u->name), "none (64-bit AIO only)");
        return;
    }
    u->lib = LoadLibraryA("amd_fidelityfx_dx12.dll");
    if (!u->lib) {
        snprintf(u->name, sizeof(u->name), "none (no amd_fidelityfx_dx12.dll)");
        return;
    }
    u->create = (PFN_ffxCreateContext)(void *)GetProcAddress(u->lib, "ffxCreateContext");
    u->destroy = (PFN_ffxDestroyContext)(void *)GetProcAddress(u->lib, "ffxDestroyContext");
    u->query = (PFN_ffxQuery)(void *)GetProcAddress(u->lib, "ffxQuery");
    u->dispatch = (PFN_ffxDispatch)(void *)GetProcAddress(u->lib, "ffxDispatch");
    if (!u->create || !u->destroy || !u->query || !u->dispatch) {
        snprintf(u->name, sizeof(u->name), "none (amd_fidelityfx_dx12.dll incomplete)");
        return;
    }
    FfxCreateBackendDX12 be;
    memset(&be, 0, sizeof(be));
    be.header.type = FFX_CREATE_BACKEND_DX12;
    be.device = dev;
    FfxCreateUpscale cd;
    memset(&cd, 0, sizeof(cd));
    cd.header.type = FFX_CREATE_UPSCALE;
    cd.header.pNext = &be.header;
    cd.maxRenderSize.width = (uint32_t)ow;
    cd.maxRenderSize.height = (uint32_t)oh;
    cd.maxUpscaleSize.width = (uint32_t)ow;
    cd.maxUpscaleSize.height = (uint32_t)oh;
    uint32_t rc = u->create(&u->ctx, &cd.header, NULL);
    if (rc != FFX_RETURN_OK || !u->ctx) {
        u->ctx = NULL;
        snprintf(u->name, sizeof(u->name), "none (no upscaler answered, code %u)", rc);
        return;
    }
    FfxQueryProviderVersion pv;
    memset(&pv, 0, sizeof(pv));
    pv.header.type = FFX_QUERY_GET_PROVIDER_VERSION;
    if (u->query(&u->ctx, &pv.header) == FFX_RETURN_OK && pv.versionName && pv.versionName[0])
        snprintf(u->name, sizeof(u->name), "FidelityFX %s", pv.versionName);
    else
        snprintf(u->name, sizeof(u->name), "FidelityFX");
    uint32_t qw = 0, qh = 0;
    FfxQueryRenderRes rr;
    memset(&rr, 0, sizeof(rr));
    rr.header.type = FFX_QUERY_UPSCALE_GETRENDERRES;
    rr.displayWidth = (uint32_t)ow;
    rr.displayHeight = (uint32_t)oh;
    rr.qualityMode = (uint32_t)quality + 1u;
    rr.pOutRenderWidth = &qw;
    rr.pOutRenderHeight = &qh;
    if (u->query(&u->ctx, &rr.header) == FFX_RETURN_OK && qw >= 16 && qh >= 16 && qw <= (uint32_t)ow &&
        qh <= (uint32_t)oh) {
        *rw = (int)qw;
        *rh = (int)qh;
    }
    int32_t pc = 0;
    FfxQueryJitterPhaseCount jp;
    memset(&jp, 0, sizeof(jp));
    jp.header.type = FFX_QUERY_UPSCALE_GETJITTERPHASECOUNT;
    jp.renderWidth = (uint32_t)*rw;
    jp.displayWidth = (uint32_t)ow;
    jp.pOutPhaseCount = &pc;
    u->phases = (u->query(&u->ctx, &jp.header) == FFX_RETURN_OK && pc > 0) ? pc : 8;
}

static void upscaler_jitter(Upscaler *u, uint64_t frame, float *jx, float *jy) {
    *jx = *jy = 0.0f;
    if (!u->ctx) return;
    FfxQueryJitterOffset jo;
    memset(&jo, 0, sizeof(jo));
    jo.header.type = FFX_QUERY_UPSCALE_GETJITTEROFFSET;
    jo.index = (int32_t)(frame % (uint64_t)u->phases);
    jo.phaseCount = u->phases;
    jo.pOutX = jx;
    jo.pOutY = jy;
    if (u->query(&u->ctx, &jo.header) != FFX_RETURN_OK) *jx = *jy = 0.0f;
}

static void upscaler_close(Upscaler *u) {
    if (u->ctx && u->destroy) u->destroy(&u->ctx, NULL);
    u->ctx = NULL;
    if (u->lib) FreeLibrary(u->lib);
    u->lib = NULL;
}

int aio_run_d3d12_npu(HINSTANCE hinst, int quality, int windowed) {
    if (quality < 0 || quality > 3) quality = 2;
    const char *cls = "AIONpuUpscaleTest";
    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = npu_wndproc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIconA(hinst, MAKEINTRESOURCEA(1));
    wc.lpszClassName = cls;
    RegisterClassA(&wc);
    HWND hwnd;
    if (windowed) {
        RECT r = {0, 0, 1280, 720};
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
        hwnd = CreateWindowA(cls, "AIO Graphics Test  -  NPU Upscaler Test",
                             (WS_OVERLAPPEDWINDOW & ~WS_THICKFRAME & ~WS_MAXIMIZEBOX) | WS_VISIBLE,
                             CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL,
                             NULL, hinst, NULL);
    } else {
        hwnd = CreateWindowA(cls, "AIO Graphics Test  -  NPU Upscaler Test", WS_POPUP | WS_VISIBLE, 0, 0,
                             GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), NULL, NULL,
                             hinst, NULL);
    }
    if (!hwnd) return 1;
    RECT cr;
    GetClientRect(hwnd, &cr);
    int ow = cr.right - cr.left, oh = cr.bottom - cr.top;
    if (ow < 64 || oh < 64) {
        ow = 1280;
        oh = 720;
    }

    HMODULE d3d12 = LoadLibraryA("d3d12.dll");
    HMODULE dxgi = LoadLibraryA("dxgi.dll");
    HMODULE d3dc = LoadLibraryA("d3dcompiler_47.dll");
    if (!d3dc) d3dc = LoadLibraryA("d3dcompiler_43.dll");
    PFN_D3D12CreateDevice_ p_create =
        d3d12 ? (PFN_D3D12CreateDevice_)(void *)GetProcAddress(d3d12, "D3D12CreateDevice") : NULL;
    PFN_D3D12SerializeRootSignature_ p_serialize =
        d3d12 ? (PFN_D3D12SerializeRootSignature_)(void *)GetProcAddress(d3d12, "D3D12SerializeRootSignature")
              : NULL;
    PFN_CreateDXGIFactory2_ p_factory =
        dxgi ? (PFN_CreateDXGIFactory2_)(void *)GetProcAddress(dxgi, "CreateDXGIFactory2") : NULL;
    PFN_D3DCompile_ p_compile = d3dc ? (PFN_D3DCompile_)(void *)GetProcAddress(d3dc, "D3DCompile") : NULL;
    if (!p_create || !p_serialize || !p_factory || !p_compile) {
        npu_fail_box("Direct3D 12 is not available in this container.\n\n"
                     "Could not load d3d12.dll / dxgi.dll / d3dcompiler (is VKD3D installed?).");
        DestroyWindow(hwnd);
        return 1;
    }
    ID3D12Device *dev = NULL;
    HRESULT hr = p_create(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev);
    if (FAILED(hr) || !dev) {
        npu_fail_box_hr(
            "Could not create a Direct3D 12 device.\n\n"
            "d3d12.dll loaded, but refused the request.",
            hr);
        DestroyWindow(hwnd);
        return 1;
    }
    ID3D12CommandQueue *queue = NULL;
    D3D12_COMMAND_QUEUE_DESC qd;
    memset(&qd, 0, sizeof(qd));
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&queue);
    IDXGIFactory2 *factory = NULL;
    p_factory(0, &IID_IDXGIFactory2, (void **)&factory);
    DXGI_SWAP_CHAIN_DESC1 scd;
    memset(&scd, 0, sizeof(scd));
    scd.Width = (UINT)ow;
    scd.Height = (UINT)oh;
    scd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.SampleDesc.Count = 1;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.BufferCount = FRAME_COUNT;
    scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    IDXGISwapChain1 *swap1 = NULL;
    IDXGISwapChain3 *swap = NULL;
    if (queue && factory)
        hr = IDXGIFactory2_CreateSwapChainForHwnd(factory, (IUnknown *)queue, hwnd, &scd, NULL, NULL, &swap1);
    if (swap1) hr = IDXGISwapChain1_QueryInterface(swap1, &IID_IDXGISwapChain3, (void **)&swap);
    if (!swap) {
        npu_fail_box_hr("Could not create the Direct3D 12 swapchain.", hr);
        DestroyWindow(hwnd);
        return 1;
    }
    ID3D12Resource *backbuf[FRAME_COUNT];
    for (UINT i = 0; i < FRAME_COUNT; i++) {
        backbuf[i] = NULL;
        IDXGISwapChain3_GetBuffer(swap, i, &IID_ID3D12Resource, (void **)&backbuf[i]);
    }

    // Upscaler first: its render-size answer sizes the targets.
    int rw = 0, rh = 0;
    Upscaler up;
    upscaler_open(&up, dev, ow, oh, quality, &rw, &rh);

    // Render-size targets + the window-size output.
    D3D12_CLEAR_VALUE cvCol, cvMv, cvDep;
    memset(&cvCol, 0, sizeof(cvCol));
    cvCol.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    cvCol.Color[0] = 0.04f;
    cvCol.Color[1] = 0.05f;
    cvCol.Color[2] = 0.08f;
    cvCol.Color[3] = 1.0f;
    memset(&cvMv, 0, sizeof(cvMv));
    cvMv.Format = DXGI_FORMAT_R16G16_FLOAT;
    memset(&cvDep, 0, sizeof(cvDep));
    cvDep.Format = DXGI_FORMAT_D32_FLOAT;
    cvDep.DepthStencil.Depth = 1.0f;
    D3D12_RESOURCE_STATES stCol = D3D12_RESOURCE_STATE_RENDER_TARGET;
    D3D12_RESOURCE_STATES stMv = D3D12_RESOURCE_STATE_RENDER_TARGET;
    D3D12_RESOURCE_STATES stDep = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    D3D12_RESOURCE_STATES stOut = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    ID3D12Resource *texCol = make_texture(dev, rw, rh, DXGI_FORMAT_R16G16B16A16_FLOAT,
                                          D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, stCol, &cvCol);
    ID3D12Resource *texMv = make_texture(dev, rw, rh, DXGI_FORMAT_R16G16_FLOAT,
                                         D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, stMv, &cvMv);
    ID3D12Resource *texDep = make_texture(dev, rw, rh, DXGI_FORMAT_R32_TYPELESS,
                                          D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL, stDep, &cvDep);
    ID3D12Resource *texOut = make_texture(dev, ow, oh, DXGI_FORMAT_R8G8B8A8_UNORM,
                                          D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS |
                                              D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                                          stOut, NULL);
    if (!texCol || !texMv || !texDep || !texOut) {
        npu_fail_box("Could not create the render targets.");
        upscaler_close(&up);
        DestroyWindow(hwnd);
        return 1;
    }

    // Descriptors: RTV 0 colour, 1 motion, 2 output; DSV 0; shader-visible SRV 0 colour.
    ID3D12DescriptorHeap *rtvHeap = NULL, *dsvHeap = NULL, *srvHeap = NULL;
    D3D12_DESCRIPTOR_HEAP_DESC hd;
    memset(&hd, 0, sizeof(hd));
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    hd.NumDescriptors = 3;
    ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&rtvHeap);
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    hd.NumDescriptors = 1;
    ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&dsvHeap);
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors = 1;
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&srvHeap);
    UINT rtvInc = ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_CPU_DESCRIPTOR_HANDLE rtvCol = cpu_start(rtvHeap), rtvMv = rtvCol, rtvOut = rtvCol;
    rtvMv.ptr += rtvInc;
    rtvOut.ptr += 2 * (SIZE_T)rtvInc;
    ID3D12Device_CreateRenderTargetView(dev, texCol, NULL, rtvCol);
    ID3D12Device_CreateRenderTargetView(dev, texMv, NULL, rtvMv);
    ID3D12Device_CreateRenderTargetView(dev, texOut, NULL, rtvOut);
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = cpu_start(dsvHeap);
    D3D12_DEPTH_STENCIL_VIEW_DESC dvd;
    memset(&dvd, 0, sizeof(dvd));
    dvd.Format = DXGI_FORMAT_D32_FLOAT;
    dvd.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    ID3D12Device_CreateDepthStencilView(dev, texDep, &dvd, dsv);
    ID3D12Device_CreateShaderResourceView(dev, texCol, NULL, cpu_start(srvHeap));

    // Root signatures: scene = one root CBV; stretch = one SRV table + a linear sampler.
    ID3D12RootSignature *rsScene = NULL, *rsStretch = NULL;
    {
        D3D12_ROOT_PARAMETER rp;
        memset(&rp, 0, sizeof(rp));
        rp.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        rp.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        D3D12_ROOT_SIGNATURE_DESC rs;
        memset(&rs, 0, sizeof(rs));
        rs.NumParameters = 1;
        rs.pParameters = &rp;
        rs.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
        ID3DBlob *sig = NULL, *err = NULL;
        if (SUCCEEDED(p_serialize(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err)) && sig) {
            ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(sig),
                                             ID3D10Blob_GetBufferSize(sig), &IID_ID3D12RootSignature,
                                             (void **)&rsScene);
            ID3D10Blob_Release(sig);
        }
        if (err) ID3D10Blob_Release(err);

        D3D12_DESCRIPTOR_RANGE range;
        memset(&range, 0, sizeof(range));
        range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        range.NumDescriptors = 1;
        D3D12_ROOT_PARAMETER tp;
        memset(&tp, 0, sizeof(tp));
        tp.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        tp.DescriptorTable.NumDescriptorRanges = 1;
        tp.DescriptorTable.pDescriptorRanges = &range;
        tp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC ss;
        memset(&ss, 0, sizeof(ss));
        ss.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        ss.AddressU = ss.AddressV = ss.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        ss.MaxLOD = D3D12_FLOAT32_MAX;
        ss.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        memset(&rs, 0, sizeof(rs));
        rs.NumParameters = 1;
        rs.pParameters = &tp;
        rs.NumStaticSamplers = 1;
        rs.pStaticSamplers = &ss;
        sig = NULL;
        err = NULL;
        if (SUCCEEDED(p_serialize(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err)) && sig) {
            ID3D12Device_CreateRootSignature(dev, 0, ID3D10Blob_GetBufferPointer(sig),
                                             ID3D10Blob_GetBufferSize(sig), &IID_ID3D12RootSignature,
                                             (void **)&rsStretch);
            ID3D10Blob_Release(sig);
        }
        if (err) ID3D10Blob_Release(err);
    }

    // Pipelines.
    ID3D12PipelineState *psoScene = NULL, *psoStretch = NULL;
    {
        ID3DBlob *vs = NULL, *ps = NULL, *vs2 = NULL, *ps2 = NULL, *err = NULL;
        int ok = SUCCEEDED(p_compile(kSceneHLSL, strlen(kSceneHLSL), "npu_scene.hlsl", NULL, NULL,
                                     "VSMain", "vs_5_0", 0, 0, &vs, &err));
        if (err) { ID3D10Blob_Release(err); err = NULL; }
        ok = ok && SUCCEEDED(p_compile(kSceneHLSL, strlen(kSceneHLSL), "npu_scene.hlsl", NULL, NULL,
                                       "PSMain", "ps_5_0", 0, 0, &ps, &err));
        if (err) { ID3D10Blob_Release(err); err = NULL; }
        ok = ok && SUCCEEDED(p_compile(kStretchHLSL, strlen(kStretchHLSL), "npu_stretch.hlsl", NULL, NULL,
                                       "VSFull", "vs_5_0", 0, 0, &vs2, &err));
        if (err) { ID3D10Blob_Release(err); err = NULL; }
        ok = ok && SUCCEEDED(p_compile(kStretchHLSL, strlen(kStretchHLSL), "npu_stretch.hlsl", NULL, NULL,
                                       "PSFull", "ps_5_0", 0, 0, &ps2, &err));
        if (err) { ID3D10Blob_Release(err); err = NULL; }
        if (ok && rsScene && rsStretch) {
            D3D12_INPUT_ELEMENT_DESC il[] = {
                {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
                {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
                {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            };
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd;
            memset(&pd, 0, sizeof(pd));
            pd.pRootSignature = rsScene;
            pd.VS.pShaderBytecode = ID3D10Blob_GetBufferPointer(vs);
            pd.VS.BytecodeLength = ID3D10Blob_GetBufferSize(vs);
            pd.PS.pShaderBytecode = ID3D10Blob_GetBufferPointer(ps);
            pd.PS.BytecodeLength = ID3D10Blob_GetBufferSize(ps);
            pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            pd.BlendState.RenderTarget[1].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            pd.SampleMask = 0xFFFFFFFFu;
            pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            pd.RasterizerState.DepthClipEnable = TRUE;
            pd.DepthStencilState.DepthEnable = TRUE;
            pd.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            pd.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
            pd.InputLayout.pInputElementDescs = il;
            pd.InputLayout.NumElements = 3;
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.NumRenderTargets = 2;
            pd.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            pd.RTVFormats[1] = DXGI_FORMAT_R16G16_FLOAT;
            pd.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            pd.SampleDesc.Count = 1;
            ID3D12Device_CreateGraphicsPipelineState(dev, &pd, &IID_ID3D12PipelineState, (void **)&psoScene);

            memset(&pd, 0, sizeof(pd));
            pd.pRootSignature = rsStretch;
            pd.VS.pShaderBytecode = ID3D10Blob_GetBufferPointer(vs2);
            pd.VS.BytecodeLength = ID3D10Blob_GetBufferSize(vs2);
            pd.PS.pShaderBytecode = ID3D10Blob_GetBufferPointer(ps2);
            pd.PS.BytecodeLength = ID3D10Blob_GetBufferSize(ps2);
            pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            pd.SampleMask = 0xFFFFFFFFu;
            pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.NumRenderTargets = 1;
            pd.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
            pd.SampleDesc.Count = 1;
            ID3D12Device_CreateGraphicsPipelineState(dev, &pd, &IID_ID3D12PipelineState, (void **)&psoStretch);
        }
        if (vs) ID3D10Blob_Release(vs);
        if (ps) ID3D10Blob_Release(ps);
        if (vs2) ID3D10Blob_Release(vs2);
        if (ps2) ID3D10Blob_Release(ps2);
    }
    if (!psoScene || !psoStretch) {
        npu_fail_box("Failed to build the NPU Upscaler Test shaders / pipelines.");
        upscaler_close(&up);
        DestroyWindow(hwnd);
        return 1;
    }

    // Geometry, per-draw constants, timestamps.
    Vtx verts[42];
    build_geometry(verts);
    ID3D12Resource *vbo = make_buffer(dev, D3D12_HEAP_TYPE_UPLOAD, sizeof(verts),
                                      D3D12_RESOURCE_STATE_GENERIC_READ);
    ID3D12Resource *cbo = make_buffer(dev, D3D12_HEAP_TYPE_UPLOAD,
                                      (UINT64)FRAME_COUNT * DRAWS_PER_FRAME * CB_STRIDE,
                                      D3D12_RESOURCE_STATE_GENERIC_READ);
    ID3D12Resource *tsBuf = make_buffer(dev, D3D12_HEAP_TYPE_READBACK, FRAME_COUNT * 2 * sizeof(UINT64),
                                        D3D12_RESOURCE_STATE_COPY_DEST);
    void *cbptr = NULL;
    UINT64 *tsptr = NULL;
    D3D12_RANGE none = {0, 0};
    if (vbo) {
        void *p = NULL;
        if (SUCCEEDED(ID3D12Resource_Map(vbo, 0, &none, &p)) && p) {
            memcpy(p, verts, sizeof(verts));
            ID3D12Resource_Unmap(vbo, 0, NULL);
        }
    }
    if (cbo) ID3D12Resource_Map(cbo, 0, &none, &cbptr);
    if (tsBuf) ID3D12Resource_Map(tsBuf, 0, NULL, (void **)&tsptr);
    ID3D12QueryHeap *tsHeap = NULL;
    {
        D3D12_QUERY_HEAP_DESC qh;
        memset(&qh, 0, sizeof(qh));
        qh.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
        qh.Count = FRAME_COUNT * 2;
        ID3D12Device_CreateQueryHeap(dev, &qh, &IID_ID3D12QueryHeap, (void **)&tsHeap);
    }
    const int dbgProbe = env_on("AIO_NPU_PROBE"), dbgReset = env_on("AIO_NPU_RESET");
    const int dbgNoJitter = env_on("AIO_NPU_NOJITTER"), dbgSplit = env_on("AIO_NPU_SPLIT");
    const UINT probeStride = align_up((UINT)((ow * 4 > rw * 8) ? ow * 4 : rw * 8), 512u);
    ID3D12Resource *probeBuf = dbgProbe ? make_buffer(dev, D3D12_HEAP_TYPE_READBACK,
                                                      (UINT64)FRAME_COUNT * 2u * probeStride,
                                                      D3D12_RESOURCE_STATE_COPY_DEST)
                                        : NULL;
    unsigned char *probePtr = NULL;
    if (probeBuf) ID3D12Resource_Map(probeBuf, 0, NULL, (void **)&probePtr);
    FILE *probeLog = NULL;
    if (probePtr) {
        char lp[400];
        aio_results_path("Benchmark", "AIO-Graphics-Test_npu_probe.log", lp, sizeof(lp));
        probeLog = fopen(lp, "w");
        if (probeLog)
            fprintf(probeLog, "# %s  %dx%d -> %dx%d  reset=%d nojitter=%d split=%d\n"
                              "# frame simT rc jx jy in_hash out_hash\n",
                    up.name, rw, rh, ow, oh, dbgReset, dbgNoJitter, dbgSplit);
    }
    uint64_t probeFrame[FRAME_COUNT] = {0};
    double probeSimT[FRAME_COUNT] = {0};
    uint32_t probeRc[FRAME_COUNT] = {0};
    float probeJ[FRAME_COUNT][2];
    int probeValid[FRAME_COUNT] = {0};
    memset(probeJ, 0, sizeof(probeJ));
    UINT64 tsFreq = 0;
    ID3D12CommandQueue_GetTimestampFrequency(queue, &tsFreq);
    if (!vbo || !cbo || !cbptr) {
        npu_fail_box("Could not create the NPU Upscaler Test buffers.");
        upscaler_close(&up);
        DestroyWindow(hwnd);
        return 1;
    }
    D3D12_VERTEX_BUFFER_VIEW vbv;
    vbv.BufferLocation = ID3D12Resource_GetGPUVirtualAddress(vbo);
    vbv.SizeInBytes = sizeof(verts);
    vbv.StrideInBytes = sizeof(Vtx);

    ID3D12CommandAllocator *alloc[FRAME_COUNT] = {0};
    for (UINT i = 0; i < FRAME_COUNT; i++)
        ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                            &IID_ID3D12CommandAllocator, (void **)&alloc[i]);
    ID3D12GraphicsCommandList *cl = NULL;
    ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc[0], NULL,
                                   &IID_ID3D12GraphicsCommandList, (void **)&cl);
    ID3D12GraphicsCommandList_Close(cl);
    ID3D12Fence *fence = NULL;
    ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence);
    HANDLE fenceEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    UINT64 fenceVal = 0, frameFence[FRAME_COUNT] = {0};
    int tsValid[FRAME_COUNT] = {0};
    UINT slot = 0;

    const float zn = 0.1f, zf = 100.0f, fovy = 0.85f;
    const float aspect = (float)ow / (float)oh;
    Mat4 proj = m4_perspective_rh(fovy, aspect, zn, zf);
    Mat4 prevWorld[DRAWS_PER_FRAME], prevViewProj = m4_identity();
    int havePrev = 0, paused = 0, failed = 0;
    uint32_t failCode = 0;
    double simT = 0.0, upMsSum = 0.0;
    int upMsCount = 0;
    double upMsShown = -1.0;

    const int dbgNoHud = env_on("AIO_NPU_NOHUD");
    if (!dbgNoHud) {
        aio_hud_create(hinst);
        aio_hud_update(hwnd, "NPU Upscaler Test  -  starting...");
    }
    int bench_on = aio_bench_active();
    LARGE_INTEGER qpf, start, prev;
    QueryPerformanceFrequency(&qpf);
    QueryPerformanceCounter(&start);
    prev = start;
    ULONGLONG last_ms = GetTickCount64();
    uint64_t frames = 0, last_frame = 0;
    MSG msg;
    // A long first NPU frame (engine start-up inside the app) must not trip the watchdog.
    aio_watchdog_start(&frames, 30);
    g_quit = 0;
    g_pause_toggle = 0;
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
        if (g_pause_toggle) {
            g_pause_toggle = 0;
            paused = !paused;
        }

        if (frameFence[slot] != 0 && ID3D12Fence_GetCompletedValue(fence) < frameFence[slot]) {
            ID3D12Fence_SetEventOnCompletion(fence, frameFence[slot], fenceEvent);
            WaitForSingleObject(fenceEvent, INFINITE);
        }
        if (probeValid[slot] && probeLog) {
            const unsigned char *pin = probePtr + (size_t)slot * 2u * probeStride;
            const unsigned char *pout = pin + probeStride;
            fprintf(probeLog, "%llu %.3f %u %.3f %.3f %08x %08x\n", (unsigned long long)probeFrame[slot],
                    probeSimT[slot], probeRc[slot], probeJ[slot][0], probeJ[slot][1],
                    fnv1a(pin, (size_t)rw * 8u), fnv1a(pout, (size_t)ow * 4u));
            probeValid[slot] = 0;
        }
        if (tsValid[slot] && tsptr && tsFreq) {
            UINT64 a = tsptr[slot * 2], b = tsptr[slot * 2 + 1];
            if (b > a) {
                upMsSum += (double)(b - a) * 1000.0 / (double)tsFreq;
                upMsCount++;
            }
        }

        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        double t = (double)(now.QuadPart - start.QuadPart) / (double)qpf.QuadPart;
        double dtMs = (double)(now.QuadPart - prev.QuadPart) * 1000.0 / (double)qpf.QuadPart;
        if (!paused && frames > 0) simT += dtMs / 1000.0;

        // Camera orbit + objects.
        float ca = (float)simT * 0.18f;
        Vec3 eye = v3(sinf(ca) * 7.5f, 2.4f + 0.4f * sinf(ca * 0.7f), cosf(ca) * 7.5f);
        Mat4 view = m4_look_at_rh(eye, v3(0.0f, 0.2f, 0.0f), v3(0.0f, 1.0f, 0.0f));
        Mat4 viewProj = m4_mul(view, proj);
        Mat4 world[DRAWS_PER_FRAME];
        float st = (float)simT;
        world[0] = m4_mul(m4_mul(m4_mul(m4_scale(1.15f), m4_rot_x(0.35f + 0.25f * sinf(st * 0.4f))),
                                 m4_rot_y(st * 0.5f)),
                          m4_translate(0.0f, 0.35f + 0.12f * sinf(st * 0.9f), 0.0f));
        for (int k = 0; k < 6; k++) {
            float ph = (float)k * 1.0471976f + st * (0.55f + 0.07f * (float)k);
            float rad = 2.55f + 0.25f * (float)(k & 1);
            world[1 + k] = m4_mul(m4_mul(m4_mul(m4_scale(0.26f), m4_rot_x(st * 1.3f + (float)k)),
                                         m4_rot_y(st * 1.7f + (float)k * 0.5f)),
                                  m4_translate(cosf(ph) * rad, 0.35f + 0.9f * sinf(ph * 2.0f), sinf(ph) * rad));
        }
        world[7] = m4_mul(m4_scale(40.0f), m4_translate(0.0f, -1.25f, 0.0f));
        if (!havePrev) {
            for (int k = 0; k < DRAWS_PER_FRAME; k++) prevWorld[k] = world[k];
            prevViewProj = viewProj;
        }

        float jx = 0.0f, jy = 0.0f;
        if (up.ctx && !failed && !dbgNoJitter) upscaler_jitter(&up, frames, &jx, &jy);
        float jndc[2] = {2.0f * jx / (float)rw, -2.0f * jy / (float)rh};
        for (int k = 0; k < DRAWS_PER_FRAME; k++) {
            DrawCB cb;
            memset(&cb, 0, sizeof(cb));
            cb.world = world[k];
            cb.prevWorld = prevWorld[k];
            cb.viewProj = viewProj;
            cb.prevViewProj = prevViewProj;
            cb.jitter[0] = jndc[0];
            cb.jitter[1] = jndc[1];
            cb.camPos[0] = eye.x;
            cb.camPos[1] = eye.y;
            cb.camPos[2] = eye.z;
            cb.params[0] = (k == 0) ? 0.0f : (k == 7) ? 2.0f : 1.0f;
            cb.params[1] = st;
            cb.params[2] = (float)(k - 1) / 6.0f;
            memcpy((char *)cbptr + ((size_t)slot * DRAWS_PER_FRAME + (size_t)k) * CB_STRIDE, &cb, sizeof(cb));
        }

        UINT bi = IDXGISwapChain3_GetCurrentBackBufferIndex(swap);
        ID3D12CommandAllocator_Reset(alloc[slot]);
        ID3D12GraphicsCommandList_Reset(cl, alloc[slot], psoScene);

        // 1. Scene at render size.
        transition(cl, texCol, &stCol, D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(cl, texMv, &stMv, D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(cl, texDep, &stDep, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        D3D12_CPU_DESCRIPTOR_HANDLE rts[2] = {rtvCol, rtvMv};
        ID3D12GraphicsCommandList_OMSetRenderTargets(cl, 2, rts, FALSE, &dsv);
        ID3D12GraphicsCommandList_ClearRenderTargetView(cl, rtvCol, cvCol.Color, 0, NULL);
        ID3D12GraphicsCommandList_ClearRenderTargetView(cl, rtvMv, cvMv.Color, 0, NULL);
        ID3D12GraphicsCommandList_ClearDepthStencilView(cl, dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, NULL);
        D3D12_VIEWPORT vpR = {0.0f, 0.0f, (float)rw, (float)rh, 0.0f, 1.0f};
        D3D12_RECT scR = {0, 0, rw, rh};
        ID3D12GraphicsCommandList_RSSetViewports(cl, 1, &vpR);
        ID3D12GraphicsCommandList_RSSetScissorRects(cl, 1, &scR);
        ID3D12GraphicsCommandList_SetGraphicsRootSignature(cl, rsScene);
        ID3D12GraphicsCommandList_IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D12GraphicsCommandList_IASetVertexBuffers(cl, 0, 1, &vbv);
        D3D12_GPU_VIRTUAL_ADDRESS cbBase = ID3D12Resource_GetGPUVirtualAddress(cbo);
        for (int k = 0; k < DRAWS_PER_FRAME; k++) {
            ID3D12GraphicsCommandList_SetGraphicsRootConstantBufferView(
                cl, 0, cbBase + ((UINT64)slot * DRAWS_PER_FRAME + (UINT64)k) * CB_STRIDE);
            if (k == 7)
                ID3D12GraphicsCommandList_DrawInstanced(cl, 6, 1, 36, 0);
            else
                ID3D12GraphicsCommandList_DrawInstanced(cl, 36, 1, 0, 0);
        }

        // 2. Upscale (or stretch) into the window-size output.
        const D3D12_RESOURCE_STATES srvState =
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        transition(cl, texCol, &stCol, srvState);
        transition(cl, texMv, &stMv, srvState);
        transition(cl, texDep, &stDep, srvState);
        if (tsHeap) ID3D12GraphicsCommandList_EndQuery(cl, tsHeap, D3D12_QUERY_TYPE_TIMESTAMP, slot * 2);
        int stretched = 1;
        probeRc[slot] = 9999u;  // = plain stretch this frame
        if (up.ctx && !failed) {
            transition(cl, texOut, &stOut, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            FfxDispatchUpscale d;
            memset(&d, 0, sizeof(d));
            d.header.type = FFX_DISPATCH_UPSCALE;
            d.commandList = cl;
            d.color = ffx_res(texCol, FFX_FMT_R16G16B16A16_FLOAT, rw, rh, FFX_USAGE_RENDERTARGET,
                              FFX_STATE_PIXEL_COMPUTE_READ);
            d.depth = ffx_res(texDep, FFX_FMT_R32_FLOAT, rw, rh, FFX_USAGE_DEPTHTARGET,
                              FFX_STATE_PIXEL_COMPUTE_READ);
            d.motionVectors = ffx_res(texMv, FFX_FMT_R16G16_FLOAT, rw, rh, FFX_USAGE_RENDERTARGET,
                                      FFX_STATE_PIXEL_COMPUTE_READ);
            d.output = ffx_res(texOut, FFX_FMT_R8G8B8A8_UNORM, ow, oh,
                               FFX_USAGE_UAV | FFX_USAGE_RENDERTARGET, FFX_STATE_UNORDERED_ACCESS);
            d.jitterOffset.x = jx;
            d.jitterOffset.y = jy;
            d.motionVectorScale.x = (float)rw;
            d.motionVectorScale.y = (float)rh;
            d.renderSize.width = (uint32_t)rw;
            d.renderSize.height = (uint32_t)rh;
            d.upscaleSize.width = (uint32_t)ow;
            d.upscaleSize.height = (uint32_t)oh;
            d.frameTimeDelta = (float)((frames > 0) ? dtMs : 16.6);
            d.preExposure = 1.0f;
            d.reset = (frames == 0) || dbgReset;
            d.cameraNear = zn;
            d.cameraFar = zf;
            d.cameraFovAngleVertical = fovy;
            d.viewSpaceToMetersFactor = 1.0f;
            uint32_t rc = up.dispatch(&up.ctx, &d.header);
            probeRc[slot] = rc;
            if (rc == FFX_RETURN_OK && dbgSplit) {
                ID3D12GraphicsCommandList_Close(cl);
                ID3D12CommandList *one[1] = {(ID3D12CommandList *)cl};
                ID3D12CommandQueue_ExecuteCommandLists(queue, 1, one);
                ID3D12GraphicsCommandList_Reset(cl, alloc[slot], NULL);
            }
            if (rc == FFX_RETURN_OK) {
                stretched = 0;
            } else {
                failed = 1;
                failCode = rc;
            }
        }
        if (stretched) {
            transition(cl, texOut, &stOut, D3D12_RESOURCE_STATE_RENDER_TARGET);
            ID3D12GraphicsCommandList_SetPipelineState(cl, psoStretch);
            ID3D12GraphicsCommandList_SetGraphicsRootSignature(cl, rsStretch);
            ID3D12GraphicsCommandList_SetDescriptorHeaps(cl, 1, &srvHeap);
            ID3D12GraphicsCommandList_SetGraphicsRootDescriptorTable(cl, 0, gpu_start(srvHeap));
            D3D12_VIEWPORT vpO = {0.0f, 0.0f, (float)ow, (float)oh, 0.0f, 1.0f};
            D3D12_RECT scO = {0, 0, ow, oh};
            ID3D12GraphicsCommandList_RSSetViewports(cl, 1, &vpO);
            ID3D12GraphicsCommandList_RSSetScissorRects(cl, 1, &scO);
            ID3D12GraphicsCommandList_OMSetRenderTargets(cl, 1, &rtvOut, FALSE, NULL);
            ID3D12GraphicsCommandList_IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ID3D12GraphicsCommandList_DrawInstanced(cl, 3, 1, 0, 0);
        }
        if (tsHeap) {
            ID3D12GraphicsCommandList_EndQuery(cl, tsHeap, D3D12_QUERY_TYPE_TIMESTAMP, slot * 2 + 1);
            if (tsBuf)
                ID3D12GraphicsCommandList_ResolveQueryData(cl, tsHeap, D3D12_QUERY_TYPE_TIMESTAMP, slot * 2, 2,
                                                           tsBuf, (UINT64)slot * 2 * sizeof(UINT64));
        }

        // 3. Output -> back buffer.
        D3D12_RESOURCE_STATES stBack = D3D12_RESOURCE_STATE_PRESENT;
        transition(cl, texOut, &stOut, D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(cl, backbuf[bi], &stBack, D3D12_RESOURCE_STATE_COPY_DEST);
        ID3D12GraphicsCommandList_CopyResource(cl, backbuf[bi], texOut);
        transition(cl, backbuf[bi], &stBack, D3D12_RESOURCE_STATE_PRESENT);
        if (probePtr) {
            // One middle row of the input (colour) and of the output, into this slot's readback area.
            transition(cl, texCol, &stCol, D3D12_RESOURCE_STATE_COPY_SOURCE);
            for (int which = 0; which < 2; which++) {
                D3D12_TEXTURE_COPY_LOCATION dst, src;
                memset(&dst, 0, sizeof(dst));
                memset(&src, 0, sizeof(src));
                src.pResource = which ? texOut : texCol;
                src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                dst.pResource = probeBuf;
                dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                dst.PlacedFootprint.Offset = ((UINT64)slot * 2u + (UINT64)which) * probeStride;
                dst.PlacedFootprint.Footprint.Format =
                    which ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_R16G16B16A16_FLOAT;
                dst.PlacedFootprint.Footprint.Width = (UINT)(which ? ow : rw);
                dst.PlacedFootprint.Footprint.Height = 1;
                dst.PlacedFootprint.Footprint.Depth = 1;
                dst.PlacedFootprint.Footprint.RowPitch = probeStride;
                int row = which ? oh / 2 : rh / 2;
                D3D12_BOX box = {0, (UINT)row, 0, (UINT)(which ? ow : rw), (UINT)row + 1u, 1};
                ID3D12GraphicsCommandList_CopyTextureRegion(cl, &dst, 0, 0, 0, &src, &box);
            }
            probeFrame[slot] = frames;
            probeSimT[slot] = simT;
            probeJ[slot][0] = jx;
            probeJ[slot][1] = jy;
            probeValid[slot] = 1;
        }
        ID3D12GraphicsCommandList_Close(cl);
        ID3D12CommandList *lists[1] = {(ID3D12CommandList *)cl};
        ID3D12CommandQueue_ExecuteCommandLists(queue, 1, lists);
        IDXGISwapChain3_Present(swap, aio_vsync ? 1 : 0, 0);
        fenceVal++;
        ID3D12CommandQueue_Signal(queue, fence, fenceVal);
        frameFence[slot] = fenceVal;
        tsValid[slot] = (tsHeap && tsBuf) ? 1 : 0;
        slot = (slot + 1) % FRAME_COUNT;

        for (int k = 0; k < DRAWS_PER_FRAME; k++) prevWorld[k] = world[k];
        prevViewProj = viewProj;
        havePrev = 1;
        frames++;

        if (bench_on) {
            aio_bench_add(dtMs);
            if (t >= (double)aio_bench_seconds()) g_quit = 1;
        }
        prev = now;

        ULONGLONG now_ms = GetTickCount64();
        if (now_ms - last_ms >= 500) {
            double secs = (double)(now_ms - last_ms) / 1000.0;
            double fps = (secs > 0.0) ? (double)(frames - last_frame) / secs : 0.0;
            if (upMsCount > 0) upMsShown = upMsSum / (double)upMsCount;
            upMsSum = 0.0;
            upMsCount = 0;
            char hud[256], ms[48];
            if (upMsShown >= 0.0)
                snprintf(ms, sizeof(ms), "%s %.2f ms", stretched ? "stretch" : "upscale", upMsShown);
            else
                ms[0] = '\0';
            if (failed)
                snprintf(hud, sizeof(hud), "NPU Upscaler   upscaler failed (code %u), plain stretch   %dx%d -> %dx%d   %.0f FPS   %s%s",
                         failCode, rw, rh, ow, oh, fps, ms, paused ? "   PAUSED" : "");
            else
                snprintf(hud, sizeof(hud), "NPU Upscaler   %s%s   %dx%d -> %dx%d   %.0f FPS   %s%s", up.name,
                         up.ctx ? "" : ", plain stretch", rw, rh, ow, oh, fps, ms, paused ? "   PAUSED" : "");
            if (!dbgNoHud) aio_hud_update(hwnd, hud);
            last_ms = now_ms;
            last_frame = frames;
        }
    }
    aio_watchdog_stop();

    if (bench_on) {
        QueryPerformanceCounter(&prev);
        double total = (double)(prev.QuadPart - start.QuadPart) / (double)qpf.QuadPart;
        char *res = aio_bench_finish("D3D12 NPU Upscaler", total);
        char info[256];
        if (failed)
            snprintf(info, sizeof(info), "Upscaler: failed (code %u), plain stretch\n%s %dx%d -> %dx%d\n",
                     failCode, kQualityName[quality], rw, rh, ow, oh);
        else
            snprintf(info, sizeof(info), "Upscaler: %s%s\n%s %dx%d -> %dx%d, %s %.2f ms\n", up.name,
                     up.ctx ? "" : ", plain stretch", kQualityName[quality], rw, rh, ow, oh,
                     up.ctx ? "upscale" : "stretch", upMsShown);
        char ipath[400];
        aio_results_path("Benchmark", "AIO-Graphics-Test_npu_upscaler.txt", ipath, sizeof(ipath));
        FILE *f = fopen(ipath, "w");
        if (f) {
            fputs(info, f);
            fclose(f);
        }
        if (res) {
            size_t n = strlen(info) + strlen(res) + 2;
            char *all = (char *)malloc(n);
            if (all) {
                snprintf(all, n, "%s\n%s", info, res);
                aio_bench_show_result(all);
                free(all);
            } else {
                aio_bench_show_result(res);
            }
            free(res);
        }
    }

    fenceVal++;
    ID3D12CommandQueue_Signal(queue, fence, fenceVal);
    if (ID3D12Fence_GetCompletedValue(fence) < fenceVal) {
        ID3D12Fence_SetEventOnCompletion(fence, fenceVal, fenceEvent);
        WaitForSingleObject(fenceEvent, INFINITE);
    }
    upscaler_close(&up);
    if (!dbgNoHud) aio_hud_destroy();

    if (fenceEvent) CloseHandle(fenceEvent);
    if (fence) ID3D12Fence_Release(fence);
    if (cl) ID3D12GraphicsCommandList_Release(cl);
    for (UINT i = 0; i < FRAME_COUNT; i++)
        if (alloc[i]) ID3D12CommandAllocator_Release(alloc[i]);
    if (tsHeap) ID3D12QueryHeap_Release(tsHeap);
    if (tsBuf) ID3D12Resource_Release(tsBuf);
    if (probeLog) fclose(probeLog);
    if (probeBuf) ID3D12Resource_Release(probeBuf);
    if (cbo) ID3D12Resource_Release(cbo);
    if (vbo) ID3D12Resource_Release(vbo);
    ID3D12PipelineState_Release(psoScene);
    ID3D12PipelineState_Release(psoStretch);
    if (rsScene) ID3D12RootSignature_Release(rsScene);
    if (rsStretch) ID3D12RootSignature_Release(rsStretch);
    if (srvHeap) ID3D12DescriptorHeap_Release(srvHeap);
    if (dsvHeap) ID3D12DescriptorHeap_Release(dsvHeap);
    if (rtvHeap) ID3D12DescriptorHeap_Release(rtvHeap);
    ID3D12Resource_Release(texOut);
    ID3D12Resource_Release(texDep);
    ID3D12Resource_Release(texMv);
    ID3D12Resource_Release(texCol);
    for (UINT i = 0; i < FRAME_COUNT; i++)
        if (backbuf[i]) ID3D12Resource_Release(backbuf[i]);
    IDXGISwapChain3_Release(swap);
    if (swap1) IDXGISwapChain1_Release(swap1);
    if (factory) IDXGIFactory2_Release(factory);
    if (queue) ID3D12CommandQueue_Release(queue);
    ID3D12Device_Release(dev);
    DestroyWindow(hwnd);
    return 0;
}
