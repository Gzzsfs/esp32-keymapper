// 視窗、繪圖和版面。
//
// 每一幀分三步：
//   1. Direct2D 把整個畫面（底、卡片、文字、控件的軌道）畫到一張貼圖；
//   2. Direct3D 把這張貼圖拷到螢幕，再用像素著色器畫每一片玻璃：讀貼圖算折射、色散、霧面、亮邊（APP 的 AGSL 照搬成 HLSL）；
//   3. Direct2D 在玻璃上面畫圓鈕的記號、霧面膠囊上的字。
// 著色器在執行時用系統的 d3dcompiler_47.dll 編譯，失敗時改畫簡化版（霧面加亮邊）。
#include "app.h"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <dbt.h>
#include <windowsx.h>
#include <stdarg.h>

#ifndef D3DCOMPILE_OPTIMIZATION_LEVEL3
#define D3DCOMPILE_OPTIMIZATION_LEVEL3 (1 << 15)
#endif

// ================================================================ 記錄

static wchar_t log_path[MAX_PATH];

void trace(const char *f, ...)
{
    if (!log_path[0]) return;
    char buf[1024];
    SYSTEMTIME t;
    GetLocalTime(&t);
    int n = snprintf(buf, sizeof buf, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a;
    va_start(a, f);
    n += vsnprintf(buf + n, sizeof buf - n - 2, f, a);
    va_end(a);
    if (n > (int)sizeof buf - 2) n = sizeof buf - 2;
    buf[n++] = '\r';
    buf[n++] = '\n';
    HANDLE h = CreateFileW(log_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w;
    WriteFile(h, buf, n, &w, nullptr);
    CloseHandle(h);
}

static LONG WINAPI crashed(EXCEPTION_POINTERS *e)
{
    HMODULE base = GetModuleHandleW(nullptr);
    void *at = e->ExceptionRecord->ExceptionAddress;
    trace("當機：例外 0x%08lX，位置 %p（程式內偏移 0x%llX）", e->ExceptionRecord->ExceptionCode, at,
          (unsigned long long)((char *)at - (char *)base));
    wchar_t msg[512];
    _snwprintf(msg, 511, L"程式發生錯誤（0x%08lX），即將關閉。\n\n請把這個檔案傳給開發者：\n%ls", e->ExceptionRecord->ExceptionCode, log_path);
    msg[511] = 0;
    MessageBoxW(nullptr, msg, L"CHY 鍵鼠映射", MB_ICONERROR);
    return EXCEPTION_EXECUTE_HANDLER;
}

// ================================================================ 玻璃著色器

static const char GLASS_HLSL[] = R"(
cbuffer L : register(b0) {
  float4 bounds; float2 view; float2 center; float2 hs; float2 stretch;
  float radius; float bevel; float bendPx; float disp;
  float mag; float frost; float rim; float inner;
  float topRefl; float caustic; float px; float shadow;
  float shadowSoft; float shadowOff; float pad0; float pad1;
  float4 fc; float4 fe;
};
Texture2D scene : register(t0);
SamplerState sm : register(s0);
struct V { float4 pos : SV_Position; float2 p : TEXCOORD0; };
V vs(uint id : SV_VertexID) {
  float2 uv = float2(id & 1, id >> 1);
  V o; o.p = lerp(bounds.xy, bounds.zw, uv);
  o.pos = float4(o.p.x / view.x * 2 - 1, 1 - o.p.y / view.y * 2, 0, 1);
  return o;
}
float box(float2 q, float2 h, float r) { float2 a = abs(q) - h + r; return length(max(a, 0)) + min(max(a.x, a.y), 0) - r; }
float ss(float a, float b, float x) { float t = saturate((x - a) / (b - a)); return t * t * (3 - 2 * t); }
float3 gam(float3 v) { return pow(saturate(v), 0.4545); }
float4 src(float2 local) { return scene.SampleLevel(sm, (center - hs + local) / view, 0); }
float4 ps(V i) : SV_Target {
  float2 q = (i.p - center) / stretch;
  float d = box(q, hs, radius);
  float2 dir = normalize(float2(box(q + float2(1, 0), hs, radius) - d, box(q + float2(0, 1), hs, radius) - d) + 1e-5);
  float bv = max(bevel, 1);
  float t = pow(saturate(-d / bv), 0.7142857);
  float depth = saturate(1 - sqrt(max(0, 1 - (1 - t) * (1 - t))));
  float edge = 1 - ss(0, bv * 0.35, -d);
  float2 base = hs + q * (1 - mag);
  float2 refr = -dir * bendPx * pow(edge, 1.6);
  float k = disp * 0.35;
  float4 g = src(base + refr);
  float3 c = float3(src(base + refr * (1 + k)).r, g.g, src(base + refr * (1 - k)).b);
  float a = g.a;
  c = lerp(c, lerp(fc.rgb, fe.rgb, pow(depth, 1.6)), frost); a = lerp(a, 1, frost);
  float nx = q.x / hs.x, ny = q.y / hs.y;
  c *= gam(float3(1, 1, 1) - float3(1, 1, 0.72) * (ss(0.75, -0.05, ny) * (1 - nx * 0.12) * topRefl * 0.6 + topRefl * 0.066));
  float up = saturate(-dir.y), left = saturate(-dir.x), right = saturate(dir.x), down = saturate(dir.y);
  c *= gam((1 - ss(-bv * 0.19, -bv * 0.024, d) * (up + left * 0.6 + right * 0.3 + down * 0.15) * inner * 2.2).xxx);
  c *= gam((1 - ss(-bv * 0.73, -bv * 0.13, d) * left * inner * 2).xxx);
  float e = (d + bv * 0.45) / (bv * 0.26);
  c *= gam((1 - exp(-e * e) * (right * 0.9 + up * 0.5 + left * 0.4 + down * 0.3) * inner * 1.5).xxx);
  float3 rc = lerp(float3(1, 1, 1), lerp(float3(0.82, 0.9, 1.08), float3(1.2, 0.95, 0.78), ss(0.1, -0.5, nx)), down * 0.6);
  rc = lerp(rc, float3(0.12, 0.6, 1.2), left * 0.85);
  float rw = max(px * 1.1, 1); float yy = q.y / (30 * px);
  float light = right * right * exp(-yy * yy) * 0.9 + down * down * 0.2 + left * left * 0.55 + up * up * 0.45;
  float3 add = rc * ss(rw * 1.6, 0, abs(d + rw * 1.8)) * light * rim + float3(1, 0.92, 0.86) * ss(0.72, 0.98, depth) * down * caustic;
  c += add; a = saturate(a + max(add.r, max(add.g, add.b)));
  float cover = saturate(0.5 - d);
  float4 lens = float4(min(c, a.xxx) * cover, a * cover);
  float sd = box(i.p - center - float2(0, shadowOff * 0.4), hs * stretch, radius);
  float soft = max(shadowSoft * 0.5, 1);
  float sh = shadow * (1 - ss(-soft, soft, sd));
  return lens + float4(0, 0, 0, sh) * (1 - lens.a);
}
)";

struct LensCB {
    float bounds[4], view[2], center[2], hs[2], stretch[2];
    float radius, bevel, bendPx, disp, mag, frost, rim, inner, topRefl, caustic, px, shadow, shadowSoft, shadowOff, pad0, pad1;
    float fc[4], fe[4];
};

typedef HRESULT(WINAPI *CompileFn)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *, ID3DInclude *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **);

// ================================================================ 視窗和繪圖資源

static HWND hwnd;
static float dp = 1;
static ID3D11Device *dev;
static ID3D11DeviceContext *ctx;
static IDXGISwapChain1 *swap;
static ID2D1Factory1 *d2f;
static ID2D1Device *d2dev;
static ID2D1DeviceContext *dc;
static IDWriteFactory *dwf;
static ID3D11Texture2D *scene_tex;
static ID3D11ShaderResourceView *scene_srv;
static ID2D1Bitmap1 *scene_bmp, *back_bmp;
static ID3D11Texture2D *back_tex;
static ID3D11RenderTargetView *back_rtv;
static ID3D11VertexShader *vs;
static ID3D11PixelShader *ps;
static ID3D11Buffer *cb;
static ID3D11BlendState *blend;
static ID3D11SamplerState *sampler;
static ID3D11RasterizerState *raster;
static int W, H;
static Gfx g;

static void release_targets()
{
    if (dc) dc->SetTarget(nullptr);
    if (ctx) ctx->OMSetRenderTargets(0, nullptr, nullptr);
    for (IUnknown **p : {(IUnknown **)&scene_bmp, (IUnknown **)&back_bmp, (IUnknown **)&scene_srv, (IUnknown **)&scene_tex,
                         (IUnknown **)&back_rtv, (IUnknown **)&back_tex})
        if (*p) { (*p)->Release(); *p = nullptr; }
}

static void make_targets()
{
    release_targets();
    swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&back_tex);
    dev->CreateRenderTargetView(back_tex, nullptr, &back_rtv);
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = W;
    td.Height = H;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    dev->CreateTexture2D(&td, nullptr, &scene_tex);
    dev->CreateShaderResourceView(scene_tex, nullptr, &scene_srv);
    D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    IDXGISurface *s;
    scene_tex->QueryInterface(__uuidof(IDXGISurface), (void **)&s);
    dc->CreateBitmapFromDxgiSurface(s, &bp, &scene_bmp);
    s->Release();
    bp.bitmapOptions = D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW;
    back_tex->QueryInterface(__uuidof(IDXGISurface), (void **)&s);
    dc->CreateBitmapFromDxgiSurface(s, &bp, &back_bmp);
    s->Release();
}

static bool init_gpu()
{
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, 3, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
    if (FAILED(hr)) hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels, 3, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
    if (FAILED(hr)) return false;
    IDXGIDevice *xd;
    dev->QueryInterface(__uuidof(IDXGIDevice), (void **)&xd);
    IDXGIAdapter *ad;
    xd->GetAdapter(&ad);
    IDXGIFactory2 *xf;
    ad->GetParent(__uuidof(IDXGIFactory2), (void **)&xf);
    DXGI_SWAP_CHAIN_DESC1 sd = {};
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    hr = xf->CreateSwapChainForHwnd(dev, hwnd, &sd, nullptr, nullptr, &swap);
    if (FAILED(hr)) { sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; hr = xf->CreateSwapChainForHwnd(dev, hwnd, &sd, nullptr, nullptr, &swap); }
    xf->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    xf->Release();
    ad->Release();
    if (FAILED(hr)) { xd->Release(); return false; }
    D2D1_FACTORY_OPTIONS fo = {};
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &fo, (void **)&d2f);
    d2f->CreateDevice(xd, &d2dev);
    xd->Release();
    d2dev->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc);
    dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown **)&dwf);
    g.init(d2f, dwf);

    // 玻璃著色器
    HMODULE m = LoadLibraryW(L"d3dcompiler_47.dll");
    CompileFn compile = m ? (CompileFn)GetProcAddress(m, "D3DCompile") : nullptr;
    if (compile) {
        ID3DBlob *vb = nullptr, *pb = nullptr, *err = nullptr;
        UINT opt = D3DCOMPILE_OPTIMIZATION_LEVEL3;
        if (SUCCEEDED(compile(GLASS_HLSL, sizeof GLASS_HLSL - 1, "glass", nullptr, nullptr, "vs", "vs_4_0", opt, 0, &vb, &err)) &&
            SUCCEEDED(compile(GLASS_HLSL, sizeof GLASS_HLSL - 1, "glass", nullptr, nullptr, "ps", "ps_4_0", opt, 0, &pb, &err))) {
            dev->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), nullptr, &vs);
            dev->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), nullptr, &ps);
        } else if (err) {
            trace("玻璃著色器編譯失敗：%.*s", (int)err->GetBufferSize(), (const char *)err->GetBufferPointer());
        }
        for (ID3DBlob *b : {vb, pb, err}) if (b) b->Release();
    } else {
        trace("找不到 d3dcompiler_47.dll，玻璃改用簡化畫法");
    }
    D3D11_BUFFER_DESC bd = {sizeof(LensCB), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    dev->CreateBuffer(&bd, nullptr, &cb);
    D3D11_BLEND_DESC bl = {};
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlend = bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    dev->CreateBlendState(&bl, &blend);
    D3D11_SAMPLER_DESC sa = {};
    sa.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sa.AddressU = sa.AddressV = sa.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sa.MaxLOD = D3D11_FLOAT32_MAX;
    dev->CreateSamplerState(&sa, &sampler);
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    dev->CreateRasterizerState(&rd, &raster);
    return true;
}

static void draw_lenses()
{
    if (g.lenses.empty() || !vs || !ps) return;
    D3D11_VIEWPORT vp = {0, 0, (float)W, (float)H, 0, 1};
    ctx->OMSetRenderTargets(1, &back_rtv, nullptr);
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetState(raster);
    float factor[4] = {};
    ctx->OMSetBlendState(blend, factor, 0xFFFFFFFF);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx->VSSetShader(vs, nullptr, 0);
    ctx->PSSetShader(ps, nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, &cb);
    ctx->PSSetConstantBuffers(0, 1, &cb);
    ctx->PSSetShaderResources(0, 1, &scene_srv);
    ctx->PSSetSamplers(0, 1, &sampler);
    for (const Lens &L : g.lenses) {
        if (L.hx < 1 || L.hy < 1) continue;
        LensCB c = {};
        float ex = L.hx * L.stretchX + L.shadowSoft + 4 * dp, ey = L.hy * L.stretchY + L.shadowSoft + L.shadowOff + 4 * dp;
        c.bounds[0] = L.cx - ex; c.bounds[1] = L.cy - ey; c.bounds[2] = L.cx + ex; c.bounds[3] = L.cy + ey;
        c.view[0] = (float)W; c.view[1] = (float)H;
        c.center[0] = L.cx; c.center[1] = L.cy;
        c.hs[0] = L.hx; c.hs[1] = L.hy;
        c.stretch[0] = L.stretchX; c.stretch[1] = L.stretchY;
        c.radius = L.radius; c.bevel = L.bevel; c.bendPx = L.refract; c.disp = L.disp; c.mag = L.mag; c.frost = sat(L.frost);
        c.rim = L.rim; c.inner = L.inner; c.topRefl = L.topRefl; c.caustic = L.caustic; c.px = dp;
        c.shadow = L.shadow > .003f ? fminf(1, L.shadow) : 0; c.shadowSoft = L.shadowSoft; c.shadowOff = L.shadowOff;
        for (int i = 0; i < 3; i++) {
            c.fc[i] = ((L.frostCenter >> (16 - 8 * i)) & 255) / 255.f;
            c.fe[i] = ((L.frostEdge >> (16 - 8 * i)) & 255) / 255.f;
        }
        ctx->UpdateSubresource(cb, 0, nullptr, &c, 0, 0);
        ctx->Draw(4, 0);
    }
    ID3D11ShaderResourceView *none = nullptr;
    ctx->PSSetShaderResources(0, 1, &none);
}

// 沒有著色器時的簡化玻璃：霧面加亮邊
static void fallback_lenses()
{
    if (vs && ps) return;
    for (const Lens &L : g.lenses) {
        float hx = L.hx * L.stretchX, hy = L.hy * L.stretchY;
        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(D2D1::RectF(L.cx - hx, L.cy - hy, L.cx + hx, L.cy + hy), L.radius, L.radius);
        uint32_t c = L.frostCenter;
        dc->FillRoundedRectangle(rr, g.brush((c & 0xFFFFFF) | (uint32_t)(255 * fmaxf(.25f, sat(L.frost))) << 24));
        dc->DrawRoundedRectangle(rr, g.brush(0x99FFFFFF), dp);
    }
}

// ================================================================ 設定（登錄檔）

static const wchar_t *REG_KEY = L"Software\\CHY\\KeymapperPC";
static std::wstring cfg_port;
static float cfg_scale = 1;
static bool cfg_block = true;

static void load_settings()
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_KEY, 0, KEY_READ, &k)) return;
    wchar_t buf[64] = {};
    DWORD size = sizeof buf - 2, v = 0, vs_ = sizeof v;
    if (!RegQueryValueExW(k, L"Port", nullptr, nullptr, (BYTE *)buf, &size)) cfg_port = buf;
    if (!RegQueryValueExW(k, L"Scale", nullptr, nullptr, (BYTE *)&v, &vs_)) cfg_scale = clampf(v / 1000.f, .25f, 4);
    vs_ = sizeof v;
    if (!RegQueryValueExW(k, L"BlockSystem", nullptr, nullptr, (BYTE *)&v, &vs_)) cfg_block = v != 0;
    RegCloseKey(k);
}

static void save_settings()
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_KEY, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr)) return;
    RegSetValueExW(k, L"Port", 0, REG_SZ, (const BYTE *)cfg_port.c_str(), (DWORD)(cfg_port.size() + 1) * 2);
    DWORD v = (DWORD)lroundf(cfg_scale * 1000);
    RegSetValueExW(k, L"Scale", 0, REG_DWORD, (const BYTE *)&v, sizeof v);
    v = cfg_block;
    RegSetValueExW(k, L"BlockSystem", 0, REG_DWORD, (const BYTE *)&v, sizeof v);
    RegCloseKey(k);
}

// ================================================================ 畫面內容

static const uint32_t BLUE = 0xFF0A84FF, ORANGE = 0xFFFF9F0A, GREEN = 0xFF30D158, INDIGO = 0xFF5E5CE6, GRAY = 0xFF8E8E93;

static Slide *slide;
static Widget *port_tabs, *scale_slider, *block_switch;
static std::vector<Widget *> widgets;
static std::vector<std::wstring> port_names;    // 分段選擇裡的串口（第 0 個是「自動」）
static BoardStatus st;
static Spring scroll;
static float scroll_target, content_h;
static Widget *active;
static bool dark;
static POINT saved_cursor;

static std::wstring fmt(const wchar_t *f, ...)
{
    wchar_t buf[256];
    va_list a;
    va_start(a, f);
    _vsnwprintf(buf, 255, f, a);
    va_end(a);
    buf[255] = 0;
    return buf;
}

static int scale_step(float s) { return (int)lroundf(logf(s / .25f) / logf(16) * 100); }
static float step_scale(int k) { return .25f * powf(16, k / 100.f); }

static void refresh_ports()
{
    std::vector<PortInfo> all = list_ports();
    port_names = {L"自動"};
    for (auto &p : all) if (p.likely && port_names.size() < 4) port_names.push_back(p.name);
    for (auto &p : all) if (!p.likely && port_names.size() < 4) port_names.push_back(p.name);
    int sel = 0;
    if (!cfg_port.empty()) {
        auto it = std::find(port_names.begin(), port_names.end(), cfg_port);
        if (it == port_names.end()) { if (port_names.size() >= 4) port_names.pop_back(); port_names.push_back(cfg_port); sel = (int)port_names.size() - 1; }
        else sel = (int)(it - port_names.begin());
    }
    if (port_tabs) tabs_set(port_tabs, port_names, sel);
    else port_tabs = make_tabs(port_names, sel, [](int k) {
        cfg_port = k == 0 ? L"" : port_names[k];
        io::set_port(cfg_port);
        save_settings();
    });
}

static void begin_capture()
{
    if (io::capturing()) return;
    SetForegroundWindow(hwnd);
    GetCursorPos(&saved_cursor);
    RECT rc;
    GetClientRect(hwnd, &rc);
    POINT c = {rc.right / 2, rc.bottom / 2};
    ClientToScreen(hwnd, &c);
    RECT clip = {c.x, c.y, c.x + 1, c.y + 1};
    ClipCursor(&clip);
    SetCursor(nullptr);
    io::begin_capture();
    SetTimer(hwnd, 2, 200, nullptr);
}

static void end_capture()
{
    if (!io::capturing()) return;
    io::end_capture();
    KillTimer(hwnd, 2);
    ClipCursor(nullptr);
    SetCursorPos(saved_cursor.x, saved_cursor.y);
    if (slide->done()) slide->unlock();
}

static void build_widgets()
{
    slide = make_slide(L"滑動開始接管", L"正在接管", L"接管中", false);
    slide->confirm = [](Slide *s) {
        begin_capture();
        if (io::capturing()) s->success(); else s->unlock();
    };
    slide->stop = [] { end_capture(); };
    refresh_ports();
    scale_slider = make_slider(100, scale_step(cfg_scale), [](int k) { cfg_scale = step_scale(k); io::set_scale(cfg_scale); }, [] { save_settings(); });
    block_switch = make_switch(cfg_block, [](bool v) { cfg_block = v; io::set_block_system(v); save_settings(); });
    widgets = {slide, port_tabs, scale_slider, block_switch};
}

// 卡片：圓角 26，裡面的列之間畫分隔線（從文字開始）
struct Card { float l, t, r, b; };

static void row_icon(float l, float cy, Icon ic, uint32_t color)
{
    g.fill_round(l + 16 * dp, cy - 15 * dp, l + 46 * dp, cy + 15 * dp, 8 * dp, color);
    g.icon(ic, l + 31 * dp, cy, 19 * dp, 0xFFFFFFFF);
}

static void separator(float l, float r, float y) { g.line(l + 58 * dp, y, r, y, fmaxf(1, dp / 3), g.pal.line); }

static float keycap(const std::wstring &s, float right, float cy)
{
    float w = fmaxf(30 * dp, g.text_width(s, 14, 700) + 16 * dp), h = 28 * dp, l = right - w;
    g.fill_round(l, cy - h / 2, right, cy + h / 2, 7 * dp, dark ? 0xFF141416 : 0xFFC7C7CC);
    g.fill_round(l, cy - h / 2, right, cy + h / 2 - 1.5f * dp, 7 * dp, dark ? 0xFF3A3A3C : 0xFFF2F2F5);
    g.text(s, l + w / 2, cy - .75f * dp, 14, g.pal.text, 700, CENTER);
    return l;
}

// 訊號鏈：鍵鼠 → 電腦 → 板子 → 手機。每一段 0 = 不知道（虛線）、1 = 通（綠）、2 = 斷（橘色叉）
static void chain(float l, float r, float top, const int seg[3])
{
    static const wchar_t *NAMES[4] = {L"鍵鼠", L"電腦", L"板子", L"手機"};
    static const Icon ICS[4] = {IC_KEYBOARD, IC_PC, IC_CHIP, IC_PHONE};
    float b = 46 * dp, step = (r - l - b) / 3, mid = top + b / 2;
    for (int i = 0; i < 4; i++) {
        float x = l + i * step, cx = x + b / 2;
        bool on = (i == 0 && seg[0] == 1) || (i > 0 && seg[i - 1] == 1) || (i < 3 && seg[i] == 1);
        g.fill_round(x, top, x + b, top + b, 14 * dp, g.pal.cell2);
        g.icon(ICS[i], cx, mid, 22 * dp, on ? g.pal.text : g.pal.sub);
        g.text(NAMES[i], cx, top + b + 16 * dp, 13, g.pal.sub, 400, CENTER);
        if (i == 3) break;
        float a = x + b + 7 * dp, e = x + step - 7 * dp, m = (a + e) / 2, k = 4.5f * dp;
        if (seg[i] == 2) {
            g.line(m - k, mid - k, m + k, mid + k, 2 * dp, g.pal.warn);
            g.line(m - k, mid + k, m + k, mid - k, 2 * dp, g.pal.warn);
        } else {
            g.line(a, mid, e, mid, 2 * dp, seg[i] == 1 ? g.pal.good : g.pal.ter, seg[i] != 1);
        }
    }
}

static float place(Widget *w, float l, float t, float width)
{
    float h = w->height(g, width);
    w->r = D2D1::RectF(l, t, l + width, t + h);
    return h;
}

// 畫整個畫面（也算出每個控件的位置）。回傳內容高度
static float paint_scene(bool draw)
{
    float pad = 16 * dp, l = pad, r = W - pad, y = 12 * dp;
    bool capturing = io::capturing();
    int mouse_hz, frames;
    io::rates(&mouse_hz, &frames);

    // ---------------- 狀態卡片
    std::wstring title, detail;
    uint32_t dot;
    int seg[3] = {capturing ? 1 : 0, st.board || st.open ? 1 : 2, st.board ? (st.phone ? 1 : 2) : 0};
    if (!st.open) { title = L"找不到板子"; detail = L"用 USB 線把板子的 COM 口接到電腦"; dot = g.pal.warn; }
    else if (!st.board) { title = L"板子沒有回應"; detail = st.port + L" 開著，但沒收到板子的狀態。板子可能是舊版韌體"; dot = g.pal.warn; }
    else if (!st.phone) { title = L"手機沒接上"; detail = L"板子已連線（" + st.port + L"），把板子的 USB 口接到手機"; dot = g.pal.warn; }
    else if (capturing) {
        title = L"接管中";
        detail = fmt(L"滑鼠 %d Hz · 每秒送出 %d 幀", mouse_hz, frames);
        if (st.src == 0) detail = L"板子正在用 S3-A 的鍵鼠，電腦送的會被忽略";
        dot = g.pal.good;
    } else {
        title = L"準備就緒";
        detail = st.port + (st.app ? L" · 手機上的懸浮球已開" : L" · 手機上的懸浮球沒開，遊戲游標不會顯示");
        dot = g.pal.good;
    }
    float card_t = y, card_b = y + 158 * dp;
    if (draw) {
        g.fill_round(l, card_t, r, card_b, 26 * dp, g.pal.card);
        g.fill_circle(l + 24 * dp, card_t + 30 * dp, 5 * dp, dot);
        g.text(title, l + 38 * dp, card_t + 30 * dp, 20, g.pal.text, 700);
        g.text(detail, l + 20 * dp, card_t + 56 * dp, 13, g.pal.sub);
        chain(l + 20 * dp, r - 20 * dp, card_t + 78 * dp, seg);
    }
    y = card_b;

    // ---------------- 滑動確認
    slide->enabled = st.open;
    if (!st.open && !slide->done()) slide->set_labels(L"先接上板子", L"正在接管", L"接管中");
    else slide->set_labels(L"滑動開始接管", L"正在接管", L"接管中");
    y += 14 * dp;
    y += place(slide, l - 16 * dp, y - 14 * dp, r - l + 32 * dp) - 28 * dp;
    if (draw) slide->paint(g);
    std::wstring hint = capturing ? L"鍵盤滑鼠現在只送到手機。按 Ctrl+Alt+F12 結束接管。"
                                  : L"滑到最右邊開始接管，也可以按 Ctrl+Alt+F12。接管時游標會藏起來，鍵盤滑鼠只送到手機。";
    y += 10 * dp;
    y += g.para(hint, l + 20 * dp, y, r - l - 40 * dp, 13, g.pal.sub, draw) + 4 * dp;

    // ---------------- 連線
    if (draw) g.text(L"連線", l + 20 * dp, y + 30 * dp, 13, g.pal.sub);
    y += 44 * dp;
    float t = y, rowh = 52 * dp;
    float tw = port_tabs->width(g), th = port_tabs->height(g, tw), m = 8 * dp;
    float row1 = t + rowh / 2, row2 = t + rowh * 1.5f;
    if (draw) g.fill_round(l, t, r, t + rowh * 2, 26 * dp, g.pal.card);
    port_tabs->r = D2D1::RectF(r - 16 * dp + m - tw, row1 - th / 2, r - 16 * dp + m, row1 + th / 2);
    if (draw) {
        row_icon(l, row1, IC_CHIP, BLUE);
        g.text(L"板子", l + 58 * dp, row1, 16, g.pal.text);
        port_tabs->paint(g);
        separator(l, r, t + rowh);
        row_icon(l, row2, IC_WAVE, GREEN);
        g.text(L"回報率", l + 58 * dp, row2, 16, g.pal.text);
        g.text(capturing ? fmt(L"滑鼠 %d Hz · %d 幀/秒", mouse_hz, frames) : std::wstring(L"接管時顯示"), r - 16 * dp, row2, 15, g.pal.sub, 400, RIGHT);
    }
    y = t + rowh * 2 + 8 * dp;
    std::wstring foot = st.open ? L"目前用 " + st.port + L"。自動會試每個 CH34x 和 ESP32 的串口，找到會回報狀態的板子。"
                                : L"自動會試每個 CH34x 和 ESP32 的串口，找到會回報狀態的板子。找不到時可以直接選串口。";
    y += g.para(foot, l + 20 * dp, y, r - l - 40 * dp, 13, g.pal.sub, draw);

    // ---------------- 接管
    if (draw) g.text(L"接管", l + 20 * dp, y + 30 * dp, 13, g.pal.sub);
    y += 44 * dp;
    t = y;
    float slider_h = scale_slider->height(g, r - l), r1 = t + 26 * dp;
    float slider_t = t + 34 * dp, row_a = slider_t + slider_h - 6 * dp, sw_c = row_a + rowh / 2, key_c = row_a + rowh * 1.5f;
    float bottom = row_a + rowh * 2;
    scale_slider->r = D2D1::RectF(l + 16 * dp - 20 * dp, slider_t, r - 16 * dp + 20 * dp, slider_t + slider_h);
    float sww = block_switch->width(g), swh = block_switch->height(g, sww);
    block_switch->r = D2D1::RectF(r - 16 * dp + 10 * dp - sww, sw_c - swh / 2, r - 16 * dp + 10 * dp, sw_c + swh / 2);
    if (draw) {
        g.fill_round(l, t, r, bottom, 26 * dp, g.pal.card);
        row_icon(l, r1, IC_CURSOR, ORANGE);
        g.text(L"滑鼠倍率", l + 58 * dp, r1, 16, g.pal.text);
        g.text(fmt(L"%.2f×", cfg_scale), r - 16 * dp, r1, 15, g.pal.sub, 400, RIGHT);
        scale_slider->paint(g);
        separator(l, r, row_a);
        row_icon(l, sw_c, IC_SHIELD, INDIGO);
        g.text(L"擋住系統按鍵", l + 58 * dp, sw_c - 9 * dp, 16, g.pal.text);
        g.text(L"Win 鍵、Alt+Tab 不會切走遊戲", l + 58 * dp, sw_c + 11 * dp, 13, g.pal.sub);
        block_switch->paint(g);
        separator(l, r, row_a + rowh);
        row_icon(l, key_c, IC_KEYBOARD, GRAY);
        g.text(L"結束接管", l + 58 * dp, key_c, 16, g.pal.text);
        float x = keycap(L"F12", r - 16 * dp, key_c);
        x = keycap(L"Alt", x - 6 * dp, key_c);
        keycap(L"Ctrl", x - 6 * dp, key_c);
    }
    y = bottom + 8 * dp;
    std::wstring note = L"滑鼠倍率是電腦送出去的位移再乘上這個數。視角靈敏度建議在手機 APP 調，這裡維持 1.00。鍵位一樣在手機 APP 或板子的網頁上設定。版本 " APP_VERSION;
    if (!vs || !ps) note += L"\n\n這台電腦編譯不了玻璃著色器，改用簡化的畫法。錯誤記錄在 %TEMP%\\keymapper-pc.log。";
    y += g.para(note, l + 20 * dp, y, r - l - 40 * dp, 13, g.pal.sub, draw);
    return y + 24 * dp;
}

// ================================================================ 一幀

static DWORD last_frame;

static bool advance()
{
    DWORD now = GetTickCount();
    float dt = last_frame ? fminf((now - last_frame) / 1000.f, 1 / 24.f) : 1 / 60.f;
    if (dt <= 0) dt = 1 / 240.f;
    bool moving = false;
    for (Widget *w : widgets) moving |= w->advance(dt);
    float max_scroll = fmaxf(0, content_h - H);
    scroll_target = clampf(scroll_target, 0, max_scroll);
    moving |= spring_step(scroll, scroll_target, 22, 1, dt);
    last_frame = moving ? now : 0;
    return moving;
}

static bool render()
{
    if (!swap || W <= 0 || H <= 0) return false;
    bool moving = advance();
    g.dp = dp;
    g.pal = Palette::make(dark);
    g.begin(dc);
    g.oy = -roundf(scroll.x);
    dc->SetTarget(scene_bmp);
    dc->BeginDraw();
    dc->Clear(D2D1::ColorF(((g.pal.bg >> 16) & 255) / 255.f, ((g.pal.bg >> 8) & 255) / 255.f, (g.pal.bg & 255) / 255.f));
    content_h = paint_scene(true);
    dc->EndDraw();
    ctx->CopyResource(back_tex, scene_tex);
    draw_lenses();
    dc->SetTarget(back_bmp);
    dc->BeginDraw();
    fallback_lenses();
    for (auto &f : g.overs) f();
    if (io::capturing()) {                       // 接管中：畫面蓋一層淡淡的主色，提醒游標被鎖住了
        dc->FillRectangle(D2D1::RectF(0, 0, (float)W, 3 * dp), g.brush(g.pal.fill));
    }
    dc->EndDraw();
    swap->Present(1, 0);
    return moving;
}

static bool animating;
static void kick() { if (!animating) { animating = true; last_frame = 0; } }

// ================================================================ 主題、DPI

static bool system_dark()
{
    DWORD v = 1, size = sizeof v;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &size);
    return v == 0;
}

static void apply_theme()
{
    dark = system_dark();
    BOOL d = dark;
    DwmSetWindowAttribute(hwnd, 20, &d, sizeof d);   // DWMWA_USE_IMMERSIVE_DARK_MODE
    uint32_t bg = Palette::make(dark).bg;
    COLORREF cap = RGB((bg >> 16) & 255, (bg >> 8) & 255, bg & 255);
    DwmSetWindowAttribute(hwnd, 35, &cap, sizeof cap);   // DWMWA_CAPTION_COLOR（Windows 11）
}

static float client_width() { return 420 * dp; }

// AdjustWindowRectExForDpi 要 Windows 10 1607 以上，執行時再找，舊系統用一般版本
static void adjust_rect(RECT *r, UINT dpi)
{
    typedef BOOL(WINAPI * Fn)(RECT *, DWORD, BOOL, DWORD, UINT);
    static Fn fn = (Fn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi");
    if (fn) fn(r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    else AdjustWindowRectEx(r, WS_OVERLAPPEDWINDOW, FALSE, 0);
}

// ================================================================ 視窗訊息

static float content_y(LPARAM l) { return GET_Y_LPARAM(l) + roundf(scroll.x); }
static float content_x(LPARAM l) { return (float)GET_X_LPARAM(l); }

static Widget *hit(float x, float y)
{
    for (Widget *w : widgets)
        if (x >= w->r.left && x <= w->r.right && y >= w->r.top && y <= w->r.bottom) return w;
    return nullptr;
}

static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_SIZE:
        W = LOWORD(lp);
        H = HIWORD(lp);
        if (swap && W > 0 && H > 0) {
            release_targets();
            swap->ResizeBuffers(0, W, H, DXGI_FORMAT_UNKNOWN, 0);
            make_targets();
            render();
        }
        return 0;
    case WM_PAINT:
        ValidateRect(h, nullptr);
        if (render()) kick();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *m = (MINMAXINFO *)lp;
        RECT r = {0, 0, (LONG)client_width(), (LONG)(360 * dp)};
        adjust_rect(&r, (UINT)(dp * 96));
        m->ptMinTrackSize.x = m->ptMaxTrackSize.x = r.right - r.left;
        m->ptMinTrackSize.y = r.bottom - r.top;
        return 0;
    }
    case WM_DPICHANGED: {
        dp = HIWORD(wp) / 96.f;
        RECT *r = (RECT *)lp;
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        kick();
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (lp && !wcscmp((const wchar_t *)lp, L"ImmersiveColorSet")) { apply_theme(); kick(); }
        return 0;
    case WM_SETCURSOR:
        if (io::capturing() && LOWORD(lp) == HTCLIENT) { SetCursor(nullptr); return TRUE; }
        break;
    case WM_LBUTTONDOWN: {
        if (io::capturing()) return 0;
        float x = content_x(lp), y = content_y(lp);
        Widget *w = hit(x, y);
        if (w && w->down(x, y, GetMessageTime())) { active = w; SetCapture(h); kick(); }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (active) { active->move(content_x(lp), content_y(lp), GetMessageTime()); kick(); }
        return 0;
    case WM_LBUTTONUP:
        if (active) {
            Widget *w = active;
            active = nullptr;
            ReleaseCapture();
            w->up(content_x(lp), content_y(lp), GetMessageTime());
            kick();
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (active) { active->cancel(); active = nullptr; kick(); }
        return 0;
    case WM_MOUSEWHEEL: {
        if (io::capturing()) return 0;
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(h, &p);
        float delta = GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA;
        Widget *w = hit((float)p.x, p.y + roundf(scroll.x));
        if (w == scale_slider) w->wheel(delta);
        else scroll_target -= delta * 80 * dp;
        kick();
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) { end_capture(); kick(); }   // 切到別的視窗：結束接管
        return 0;
    case WM_TIMER:
        if (wp == 1) kick();                     // 每 0.5 秒更新回報率
        if (wp == 2 && io::capturing()) {        // 接管中：確認還在前景，游標還鎖著
            if (GetForegroundWindow() != h) end_capture();
            else {
                RECT rc;
                GetClientRect(h, &rc);
                POINT c = {rc.right / 2, rc.bottom / 2};
                ClientToScreen(h, &c);
                RECT clip = {c.x, c.y, c.x + 1, c.y + 1};
                ClipCursor(&clip);
            }
        }
        return 0;
    case WM_HOTKEY:                              // 沒在接管時按 Ctrl+Alt+F12：自己滑到底
        if (!io::capturing()) {
            ShowWindow(h, SW_RESTORE);
            SetForegroundWindow(h);
            slide->slide_to_end();
            kick();
        }
        return 0;
    case WM_IO_STOP:
        end_capture();
        kick();
        return 0;
    case WM_IO_STATUS:
        st = io::status();
        kick();
        return 0;
    case WM_DEVICECHANGE:
        if (wp == DBT_DEVNODES_CHANGED) { refresh_ports(); kick(); }
        return TRUE;
    case WM_DESTROY:
        end_capture();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int show)
{
    GetTempPathW(MAX_PATH, log_path);
    wcscat(log_path, L"keymapper-pc.log");
    DeleteFileW(log_path);
    SetUnhandledExceptionFilter(crashed);
    OSVERSIONINFOW ver = {sizeof ver};
    typedef LONG(WINAPI * VerFn)(OSVERSIONINFOW *);
    VerFn rtl_ver = (VerFn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    if (rtl_ver) rtl_ver(&ver);
    trace("CHY 鍵鼠映射 %ls 啟動，Windows %lu.%lu.%lu", APP_VERSION, ver.dwMajorVersion, ver.dwMinorVersion, ver.dwBuildNumber);
    HANDLE one = CreateMutexW(nullptr, TRUE, L"CHYKeymapperPC");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {   // 已經開著：叫出原本的視窗；找不到視窗（上次卡住了）就照常啟動
        HWND w = FindWindowW(L"CHYKeymapperPC", nullptr);
        if (w) { trace("已經開著，叫出原本的視窗"); ShowWindow(w, SW_RESTORE); SetForegroundWindow(w); return 0; }
        trace("有另一個執行個體但找不到視窗，照常啟動");
    }
    typedef BOOL(WINAPI * AwareFn)(HANDLE);         // Windows 10 1703 以上
    AwareFn aware = (AwareFn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext");
    if (!aware || !aware((HANDLE)-4)) SetProcessDPIAware();   // -4 = DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    load_settings();

    WNDCLASSEXW wc = {sizeof wc};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"CHYKeymapperPC";
    RegisterClassExW(&wc);

    POINT origin = {0, 0};
    HMONITOR mon = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
    UINT dpx = 96, dpy = 96;
    typedef HRESULT(WINAPI * GetDpiFn)(HMONITOR, int, UINT *, UINT *);
    HMODULE shcore = LoadLibraryW(L"shcore.dll");
    GetDpiFn get_dpi = shcore ? (GetDpiFn)GetProcAddress(shcore, "GetDpiForMonitor") : nullptr;
    if (get_dpi) get_dpi(mon, 0, &dpx, &dpy);
    dp = dpx / 96.f;
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(mon, &mi);
    float work_h = (float)(mi.rcWork.bottom - mi.rcWork.top);
    RECT r = {0, 0, (LONG)client_width(), (LONG)fminf(812 * dp, work_h - 80 * dp)};
    adjust_rect(&r, dpx);
    hwnd = CreateWindowExW(0, wc.lpszClassName, L"CHY 鍵鼠映射", WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX, CW_USEDEFAULT, CW_USEDEFAULT,
                           r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    trace("視窗 %p，縮放 %.2f", (void *)hwnd, dp);
    apply_theme();
    if (!init_gpu()) {
        trace("建立 Direct3D 失敗");
        MessageBoxW(hwnd, L"這台電腦無法建立 Direct3D 11 繪圖裝置，程式無法執行。", L"CHY 鍵鼠映射", MB_ICONERROR);
        return 1;
    }
    RECT cr;
    GetClientRect(hwnd, &cr);
    W = cr.right;
    H = cr.bottom;
    trace("繪圖裝置就緒，著色器%s", vs && ps ? "可用" : "不可用");
    make_targets();
    build_widgets();
    trace("控件就緒");
    io::set_port(cfg_port);
    io::set_scale(cfg_scale);
    io::set_block_system(cfg_block);
    io::start(hwnd);
    RegisterHotKey(hwnd, 1, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_F12);
    SetTimer(hwnd, 1, 500, nullptr);
    ShowWindow(hwnd, show);
    trace("視窗已顯示");
    kick();

    MSG m;
    while (true) {
        if (animating) {
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                if (m.message == WM_QUIT) goto done;
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
            animating = render();
        } else {
            if (GetMessageW(&m, nullptr, 0, 0) <= 0) break;
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
done:
    io::stop();
    ReleaseMutex(one);
    return 0;
}
