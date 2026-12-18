#pragma once
#include <algorithm>
#include <cmath>

namespace ImageGeometry
{
    struct Transform
    {
        float x=0, y=0, width=0, height=0; // zero rectangle = automatic layout
        bool operator==(const Transform &) const = default;
        bool Automatic() const { return width == 0 && height == 0; }
    };
    struct Point { double x=0, y=0; };
    struct Rect { double x=0, y=0, w=0, h=0; };
    inline bool Valid(const Transform &t)
    {
        if (!std::isfinite(t.x) || !std::isfinite(t.y) || !std::isfinite(t.width) || !std::isfinite(t.height)) return false;
        if (t.Automatic()) return t.x==0 && t.y==0;
        return t.x>=0 && t.y>=0 && t.width>0 && t.height>0 &&
            t.x+t.width<=1.000001f && t.y+t.height<=1.000001f;
    }
    inline Rect Fit(Rect r, double aspect)
    {
        if (r.w<=0 || r.h<=0 || aspect<=0 || !std::isfinite(aspect)) return {};
        const double w=std::min(r.w,r.h*aspect), h=w/aspect;
        return {r.x+(r.w-w)*.5,r.y+(r.h-h)*.5,w,h};
    }
    inline Rect Resolve(const Transform &t, Rect area, Rect automatic, double aspect)
    {
        if (t.Automatic() || !Valid(t)) return Fit(automatic,aspect);
        return Fit({area.x+t.x*area.w,area.y+t.y*area.h,
            std::min(double(t.width),1.-t.x)*area.w,
            std::min(double(t.height),1.-t.y)*area.h},aspect);
    }
    inline Transform Normalize(Rect r, Rect a)
    {
        if (a.w<=0 || a.h<=0 || r.w<=0 || r.h<=0) return {};
        r.w=std::min(r.w,a.w); r.h=std::min(r.h,a.h);
        r.x=std::clamp(r.x,a.x,a.x+a.w-r.w);
        r.y=std::clamp(r.y,a.y,a.y+a.h-r.h);
        return {float((r.x-a.x)/a.w),float((r.y-a.y)/a.h),
            float(r.w/a.w),float(r.h/a.h)};
    }
    inline Rect Move(Rect r, Rect area, Point delta)
    {
        r.x=std::clamp(r.x+delta.x,area.x,std::max(area.x,area.x+area.w-r.w));
        r.y=std::clamp(r.y+delta.y,area.y,std::max(area.y,area.y+area.h-r.h));
        return r;
    }
    // Project pointer delta onto the original diagonal, preserve aspect
    // and hold the opposite corner fixed.
    inline Rect Resize(Rect r, Rect area, Point delta, bool left, bool top)
    {
        if (r.w<=0 || r.h<=0) return r;
        const double ax=left?r.x+r.w:r.x, ay=top?r.y+r.h:r.y;
        const double vx=left?-r.w:r.w, vy=top?-r.h:r.h;
        const double limit=std::max(0.,std::min(
            (left?ax-area.x:area.x+area.w-ax)/r.w,
            (top?ay-area.y:area.y+area.h-ay)/r.h));
        if (limit<=0) return r;
        const double minimum=std::min(limit, std::max(.05,12./std::max(r.w,r.h)));
        const double k=std::clamp(1.+(delta.x*vx+delta.y*vy)/(vx*vx+vy*vy),minimum,limit);
        const double w=r.w*k,h=r.h*k;
        return {left?ax-w:ax,top?ay-h:ay,w,h};
    }
}
