#include "render/SharedGpuRenderer.h"
#include "render/PaperMesh.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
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
float4 MaskPS(MeshOutput i) : SV_Target { return float4(0,0,0,1); }
float4 ScreenVS(uint id : SV_VertexID) : SV_Position {
    return float4(id==2 ? 3 : -1, id==1 ? -3 : 1, 0, 1);
}
float4 ResolvePS(float4 p : SV_Position) : SV_Target {
    int2 q=int2(p.xy)*2;
    return (source.Load(int3(q,0))+source.Load(int3(q+int2(1,0),0))+
            source.Load(int3(q+int2(0,1),0))+source.Load(int3(q+1,0)))*0.25;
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
    int2 center=int2(p.xy), step=int2(shade.zw);
    float a=0;
    [unroll] for(int i=-5;i<=5;++i) {
        int2 q=center+i*step;
        if(all(q>=0)&&all(q<int(geom.x))) a+=source.Load(int3(q,0)).a;
    }
    return float4(0,0,0,a*(1.0/11.0)*shade.y);
}
)HLSL";

        struct Vertex { float x,y,u,v,light; };
        struct Params { float geom[4], rot[4], shade[4]; };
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
        struct LayerDib
        {
            HDC dc = nullptr;
            HBITMAP bitmap = nullptr;
            HGDIOBJ old = nullptr;
            void *bits = nullptr;
            int capacity = 0;
            ~LayerDib() { Reset(); }
            void Reset()
            {
                if (dc && old && old != HGDI_ERROR) SelectObject(dc,old);
                if (bitmap) DeleteObject(bitmap);
                if (dc) DeleteDC(dc);
                dc=nullptr;bitmap=nullptr;old=nullptr;bits=nullptr;capacity=0;
            }
            bool Ensure(HDC screen,int n)
            {
                if(capacity>=n) return true;
                Reset();
                dc=CreateCompatibleDC(screen);
                if(!dc) return false;
                BITMAPINFO info{};
                info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
                info.bmiHeader.biWidth=n; info.bmiHeader.biHeight=-n;
                info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
                info.bmiHeader.biCompression=BI_RGB;
                bitmap=CreateDIBSection(screen,&info,DIB_RGB_COLORS,&bits,nullptr,0);
                if(!bitmap||!bits){Reset();return false;}
                old=SelectObject(dc,bitmap);
                if(!old||old==HGDI_ERROR){Reset();return false;}
                capacity=n;return true;
            }
        };
        Stats counters;
        // Appends to %LOCALAPPDATA%/PaperMess/gpu.log so a driver reset leaves evidence.
        void Log(const std::wstring &line)
        {
            OutputDebugStringW((L"PaperMess: "+line+L"\n").c_str());
            const wchar_t *base=_wgetenv(L"LOCALAPPDATA");
            if(!base)return;
            std::error_code ec;
            auto dir=std::filesystem::path(base)/L"PaperMess";
            std::filesystem::create_directories(dir,ec);
            auto path=dir/L"gpu.log";
            if(std::filesystem::exists(path,ec)&&std::filesystem::file_size(path,ec)>256*1024)
                std::filesystem::remove(path,ec);
            std::wofstream out(path,std::ios::app);
            SYSTEMTIME t;GetLocalTime(&t);
            wchar_t stamp[32];
            swprintf(stamp,32,L"%04d-%02d-%02d %02d:%02d:%02d ",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond);
            out<<stamp<<line<<L"\n";
        }
        // A frame approaching the 2 s TDR limit is the signature of an imminent driver reset.
        struct SlowFrameWatch
        {
            std::chrono::steady_clock::time_point start=std::chrono::steady_clock::now();
            int canvas;
            explicit SlowFrameWatch(int n):canvas(n){}
            ~SlowFrameWatch()
            {
                static int reported=0;
                const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();
                if(ms>=500&&reported<20)
                {
                    ++reported;
                    Log(L"slow GPU frame: "+std::to_wstring(ms)+L" ms, canvas "+std::to_wstring(canvas));
                }
            }
        };
        struct Renderer
        {
            bool attempted=false, ready=false;
            ComPtr<ID3D11Device> device;
            ComPtr<ID3D11DeviceContext> ctx;
            ComPtr<ID3D11VertexShader> meshVS, screenVS;
            ComPtr<ID3D11PixelShader> paperPS, maskPS, resolvePS, flatPS, flatShadowPS, blurPS;
            ComPtr<ID3D11InputLayout> layout;
            ComPtr<ID3D11RasterizerState> raster;
            ComPtr<ID3D11SamplerState> sampler;
            ComPtr<ID3D11Buffer> vertices, constants;
            std::array<CachedTexture,CacheCapacity> cache{};
            uint64_t clock=0;
            int capacity=0;
            Target high, output, maskA, maskB;
            ComPtr<ID3D11Texture2D> staging;
            LayerDib dib;

            bool Compile(const char *entry,const char *profile,ComPtr<ID3DBlob> &blob)
            {
                ComPtr<ID3DBlob> error;
                HRESULT hr=D3DCompile(Shaders,strlen(Shaders),"PaperMess shaders",nullptr,nullptr,
                                      entry,profile,D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&blob,&error);
                if(FAILED(hr)&&error) OutputDebugStringA(static_cast<const char*>(error->GetBufferPointer()));
                return SUCCEEDED(hr);
            }
            bool PS(const char *entry,ComPtr<ID3D11PixelShader> &out)
            {
                ComPtr<ID3DBlob> blob;
                return Compile(entry,"ps_4_0",blob)&&
                    SUCCEEDED(device->CreatePixelShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&out));
            }
            bool Init()
            {
                if(attempted) return ready;
                attempted=true;
                const D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_0,D3D_FEATURE_LEVEL_10_1,D3D_FEATURE_LEVEL_10_0};
                const UINT flags=D3D11_CREATE_DEVICE_BGRA_SUPPORT|D3D11_CREATE_DEVICE_SINGLETHREADED;
                // The renderer only composites small textures into layered windows. Prefer
                // the integrated GPU: it avoids waking/overloading a discrete card (and its
                // driver) on hybrid laptops. PAPERMESS_GPU=high restores the old behaviour.
                const wchar_t *pref=_wgetenv(L"PAPERMESS_GPU");
                const bool high=pref&&_wcsicmp(pref,L"high")==0;
                std::wstring chosen;
                ComPtr<IDXGIFactory6> factory;
                if(!high&&SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
                    for(UINT i=0;!device;++i)
                    {
                        ComPtr<IDXGIAdapter1> adapter;
                        if(FAILED(factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_MINIMUM_POWER,IID_PPV_ARGS(&adapter))))break;
                        DXGI_ADAPTER_DESC1 d{};adapter->GetDesc1(&d);
                        if(d.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)continue;
                        if(SUCCEEDED(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,flags,levels,
                                UINT(std::size(levels)),D3D11_SDK_VERSION,&device,nullptr,&ctx)))
                            chosen=d.Description;
                        else {device.Reset();ctx.Reset();}
                    }
                if(!device)
                {
                    if(FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,flags,levels,
                            UINT(std::size(levels)),D3D11_SDK_VERSION,&device,nullptr,&ctx))) return false;
                    chosen=L"(system default)";
                }
                Log(L"D3D11 adapter: "+chosen);
                ComPtr<ID3DBlob> blob;
                if(!Compile("MeshVS","vs_4_0",blob)||FAILED(device->CreateVertexShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&meshVS))) return false;
                const D3D11_INPUT_ELEMENT_DESC elems[]={
                    {"POSITION",0,DXGI_FORMAT_R32G32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
                    {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,8,D3D11_INPUT_PER_VERTEX_DATA,0},
                    {"TEXCOORD",1,DXGI_FORMAT_R32_FLOAT,0,16,D3D11_INPUT_PER_VERTEX_DATA,0}};
                if(FAILED(device->CreateInputLayout(elems,UINT(std::size(elems)),blob->GetBufferPointer(),blob->GetBufferSize(),&layout))) return false;
                blob.Reset();
                if(!Compile("ScreenVS","vs_4_0",blob)||FAILED(device->CreateVertexShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&screenVS))) return false;
                if(!PS("PaperPS",paperPS)||!PS("MaskPS",maskPS)||!PS("ResolvePS",resolvePS)||
                   !PS("FlatPS",flatPS)||!PS("FlatShadowPS",flatShadowPS)||!PS("BlurPS",blurPS)) return false;
                D3D11_RASTERIZER_DESC rs{};rs.FillMode=D3D11_FILL_SOLID;rs.CullMode=D3D11_CULL_NONE;rs.DepthClipEnable=TRUE;
                if(FAILED(device->CreateRasterizerState(&rs,&raster))) return false;
                D3D11_SAMPLER_DESC sd{};sd.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
                sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_BORDER;
                sd.ComparisonFunc=D3D11_COMPARISON_NEVER;sd.MaxLOD=D3D11_FLOAT32_MAX;
                if(FAILED(device->CreateSamplerState(&sd,&sampler))) return false;
                D3D11_BUFFER_DESC bd{};bd.ByteWidth=UINT(sizeof(Vertex)*PaperMesh::COLS*PaperMesh::ROWS*6);
                bd.Usage=D3D11_USAGE_DYNAMIC;bd.BindFlags=D3D11_BIND_VERTEX_BUFFER;bd.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
                if(FAILED(device->CreateBuffer(&bd,nullptr,&vertices))) return false;
                bd={};bd.ByteWidth=sizeof(Params);bd.Usage=D3D11_USAGE_DEFAULT;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
                if(FAILED(device->CreateBuffer(&bd,nullptr,&constants))) return false;
                ++counters.devices;ready=true;
                OutputDebugStringW(L"PaperMess: shared D3D11 hardware renderer active.\n");
                return true;
            }
            void ReleaseScratch()
            {
                if(ctx) { ctx->ClearState();ctx->Flush(); }
                high={};output={};maskA={};maskB={};staging.Reset();dib.Reset();capacity=0;
            }
            void Disable()
            {
                if(ctx) {ctx->ClearState();ctx->Flush();}
                for(auto &e:cache)e={};
                ReleaseScratch();
                ready=false;ctx.Reset();device.Reset();
                meshVS.Reset();screenVS.Reset();paperPS.Reset();maskPS.Reset();resolvePS.Reset();
                flatPS.Reset();flatShadowPS.Reset();blurPS.Reset();layout.Reset();raster.Reset();sampler.Reset();
                vertices.Reset();constants.Reset();
            }
            D3D11_TEXTURE2D_DESC Desc(int w,int h) const
            {
                D3D11_TEXTURE2D_DESC d{};d.Width=w;d.Height=h;d.MipLevels=1;d.ArraySize=1;
                d.Format=Format;d.SampleDesc.Count=1;d.Usage=D3D11_USAGE_DEFAULT;
                return d;
            }
            bool MakeTarget(Target &t,int n)
            {
                auto d=Desc(n,n);d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
                return SUCCEEDED(device->CreateTexture2D(&d,nullptr,&t.tex))&&
                    SUCCEEDED(device->CreateRenderTargetView(t.tex.Get(),nullptr,&t.rtv))&&
                    SUCCEEDED(device->CreateShaderResourceView(t.tex.Get(),nullptr,&t.srv));
            }
            bool Ensure(int n)
            {
                if(n<=capacity)return true;
                ReleaseScratch();
                if(!MakeTarget(high,n*2)||!MakeTarget(output,n)||!MakeTarget(maskA,n)||!MakeTarget(maskB,n))return false;
                auto d=Desc(n,n);d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                if(FAILED(device->CreateTexture2D(&d,nullptr,&staging)))return false;
                capacity=n;return true;
            }
            bool Texture(Note &note,const uint32_t *pixels,bool cacheable,bool hit,CachedTexture &temp,ID3D11ShaderResourceView *&srv)
            {
                CachedTexture *slot=&temp;
                if(cacheable)
                {
                    slot=&cache[0];
                    for(auto &e:cache)
                    {
                        if(e.owner==&note){slot=&e;break;}
                        if(!e.owner||e.used<slot->used)slot=&e;
                    }
                    if(hit&&slot->owner==&note&&slot->w==note.width&&slot->h==note.height&&slot->srv)
                    {slot->used=++clock;srv=slot->srv.Get();++counters.hits;return true;}
                }
                if(!slot->tex||slot->w!=note.width||slot->h!=note.height)
                {
                    *slot={};
                    auto d=Desc(note.width,note.height);d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
                    D3D11_SUBRESOURCE_DATA data{pixels,UINT(note.width*4),0};
                    if(FAILED(device->CreateTexture2D(&d,&data,&slot->tex))||
                       FAILED(device->CreateShaderResourceView(slot->tex.Get(),nullptr,&slot->srv)))return false;
                }
                else ctx->UpdateSubresource(slot->tex.Get(),0,nullptr,pixels,UINT(note.width*4),0);
                slot->owner=&note;slot->w=note.width;slot->h=note.height;slot->used=++clock;
                srv=slot->srv.Get();++counters.uploads;return true;
            }
            Params ParamsFor(const Note &n,int canvas) const
            {
                return {{float(canvas),float(n.width),float(n.height),float(MARGIN)},
                        {float(std::cos(n.angle)),float(std::sin(n.angle)),float(PaperMaterial::SHADOW_OFFSET_X),float(PaperMaterial::SHADOW_OFFSET_Y)},
                        {float(PaperMaterial::SHADOW_RADIUS),float(PaperMaterial::SHADOW_OPACITY),0,0}};
            }
            void Unbind()
            {
                ID3D11ShaderResourceView *empty=nullptr;
                ctx->PSSetShaderResources(0,1,&empty);
                ctx->OMSetRenderTargets(0,nullptr,nullptr);
            }
            void Setup(Target &to,int n,ID3D11PixelShader *ps,ID3D11ShaderResourceView *src,const Params &p)
            {
                Unbind();
                auto *rt=to.rtv.Get();ctx->OMSetRenderTargets(1,&rt,nullptr);
                const float zero[4]={};ctx->ClearRenderTargetView(rt,zero);
                D3D11_VIEWPORT vp{0,0,float(n),float(n),0,1};ctx->RSSetViewports(1,&vp);
                ctx->RSSetState(raster.Get());ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                ctx->PSSetShader(ps,nullptr,0);ctx->PSSetShaderResources(0,1,&src);
                auto *s=sampler.Get();ctx->PSSetSamplers(0,1,&s);
                ctx->UpdateSubresource(constants.Get(),0,nullptr,&p,0,0);
                auto *cb=constants.Get();ctx->PSSetConstantBuffers(0,1,&cb);
            }
            void Screen(Target &to,int n,ID3D11PixelShader *ps,ID3D11ShaderResourceView *src,const Params &p)
            {
                Setup(to,n,ps,src,p);
                ctx->IASetInputLayout(nullptr);
                ctx->VSSetShader(screenVS.Get(),nullptr,0);ctx->Draw(3,0);Unbind();
            }
            bool Mesh(Target &to,int n,int canvas,const PaperMesh::Mesh &mesh,bool shadow,
                      ID3D11ShaderResourceView *src,const Params &p)
            {
                D3D11_MAPPED_SUBRESOURCE map{};
                if(FAILED(ctx->Map(vertices.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&map)))return false;
                auto *dst=static_cast<Vertex*>(map.pData);UINT count=0;
                for(const auto &t:mesh.triangles)
                    for(int i:{t.a,t.b,t.c})
                    {
                        const auto &v=mesh.vertices[i];auto xy=shadow?v.shadow:v.screen;
                        dst[count++]={float((xy.x+.5)*2/canvas-1),float(1-(xy.y+.5)*2/canvas),float(v.u),float(v.v),float(v.light)};
                    }
                ctx->Unmap(vertices.Get(),0);
                Setup(to,n,shadow?maskPS.Get():paperPS.Get(),src,p);
                ctx->IASetInputLayout(layout.Get());auto *vb=vertices.Get();UINT stride=sizeof(Vertex),offset=0;
                ctx->IASetVertexBuffers(0,1,&vb,&stride,&offset);ctx->VSSetShader(meshVS.Get(),nullptr,0);
                ctx->Draw(count,0);Unbind();return true;
            }
            template<class Read> bool Frame(Note &note,const uint32_t *pixels,int n,bool cacheable,bool hit,bool reuseShadow,Read &&read)
            {
                if(!Ensure(n))return false;
                CachedTexture temp;ID3D11ShaderResourceView *src=nullptr;
                if(!Texture(note,pixels,cacheable,hit,temp,src))return false;
                const auto p=ParamsFor(note,n);
                const bool curved=PaperBending::Curved(note.bending);
                PaperMesh::Mesh mesh;
                if(curved)
                {
                    mesh=PaperMesh::Build(note.width,note.height,MARGIN,note.bending,note.angle,n);
                    if(!Mesh(high,n*2,n,mesh,false,src,p))return false;
                    Screen(output,n,resolvePS.Get(),high.srv.Get(),p);
                }
                else Screen(output,n,flatPS.Get(),src,p);
                if(!read(false))return false;
                if(!reuseShadow)
                {
                    if(curved)
                    {
                        if(!Mesh(maskA,n,n,mesh,true,nullptr,p))return false;
                        auto b=p;b.shade[1]=1;b.shade[2]=1;b.shade[3]=0;
                        Screen(maskB,n,blurPS.Get(),maskA.srv.Get(),b);
                        b.shade[2]=0;b.shade[3]=1;
                        Screen(maskA,n,blurPS.Get(),maskB.srv.Get(),b);
                        b.shade[2]=1;b.shade[3]=0;
                        Screen(maskB,n,blurPS.Get(),maskA.srv.Get(),b);
                        b.shade[1]=float(PaperMaterial::SHADOW_OPACITY);b.shade[2]=0;b.shade[3]=1;
                        Screen(output,n,blurPS.Get(),maskB.srv.Get(),b);
                    }
                    else Screen(output,n,flatShadowPS.Get(),nullptr,p);
                    if(!read(true))return false;
                }
                ++counters.frames;return true;
            }
            bool Read(int n,void *dest,size_t stride)
            {
                D3D11_BOX box{0,0,0,UINT(n),UINT(n),1};
                ctx->CopySubresourceRegion(staging.Get(),0,0,0,0,output.tex.Get(),0,&box);
                D3D11_MAPPED_SUBRESOURCE map{};
                if(FAILED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&map)))return false;
                for(int y=0;y<n;++y)std::memcpy(static_cast<char*>(dest)+y*stride,
                         static_cast<const char*>(map.pData)+size_t(y)*map.RowPitch,size_t(n)*4);
                ctx->Unmap(staging.Get(),0);return true;
            }
        };
        Renderer renderer;
        bool Fail()
        {
            ++counters.failures;
            if(renderer.device)
            {
                const HRESULT reason=renderer.device->GetDeviceRemovedReason();
                wchar_t msg[96];swprintf(msg,96,L"GPU renderer disabled; device removed reason=0x%08lX",static_cast<unsigned long>(reason));
                Log(msg);
            }
            renderer.Disable();
            OutputDebugStringW(L"PaperMess: GPU unavailable; continuing with CPU renderer.\n");
            return false;
        }
    }
    Stats GetStats()
    {
        auto s=counters;
        for(const auto &e:renderer.cache) if(e.owner)++s.textures;
        return s;
    }
    bool Available()
    {
        if(!enabled)return false;
        if(renderer.attempted)return renderer.ready;
        return renderer.Init()||Fail();
    }
    bool Present(Note &note,HDC screen,const uint32_t *pixels,int n,POINT *destination,
                 bool cacheable,bool textureHit,bool reuseShadow)
    {
        if(!Available())return false;
        SlowFrameWatch watch(n);
        if(!renderer.Frame(note,pixels,n,cacheable,textureHit,reuseShadow,[&](bool shadow)
        {
            if(!renderer.dib.Ensure(screen,n))return false;
            GdiFlush();
            if(!renderer.Read(n,renderer.dib.bits,size_t(renderer.dib.capacity)*4))return false;
            SIZE size{n,n}; POINT origin{};
            BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
            return UpdateLayeredWindow(shadow?note.shadow:note.hwnd,screen,destination,&size,
                    renderer.dib.dc,&origin,0,&blend,ULW_ALPHA)!=FALSE;
        })) return Fail();
        if(!reuseShadow)note.shadowReady=true;
        return true;
    }
    bool Capture(Note &note,const uint32_t *pixels,int n,bool hit,std::vector<uint32_t> &paper,std::vector<uint32_t> &shadow)
    {
        if(!Available())return false;
        if(!renderer.Frame(note,pixels,n,true,hit,false,[&](bool shade)
        {
            auto &out=shade?shadow:paper;out.resize(size_t(n)*n);
            return renderer.Read(n,out.data(),size_t(n)*4);
        }))return Fail();
        return true;
    }
    void Forget(const Note *note)
    {
        for(auto &e:renderer.cache)if(e.owner==note)e={};
        if(GetStats().textures==0&&renderer.ready)renderer.ReleaseScratch();
    }
    void Shutdown(){renderer.Disable();}
}
