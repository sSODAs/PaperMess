#include "ui/AcrylicMenu.h"
#include "ui/AcrylicSurface.h"
#include "ui/ModernPanel.h"

namespace AcrylicMenu
{
    struct Item
    {
        std::wstring text;
        UINT id=0;
        HMENU child=nullptr;
        bool separator=false,checked=false,disabled=false;
    };
    inline std::vector<Item> Read(HMENU menu)
    {
        std::vector<Item> items;
        for(int i=0;i<GetMenuItemCount(menu);++i)
        {
            wchar_t buf[512]{};
            MENUITEMINFOW info{sizeof(info)};
            info.fMask=MIIM_FTYPE|MIIM_STATE|MIIM_ID|MIIM_SUBMENU|MIIM_STRING;
            info.dwTypeData=buf;info.cch=DWORD(std::size(buf));
            if(!GetMenuItemInfoW(menu,i,TRUE,&info))continue;
            items.push_back({buf,info.wID,info.hSubMenu,(info.fType&MFT_SEPARATOR)!=0,
                             (info.fState&MFS_CHECKED)!=0,(info.fState&MFS_DISABLED)!=0});
        }
        return items;
    }
    // Windows outline symbols; keep command IDs and menu state independent.
    inline wchar_t IconFor(const Item &item)
    {
        const auto &s=item.text;
        if(s==L"Replace Image...") return 0xEB9F;
        if(s==L"Reset Placement" || s==L"Refresh") return 0xE72C;
        if(s==L"Bring to front") return 0xE74A;
        if(s==L"Send to back") return 0xE74B;
        if(s==L"Remove Image" || s==L"Delete note" || s==L"Delete folder") return 0xE74D;
        if(s==L"Store note") return 0xE7B8;
        if(s==L"Show note" || s==L"Show all notes") return 0xE890;
        if(s==L"Hide all notes") return 0xED1A;
        if(s==L"Move to") return 0xE8DE;
        if(s==L"Float above apps") return 0xE718;
        if(s==L"Attach to desktop") return 0xE7F4;
        if(s==L"Rename note" || s==L"Rename folder") return 0xE8AC;
        if(s==L"Duplicate") return 0xE8C8;
        if(s==L"New note" || s==L"New note in folder") return 0xE7C3;
        if(s==L"New folder") return 0xE8F4;
        if(s==L"Sort by") return 0xE8CB;
        if(s==L"Name") return 0xE8D2;
        if(s==L"Date modified") return 0xE787;
        if(s==L"Type") return 0xE8A5;
        if(s==L"Size") return 0xE740;
        if(s==L"Color") return 0xE790;
        if(s==L"Ascending") return 0xE74A;
        if(s==L"Descending") return 0xE74B;
        if(item.id>=3200 && item.id<3400)
            return item.id==3200 ? 0xE8A5 : 0xE8B7; // Unfiled document / folder
        return 0xE8D2; // font choices and future commands
    }
    constexpr int Pad=6, Row=32, Sep=9, ScrollBand=14;
    inline int Height(const Item &i){return i.separator?Sep:Row;}
    struct Popup
    {
        HWND hwnd=nullptr;
        std::vector<Item> items;
        int width=196,height=0,top=0,selected=-1,parentRow=-1;
        bool scrolling=false;
        ~Popup(){if(hwnd&&IsWindow(hwnd))DestroyWindow(hwnd);}
        int ViewFirst()const{return Pad+(scrolling?ScrollBand:0);}
        int ViewLast()const{return height-Pad-(scrolling?ScrollBand:0);}
        int End()const
        {
            int y=ViewFirst(),i=top;
            for(;i<int(items.size())&&y+Height(items[i])<=ViewLast();++i)y+=Height(items[i]);
            return i;
        }
        int Y(int row)const
        {
            if(row<top||row>=End())return -1;
            int y=ViewFirst();for(int i=top;i<row;++i)y+=Height(items[i]);return y;
        }
        int Hit(POINT p)const
        {
            if(p.x<Pad||p.x>=width-Pad||p.y<ViewFirst()||p.y>=ViewLast())return -1;
            for(int i=top;i<End();++i)
            {
                const int y=Y(i);
                if(p.y>=y&&p.y<y+Height(items[i]))
                    return items[i].separator||items[i].disabled?-1:i;
            }
            return -1;
        }
        void Paint(Gdiplus::Graphics &g)
        {
            using namespace Gdiplus;
            using ModernPanel::C;using ModernPanel::Round;using ModernPanel::Label;
            const bool glass=AcrylicSurface::Active(hwnd);
            g.Clear(glass?Color(0,0,0,0):C(0xF7F7F7));
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
            Round(g,.5f,.5f,float(width-1),float(height-1),10,
                  AcrylicSurface::NoFill,0xD4D4D4);
            for(int i=top;i<End();++i)
            {
                const auto &item=items[i];const int y=Y(i);
                if(item.separator)
                {
                    Pen line(Color(90,120,120,120),1.f);
                    g.DrawLine(&line,12,y+Sep/2,width-12,y+Sep/2);continue;
                }
                if(i==selected)
                    Round(g,float(Pad),float(y),float(width-2*Pad),float(Row),6,0xE5E5E5);
                const DWORD color=item.disabled?0x999999:0x242424;
                Label(g,item.text,38,y,width-76,Row,14,color);
                Pen pen(C(color),1.45f);pen.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
                FontFamily symbols(L"Segoe MDL2 Assets");
                Font glyphFont(&symbols,16.f,FontStyleRegular,UnitPixel);
                SolidBrush ink(C(color));
                StringFormat centered;
                centered.SetAlignment(StringAlignmentCenter);
                centered.SetLineAlignment(StringAlignmentCenter);
                const wchar_t glyph=IconFor(item);
                if(item.id>3200 && item.id<3400)
                {
                    const int cy=y+8;
                    Point outline[]={{14,cy+2},{20,cy+2},{23,cy+5},{30,cy+5},{30,cy+16},{14,cy+16},{14,cy+2}};
                    g.DrawLines(&pen,outline,7);
                }
                else if(symbols.GetLastStatus()==Ok && glyphFont.GetLastStatus()==Ok)
                    g.DrawString(&glyph,1,&glyphFont,RectF(10.f,float(y),24.f,float(Row)),&centered,&ink);
                else
                    g.DrawRectangle(&pen,16,y+10,12,12);
                if(item.checked)
                {
                    const int x=width-(item.child?36:22);
                    g.DrawLine(&pen,x-5,y+16,x-1,y+20);g.DrawLine(&pen,x-1,y+20,x+6,y+12);
                }
                if(item.child)
                {
                    g.DrawLine(&pen,width-19,y+11,width-14,y+16);
                    g.DrawLine(&pen,width-14,y+16,width-19,y+21);
                }
            }
            if(scrolling)
            {
                Pen pen(C(0x777777),1.3f);
                if(top>0){g.DrawLine(&pen,width/2-4,Pad+9,width/2,Pad+5);g.DrawLine(&pen,width/2,Pad+5,width/2+4,Pad+9);}
                if(End()<int(items.size())){g.DrawLine(&pen,width/2-4,height-Pad-9,width/2,height-Pad-5);g.DrawLine(&pen,width/2,height-Pad-5,width/2+4,height-Pad-9);}
            }
        }
        void Repaint(){if(hwnd){InvalidateRect(hwnd,nullptr,FALSE);UpdateWindow(hwnd);}}
        void Select(int row)
        {
            if(row==selected)return;
            selected=row;Repaint();
        }
        bool Selectable(int i)const{return i>=0&&i<int(items.size())&&!items[i].separator&&!items[i].disabled;}
        void Reveal(int row)
        {
            if(row<top)top=row;
            while(row>=End()&&top<row)++top;
            Repaint();
        }
        void Step(int delta)
        {
            if(items.empty())return;
            int i=selected;
            if(i<0)i=delta>0?-1:0;
            for(size_t k=0;k<items.size();++k)
            {
                i=(i+delta+int(items.size()))%int(items.size());
                if(Selectable(i)){selected=i;Reveal(i);return;}
            }
        }
        void Scroll(int delta)
        {
            if(!scrolling)return;
            if(delta<0)top=std::max(0,top-1);
            else if(End()<int(items.size()))++top;
            if(Y(selected)<0)selected=-1;
            Repaint();
        }
        static LRESULT CALLBACK Proc(HWND h,UINT msg,WPARAM w,LPARAM l)
        {
            if(msg==WM_NCCREATE)
            {
                auto *self=static_cast<Popup*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
                self->hwnd=h;
                SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
            }
            auto *self=reinterpret_cast<Popup*>(GetWindowLongPtrW(h,GWLP_USERDATA));
            if(msg==WM_ERASEBKGND)return 1;
            if(msg==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
            if(msg==WM_PAINT&&self)
            {
                PAINTSTRUCT ps{};auto dc=BeginPaint(h,&ps);
                AcrylicSurface::Paint(dc,self->width,self->height,[&](auto &g){self->Paint(g);});
                EndPaint(h,&ps);return 0;
            }
            if(msg==WM_NCDESTROY&&self)
            {
                AcrylicSurface::Clear(h);self->hwnd=nullptr;
                SetWindowLongPtrW(h,GWLP_USERDATA,0);
            }
            return DefWindowProcW(h,msg,w,l);
        }
        bool Open(HWND owner,HMENU menu,POINT anchor,RECT parent={},int row=-1)
        {
            items=Read(menu);if(items.empty())return false;parentRow=row;
            constexpr wchar_t name[]=L"PaperMessAcrylicMenu";
            WNDCLASSW wc{};wc.lpfnWndProc=Proc;wc.hInstance=g_instance;wc.lpszClassName=name;
            wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
            if(!RegisterClassW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
            MONITORINFO mi{sizeof(mi)};
            if(!GetMonitorInfoW(MonitorFromPoint(anchor,MONITOR_DEFAULTTONEAREST),&mi))return false;
            auto work=mi.rcWork;
            HDC dc=GetDC(owner);
            if(dc)
            {
                HFONT font=CreateFontW(-14,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                                       OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Segoe UI");
                HGDIOBJ old=font?SelectObject(dc,font):nullptr;
                for(const auto &item:items){SIZE size{};GetTextExtentPoint32W(dc,item.text.c_str(),int(item.text.size()),&size);width=std::max(width,int(size.cx)+80);}
                if(font){if(old&&old!=HGDI_ERROR)SelectObject(dc,old);DeleteObject(font);}ReleaseDC(owner,dc);
            }
            width=std::clamp(width,160,std::max(160,std::min(340,int(work.right-work.left))));
            height=2*Pad;for(auto &item:items)height+=Height(item);
            int maxHeight=std::max(90,int(work.bottom-work.top)-12);
            scrolling=height>maxHeight;if(scrolling)height=maxHeight;
            int x=anchor.x,y=anchor.y;
            if(row>=0&&x+width>work.right)x=parent.left-width;
            x=std::clamp(x,int(work.left),std::max(int(work.left),int(work.right)-width));
            y=std::clamp(y,int(work.top),std::max(int(work.top),int(work.bottom)-height));
            hwnd=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,name,L"PaperMess menu",WS_POPUP,
                                 x,y,width,height,owner,nullptr,g_instance,this);
            if(!hwnd)return false;
            AcrylicSurface::NoChrome(hwnd);if(AcrylicSurface::MenuGlassAllowed())AcrylicSurface::Apply(hwnd);
            HRGN clip=CreateRoundRectRgn(0,0,width+1,height+1,18,18);
            if(clip&&!SetWindowRgn(hwnd,clip,FALSE))DeleteObject(clip);
            ShowWindow(hwnd,SW_SHOWNOACTIVATE);UpdateWindow(hwnd);return true;
        }
    };

    // Test Win32 menu model and popup layout without moving the user's cursor.
    bool Test(HWND owner)
    {
        HMENU root=CreatePopupMenu(),sub=CreatePopupMenu();
        if(!root||!sub){if(root)DestroyMenu(root);if(sub)DestroyMenu(sub);return false;}
        AppendMenuW(root,MF_STRING,100,L"New note");
        AppendMenuW(root,MF_SEPARATOR,0,nullptr);
        AppendMenuW(root,MF_POPUP,reinterpret_cast<UINT_PTR>(sub),L"Sort by");
        AppendMenuW(sub,MF_STRING|MF_CHECKED,101,L"Name");
        AppendMenuW(sub,MF_STRING,102,L"Date modified");
        bool ok=false;
        {
            Popup p,q;
            RECT ownerRect{};
            GetWindowRect(owner,&ownerRect);
            POINT anchor{ownerRect.left+42,ownerRect.top+75};
            if(p.Open(owner,root,anchor))
            {
                p.Step(1);
                const bool model=p.items.size()==3&&p.selected==0&&p.Hit({32,p.Y(0)+10})==0;
                p.Step(1);RECT r{};GetWindowRect(p.hwnd,&r);
                const int y=p.Y(2);const bool submenu=p.selected==2&&p.items[2].child==sub&&
                    q.Open(owner,sub,{r.right-1,r.top+y-Pad},r,2);
                if(submenu)
                {
                    q.Step(1);
                    const bool surface=!AcrylicSurface::MenuGlassAllowed()||
                       (AcrylicSurface::Active(p.hwnd)&&AcrylicSurface::Active(q.hwnd));
                    ok=model&&surface&&q.selected==0&&q.items[0].checked&&q.items[0].id==101&&
                        q.Hit({32,q.Y(0)+10})==0;
                }
            }
        }
        DestroyMenu(root);return ok;
    }

    // Keeps HMENU as the authoritative command tree. Only the presentation
    // and modal tracking are custom; the caller still receives the command ID.
    UINT Track(HWND owner,HMENU menu,POINT point)
    {
        std::vector<std::unique_ptr<Popup>> chain;
        auto root=std::make_unique<Popup>();
        if(!root->Open(owner,menu,point))
            return TrackPopupMenuEx(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,point.x,point.y,owner,nullptr);
        HWND capture=root->hwnd;chain.push_back(std::move(root));
        SetCapture(capture);
        if(GetCapture()!=capture)
        {
            chain.clear();
            return TrackPopupMenuEx(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,point.x,point.y,owner,nullptr);
        }
        auto child=[&](size_t level,int row,bool selectFirst)
        {
            if(level>=chain.size()||!chain[level]->Selectable(row))return;
            Popup &p=*chain[level];p.Select(row);
            HMENU sub=p.items[row].child;
            if(!sub){chain.resize(level+1);return;}
            if(chain.size()>level+1&&chain[level+1]->parentRow==row)
            {
                if(selectFirst&&chain[level+1]->selected<0)chain[level+1]->Step(1);
                return;
            }
            chain.resize(level+1);
            RECT r{};GetWindowRect(p.hwnd,&r);
            const int y=p.Y(row);if(y<0)return;
            auto q=std::make_unique<Popup>();
            if(q->Open(owner,sub,POINT{r.right-1,r.top+y-Pad},r,row))
            {
                if(selectFirst)q->Step(1);
                chain.push_back(std::move(q));
            }
        };
        auto locate=[&](POINT p,POINT &local)->int
        {
            for(int i=int(chain.size())-1;i>=0;--i)
            {
                RECT r{};if(GetWindowRect(chain[i]->hwnd,&r)&&PtInRect(&r,p))
                {local={p.x-r.left,p.y-r.top};return i;}
            }
            return -1;
        };
        UINT choice=0;bool done=false;MSG msg{};
        while(!done&&IsWindow(owner)&&IsWindow(capture)&&GetCapture()==capture)
        {
            BOOL ret=GetMessageW(&msg,nullptr,0,0);
            if(ret<=0){if(ret==0)PostQuitMessage(int(msg.wParam));break;}
            if(msg.message==WM_MOUSEMOVE||msg.message==WM_LBUTTONUP||msg.message==WM_RBUTTONUP||
               msg.message==WM_LBUTTONDOWN||msg.message==WM_RBUTTONDOWN||msg.message==WM_MOUSEWHEEL)
            {
                POINT screen{},local{};GetCursorPos(&screen);int level=locate(screen,local);
                if(level<0)
                {
                    if(msg.message==WM_LBUTTONDOWN||msg.message==WM_RBUTTONDOWN)done=true;
                    continue;
                }
                auto &p=*chain[level];int row=p.Hit(local);
                if(msg.message==WM_MOUSEWHEEL)
                {
                    chain.resize(size_t(level)+1);p.Scroll(GET_WHEEL_DELTA_WPARAM(msg.wParam)>0?-1:1);continue;
                }
                if(msg.message==WM_MOUSEMOVE)
                {
                    if(row>=0)child(size_t(level),row,false);
                    continue;
                }
                if(msg.message==WM_LBUTTONUP||msg.message==WM_RBUTTONUP)
                {
                    if(row>=0)
                    {
                        if(p.items[row].child)child(size_t(level),row,true);
                        else {choice=p.items[row].id;done=true;}
                    }
                    else if(p.scrolling&&local.y<p.ViewFirst()){chain.resize(size_t(level)+1);p.Scroll(-1);}
                    else if(p.scrolling&&local.y>=p.ViewLast()){chain.resize(size_t(level)+1);p.Scroll(1);}
                }
                continue;
            }
            if(msg.message==WM_KEYDOWN||msg.message==WM_SYSKEYDOWN)
            {
                auto &p=*chain.back();const size_t level=chain.size()-1;
                switch(msg.wParam)
                {
                case VK_ESCAPE: if(level)chain.pop_back();else done=true;break;
                case VK_UP:p.Step(-1);break;
                case VK_DOWN:p.Step(1);break;
                case VK_HOME:p.selected=-1;p.Step(1);break;
                case VK_END:p.selected=0;p.Step(-1);break;
                case VK_LEFT:if(level)chain.pop_back();break;
                case VK_RIGHT:child(level,p.selected,true);break;
                case VK_SPACE:case VK_RETURN:
                    if(p.Selectable(p.selected))
                    {
                        if(p.items[p.selected].child)child(level,p.selected,true);
                        else{choice=p.items[p.selected].id;done=true;}
                    }break;
                case VK_MENU:done=true;break;
                default:break;
                }
                continue;
            }
            if(msg.message==WM_CANCELMODE||(msg.message==WM_ACTIVATEAPP&&!msg.wParam))done=true;
            TranslateMessage(&msg);DispatchMessageW(&msg);
        }
        if(GetCapture()==capture)ReleaseCapture();
        chain.clear();
        return choice;
    }
}
