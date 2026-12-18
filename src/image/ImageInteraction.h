#pragma once
#include "image/ImageTexture.h"

namespace PaperImage
{
    using Grip=PaperInteraction::Grip;
    inline ImageGeometry::Point LocalPoint(const Note &n, POINT p)
    {
        RECT b{};
        if (!GetWindowRect(n.hwnd,&b)) return {};
        const double dx=p.x-(b.left+b.right-1)*.5,dy=p.y-(b.top+b.bottom-1)*.5;
        const double c=std::cos(n.angle),s=std::sin(n.angle);
        return {c*dx+s*dy+(n.width-1)*.5,
            PaperBending::UnprojectY(-s*dx+c*dy+(n.height-1)*.5,n.height,MARGIN,n.bending)};
    }
    inline Grip ImageHit(const Note &n, POINT p, bool handles)
    {
        if (!n.imagePreview) return Grip::Outside;
        const auto r=DisplayRect(n,*n.imagePreview);
        const auto q=LocalPoint(n,p);
        constexpr double edge=8.;
        auto nearCorner=[&](double x,double y){return std::abs(q.x-x)<=edge && std::abs(q.y-y)<=edge;};
        if(handles)
        {
            if(nearCorner(r.x,r.y)) return Grip::ResizeTopLeft;
            if(nearCorner(r.x+r.w,r.y)) return Grip::ResizeTopRight;
            if(nearCorner(r.x,r.y+r.h)) return Grip::ResizeBottomLeft;
            if(nearCorner(r.x+r.w,r.y+r.h)) return Grip::ResizeBottomRight;
        }
        return q.x>=r.x&&q.x<=r.x+r.w&&q.y>=r.y&&q.y<=r.y+r.h ? Grip::Move:Grip::Outside;
    }
    inline void FinishImageGesture(Note &n)
    {
        const bool changed=n.imageGestureChanged;
        n.imageGrip=Grip::Outside;
        n.imageGestureChanged=false;
        if(changed)
        {
            TouchNote(n);
            if(n.hwnd) RenderAndSync(n);
            RefreshSidebar();
        }
    }
    inline void EndImageEdit(Note &n)
    {
        if(!n.imageEditing) return;
        n.imageEditing=false;
        const bool changed=n.imageGestureChanged;
        FinishImageGesture(n);
        if(GetCapture()==n.hwnd) ReleaseCapture();
        if(!changed && n.hwnd) RenderAndSync(n);
    }
    inline void BeginImageEdit(Note &n)
    {
        if(g_clickThrough || !n.hwnd || n.imageFile.empty() || !Preview(n)) return;
        if(g_activeEditor) EndInlineEdit(*g_activeEditor);
        BringNoteToFront(n);
        SetForegroundWindow(n.hwnd);
        SetFocus(n.hwnd);
        if(GetFocus()!=n.hwnd) return;
        n.imageEditing=true;
        n.imageGrip=Grip::Outside;
        n.imageGestureChanged=false;
        RenderAndSync(n);
    }
    inline void BeginImageGesture(Note &n, POINT p)
    {
        const Grip grip=ImageHit(n,p,true);
        if(grip==Grip::Outside) { EndImageEdit(n); return; }
        n.imageGrip=grip;
        n.imageGestureStart=DisplayRect(n,*n.imagePreview);
        n.imagePointerStart=LocalPoint(n,p);
        n.imageGestureChanged=false;
        SetCapture(n.hwnd);
        if(GetCapture()!=n.hwnd) n.imageGrip=Grip::Outside;
    }
    inline void MoveImageGesture(Note &n, POINT p)
    {
        if(n.imageGrip==Grip::Outside) return;
        const auto q=LocalPoint(n,p);
        const ImageGeometry::Point d{q.x-n.imagePointerStart.x,q.y-n.imagePointerStart.y};
        if(!n.imageGestureChanged && std::hypot(d.x,d.y)<1.) return;
        auto r=n.imageGestureStart;
        if(n.imageGrip==Grip::Move) r=ImageGeometry::Move(r,Area(n),d);
        else r=ImageGeometry::Resize(r,Area(n),d,
            n.imageGrip==Grip::ResizeTopLeft||n.imageGrip==Grip::ResizeBottomLeft,
            n.imageGrip==Grip::ResizeTopLeft||n.imageGrip==Grip::ResizeTopRight);
        const auto next=ImageGeometry::Normalize(r,Area(n));
        if(ImageGeometry::Valid(next) && next!=n.imageTransform)
        {
            n.imageTransform=next;
            n.imageGestureChanged=true;
            QueueAnimationRender(n);
        }
    }
    inline void ResetImagePlacement(Note &n)
    {
        if(n.imageFile.empty()) return;
        n.imageTransform={};
        TouchNote(n);
        RenderAndSync(n);
        RefreshSidebar();
    }
}
