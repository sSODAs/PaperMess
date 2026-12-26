#pragma once
#include "app/AppContext.h"
#include <dwrite.h>
#include <d2d1.h>
#include <wrl/client.h>
#include <optional>
#include <cstring>
#include <utility>

namespace RichText
{
    using Microsoft::WRL::ComPtr;
    inline ComPtr<IDWriteFactory> writer;
    inline ComPtr<ID2D1Factory> drawing;
    inline bool Init()
    {
        if (!writer && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                                                  __uuidof(IDWriteFactory), reinterpret_cast<IUnknown **>(writer.GetAddressOf()))))
            return false;
        if (!drawing && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                                 drawing.GetAddressOf())))
            return false;
        return true;
    }
    inline NoteStyle Default(const Note &n) { return {n.fontSize, n.fontIndex, n.inkColor, n.fontWeight, n.fontDecoration}; }
    inline NoteStyle At(const Note &n, size_t i) { return i < n.richStyles.size() ? n.richStyles[i] : Default(n); }
    inline int AlignAt(const Note &n, size_t i) { return i < n.paragraphStyles.size() ? n.paragraphStyles[i] : n.horizontalAlign; }
    inline void Sync(Note &n)
    {
        n.richStyles.resize(n.text.size(), Default(n));
        n.paragraphStyles.resize(n.text.size() + 1, n.horizontalAlign);
        n.caret = std::min(n.caret, n.text.size());
        n.anchor = std::min(n.anchor, n.text.size());
    }
    inline std::pair<size_t, size_t> Selection(const Note &n)
    {
        return {std::min({n.anchor, n.caret, n.text.size()}), std::min(std::max(n.anchor, n.caret), n.text.size())};
    }
    inline bool HasSelection(const Note &n)
    {
        auto [a, b] = Selection(n);
        return a != b;
    }
    inline void Collapse(Note &n) { n.anchor = n.caret = std::min(n.caret, n.text.size()); }
    inline size_t Previous(const Note &n, size_t p)
    {
        if (!p)
            return 0;
        --p;
        if (p && n.text[p] >= 0xDC00 && n.text[p] <= 0xDFFF && n.text[p - 1] >= 0xD800 && n.text[p - 1] <= 0xDBFF)
            --p;
        return p;
    }
    inline size_t Next(const Note &n, size_t p)
    {
        if (p >= n.text.size())
            return n.text.size();
        if (p + 1 < n.text.size() && n.text[p] >= 0xD800 && n.text[p] <= 0xDBFF && n.text[p + 1] >= 0xDC00 && n.text[p + 1] <= 0xDFFF)
            return p + 2;
        return p + 1;
    }
    inline void Replace(Note &n, std::wstring value)
    {
        Sync(n);
        auto [a, b] = Selection(n);
        size_t room = MAX_NOTE_LENGTH - (n.text.size() - (b - a));
        if (value.size() > room)
        {
            value.resize(room);
            if (!value.empty() && value.back() >= 0xD800 && value.back() <= 0xDBFF)
                value.pop_back();
        }
        if (a == b && value.empty()) return;
        NoteStyle style = n.typingStyle && a == b ? *n.typingStyle : (a < b ? At(n, a) : (a ? At(n, a - 1) : Default(n)));
        n.preferredCaretX.reset();
        TouchNote(n);
        int align = AlignAt(n, a);
        n.text.replace(a, b - a, value);
        n.richStyles.erase(n.richStyles.begin() + a, n.richStyles.begin() + b);
        n.richStyles.insert(n.richStyles.begin() + a, value.size(), style);
        n.paragraphStyles.erase(n.paragraphStyles.begin() + a, n.paragraphStyles.begin() + b);
        n.paragraphStyles.insert(n.paragraphStyles.begin() + a, value.size(), align);
        n.anchor = n.caret = a + value.size();
    }
    inline void Erase(Note &n, bool forward)
    {
        Sync(n);
        if (!HasSelection(n))
            n.anchor = forward ? Next(n, n.caret) : Previous(n, n.caret);
        Replace(n, L"");
    }
    template <class T>
    inline void Apply(Note &n, T NoteStyle::*member, T value)
    {
        Sync(n);
        auto [a, b] = Selection(n);
        if (a == b)
        {
            a = 0;
            b = n.text.size();
            NoteStyle d = Default(n);
            d.*member = value;
            n.fontSize = d.size;
            n.fontIndex = d.face;
            n.inkColor = d.ink;
            n.fontWeight = d.weight;
            n.fontDecoration = d.decoration;
        }
        for (size_t i = a; i < b; ++i)
            n.richStyles[i].*member = value;
        n.typingStyle.reset();
        n.preferredCaretX.reset();
        TouchNote(n);
    }
    template <class T>
    inline std::optional<T> Common(const Note &n, T NoteStyle::*member)
    {
        auto [a, b] = Selection(n);
        if (a == b)
        {
            a = 0;
            b = n.text.size();
        }
        T first = (a < b ? At(n, a) : Default(n)).*member;
        for (size_t i = a + 1; i < b; ++i)
            if (At(n, i).*member != first)
                return std::nullopt;
        return first;
    }
    inline void ResetCaretIntent(Note &n) { n.typingStyle.reset(); n.preferredCaretX.reset(); }
    inline NoteStyle CaretStyle(const Note &n)
    {
        if (n.typingStyle) return *n.typingStyle;
        return n.caret ? At(n, n.caret - 1) : (n.text.empty() ? Default(n) : At(n, 0));
    }
    template<class T> inline void KeyboardStyle(Note &n, T NoteStyle::*member, T value)
    {
        if (HasSelection(n)) Apply(n, member, value);
        else { auto style = CaretStyle(n); style.*member = value; n.typingStyle = style; }
    }
    inline void ToggleBold(Note &n)
    {
        auto current = HasSelection(n) ? Common(n, &NoteStyle::weight) : std::optional<int>(CaretStyle(n).weight);
        KeyboardStyle(n, &NoteStyle::weight, current && *current == 700 ? 400 : 700);
    }
    inline void CycleDecoration(Note &n)
    {
        auto current = HasSelection(n) ? Common(n, &NoteStyle::decoration) : std::optional<int>(CaretStyle(n).decoration);
        KeyboardStyle(n, &NoteStyle::decoration, current ? (*current + 1) % 3 : 1);
    }
    struct ParagraphRange
    {
        size_t start, end;
        bool newline;
    };
    inline std::vector<ParagraphRange> Paragraphs(const Note &n)
    {
        std::vector<ParagraphRange> out;
        size_t a = 0;
        for (;;)
        {
            size_t b = n.text.find(L'\n', a);
            bool nl = b != std::wstring::npos;
            if (!nl)
                b = n.text.size();
            out.push_back({a, b, nl});
            if (!nl)
                break;
            a = b + 1;
        }
        return out;
    }
    inline bool Affected(const ParagraphRange &p, size_t a, size_t b) { return a == b || (a < p.end + (p.newline ? 1 : 0) && b > p.start); }
    inline void SetAlignment(Note &n, int value)
    {
        Sync(n);
        auto [a, b] = Selection(n);
        TouchNote(n);
        n.preferredCaretX.reset();
        if (a == b)
            n.horizontalAlign = value;
        for (auto p : Paragraphs(n))
            if (Affected(p, a, b))
            {
                size_t last = p.end; // include newline or final sentinel
                for (size_t i = p.start; i <= last; ++i)
                    n.paragraphStyles[i] = value;
            }
    }
    inline int CommonAlignment(const Note &n)
    {
        auto [a, b] = Selection(n);
        int result = -1;
        for (auto p : Paragraphs(n))
            if (Affected(p, a, b))
            {
                int v = AlignAt(n, p.start);
                if (result < 0)
                    result = v;
                else if (result != v)
                    return -1;
            }
        return result;
    }
    inline D2D1_COLOR_F Color(COLORREF c) { return D2D1::ColorF(GetRValue(c) / 255.f, GetGValue(c) / 255.f, GetBValue(c) / 255.f); }
    inline RECT TextRect(const Note &n)
    {
        RECT r{MARGIN + 18, MARGIN + 22, n.width - MARGIN - 18, n.height - MARGIN - 18};
        if (!n.imageFile.empty()) r.bottom = n.height / 2 - 4;
        return r;
    }
    struct Paragraph
    {
        ParagraphRange range;
        ComPtr<IDWriteTextLayout> layout;
        float y = 0, height = 0;
    };
    struct Layout
    {
        RECT rect{};
        float offset = 0;
        std::vector<Paragraph> paragraphs;
    };
    inline bool MakeLayout(const Note &n, Layout &result)
    {
        if (!Init())
            return false;
        result.rect = TextRect(n);
        float w = static_cast<float>(result.rect.right - result.rect.left);
        float total = 0;
        for (auto p : Paragraphs(n))
        {
            NoteStyle base = p.start < p.end ? At(n, p.start) : Default(n);
            ComPtr<IDWriteTextFormat> format;
            if (FAILED(writer->CreateTextFormat(PaperFormat::FONTS[base.face], nullptr, static_cast<DWRITE_FONT_WEIGHT>(base.weight),
                                                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, static_cast<float>(base.size), L"en-US", format.GetAddressOf())))
                return false;
            constexpr DWRITE_TEXT_ALIGNMENT flags[] = {DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_TEXT_ALIGNMENT_JUSTIFIED};
            format->SetTextAlignment(flags[std::clamp(AlignAt(n, p.start), 0, 3)]);
            format->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            Paragraph item;
            item.range = p;
            item.y = total;
            if (FAILED(writer->CreateTextLayout(n.text.c_str() + p.start, static_cast<UINT32>(p.end - p.start), format.Get(), w, 100000.f, item.layout.GetAddressOf())))
                return false;
            for (size_t i = p.start; i < p.end;)
            {
                NoteStyle s = At(n, i);
                size_t j = i + 1;
                while (j < p.end && At(n, j) == s)
                    ++j;
                DWRITE_TEXT_RANGE range{static_cast<UINT32>(i - p.start), static_cast<UINT32>(j - i)};
                item.layout->SetFontFamilyName(PaperFormat::FONTS[s.face], range);
                item.layout->SetFontSize(static_cast<float>(s.size), range);
                item.layout->SetFontWeight(static_cast<DWRITE_FONT_WEIGHT>(s.weight), range);
                item.layout->SetUnderline(s.decoration == 1, range);
                item.layout->SetStrikethrough(s.decoration == 2, range);
                i = j;
            }
            DWRITE_TEXT_METRICS m{};
            if (FAILED(item.layout->GetMetrics(&m)))
                return false;
            item.height = m.height > 0 ? m.height : base.size * 1.3f;
            total += item.height;
            result.paragraphs.push_back(std::move(item));
        }
        float free = std::max(0.f, static_cast<float>(result.rect.bottom - result.rect.top) - total);
        result.offset = n.verticalAlign == 1 ? free * .5f : n.verticalAlign == 2 ? free
                                                                                 : 0.f;
        return true;
    }
    // Visual lines include DirectWrite word wrapping, not only explicit newlines.
    inline size_t VerticalCaret(Note &n, int direction)
    {
        Layout l;
        if (!MakeLayout(n, l)) return n.caret;
        struct Line { size_t paragraph, first, end; float y, height; };
        std::vector<Line> lines;
        size_t currentParagraph = 0;
        float x = 0;
        for (size_t i = 0; i < l.paragraphs.size(); ++i)
        {
            auto &p = l.paragraphs[i];
            UINT32 count = 0;
            p.layout->GetLineMetrics(nullptr, 0, &count);
            std::vector<DWRITE_LINE_METRICS> metrics(count);
            if (!count || FAILED(p.layout->GetLineMetrics(metrics.data(), count, &count)))
                lines.push_back({i,p.range.start,p.range.end,p.y,p.height});
            else {
                size_t at = p.range.start; float top = p.y;
                for (UINT32 k = 0; k < count; ++k) {
                    const size_t end = std::min(p.range.end, at + metrics[k].length);
                    lines.push_back({i,at,end,top,std::max(1.f,metrics[k].height)});
                    at = end; top += metrics[k].height;
                }
            }
            if (n.caret >= p.range.start && n.caret <= p.range.end) {
                currentParagraph = i;
                const size_t len = p.range.end - p.range.start, pos = n.caret - p.range.start;
                if (len) {
                    float cy = 0; DWRITE_HIT_TEST_METRICS m{};
                    p.layout->HitTestTextPosition(UINT32(pos == len ? len - 1 : pos), pos == len, &x, &cy, &m);
                } else {
                    const int align = AlignAt(n,p.range.start);
                    x = float(l.rect.right-l.rect.left) * (align == 1 ? .5f : align == 2 ? 1.f : 0.f);
                }
            }
        }
        if (lines.empty()) return n.caret;
        size_t current = 0;
        for (size_t i = 0; i < lines.size(); ++i)
            if (lines[i].paragraph == currentParagraph && lines[i].first <= n.caret) current = i;
        if (!n.preferredCaretX) n.preferredCaretX = x;
        const int target = int(current) + direction;
        if (target < 0 || target >= int(lines.size())) return n.caret;
        const auto &line = lines[size_t(target)]; auto &p = l.paragraphs[line.paragraph];
        if (line.first == line.end) return line.first;
        BOOL trailing = FALSE, inside = FALSE; DWRITE_HIT_TEST_METRICS m{};
        if (FAILED(p.layout->HitTestPoint(*n.preferredCaretX, line.y-p.y+line.height*.5f, &trailing, &inside, &m))) return line.first;
        size_t pos = std::clamp(p.range.start + m.textPosition + (trailing ? m.length : 0), line.first, line.end);
        // A soft-wrap boundary belongs to the next line in our caret representation.
        if (pos == line.end && line.end < p.range.end)
            pos = std::clamp(p.range.start + m.textPosition, line.first, line.end-1);
        if (pos > 0 && pos < n.text.size() && n.text[pos] >= 0xDC00 && n.text[pos] <= 0xDFFF && n.text[pos-1] >= 0xD800 && n.text[pos-1] <= 0xDBFF) --pos;
        return pos;
    }
    inline ComPtr<ID2D1DCRenderTarget> paintTarget; // Reused across texture builds.

    inline bool Draw(HDC dc, Note &n, const uint32_t *pixels)
    {
        Sync(n);
        // An empty note that is not being edited has no glyphs, caret or selection.
        if (n.text.empty() && !n.editing && g_formatTarget != &n)
            return true;
        Layout l;
        if (!MakeLayout(n, l))
            return false;
        // Software: the result is read back from a GDI DIB anyway, so a hardware
        // render target only adds a second GPU device/surface per texture build.
        auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                                                  D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96, 96);
        if (!paintTarget && FAILED(drawing->CreateDCRenderTarget(&props, paintTarget.GetAddressOf())))
            return false;
        ComPtr<ID2D1DCRenderTarget> target = paintTarget;
        RECT full{0, 0, n.width, n.height};
        GdiFlush();
        if (FAILED(target->BindDC(dc, &full)))
            return false;
        ComPtr<ID2D1Bitmap> background;
        auto bitmapProps = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96, 96);
        if (FAILED(target->CreateBitmap(D2D1::SizeU(n.width, n.height), pixels, n.width * 4, &bitmapProps, background.GetAddressOf())))
            return false;
        ComPtr<ID2D1SolidColorBrush> normal, selection, caret;
        if (FAILED(target->CreateSolidColorBrush(Color(n.inkColor), normal.GetAddressOf())) ||
            FAILED(target->CreateSolidColorBrush(D2D1::ColorF(0.60f, 0.76f, 1.f, 0.76f), selection.GetAddressOf())) ||
            FAILED(target->CreateSolidColorBrush(D2D1::ColorF(0.12f, 0.12f, 0.12f), caret.GetAddressOf())))
            return false;
        target->BeginDraw();
        target->DrawBitmap(background.Get(), D2D1::RectF(0, 0, static_cast<float>(n.width), static_cast<float>(n.height)), 1.f, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        target->PushAxisAlignedClip(D2D1::RectF(static_cast<float>(l.rect.left), static_cast<float>(l.rect.top), static_cast<float>(l.rect.right), static_cast<float>(l.rect.bottom)), D2D1_ANTIALIAS_MODE_ALIASED);
        auto [a, b] = Selection(n);
        bool show = n.editing || g_formatTarget == &n;
        for (auto &p : l.paragraphs)
        {
            float x = static_cast<float>(l.rect.left), y = l.rect.top + l.offset + p.y;
            for (size_t i = p.range.start; i < p.range.end;)
            {
                auto s = At(n, i);
                size_t j = i + 1;
                while (j < p.range.end && At(n, j) == s)
                    ++j;
                ComPtr<ID2D1SolidColorBrush> brush;
                if (SUCCEEDED(target->CreateSolidColorBrush(Color(s.ink), brush.GetAddressOf())))
                    p.layout->SetDrawingEffect(brush.Get(), {static_cast<UINT32>(i - p.range.start), static_cast<UINT32>(j - i)});
                i = j;
            }
            size_t first = std::max(a, p.range.start), last = std::min(b, p.range.end);
            if (show && first < last)
            {
                UINT32 count = 0;
                UINT32 start = static_cast<UINT32>(first - p.range.start), len = static_cast<UINT32>(last - first);
                p.layout->HitTestTextRange(start, len, x, y, nullptr, 0, &count);
                if (count)
                {
                    std::vector<DWRITE_HIT_TEST_METRICS> m(count);
                    if (SUCCEEDED(p.layout->HitTestTextRange(start, len, x, y, m.data(), count, &count)))
                        for (UINT32 k = 0; k < count; ++k)
                            target->FillRectangle(D2D1::RectF(m[k].left, m[k].top, m[k].left + m[k].width, m[k].top + m[k].height), selection.Get());
                }
            }
            target->DrawTextLayout(D2D1::Point2F(x, y), p.layout.Get(), normal.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            if (n.editing && a == b && a >= p.range.start && a <= p.range.end)
            {
                float cx = 0, cy = 0;
                DWRITE_HIT_TEST_METRICS m{};
                size_t len = p.range.end - p.range.start, pos = a - p.range.start;
                if (len)
                {
                    BOOL trailing = pos == len;
                    UINT32 index = static_cast<UINT32>(trailing ? len - 1 : pos);
                    if (FAILED(p.layout->HitTestTextPosition(index, trailing, &cx, &cy, &m)))
                        m.height = p.height;
                }
                else
                {
                    int align = AlignAt(n, p.range.start);
                    float w = static_cast<float>(l.rect.right - l.rect.left);
                    cx = align == 1 ? w / 2 : align == 2 ? w
                                                         : 0;
                    m.height = p.height;
                }
                target->DrawLine(D2D1::Point2F(x + cx, y + cy), D2D1::Point2F(x + cx, y + cy + std::max(1.f, m.height)), caret.Get(), 1.3f);
            }
        }
        target->PopAxisAlignedClip();
        const bool drawn = SUCCEEDED(target->EndDraw());
        if (!drawn)
            paintTarget.Reset(); // Recreate after device loss or any other failure.
        return drawn;
    }
    inline size_t Hit(const Note &n, POINT screen)
    {
        Layout l;
        if (!MakeLayout(n, l))
            return n.text.size();
        RECT bounds{};
        GetWindowRect(n.hwnd, &bounds);
        double dx = screen.x - (bounds.left + bounds.right - 1) * .5, dy = screen.y - (bounds.top + bounds.bottom - 1) * .5;
        double c = std::cos(n.angle), s = std::sin(n.angle);
        float x = static_cast<float>(c * dx + s * dy + (n.width - 1) * .5 - l.rect.left);
        const double projectedY = -s * dx + c * dy + (n.height - 1) * .5;
        const double textureY = PaperBending::UnprojectY(projectedY, n.height, MARGIN, n.bending);
        float y = static_cast<float>(textureY - l.rect.top - l.offset);
        if (y < 0)
            return 0;
        for (auto &p : l.paragraphs)
        {
            if (y >= p.y + p.height)
                continue;
            if (p.range.start == p.range.end)
                return p.range.start;
            BOOL trailing = FALSE, inside = FALSE;
            DWRITE_HIT_TEST_METRICS m{};
            if (SUCCEEDED(p.layout->HitTestPoint(x, y - p.y, &trailing, &inside, &m)))
                return std::min(p.range.end, p.range.start + m.textPosition + (trailing ? m.length : 0));
            return p.range.end;
        }
        return n.text.size();
    }
    inline bool Copy(const Note &n)
    {
        auto [a, b] = Selection(n);
        if (a == b)
            return false;
        std::wstring text;
        for (size_t i = a; i < b; ++i)
        {
            if (n.text[i] == L'\n')
                text += L'\r';
            text += n.text[i];
        }
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t));
        if (!h)
            return false;
        void *p = GlobalLock(h);
        if (!p)
        {
            GlobalFree(h);
            return false;
        }
        std::memcpy(p, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(h);
        if (!OpenClipboard(n.hwnd))
        {
            GlobalFree(h);
            return false;
        }
        bool ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, h) != nullptr;
        if (!ok)
            GlobalFree(h);
        CloseClipboard();
        return ok;
    }
} // namespace RichText
