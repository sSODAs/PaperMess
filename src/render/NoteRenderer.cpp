#include <algorithm>
#include <execution>
#include <numeric>
#include <vector>
#include "render/NoteRenderer.h"
#include "image/ImageTexture.h"
#include "render/SharedGpuRenderer.h"
#include "render/PaperMesh.h"
#include "render/PaperMaterial.h"
#include "text/RichText.h"
#include "diagnostics/PaperBenchmark.h"
int CanvasFor(const Note &note)
{
    double diagonal = std::hypot(
        static_cast<double>(note.width),
        static_cast<double>(note.height));

    int canvas =
        static_cast<int>(std::ceil(diagonal + 96.0));

    canvas = std::max(PAPER_CANVAS, canvas);
    // Bucket canvas sizes to avoid reallocating on every resize step.
    const int bucket = note.resizing ? 128 : 64;
    canvas = ((canvas + bucket - 1) / bucket) * bucket;
    RECT current{};
    if ((note.resizing || note.bendingClock) && note.hwnd && GetWindowRect(note.hwnd, &current))
        canvas = std::max(canvas, int(current.right - current.left));

    if (canvas & 1)
        ++canvas;

    return canvas;
}

void ClampNoteSize(Note &note)
{
    note.width = std::clamp(
        note.width,
        PaperFormat::MIN_SIZE,
        PaperFormat::MAX_SIZE);

    note.height = std::clamp(
        note.height,
        PaperFormat::MIN_SIZE,
        PaperFormat::MAX_SIZE);

    if (note.width & 1)
        ++note.width;
    if (note.height & 1)
        ++note.height;
}

// --------------------------------------------------
// Shadow sync
// --------------------------------------------------

void SyncShadow(Note &note)
{
    if (g_layerPairUpdate || !note.shadow || !note.hwnd)
        return;

    if (!note.shadowReady ||
        !IsWindowVisible(note.hwnd))
    {
        if (IsWindowVisible(note.shadow))
            ShowWindow(note.shadow, SW_HIDE);
        return;
    }

    RECT bounds{};

    if (!GetWindowRect(note.hwnd, &bounds))
        return;

    RECT shadowBounds{};
    if (GetWindowRect(note.shadow, &shadowBounds) && EqualRect(&bounds, &shadowBounds) &&
        IsWindowVisible(note.shadow) && GetWindow(note.hwnd, GW_HWNDNEXT) == note.shadow &&
        ((GetWindowLongPtrW(note.hwnd, GWL_EXSTYLE) ^ GetWindowLongPtrW(note.shadow, GWL_EXSTYLE)) & WS_EX_TOPMOST) == 0)
        return;
    SetWindowPos(
        note.shadow,
        note.hwnd,
        bounds.left,
        bounds.top,
        bounds.right - bounds.left,
        bounds.bottom - bounds.top,
        SWP_NOACTIVATE |
            SWP_NOOWNERZORDER |
            SWP_SHOWWINDOW);
}

// --------------------------------------------------
// Rendering
// --------------------------------------------------

PaperTextureKey TextureKeyFor(Note &note)
{
    RichText::Sync(note);
    const bool selection = note.editing || g_formatTarget == &note;
    const auto [a, b] = RichText::Selection(note);
    return {note.width, note.height, note.colorIndex, note.horizontalAlign, note.verticalAlign,
            RichText::Default(note), note.text, note.richStyles, note.paragraphStyles,
            note.editing, selection, selection ? a : 0, selection ? b : 0,
            note.imageFile, PaperImage::Resolution(note), note.imageTransform, note.imageEditing, note.imageBehindText};
}
PaperRenderCache::ShadowKey<PaperBending::ROWS> ShadowKeyFor(const Note &note, int canvas)
{
    PaperRenderCache::ShadowKey<PaperBending::ROWS> key{};
    key.width = note.width;
    key.height = note.height;
    key.canvas = canvas;
    key.rotation = note.angle;
    key.curved = PaperBending::Curved(note.bending);
    if (key.curved)
    {
        key.pins = note.bending.pinRows;
        key.lift = note.bending.lift;
        key.angles = note.bending.angle;
    }
    return key;
}

bool BuildPaperTexture(Note &note, HDC screenDC, std::vector<uint32_t> &out, bool &richOK)
{
    const int width = note.width, height = note.height;
    HDC memoryDC = CreateCompatibleDC(screenDC);
    if (!memoryDC)
        return false;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screenDC, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap || !bits)
    {
        if (bitmap)
            DeleteObject(bitmap);
        DeleteDC(memoryDC);
        return false;
    }
    HGDIOBJ oldBitmap = SelectObject(memoryDC, bitmap);
    if (!oldBitmap || oldBitmap == HGDI_ERROR)
    {
        DeleteObject(bitmap);
        DeleteDC(memoryDC);
        return false;
    }
    auto *pixels = static_cast<uint32_t *>(bits);
    const PaperColor &paper = PALETTE[note.colorIndex];
    // The per-pixel surface shading (sin, noise, rounding) is pure, so rows can be
    // shaded on all cores. This ran single-threaded for every resize step.
    std::vector<int> rows(static_cast<size_t>(height), 0);
    std::iota(rows.begin(), rows.end(), 0);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int y)
                  { PaperMaterial::SurfaceRow(paper.body, pixels + size_t(y) * width, y, width, height, MARGIN); });
    if (!note.imageFile.empty() && note.imageBehindText)
        PaperImage::Composite(note, pixels);
    richOK = RichText::Draw(memoryDC, note, pixels);
    if (!richOK)
    {
        OutputDebugStringW(L"PaperMess: Rich text renderer failed; using plain text.\n");
        HFONT fallback = CreateFontW(-note.fontSize, 0, 0, 0, note.fontWeight,
                                     FALSE, note.fontDecoration == 1, note.fontDecoration == 2, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                     ANTIALIASED_QUALITY, DEFAULT_PITCH, PaperFormat::FONTS[note.fontIndex]);
        HGDIOBJ oldFont = fallback ? SelectObject(memoryDC, fallback) : nullptr;
        SetBkMode(memoryDC, TRANSPARENT);
        SetTextColor(memoryDC, note.inkColor);
        RECT textRect = RichText::TextRect(note);
        DrawTextW(memoryDC, note.text.c_str(), -1, &textRect, DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
        if (fallback)
        {
            if (oldFont && oldFont != HGDI_ERROR)
                SelectObject(memoryDC, oldFont);
            DeleteObject(fallback);
        }
    }
    GdiFlush();
    if (!note.imageFile.empty() && !note.imageBehindText)
        PaperImage::Composite(note, pixels);
    if (note.imageEditing)
        PaperImage::DrawEditor(note, pixels);
    // Clear the margin and force the paper opaque; branch-free inner loop.
    for (int y = 0; y < height; ++y)
    {
        uint32_t *row = pixels + size_t(y) * width;
        if (y < MARGIN || y >= height - MARGIN)
        {
            std::fill(row, row + width, 0u);
            continue;
        }
        std::fill(row, row + MARGIN, 0u);
        for (int x = MARGIN; x < width - MARGIN; ++x)
            row[x] |= 0xFF000000u;
        std::fill(row + width - MARGIN, row + width, 0u);
    }
    // Release GDI objects even if allocation throws.
    try
    {
        out.assign(pixels, pixels + size_t(width) * height);
    }
    catch (...)
    {
        SelectObject(memoryDC, oldBitmap);
        DeleteObject(bitmap);
        DeleteDC(memoryDC);
        throw;
    }
    SelectObject(memoryDC, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(memoryDC);
    return true;
}

bool RenderNote(Note &note)
{
    ForgetPendingRender(note);
    PaperBenchmark::Scope perf(PaperBenchmark::Kind::Render);
    ClampNoteSize(note);
    const int width = note.width, height = note.height, canvas = CanvasFor(note);
    RECT bounds{};
    if (!GetWindowRect(note.hwnd, &bounds))
        return false;
    POINT destination{(bounds.left + bounds.right - canvas) / 2, (bounds.top + bounds.bottom - canvas) / 2};
    HDC screenDC = GetDC(nullptr);
    if (!screenDC)
        return false;
    struct ReleaseScreen
    {
        HDC dc;
        ~ReleaseScreen() { ReleaseDC(nullptr, dc); }
    } release{screenDC};
    std::vector<uint32_t> scratch;
    auto key = TextureKeyFor(note);
    const auto *texture = g_renderCacheEnabled ? g_textureCache.Find(&note, key) : nullptr;
    const bool textureHit = texture != nullptr;
    if (texture)
    {
        if (PaperBenchmark::enabled)
            ++PaperBenchmark::textureHits;
    }
    else
    {
        if (PaperBenchmark::enabled)
            ++PaperBenchmark::textureMisses;
        bool richOK = false;
        if (!BuildPaperTexture(note, screenDC, scratch, richOK))
            return false;
        if (g_renderCacheEnabled && richOK)
            texture = &g_textureCache.Store(&note, std::move(key), std::move(scratch));
        else
            texture = &scratch; // Never cache a transient DirectWrite failure.
    }
    const auto shadowKey = ShadowKeyFor(note, canvas);
    const bool reuse = g_renderCacheEnabled && note.shadowReady && note.shadowStamp && *note.shadowStamp == shadowKey;
    if (PaperBenchmark::enabled)
    {
        if (reuse)
            ++PaperBenchmark::shadowHits;
        else
            ++PaperBenchmark::shadowMisses;
    }

    const bool preview = shadowKey.curved && note.bendingClock != 0 && !note.editing && width * height >= 360 * 360;

    // Full 4-sample paper coverage on GPU even while animating. The existing
    // CPU preview path remains the safety net if no hardware device is available.
    const bool gpu = SharedGpu::Present(note, screenDC, texture->data(), canvas, &destination,
                                        texture != &scratch, textureHit, reuse);

    bool result = gpu;

    if (!gpu)
    {
        if (!SharedGpu::PrepareCpuShadow(note))
        {
            note.shadowStamp.reset();
            return false;
        }

        const bool cpuReuse = reuse && note.shadowReady;

        if (shadowKey.curved)
            result = PaperMesh::Present(note.hwnd, note.shadow, screenDC, texture->data(), width, height, MARGIN,
                                        note.bending, note.angle, canvas, &destination, note.shadowReady, cpuReuse, !preview);
        else
        {
            result = PaperRotation::Present(note.hwnd, screenDC, texture->data(), width, height, note.angle, canvas, &destination);
            if (result && !cpuReuse)
                note.shadowReady = PaperMaterial::RenderShadow(note.shadow, screenDC, width, height, MARGIN, note.angle, canvas, &destination);
        }
    }
    if (result)
    {
        note.previewFrame = preview && !gpu;
        if (note.shadowReady)
            note.shadowStamp = shadowKey;
        else
            note.shadowStamp.reset();
        SyncShadow(note);
    }
    else
        note.shadowStamp.reset();
    return result;
}

void RenderAndSync(Note &note)
{
    RenderNote(note);
}
