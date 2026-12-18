#pragma once
#include "image/ImageAttachment.h"
#include "app/AppContext.h"
#include "workspace/PaperPersistence.h"

// D3D11 already uploads the composed note pixels. No extra GPU texture.
namespace PaperImage
{
    inline fs::path Directory()
    {
        auto dir = PaperPersistence::Directory();
        if (dir.empty()) throw std::runtime_error("Workspace location unavailable");
        return dir / L"images";
    }

    inline unsigned Resolution(const Note &n)
    {
        if (n.imageFile.empty()) return 0;
        if (n.resizing)
            return n.imagePreviewResolution ? n.imagePreviewResolution : 512u;
        return std::max(n.width, n.height) > 512 ? 1024u : 512u;
    }

    inline void ResetPreview(Note &n)
    {
        n.imagePreview.reset();
        n.imagePreviewResolution = 0;
    }

    inline const ImageData* Preview(Note &n)
    {
        if (n.imageFile.empty()) return nullptr;
        const auto resolution = Resolution(n);
        if (n.imagePreviewResolution != resolution)
        {
            // Remember failed attempts too: missing assets must not cause
            // repeated I/O during animation.
            n.imagePreviewResolution = resolution;
            try
            {
                n.imagePreview = std::make_shared<ImageData>(
                    Load(Directory() / n.imageFile, resolution));
            }
            catch (...)
            {
                // Retain an older preview if resizing to a larger one fails.
                OutputDebugStringW(L"PaperMess: image preview unavailable.\n");
            }
        }
        return n.imagePreview.get();
    }

    inline ImageGeometry::Rect Area(const Note &n)
    {
        const int pad=MARGIN+18;
        return {double(pad),double(pad),double(n.width-2*pad),double(n.height-2*pad)};
    }
    inline ImageGeometry::Rect DisplayRect(const Note &n, const ImageData &im)
    {
        const RECT r=NoteImageRect(n);
        const ImageGeometry::Rect automatic{double(r.left),double(r.top),
            double(r.right-r.left),double(r.bottom-r.top)};
        return ImageGeometry::Resolve(n.imageTransform,Area(n),automatic,
            double(im.width)/std::max(1u,im.height));
    }
    inline RECT PixelRect(const Note &n, const ImageData &im)
    {
        const auto r=DisplayRect(n,im);
        const auto a=Area(n);
        const int left=std::clamp(int(std::lround(r.x)),int(a.x),int(a.x+a.w)-1);
        const int top=std::clamp(int(std::lround(r.y)),int(a.y),int(a.y+a.h)-1);
        return {left,top,std::clamp(int(std::lround(r.x+r.w)),left+1,int(a.x+a.w)),
            std::clamp(int(std::lround(r.y+r.h)),top+1,int(a.y+a.h))};
    }
    // Decorations are baked into the *transient* paper texture, so they
    // follow the same bending/rotation, and never enter the workspace asset.
    inline void DrawEditor(Note &n, uint32_t *pixels)
    {
        if (!n.imageEditing || !n.imagePreview) return;
        RECT r=PixelRect(n,*n.imagePreview);
        auto fill=[&](int l,int t,int rr,int bb,uint32_t color)
        {
            for(int y=std::max(t,MARGIN);y<std::min(bb,n.height-MARGIN);++y)
                for(int x=std::max(l,MARGIN);x<std::min(rr,n.width-MARGIN);++x)
                    pixels[size_t(y)*n.width+x]=color;
        };
        constexpr uint32_t blue=0xFF2878DAu, white=0xFFFFFFFFu;
        fill(r.left,r.top,r.right,r.top+1,blue);
        fill(r.left,r.bottom-1,r.right,r.bottom,blue);
        fill(r.left,r.top,r.left+1,r.bottom,blue);
        fill(r.right-1,r.top,r.right,r.bottom,blue);
        for(int x:{r.left,r.right-1}) for(int y:{r.top,r.bottom-1})
        {
            fill(x-4,y-4,x+5,y+5,blue);
            fill(x-2,y-2,x+3,y+3,white);
        }
    }

    // Source RGBA, destination opaque BGRA (0xAARRGGBB).
    // Blend the four adjacent samples against the paper color before interpolation.
    inline void Composite(Note &n, uint32_t *pixels)
    {
        const auto *im = Preview(n);
        if (!im || !im->width || !im->height || im->pixels.empty()) return;
        const RECT r=PixelRect(n,*im);
        const int w=r.right-r.left,h=r.bottom-r.top,left=r.left,top=r.top;
        for (int y=0; y<h; ++y)
        {
            const float sy = std::clamp((y+.5f)*im->height/h-.5f, 0.f, float(im->height-1));
            const unsigned y0 = unsigned(sy), y1 = std::min(y0+1, im->height-1);
            const float dy = sy-y0;
            for (int x=0; x<w; ++x)
            {
                const float sx = std::clamp((x+.5f)*im->width/w-.5f, 0.f, float(im->width-1));
                const unsigned x0 = unsigned(sx), x1 = std::min(x0+1, im->width-1);
                const float dx = sx-x0;
                auto &dst = pixels[size_t(top+y)*n.width+left+x];
                uint32_t result = 0xFF000000u;
                for (unsigned c=0; c<3; ++c)
                {
                    const unsigned shift = (2-c)*8;
                    const float bg = float((dst >> shift)&255u);
                    auto sample = [&](unsigned xx, unsigned yy)
                    {
                        const auto *p = &im->pixels[(size_t(yy)*im->width+xx)*4];
                        const float a = p[3]/255.f;
                        return p[c]*a + bg*(1-a);
                    };
                    const float a = sample(x0,y0)*(1-dx)+sample(x1,y0)*dx;
                    const float b = sample(x0,y1)*(1-dx)+sample(x1,y1)*dx;
                    result |= uint32_t(std::clamp(std::lround(a*(1-dy)+b*dy),0L,255L)) << shift;
                }
                dst = result;
            }
        }
    }
}
