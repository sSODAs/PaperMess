#include "render/SharedGpuRenderer.h"
#include "render/PaperMesh.h"
#include <d3d11.h>
#include <dcomp.h>
#include <unordered_map>
#include <unordered_set>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <dxgi1_4.h>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <wrl/client.h>
#include <cstring>

namespace SharedGpu
{
    using Microsoft::WRL::ComPtr;
    namespace
    {
        constexpr DXGI_FORMAT Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        constexpr size_t CacheCapacity = 8;
        const char *Shaders = R"HLSL(
cbuffer Params : register(b0) {
    float4 geom; // canvas, width, height, margin
    float4 rot;  // cos, sin, shadow offset x/y
    float4 shade; // radius, opacity, blur direction x/y
};
Texture2D<float4> source : register(t0);
SamplerState linearBorder : register(s0);
struct MeshInput { float2 p : POSITION; float2 uv : TEXCOORD0; float light : TEXCOORD1; };
struct MeshOutput { float4 p : SV_Position; float2 uv : TEXCOORD0; float light : TEXCOORD1; };
MeshOutput MeshVS(MeshInput i) {
    MeshOutput o; o.p=float4(i.p,0,1); o.uv=i.uv; o.light=i.light; return o;
}
float4 PaperPS(MeshOutput i) : SV_Target {
    float2 uv=clamp(i.uv,geom.ww,geom.yz-geom.ww-1);
    float4 c=source.Sample(linearBorder,(uv+0.5)/geom.yz);
    return float4(min(c.rgb*i.light,c.aaa),c.a);
}
float4 MaskPS(MeshOutput i) : SV_Target { return float4(1,0,0,0); }
float4 ScreenVS(uint id : SV_VertexID) : SV_Position {
    return float4(id==2 ? 3 : -1, id==1 ? -3 : 1, 0, 1);
}
float4 ResolvePS(float4 p : SV_Position) : SV_Target {
    int2 q=int2(p.xy)*2;
    uint w,h;
    source.GetDimensions(w,h);
    return source.SampleLevel(linearBorder,(q+1.0)/float2(w,h),0);
}
float2 Local(float2 p) {
    float2 d=p-geom.xx*0.5;
    return float2(rot.x*d.x+rot.y*d.y,-rot.y*d.x+rot.x*d.y);
}
float4 FlatPS(float4 p : SV_Position) : SV_Target {
    float2 uv=Local(p.xy)/geom.yz+0.5;
    return source.Sample(linearBorder,uv);
}
float4 FlatShadowPS(float4 p : SV_Position) : SV_Target {
    float2 q=Local(p.xy-rot.zw);
    float2 halfSize=geom.yz*0.5-geom.ww;
    float2 d=abs(q)-halfSize;
    float dist=length(max(d,0))+min(max(d.x,d.y),0);
    float depth=saturate((q.y+halfSize.y)/(2*halfSize.y));
    return float4(0,0,0,(1-smoothstep(0,shade.x,dist))*shade.y*(0.75+0.25*depth));
}
float4 BlurPS(float4 p : SV_Position) : SV_Target {
    // Convolving two radius-five boxes gives weights 1..11..1.
    // Pair adjacent taps using bilinear filtering, once per axis.
    uint w,h;
    source.GetDimensions(w,h);
    float2 inv=1.0/float2(w,h);
    float a=11*source.Load(int3(int2(p.xy),0)).r;
    [unroll] for(int i=1;i<=9;i+=2) {
        float weight=21-2*i;
        float2 delta=shade.zw*(i+(10-i)/weight);
        a+=weight*(source.SampleLevel(linearBorder,(p.xy+delta)*inv,0).r+
                   source.SampleLevel(linearBorder,(p.xy-delta)*inv,0).r);
    }
    a*=1.0/121.0;
    return shade.z != 0 ? float4(a,0,0,0) : float4(0,0,0,a*shade.y);
}
)HLSL";

        struct Vertex
        {
            float x, y, u, v, light, shadowX, shadowY;
        };
        struct Params
        {
            float geom[4], rot[4], shade[4];
        };
        struct Target
        {
            ComPtr<ID3D11Texture2D> tex;
            ComPtr<ID3D11RenderTargetView> rtv;
            ComPtr<ID3D11ShaderResourceView> srv;
        };
        struct CachedTexture
        {
            const Note *owner = nullptr;
            int w = 0, h = 0;
            uint64_t used = 0;
            ComPtr<ID3D11Texture2D> tex;
            ComPtr<ID3D11ShaderResourceView> srv;
        };
        struct CompositionLayer
        {
            ComPtr<IDCompositionTarget> target;
            ComPtr<IDCompositionVisual> visual;
            ComPtr<IDCompositionSurface> surface;
            int size = 0;
            int activeSize = 0;
        };
        struct PinPresentation
        {
            CompositionLayer paper, shadow;
            std::array<POINT, 4 * PaperMesh::ROWS> outline{};
            bool shaped = false;
            std::optional<PaperMesh::Mesh> pose;
            RECT dirty{};
        };
        Stats counters;
        // Appends to %LOCALAPPDATA%/PaperMess/gpu.log so a driver reset leaves evidence.
        void Log(const std::wstring &line)
        {
            OutputDebugStringW((L"PaperMess: " + line + L"\n").c_str());
            const wchar_t *base = _wgetenv(L"LOCALAPPDATA");
            if (!base)
                return;
            std::error_code ec;
            auto dir = std::filesystem::path(base) / L"PaperMess";
            std::filesystem::create_directories(dir, ec);
            auto path = dir / L"gpu.log";
            if (std::filesystem::exists(path, ec) && std::filesystem::file_size(path, ec) > 256 * 1024)
                std::filesystem::remove(path, ec);
            std::wofstream out(path, std::ios::app);
            SYSTEMTIME t;
            GetLocalTime(&t);
            wchar_t stamp[32];
            swprintf(stamp, 32, L"%04d-%02d-%02d %02d:%02d:%02d ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
            out << stamp << line << L"\n";
        }
        bool HrFailed(HRESULT hr, const wchar_t* stage) { if (FAILED(hr)) { Log(std::wstring(stage) + L" HRESULT=" + std::to_wstring(static_cast<unsigned long>(hr))); return true; } return false; }
        // A frame approaching the 2 s TDR limit is the signature of an imminent driver reset.
        struct SlowFrameWatch
        {
            std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
            int canvas;
            explicit SlowFrameWatch(int n) : canvas(n) {}
            ~SlowFrameWatch()
            {
                static int reported = 0;
                const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
                if (ms >= 500 && reported < 20)
                {
                    ++reported;
                    Log(L"slow GPU frame: " + std::to_wstring(ms) + L" ms, canvas " + std::to_wstring(canvas));
                }
            }
        };

        // Diagnostic only. Each interval includes setup, clear and the draw.
        // D3D11 timestamps measure the complete pipeline, not isolated VS/PS time.
        struct PassTimer
        {
            ComPtr<ID3D11Query> disjoint;
            std::array<ComPtr<ID3D11Query>, 8> stamps;
            std::array<const char *, 7> names{};
            size_t count = 0;

            bool Init(ID3D11Device *device)
            {
                D3D11_QUERY_DESC desc{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
                if (FAILED(device->CreateQuery(&desc, &disjoint)))
                    return false;
                desc.Query = D3D11_QUERY_TIMESTAMP;
                for (auto &q : stamps)
                    if (FAILED(device->CreateQuery(&desc, &q)))
                        return false;
                return true;
            }

            bool Collect(ID3D11DeviceContext *ctx, int frame, std::ostream &out)
            {
                const auto deadline = GetTickCount64() + 2000;
                ctx->Flush();
                auto fetch = [&](ID3D11Query *query, auto &value)
                {
                    HRESULT hr;
                    while ((hr = ctx->GetData(query, &value, sizeof(value), D3D11_ASYNC_GETDATA_DONOTFLUSH)) == S_FALSE)
                    {
                        if (GetTickCount64() >= deadline)
                            return false;
                        Sleep(1);
                    }
                    return hr == S_OK;
                };
                D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
                if (!fetch(disjoint.Get(), clock) || clock.Disjoint || !clock.Frequency)
                    return false;
                UINT64 previous = 0;
                if (!fetch(stamps[0].Get(), previous))
                    return false;
                for (size_t i = 0; i < count; ++i)
                {
                    UINT64 end = 0;
                    if (!fetch(stamps[i + 1].Get(), end) || end < previous)
                        return false;
                    if (frame >= 0)
                        out << frame << ',' << i << ',' << names[i] << ','
                            << (end - previous) * 1e6 / clock.Frequency << '\n';
                    previous = end;
                }
                return bool(out);
            }
        };

        struct Renderer
        {
            PassTimer *timer = nullptr;
            bool attempted = false, ready = false;
            ComPtr<ID3D11Device> device;
            ComPtr<ID3D11DeviceContext> ctx;
            ComPtr<ID3D11VertexShader> meshVS, screenVS;
            ComPtr<ID3D11PixelShader> paperPS, maskPS, resolvePS, flatPS, flatShadowPS, blurPS;
            ComPtr<ID3D11InputLayout> layout, shadowLayout;
            ComPtr<ID3D11RasterizerState> raster;
            ComPtr<ID3D11SamplerState> sampler;
            ComPtr<ID3D11Buffer> vertices, indices, constants;
            std::array<CachedTexture, CacheCapacity> cache{};
            uint64_t clock = 0;
            int capacity = 0;
            Target high, output, maskA, maskB;
            std::optional<Params> lastParams;
            ComPtr<ID3D11Texture2D> staging;
            ComPtr<IDCompositionDevice> composition;
            std::unordered_map<const Note *, PinPresentation> pins;
            std::unordered_set<const Note *> failedPins;
            bool compositionAttempted = false;

            bool InitComposition()
            {
                if (compositionAttempted)
                    return composition != nullptr;
                compositionAttempted = true;
                ComPtr<IDXGIDevice> dxgi;
                const bool ok = SUCCEEDED(device.As(&dxgi)) &&
                                SUCCEEDED(DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(&composition)));
                Log(ok ? L"DirectComposition active; no live GPU readback" : L"DirectComposition unavailable; using CPU presentation");
                return ok;
            }

            static bool PrepareShadow(Note &note, bool useComposition)
            {
                if (!IsWindow(note.hwnd) || !IsWindow(note.shadow))
                    return false;

                const DWORD oldStyle = static_cast<DWORD>(
                    GetWindowLongPtrW(note.shadow, GWL_EXSTYLE));

                const bool currentComposition =
                    (oldStyle & WS_EX_NOREDIRECTIONBITMAP) != 0;

                // ไม่ต้องสร้าง HWND ใหม่ถ้าใช้ backend เดิม
                if (currentComposition == useComposition)
                    return true;

                RECT bounds{};

                if (!GetWindowRect(note.hwnd, &bounds))
                    return false;

                DWORD style =
                    (oldStyle & ~WS_EX_NOREDIRECTIONBITMAP) |
                    WS_EX_LAYERED |
                    WS_EX_TRANSPARENT |
                    WS_EX_NOACTIVATE |
                    WS_EX_TOOLWINDOW;

                if (useComposition)
                    style |= WS_EX_NOREDIRECTIONBITMAP;

                // ใช้คลาส Note เดิมที่ไม่มีพื้นหลังของ STATIC Control
                HWND replacement = CreateWindowExW(
                    style,
                    NOTE_CLASS,
                    L"",
                    WS_POPUP,
                    bounds.left,
                    bounds.top,
                    bounds.right - bounds.left,
                    bounds.bottom - bounds.top,
                    nullptr,
                    nullptr,
                    g_instance,
                    nullptr);

                if (!replacement)
                    return false;

                HWND previous = note.shadow;

                if (!DestroyWindow(previous))
                {
                    DestroyWindow(replacement);
                    return false;
                }

                note.shadow = replacement;
                note.shadowReady = false;
                note.shadowStamp.reset();

                return true;
            }

            bool EnsureLayer(CompositionLayer &layer, HWND hwnd, int n)
            {
                if (!layer.target)
                {
                    // Retain layered style for the whole-window click-through shortcut
                    // and shadow companion. The paper region supplies geometry hit testing.
                    if ((GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_LAYERED) && !SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA))
                        return false;
                    if (HrFailed(composition->CreateTargetForHwnd(hwnd, TRUE, &layer.target), L"CreateTargetForHwnd") ||
                        HrFailed(composition->CreateVisual(&layer.visual), L"CreateVisual") ||
                        HrFailed(layer.target->SetRoot(layer.visual.Get()), L"SetRoot"))
                        return false;
                }
                // CanvasFor already retains the high-water mark during resize.
                // Exact capacity makes the first CopyToLayer a complete update.
                if (layer.surface && layer.activeSize == n)
                    return true;
                if (!layer.surface || layer.size < n || layer.size - n >= 128)
                {
                    ComPtr<IDCompositionSurface> surface;
                    if (HrFailed(composition->CreateSurface(n, n, Format, DXGI_ALPHA_MODE_PREMULTIPLIED, &surface), L"CreateSurface") ||
                        HrFailed(layer.visual->SetContent(surface.Get()), L"SetContent"))
                        return false;
                    layer.surface = std::move(surface);
                    layer.size = n;
                    ++counters.surfaces;
                }
                const D2D_RECT_F clip{0, 0, float(n), float(n)};
                if (FAILED(layer.visual->SetClip(clip))) return false;
                layer.activeSize = n;
                return true;
            }
            bool CopyToLayer(CompositionLayer &layer, const RECT &update)
            {
                POINT offset{};
                ComPtr<IDXGISurface> surface;
                if (HrFailed(layer.surface->BeginDraw(&update, IID_PPV_ARGS(&surface), &offset), L"BeginDraw"))
                    return false;
                ComPtr<ID3D11Texture2D> texture;
                HRESULT hr = surface.As(&texture);
                if (SUCCEEDED(hr))
                {
                    const D3D11_BOX box{UINT(update.left), UINT(update.top), 0,
                                        UINT(update.right), UINT(update.bottom), 1};
                    counters.copiedPixels += uint64_t(box.right - box.left) * (box.bottom - box.top);
                    ctx->CopySubresourceRegion(texture.Get(), 0, UINT(offset.x), UINT(offset.y), 0, output.tex.Get(), 0, &box);
                }
                const HRESULT end = layer.surface->EndDraw();
                return !HrFailed(hr, L"copy texture query") && !HrFailed(end, L"copy EndDraw");
            }
            static void RestoreLayered(HWND hwnd)
            {
                if (!IsWindow(hwnd))
                    return;
                const auto style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
                // SetLayeredWindowAttributes disables UpdateLayeredWindow until
                // the layered bit is reset.
                SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style & ~WS_EX_LAYERED);
                SetWindowLongPtrW(hwnd, GWL_EXSTYLE, (style & ~WS_EX_NOREDIRECTIONBITMAP) | WS_EX_LAYERED);
                SetWindowRgn(hwnd, nullptr, FALSE);
            }

            static void ReleaseLayer(CompositionLayer &layer)
            {
                if (layer.visual)
                    layer.visual->SetContent(nullptr);

                if (layer.target)
                    layer.target->SetRoot(nullptr);

                layer.surface.Reset();
                layer.visual.Reset();
                layer.target.Reset();

                layer.size = 0;
            }

            void ReleasePin(const Note *note, bool restore)
            {
                auto it = pins.find(note);

                if (it == pins.end())
                    return;

                ReleaseLayer(it->second.paper);
                ReleaseLayer(it->second.shadow);

                pins.erase(it);

                if (composition)
                    composition->Commit();

                if (restore)
                {
                    RestoreLayered(note->hwnd);
                    RestoreLayered(note->shadow);
                }
            }

            bool ShapeInput(Note &note, int n, PinPresentation &pin)
            {
                // The old layered pixel-alpha hit test is not available for
                // composition content. Union the mesh strips into a native region.
                if (!pin.pose)
                    pin.pose = PaperMesh::Build(note.width, note.height, MARGIN, note.bending, note.angle, n);
                const auto &mesh = *pin.pose;
                std::array<POINT, 4 * PaperMesh::ROWS> points{};
                std::array<int, PaperMesh::ROWS> counts{};
                int k = 0;
                for (int j = 0; j < PaperMesh::ROWS; ++j)
                {
                    const int a = j * (PaperMesh::COLS + 1), b = a + PaperMesh::COLS;
                    const int c = b + PaperMesh::COLS + 1, d = a + PaperMesh::COLS + 1;
                    for (int i : {a, b, c, d})
                    {
                        const auto p = mesh.vertices[i].screen;
                        points[k++] = {LONG(std::lround(p.x + .5)), LONG(std::lround(p.y + .5))};
                    }
                    counts[j] = 4;
                }
                if (pin.shaped && std::equal(points.begin(), points.end(), pin.outline.begin(),
                    [](POINT a, POINT b) { return a.x == b.x && a.y == b.y; }))
                    return true;
                HRGN region = CreatePolyPolygonRgn(points.data(), counts.data(), int(counts.size()), WINDING);
                if (!region)
                    return false;
                // Keep the native opaque backing inside the rendered paper edge.
                HRGN inner = CreateRectRgn(0, 0, 0, 0);
                if (!inner) { DeleteObject(region); return false; }
                for (const POINT delta : {POINT{1,0}, POINT{-1,0}, POINT{0,1}, POINT{0,-1}})
                {
                    CombineRgn(inner, region, nullptr, RGN_COPY);
                    OffsetRgn(inner, delta.x, delta.y);
                    CombineRgn(region, region, inner, RGN_AND);
                }
                DeleteObject(inner);
                if (!SetWindowRgn(note.hwnd, region, FALSE))
                {
                    DeleteObject(region);
                    return false;
                }
                pin.outline = points;
                pin.shaped = true;
                return true;
            }

            bool Compile(const char *entry, const char *profile, ComPtr<ID3DBlob> &blob)
            {
                ComPtr<ID3DBlob> error;
                HRESULT hr = D3DCompile(Shaders, strlen(Shaders), "PaperMess shaders", nullptr, nullptr,
                                        entry, profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &error);
                if (FAILED(hr) && error)
                    OutputDebugStringA(static_cast<const char *>(error->GetBufferPointer()));
                return SUCCEEDED(hr);
            }
            bool PS(const char *entry, ComPtr<ID3D11PixelShader> &out)
            {
                ComPtr<ID3DBlob> blob;
                return Compile(entry, "ps_4_0", blob) &&
                       SUCCEEDED(device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &out));
            }
            bool Init()
            {
                if (attempted)
                    return ready;
                attempted = true;
                const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
                const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_SINGLETHREADED;
                // Choose once per shared device. System delegates to the
                // Windows default. High and minimum use explicit DXGI ordering.
                const wchar_t *pref = _wgetenv(L"PAPERMESS_GPU");
                const bool system = !pref || (_wcsicmp(pref, L"minimum") && _wcsicmp(pref, L"high"));
                const auto preference = pref && !_wcsicmp(pref, L"high")
                    ? DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE : DXGI_GPU_PREFERENCE_MINIMUM_POWER;
                std::wstring chosen;
                ComPtr<IDXGIFactory6> factory;
                if (!system && SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
                    for (UINT i = 0; !device; ++i)
                    {
                        ComPtr<IDXGIAdapter1> adapter;
                        if (FAILED(factory->EnumAdapterByGpuPreference(i, preference, IID_PPV_ARGS(&adapter))))
                            break;
                        DXGI_ADAPTER_DESC1 d{};
                        adapter->GetDesc1(&d);
                        if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
                            continue;
                        if (SUCCEEDED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, levels,
                                                        UINT(std::size(levels)), D3D11_SDK_VERSION, &device, nullptr, &ctx)))
                            chosen = d.Description;
                        else
                        {
                            device.Reset();
                            ctx.Reset();
                        }
                    }
                if (!device)
                {
                    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels,
                                                 UINT(std::size(levels)), D3D11_SDK_VERSION, &device, nullptr, &ctx)))
                        return false;
                    chosen = L"(system default)";
                    ComPtr<IDXGIDevice> dxgi;
                    ComPtr<IDXGIAdapter> adapter;
                    DXGI_ADAPTER_DESC desc{};
                    if (SUCCEEDED(device.As(&dxgi)) && SUCCEEDED(dxgi->GetAdapter(&adapter)) &&
                        SUCCEEDED(adapter->GetDesc(&desc)))
                        chosen = desc.Description;
                }
                Log(L"D3D11 adapter: " + chosen);
                ComPtr<ID3DBlob> blob;
                if (!Compile("MeshVS", "vs_4_0", blob) || FAILED(device->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &meshVS)))
                    return false;
                D3D11_INPUT_ELEMENT_DESC elems[] = {
                    {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                    {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
                    {"TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0}};
                if (FAILED(device->CreateInputLayout(elems, UINT(std::size(elems)), blob->GetBufferPointer(), blob->GetBufferSize(), &layout)))
                    return false;
                elems[0].AlignedByteOffset = offsetof(Vertex, shadowX);
                if (FAILED(device->CreateInputLayout(elems, UINT(std::size(elems)), blob->GetBufferPointer(), blob->GetBufferSize(), &shadowLayout)))
                    return false;
                blob.Reset();
                if (!Compile("ScreenVS", "vs_4_0", blob) || FAILED(device->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &screenVS)))
                    return false;
                if (!PS("PaperPS", paperPS) || !PS("MaskPS", maskPS) || !PS("ResolvePS", resolvePS) ||
                    !PS("FlatPS", flatPS) || !PS("FlatShadowPS", flatShadowPS) || !PS("BlurPS", blurPS))
                    return false;
                D3D11_RASTERIZER_DESC rs{};
                rs.FillMode = D3D11_FILL_SOLID;
                rs.CullMode = D3D11_CULL_NONE;
                rs.ScissorEnable = TRUE;
                rs.DepthClipEnable = TRUE;
                if (FAILED(device->CreateRasterizerState(&rs, &raster)))
                    return false;
                D3D11_SAMPLER_DESC sd{};
                sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
                sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
                sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
                sd.MaxLOD = D3D11_FLOAT32_MAX;
                if (FAILED(device->CreateSamplerState(&sd, &sampler)))
                    return false;
                D3D11_BUFFER_DESC bd{};
                bd.ByteWidth = UINT(sizeof(Vertex) * (PaperMesh::COLS + 1) * (PaperMesh::ROWS + 1));
                bd.Usage = D3D11_USAGE_DYNAMIC;
                bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
                bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                if (FAILED(device->CreateBuffer(&bd, nullptr, &vertices)))
                    return false;
                bd = {};
                static_assert(sizeof(PaperMesh::Triangle) == 3 * sizeof(UINT));
                bd.ByteWidth = sizeof(PaperMesh::Mesh::triangles);
                bd.Usage = D3D11_USAGE_IMMUTABLE;
                bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
                D3D11_SUBRESOURCE_DATA topology{PaperMesh::Mesh::triangles.data()};
                if (FAILED(device->CreateBuffer(&bd, &topology, &indices)))
                    return false;
                bd = {};
                bd.ByteWidth = sizeof(Params);
                bd.Usage = D3D11_USAGE_DEFAULT;
                bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
                if (FAILED(device->CreateBuffer(&bd, nullptr, &constants)))
                    return false;
                ++counters.devices;
                ready = true;
                OutputDebugStringW(L"PaperMess: shared D3D11 hardware renderer active.\n");
                return true;
            }

            void ReleaseScratch()
            {
                // Remove references held by the immediate context.
                if (ctx)
                    ctx->ClearState();

                // Release application-owned GPU resources.
                high = {};
                output = {};
                maskA = {};
                maskB = {};

                staging.Reset();
                capacity = 0;

                // Submit pending destruction after releasing references.
                if (ctx)
                    ctx->Flush();
            }

            void Disable()
            {
                if (ctx)
                {
                    ctx->ClearState();
                    ctx->Flush();
                }
                while (!pins.empty())
                    ReleasePin(pins.begin()->first, true);
                composition.Reset();
                failedPins.clear();
                for (auto &e : cache)
                    e = {};
                ReleaseScratch();
                ready = false;
                ctx.Reset();
                device.Reset();
                meshVS.Reset();
                screenVS.Reset();
                paperPS.Reset();
                maskPS.Reset();
                resolvePS.Reset();
                flatPS.Reset();
                flatShadowPS.Reset();
                blurPS.Reset();
                layout.Reset();
                shadowLayout.Reset();
                raster.Reset();
                sampler.Reset();
                vertices.Reset();
                indices.Reset();
                constants.Reset();
                lastParams.reset();
            }

            void TrimUnusedMemory()
            {
                if (!device || !ready)
                    return;

                // Never trim while composition pins are active.
                if (!pins.empty())
                    return;

                for (const auto &entry : cache)
                {
                    if (entry.owner)
                        return;
                }

                ReleaseScratch();

                ComPtr<IDXGIDevice3> dxgiDevice;

                if (SUCCEEDED(device.As(&dxgiDevice)))
                {
                    dxgiDevice->Trim();
                }
            }

            D3D11_TEXTURE2D_DESC Desc(int w, int h) const
            {
                D3D11_TEXTURE2D_DESC d{};
                d.Width = w;
                d.Height = h;
                d.MipLevels = 1;
                d.ArraySize = 1;
                d.Format = Format;
                d.SampleDesc.Count = 1;
                d.Usage = D3D11_USAGE_DEFAULT;
                return d;
            }
            bool MakeTarget(Target &t, int n, DXGI_FORMAT format = Format)
            {
                auto d = Desc(n, n);
                d.Format = format;
                d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
                return SUCCEEDED(device->CreateTexture2D(&d, nullptr, &t.tex)) &&
                       SUCCEEDED(device->CreateRenderTargetView(t.tex.Get(), nullptr, &t.rtv)) &&
                       SUCCEEDED(device->CreateShaderResourceView(t.tex.Get(), nullptr, &t.srv));
            }
            bool Ensure(int n, bool curved)
            {
                if (n <= capacity && (!curved || high.tex))
                    return true;
                // Grow with headroom. Resizing a note enlarges the canvas by a few
                // pixels per frame; allocating exactly n recreated four render
                // targets (one of them 2n x 2n) on every frame, causing multi-
                // hundred-millisecond stalls. Targets are only read with Load()
                // and explicit viewports, so oversized targets are safe.
                if (n > capacity)
                {
                    const int cap = (n + 255) & ~255;
                    ReleaseScratch();
                    if (!MakeTarget(output, cap))
                        return false;
                    capacity = cap;
                }
                if (!curved)
                    return true;
                return MakeTarget(maskA, capacity, DXGI_FORMAT_R8_UNORM) &&
                       MakeTarget(maskB, capacity, DXGI_FORMAT_R8_UNORM) &&
                       MakeTarget(high, capacity * 2);
            }
            bool Texture(Note &note, const uint32_t *pixels, bool cacheable, bool hit, CachedTexture &temp, ID3D11ShaderResourceView *&srv)
            {
                CachedTexture *slot = &temp;
                if (cacheable)
                {
                    slot = &cache[0];
                    for (auto &e : cache)
                    {
                        if (e.owner == &note)
                        {
                            slot = &e;
                            break;
                        }
                        if (!e.owner || e.used < slot->used)
                            slot = &e;
                    }
                    if (hit && slot->owner == &note && slot->w == note.width && slot->h == note.height && slot->srv)
                    {
                        slot->used = ++clock;
                        srv = slot->srv.Get();
                        ++counters.hits;
                        return true;
                    }
                }
                if (!slot->tex || slot->w != note.width || slot->h != note.height)
                {
                    *slot = {};
                    auto d = Desc(note.width, note.height);
                    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                    D3D11_SUBRESOURCE_DATA data{pixels, UINT(note.width * 4), 0};
                    if (FAILED(device->CreateTexture2D(&d, &data, &slot->tex)) ||
                        FAILED(device->CreateShaderResourceView(slot->tex.Get(), nullptr, &slot->srv)))
                        return false;
                }
                else
                    ctx->UpdateSubresource(slot->tex.Get(), 0, nullptr, pixels, UINT(note.width * 4), 0);
                slot->owner = &note;
                slot->w = note.width;
                slot->h = note.height;
                slot->used = ++clock;
                srv = slot->srv.Get();
                ++counters.uploads;
                return true;
            }
            Params ParamsFor(const Note &n, int canvas) const
            {
                return {{float(canvas), float(n.width), float(n.height), float(MARGIN)},
                        {float(std::cos(n.angle)), float(std::sin(n.angle)), float(PaperMaterial::SHADOW_OFFSET_X), float(PaperMaterial::SHADOW_OFFSET_Y)},
                        {float(PaperMaterial::SHADOW_RADIUS), float(PaperMaterial::SHADOW_OPACITY), 0, 0}};
            }
            void Unbind()
            {
                ID3D11ShaderResourceView *empty = nullptr;
                ctx->PSSetShaderResources(0, 1, &empty);
                ctx->OMSetRenderTargets(0, nullptr, nullptr);
            }
            // Canvas-space bounds of everything the current frame can touch. The
            // canvas is far larger than the paper, and the blur passes are the
            // most expensive GPU work, so only shade inside these bounds.
            D3D11_RECT area{};
            void SetArea(double left, double top, double right, double bottom, int canvas)
            {
                // Covers two 5-texel blur passes per axis with room to spare.
                constexpr double pad = 16.0;
                area.left = LONG((std::max)(0.0, std::floor(left - pad)));
                area.top = LONG((std::max)(0.0, std::floor(top - pad)));
                area.right = LONG((std::min)(double(canvas), std::ceil(right + pad)));
                area.bottom = LONG((std::min)(double(canvas), std::ceil(bottom + pad)));
            }
            void Setup(Target &to, int n, ID3D11PixelShader *ps, ID3D11ShaderResourceView *src, const Params &p)
            {
                if (timer && timer->count < timer->names.size())
                {
                    ctx->End(timer->stamps[timer->count].Get());
                    timer->names[timer->count++] =
                        ps == paperPS.Get() ? "MeshVS+PaperPS" :
                        ps == maskPS.Get() ? "MeshVS+MaskPS" :
                        ps == resolvePS.Get() ? "ScreenVS+ResolvePS" :
                        ps == flatPS.Get() ? "ScreenVS+FlatPS" :
                        ps == flatShadowPS.Get() ? "ScreenVS+FlatShadowPS" :
                        p.shade[2] ? "ScreenVS+BlurPS_H" : "ScreenVS+BlurPS_V";
                }
                Unbind();
                auto *rt = to.rtv.Get();
                ctx->OMSetRenderTargets(1, &rt, nullptr);
                const float zero[4] = {};
                ctx->ClearRenderTargetView(rt, zero);
                D3D11_VIEWPORT vp{0, 0, float(n), float(n), 0, 1};
                ctx->RSSetViewports(1, &vp);
                ctx->RSSetState(raster.Get());
                const LONG k = LONG(n / int(p.geom[0])); // 2 for the supersampled target.
                const D3D11_RECT clip{area.left * k, area.top * k, area.right * k, area.bottom * k};
                ctx->RSSetScissorRects(1, &clip);
                ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                ctx->PSSetShader(ps, nullptr, 0);
                ctx->PSSetShaderResources(0, 1, &src);
                auto *s = sampler.Get();
                ctx->PSSetSamplers(0, 1, &s);
                // Mesh, resolve and mask passes share the same constants.
                if (!lastParams || std::memcmp(&*lastParams, &p, sizeof(p)) != 0)
                {
                    ctx->UpdateSubresource(constants.Get(), 0, nullptr, &p, 0, 0);
                    lastParams = p;
                }
                auto *cb = constants.Get();
                ctx->PSSetConstantBuffers(0, 1, &cb);
            }
            void Screen(Target &to, int n, ID3D11PixelShader *ps, ID3D11ShaderResourceView *src, const Params &p)
            {
                Setup(to, n, ps, src, p);
                ctx->IASetInputLayout(nullptr);
                ctx->VSSetShader(screenVS.Get(), nullptr, 0);
                ++counters.draws;
                ctx->Draw(3, 0);
                Unbind();
            }
            bool Mesh(Target &to, int n, int canvas, const PaperMesh::Mesh &mesh, bool shadow,
                      ID3D11ShaderResourceView *src, const Params &p)
            {
                // The mask pass consumes the paper pass's buffer with a different position offset.
                if (!shadow)
                {
                    D3D11_MAPPED_SUBRESOURCE map{};
                    if (FAILED(ctx->Map(vertices.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map)))
                        return false;
                    auto *dst = static_cast<Vertex *>(map.pData);
                    auto x = [canvas](double v) { return float((v + .5) * 2 / canvas - 1); };
                    auto y = [canvas](double v) { return float(1 - (v + .5) * 2 / canvas); };
                    for (const auto &v : mesh.vertices)
                        *dst++ = {x(v.screen.x), y(v.screen.y), float(v.u), float(v.v), float(v.light),
                                  x(v.shadow.x), y(v.shadow.y)};
                    ctx->Unmap(vertices.Get(), 0);
                }
                Setup(to, n, shadow ? maskPS.Get() : paperPS.Get(), src, p);
                ctx->IASetInputLayout(shadow ? shadowLayout.Get() : layout.Get());
                auto *vb = vertices.Get();
                UINT stride = sizeof(Vertex), offset = 0;
                ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
                ctx->VSSetShader(meshVS.Get(), nullptr, 0);
                ctx->IASetIndexBuffer(indices.Get(), DXGI_FORMAT_R32_UINT, 0);
                ++counters.draws;
                ctx->DrawIndexed(UINT(mesh.triangles.size() * 3), 0, 0);
                Unbind();
                return true;
            }
            // Include both poses so pixels left behind by a moving edge are cleared.
            // Unchanged triangles outside this rectangle retain their DComp pixels.
            static RECT ChangedBounds(const PaperMesh::Mesh &oldPose, const PaperMesh::Mesh &next, int n)
            {
                RECT bounds{n, n, 0, 0};
                auto include = [&](PaperMesh::Vec2 p)
                {
                    bounds.left = std::min(bounds.left, LONG(std::floor(p.x)));
                    bounds.top = std::min(bounds.top, LONG(std::floor(p.y)));
                    bounds.right = std::max(bounds.right, LONG(std::ceil(p.x)));
                    bounds.bottom = std::max(bounds.bottom, LONG(std::ceil(p.y)));
                };
                auto changed = [&](int i)
                {
                    const auto &a = oldPose.vertices[i], &b = next.vertices[i];
                    return a.screen.x != b.screen.x || a.screen.y != b.screen.y ||
                           a.shadow.x != b.shadow.x || a.shadow.y != b.shadow.y ||
                           a.u != b.u || a.v != b.v || a.light != b.light;
                };
                for (const auto &t : next.triangles)
                {
                    if (!changed(t.a) && !changed(t.b) && !changed(t.c))
                        continue;
                    for (int i : {t.a, t.b, t.c})
                    {
                        include(oldPose.vertices[i].screen);
                        include(oldPose.vertices[i].shadow);
                        include(next.vertices[i].screen);
                        include(next.vertices[i].shadow);
                    }
                }
                RECT canvas{0, 0, n, n}, clipped{};
                // Ten pixels of blur support plus rasterization and rounding.
                InflateRect(&bounds, 12, 12);
                return IntersectRect(&clipped, &bounds, &canvas) ? clipped : canvas;
            }

            template <class Read>
            bool Frame(Note &note, const uint32_t *pixels, int n, bool cacheable, bool hit, bool reuseShadow, PinPresentation *pin, Read &&read)
            {
                if (!Ensure(n, PaperBending::Curved(note.bending)))
                    return false;
                CachedTexture temp;
                ID3D11ShaderResourceView *src = nullptr;
                if (!Texture(note, pixels, cacheable, hit, temp, src))
                    return false;
                const auto p = ParamsFor(note, n);
                const bool curved = PaperBending::Curved(note.bending);

                PaperMesh::Mesh scratch;
                if (curved)
                {
                    if (!reuseShadow || !pin || !pin->pose)
                    {
                        ++counters.meshes;
                        scratch = PaperMesh::Build(note.width, note.height, MARGIN, note.bending, note.angle, n);
                        if (pin)
                        {
                            if (hit && pin->pose)
                                pin->dirty = ChangedBounds(*pin->pose, scratch, n);
                            pin->pose = scratch;
                        }
                    }
                    const auto &mesh = pin ? *pin->pose : scratch;
                    double left = n, top = n, right = 0, bottom = 0;
                    for (const auto &v : mesh.vertices)
                        for (const auto &xy : {v.screen, v.shadow})
                        {
                            left = (std::min)(left, double(xy.x));
                            top = (std::min)(top, double(xy.y));
                            right = (std::max)(right, double(xy.x));
                            bottom = (std::max)(bottom, double(xy.y));
                        }
                    SetArea(left, top, right, bottom, n);
                    if (pin)
                    {
                        // Compute the blur inputs beyond the copied rectangle too.
                        RECT input = pin->dirty;
                        InflateRect(&input, 11, 11);
                        RECT clipped{};
                        if (IntersectRect(&clipped, &input, &area))
                            area = clipped;
                    }
                    if (!Mesh(high, n * 2, n, mesh, false, src, p))
                        return false;
                    Screen(output, n, resolvePS.Get(), high.srv.Get(), p);
                }
                else
                {
                    if (pin) pin->pose.reset();
                    const double c = std::abs(std::cos(note.angle)), s = std::abs(std::sin(note.angle));
                    const double halfW = (c * note.width + s * note.height) * 0.5;
                    const double halfH = (s * note.width + c * note.height) * 0.5;
                    const double middle = n * 0.5;
                    const double reach = PaperMaterial::SHADOW_RADIUS +
                                         (std::max)(PaperMaterial::SHADOW_OFFSET_X, PaperMaterial::SHADOW_OFFSET_Y);
                    SetArea(middle - halfW - reach, middle - halfH - reach,
                            middle + halfW + reach, middle + halfH + reach, n);
                    Screen(output, n, flatPS.Get(), src, p);
                }
                if (!read(false))
                    return false;
                if (!reuseShadow)
                {
                    ++counters.shadows;
                    if (curved)
                    {
                        if (!Mesh(maskA, n, n, pin ? *pin->pose : scratch, true, nullptr, p))
                            return false;
                        auto b = p;
                        b.shade[1] = 1;
                        b.shade[2] = 1;
                        b.shade[3] = 0;
                        Screen(maskB, n, blurPS.Get(), maskA.srv.Get(), b);
                        b.shade[1] = float(PaperMaterial::SHADOW_OPACITY);
                        b.shade[2] = 0;
                        b.shade[3] = 1;
                        Screen(output, n, blurPS.Get(), maskB.srv.Get(), b);
                    }
                    else
                        Screen(output, n, flatShadowPS.Get(), nullptr, p);
                    if (!read(true))
                        return false;
                }
                ++counters.frames;
                return true;
            }

            bool Read(int n, void *dest, size_t stride)
            {
                // Diagnostic-only readback; never allocate staging in live rendering.
                if (!staging)
                {
                    auto d = Desc(capacity, capacity);
                    d.Usage = D3D11_USAGE_STAGING;
                    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                    if (FAILED(device->CreateTexture2D(&d, nullptr, &staging)))
                        return false;
                }
                ++counters.readbacks;
                D3D11_BOX box{0, 0, 0, UINT(n), UINT(n), 1};
                ctx->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, output.tex.Get(), 0, &box);
                D3D11_MAPPED_SUBRESOURCE map{};
                if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map)))
                    return false;
                for (int y = 0; y < n; ++y)
                    std::memcpy(static_cast<char *>(dest) + y * stride,
                                static_cast<const char *>(map.pData) + size_t(y) * map.RowPitch, size_t(n) * 4);
                ctx->Unmap(staging.Get(), 0);
                return true;
            }
        };

        Renderer renderer;

        bool Fail()
        {
            ++counters.failures;
            if (renderer.device)
            {
                const HRESULT reason = renderer.device->GetDeviceRemovedReason();
                wchar_t msg[96];
                swprintf(msg, 96, L"GPU renderer disabled; device removed reason=0x%08lX", static_cast<unsigned long>(reason));
                Log(msg);
            }
            renderer.Disable();
            OutputDebugStringW(L"PaperMess: GPU unavailable; continuing with CPU renderer.\n");
            return false;
        }
    }

    MemoryInfo QueryMemory()
    {
        MemoryInfo result{};

        // Monitoring must not initialize the GPU.
        if (!renderer.device || !renderer.ready)
            return result;

        Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice;

        if (FAILED(renderer.device.As(&dxgiDevice)))
            return result;

        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;

        if (FAILED(dxgiDevice->GetAdapter(&adapter)))
            return result;

        Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter3;

        if (FAILED(adapter.As(&adapter3)))
            return result;

        DXGI_QUERY_VIDEO_MEMORY_INFO local{};

        if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(
                0,
                DXGI_MEMORY_SEGMENT_GROUP_LOCAL,
                &local)))
        {
            result.localUsage = local.CurrentUsage;
            result.localBudget = local.Budget;
            result.localValid = true;
        }

        DXGI_QUERY_VIDEO_MEMORY_INFO nonLocal{};

        if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(
                0,
                DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL,
                &nonLocal)))
        {
            result.nonLocalUsage = nonLocal.CurrentUsage;
            result.nonLocalBudget = nonLocal.Budget;
            result.nonLocalValid = true;
        }

        return result;
    }

    Stats GetStats()
    {
        auto s = counters;
        s.pins = renderer.pins.size();
        for (const auto &e : renderer.cache)
            if (e.owner)
                ++s.textures;
        return s;
    }

    bool Available()
    {
        if (!enabled)
            return false;
        if (renderer.attempted)
            return renderer.ready;
        return renderer.Init() || Fail();
    }

    bool PrepareCpuShadow(Note &note)
    {
        return Renderer::PrepareShadow(note, false);
    }

    namespace
    {
        struct Submission
        {
            Note *note;
            HWND hwnd;
            bool reshape;
        };
        std::array<Submission, 32> submissions{};
        size_t submitted = 0;
        bool batching = false;
    }

    void BeginBatch() { batching = true; }

    void EndBatch()
    {
        batching = false;
        if (!submitted)
            return;
        const size_t count = submitted;
        submitted = 0;
        const bool committed = renderer.composition &&
            !HrFailed(renderer.composition->Commit(), L"Batch commit");
        if (committed)
            ++counters.commits;
        for (size_t i = 0; i < count; ++i)
        {
            const auto entry = submissions[i];
            if (!IsLiveNote(entry.note) || entry.note->hwnd != entry.hwnd)
                continue;
            auto it = renderer.pins.find(entry.note);
            if (it == renderer.pins.end())
                continue;
            auto &pin = it->second;
            if (committed && (!entry.reshape ||
                renderer.ShapeInput(*entry.note, pin.paper.activeSize, pin)))
            {
                ++counters.presentations;
                continue;
            }
            // A failed asynchronous submission must not leave a stale cache hit.
            ++counters.failures;
            entry.note->shadowReady = false;
            entry.note->shadowStamp.reset();
            renderer.ReleasePin(entry.note, true);
            renderer.failedPins.insert(entry.note);
            RenderNote(*entry.note);
        }
    }

    bool Present(Note &note, HDC screen, const uint32_t *pixels, int n, POINT *destination,
                 bool cacheable, bool textureHit, bool reuseShadow)
    {
        (void)screen;
        if (!Available() || !renderer.InitComposition() || renderer.failedPins.count(&note))
        {
            if (renderer.pins.count(&note))
            {
                note.shadowReady = false;
                renderer.ReleasePin(&note, true);
            }
            return false;
        }

        // Native composition requires a fresh HWND after layered CPU fallback.
        if (!_wgetenv(L"PAPERMESS_LEGACY_BACKEND") && !renderer.pins.count(&note) &&
            (!(GetWindowLongPtrW(note.hwnd, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP) || (GetWindowLongPtrW(note.hwnd, GWL_EXSTYLE) & WS_EX_LAYERED)))
        {
            HWND old = note.hwnd;
            if (GetCapture() == old || note.editing) return false;
            RECT r{};
            wchar_t cls[256]{};
            if (!GetWindowRect(old, &r) || !GetClassNameW(old, cls, 256)) return false;
            const auto ex = GetWindowLongPtrW(old, GWL_EXSTYLE);
            const bool visible = IsWindowVisible(old);
            HWND fresh = CreateWindowExW(DWORD((ex & ~WS_EX_LAYERED) | WS_EX_NOREDIRECTIONBITMAP),
                cls, L"PaperMess Note", WS_POPUP, r.left, r.top, r.right-r.left, r.bottom-r.top,
                nullptr, nullptr, GetModuleHandleW(nullptr), &note);
            if (!fresh) return false;
            SetWindowLongPtrW(old, GWLP_USERDATA, 0);
            note.hwnd = fresh;
            DragAcceptFiles(fresh, TRUE);
            SetWindowPos(fresh, old, 0,0,0,0, SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
            DestroyWindow(old);
            if (visible) ShowWindow(fresh, SW_SHOWNOACTIVATE);
            note.shadowReady = false;
            reuseShadow = false;
        }
        if (!Renderer::PrepareShadow(note, true))
            return false;

        SlowFrameWatch watch(n);
        auto &pin = renderer.pins[&note];

        const bool canvasChanged = pin.paper.activeSize != n || pin.shadow.activeSize != n;
        const bool geometryChanged = !reuseShadow || canvasChanged;
        reuseShadow = !geometryChanged;
        auto fail = [&]()
        {
            ++counters.failures;
            note.shadowReady = false;
            renderer.ReleasePin(&note, true);
            renderer.failedPins.insert(&note);
            Log(L"composition pin failed; CPU fallback until pin reattached");
            return false;
        };
        if (!renderer.EnsureLayer(pin.paper, note.hwnd, n) ||
            !renderer.EnsureLayer(pin.shadow, note.shadow, n))
            return fail();
        if (canvasChanged || !note.shadowReady || !note.shadowStamp || !note.shadowStamp->curved)
            pin.pose.reset();
        pin.dirty = {0, 0, n, n};
        if (!renderer.Frame(note, pixels, n, cacheable, textureHit, reuseShadow, &pin, [&](bool shadow)
                            { return renderer.CopyToLayer(shadow ? pin.shadow : pin.paper, pin.dirty); }))
            return fail();
        static const bool syncCommit = _wgetenv(L"PAPERMESS_SYNC_COMMIT") != nullptr;
        RECT current{};
        if (batching && !canvasChanged && !syncCommit && GetWindowRect(note.hwnd, &current) &&
            current.left == destination->x && current.top == destination->y &&
            current.right - current.left == n && current.bottom - current.top == n)
        {
            submissions[submitted++] = {&note, note.hwnd, geometryChanged};
            note.shadowReady = true;
            if (submitted == submissions.size())
            {
                EndBatch();
                BeginBatch();
            }
            return true;
        }
        // Publish the new paper and shadow content before exposing the new
        // native input region. Commit is asynchronous; on geometry changes
        // wait for the compositor to process it before changing the HWND mask.
        if (HrFailed(renderer.composition->Commit(), L"Commit"))
            return fail();
        // WaitForCommitCompletion blocks the UI thread until DWM has consumed the
        // commit (~25 ms measured here), which capped dragging at ~24 fps. Only
        // wait when the window itself is about to change size (first pin or a new
        // 64 px canvas bucket), so HWND bounds and content stay together. Frames
        // that only reshape paper inside the same canvas commit asynchronously.
        // PAPERMESS_SYNC_COMMIT restores waiting on every frame for comparison.
        ++counters.commits;
        if (canvasChanged || syncCommit)
        {
            const auto start = NowMicros();
            if (HrFailed(renderer.composition->WaitForCommitCompletion(), L"WaitForCommitCompletion"))
                return fail();
            counters.waitMicros += NowMicros() - start;
        }
        RECT bounds{};
        if (!GetWindowRect(note.hwnd, &bounds))
            return fail();
        if (bounds.left != destination->x || bounds.top != destination->y ||
            bounds.right - bounds.left != n || bounds.bottom - bounds.top != n)
        {
            // Move both companion windows in one window-manager transaction.
            const bool previousPairUpdate = g_layerPairUpdate;
            g_layerPairUpdate = true;
            constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOCOPYBITS;
            HDWP batch = BeginDeferWindowPos(2);
            if (batch) batch = DeferWindowPos(batch, note.hwnd, nullptr,
                destination->x, destination->y, n, n, flags);
            if (batch) batch = DeferWindowPos(batch, note.shadow, nullptr,
                destination->x, destination->y, n, n, flags);
            const bool moved = batch && EndDeferWindowPos(batch);
            g_layerPairUpdate = previousPairUpdate;
            if (!moved) { Log(L"DeferWindowPos failed: " + std::to_wstring(GetLastError())); return fail(); }
        }
        if (geometryChanged)
        {
            if (!renderer.ShapeInput(note, n, pin))
                return fail();
        }
        note.shadowReady = true;
        ++counters.presentations;
        return true;
    }

    bool VerifyDirtyRegions(Note &note, const uint32_t *pixels, int canvas)
    {
        // Reconstruct retained layers using only the proposed dirty boxes, then
        // compare every pixel against a full draw including the erased edges.
        PinPresentation pin;
        Note sample;
        sample.width = note.width;
        sample.height = note.height;
        sample.bending = note.bending;
        std::vector<uint32_t> retained[2], rendered(size_t(canvas) * canvas);
        for (auto &layer : retained)
            layer.resize(rendered.size());
        bool partial = false, ok = true;
        for (int i = 0; i < 8 && ok; ++i)
        {
            sample.angle = i < 4 ? .12 : -.23;
            sample.bending.angle.back() = i % 2 ? .15 : .68;
            pin.dirty = {0, 0, canvas, canvas};
            ok = renderer.Frame(sample, pixels, canvas, true, i != 0, false, &pin, [&](bool shadow)
            {
                if (!renderer.Read(canvas, rendered.data(), size_t(canvas) * 4))
                    return false;
                const auto &r = pin.dirty;
                partial |= r.bottom - r.top < canvas / 2;
                for (int y = r.top; y < r.bottom; ++y)
                {
                    const size_t offset = size_t(y) * canvas + r.left;
                    std::copy_n(rendered.data() + offset, r.right - r.left, retained[shadow].data() + offset);
                }
                return true;
            });
            ok = ok && renderer.Frame(sample, pixels, canvas, true, true, false, nullptr, [&](bool shadow)
            {
                return renderer.Read(canvas, rendered.data(), size_t(canvas) * 4) &&
                       retained[shadow] == rendered;
            });
        }
        Forget(&sample);
        return ok && partial;
    }

    bool ProfilePasses(Note &note, const uint32_t *pixels, int canvas)
    {
        PassTimer timer;
        std::ofstream out("outputs/gpu_passes.csv");
        if (!out || !Available() || !timer.Init(renderer.device.Get()))
            return false;
        out << "frame,pass,shaders,gpu_us\n";
        auto *ctx = renderer.ctx.Get();
        Note sample;
        sample.width = note.width;
        sample.height = note.height;
        for (int i = -8; i < 64; ++i)
        {
            sample.angle = .17 + .012 * i;
            sample.bending = i < 48 ? note.bending : PaperBending::State{};
            timer.count = 0;
            ctx->Begin(timer.disjoint.Get());
            renderer.timer = &timer;
            const bool ok = renderer.Frame(sample, pixels, canvas, true, i != -8, false, nullptr,
                                           [](bool) { return true; });
            renderer.timer = nullptr;
            ctx->End(timer.stamps[timer.count].Get());
            ctx->End(timer.disjoint.Get());
            if (!ok || !timer.count || !timer.Collect(ctx, i, out))
            {
                Forget(&sample);
                return false;
            }
        }
        Forget(&sample);
        return true;
    }

    bool Capture(Note &note, const uint32_t *pixels, int n, bool hit, std::vector<uint32_t> &paper, std::vector<uint32_t> &shadow)
    {
        if (!Available())
            return false;
        if (!renderer.Frame(note, pixels, n, true, hit, false, nullptr, [&](bool shade)
                            {
            auto &out=shade?shadow:paper;out.resize(size_t(n)*n);
            return renderer.Read(n,out.data(),size_t(n)*4); }))
            return Fail();
        return true;
    }

    void Forget(const Note *note)
    {
        renderer.ReleasePin(note, false);

        renderer.failedPins.erase(note);

        for (auto &entry : renderer.cache)
        {
            if (entry.owner == note)
                entry = {};
        }

        if (!renderer.ready)
            return;

        const auto stats = GetStats();

        if (stats.textures == 0)
        {
            if (stats.pins == 0)
                renderer.TrimUnusedMemory();
            else
                renderer.ReleaseScratch();
        }
    }

    void Shutdown() { renderer.Disable(); }
}
