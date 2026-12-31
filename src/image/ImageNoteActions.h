#pragma once
#include "image/ImageInteraction.h"
#include "text/RichText.h"
#include <commdlg.h>
#include "ui/AcrylicMenu.h"

namespace PaperImage
{
    inline void Alert(HWND owner)
    {
        MessageBoxW(owner, L"Could not add this image.", L"PaperMess", MB_OK|MB_ICONWARNING);
    }

    inline void Changed(Note &n)
    {
        TouchNote(n);
        if (n.hwnd) RenderAndSync(n);
        RefreshSidebar();
    }

    // An imported original remains on disk even if the note is later
    // removed; workspace.backup.pmws may still reference it.
    inline void Commit(Note &n, const fs::path &path)
    {
        const auto resolution = std::max(n.width, n.height)>512 ? 1024u : 512u;
        auto image = std::make_shared<ImageData>(Load(path,resolution));
        const auto filename = path.filename().wstring();
        const bool replace=!n.imageFile.empty();
        n.imageFile = filename;
        if (!replace) { n.imageTransform={}; n.imageBehindText=false; }
        n.imagePreview = std::move(image);
        n.imagePreviewResolution = resolution;
    }

    inline void AddFile(Note &n, const fs::path &source)
    {
        fs::path path;
        try { path = ImportFile(source,Directory()); Commit(n,path); }
        catch (...)
        {
            std::error_code ec;
            if (!path.empty()) fs::remove(path,ec);
            Alert(n.hwnd);
            return;
        }
        Changed(n);
    }

    inline bool HasClipboardImage()
    {
        const UINT png = RegisterClipboardFormatW(L"PNG");
        return (png && IsClipboardFormatAvailable(png)) ||
            IsClipboardFormatAvailable(CF_BITMAP);
    }

    inline void Paste(Note &n)
    {
        fs::path path;
        try
        {
            path = ImportClipboard(n.hwnd,Directory());
            if (path.empty()) { Alert(n.hwnd); return; }
            Commit(n,path);
        }
        catch (...)
        {
            std::error_code ec;
            if (!path.empty()) fs::remove(path,ec);
            Alert(n.hwnd);
            return;
        }
        Changed(n);
    }

    inline void PickFile(Note &n)
    {
        std::vector<wchar_t> filename(32768);
        OPENFILENAMEW ofn{};
        ofn.lStructSize=sizeof(ofn);
        ofn.hwndOwner=n.hwnd;
        ofn.lpstrFilter=L"Images\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.webp;*.heic\0All files\0*.*\0";
        ofn.lpstrFile=filename.data();
        ofn.nMaxFile=DWORD(filename.size());
        ofn.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
        Note *target=&n;
        if (GetOpenFileNameW(&ofn) && IsLiveNote(target))
            AddFile(*target,filename.data());
    }

    inline void Remove(Note &n)
    {
        EndImageEdit(n);
        n.imageFile.clear();
        n.imageTransform={};
        ResetPreview(n);
        Changed(n);
    }

    // The attached image owns its context actions, not Note Settings.
    inline void ShowImageContextMenu(Note &n, POINT screen)
    {
        if (n.imageFile.empty() || !n.hwnd) return;
        HMENU menu = CreatePopupMenu();
        if (!menu) return;
        AppendMenuW(menu, MF_STRING, 1, L"Replace Image...");
        AppendMenuW(menu, MF_STRING, 2, L"Reset Placement");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (!n.imageBehindText ? MF_CHECKED : 0), 4, L"Bring to front");
        AppendMenuW(menu, MF_STRING | (n.imageBehindText ? MF_CHECKED : 0), 5, L"Send to back");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, 3, L"Remove Image");
        const bool selected = n.imageEditing;
        Note *target = &n;
        const UINT choice = AcrylicMenu::Track(n.hwnd, menu, screen);
        DestroyMenu(menu);
        if (!IsLiveNote(target) || !target->hwnd || target->imageFile.empty()) return;
        switch (choice)
        {
        case 1: PickFile(*target); break;
        case 2: ResetImagePlacement(*target); break;
        case 3: Remove(*target); return;
        case 4: case 5:
            if (target->imageBehindText != (choice == 5)) {
                RichText::Remember(*target);
                target->imageBehindText = choice == 5;
                Changed(*target);
            }
            break;
        default: break;
        }
        // Native dialog/focus changes may deselect the image. Preserve an
        // existing selection, but don't enter edit mode on a normal right-click.
        if (selected && IsLiveNote(target) && target->hwnd && !target->imageEditing)
            BeginImageEdit(*target);
    }
}
