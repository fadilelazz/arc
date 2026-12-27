#include "theme.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>

namespace arc::ui {
namespace {

ThemeChoice g_choice = ThemeChoice::System;
Palette g_palette{};
ID2D1Factory* g_d2d = nullptr;
IDWriteFactory* g_dwrite = nullptr;
ID2D1DCRenderTarget* g_target = nullptr;
ID2D1SolidColorBrush* g_brush = nullptr;

// Dark menus and scrollbars rely on uxtheme exports that Microsoft does not document
// (ordinals 133, 135, 136; Windows 10 1903 and later). If they are missing, those parts stay light.
using AllowDarkForWindow = BOOL(WINAPI*)(HWND, BOOL);
using SetPreferredAppMode = int(WINAPI*)(int);
using FlushMenuThemes = void(WINAPI*)();
AllowDarkForWindow g_allowDark = nullptr;
SetPreferredAppMode g_setMode = nullptr;
FlushMenuThemes g_flushMenus = nullptr;

bool systemUsesDark() {
    DWORD light = 1, size = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light == 0;
}

D2D1_COLOR_F d2d(COLORREF c) {
    return D2D1::ColorF(GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f);
}

IDWriteTextFormat* format(float size, bool center) {
    // Few distinct combinations exist, so cache them for the life of the process.
    struct Slot { float size; bool center; IDWriteTextFormat* f; };
    static Slot slots[8]{};
    for (auto& s : slots) {
        if (s.f && s.size == size && s.center == center) return s.f;
        if (!s.f) {
            if (FAILED(g_dwrite->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                                  DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"",
                                                  &s.f)))
                return nullptr;
            s.size = size;
            s.center = center;
            s.f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            s.f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            s.f->SetTextAlignment(center ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_LEADING);
            return s.f;
        }
    }
    return slots[0].f;
}
} // namespace

void refreshPalette() {
    const bool dark = g_choice == ThemeChoice::Dark || (g_choice == ThemeChoice::System && systemUsesDark());
    HIGHCONTRASTW hc{sizeof hc, 0, nullptr};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON)) {
        g_palette = {false, GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_BTNFACE), GetSysColor(COLOR_WINDOWTEXT),
                     GetSysColor(COLOR_WINDOWTEXT), GetSysColor(COLOR_WINDOWTEXT), GetSysColor(COLOR_BTNFACE),
                     GetSysColor(COLOR_BTNFACE), GetSysColor(COLOR_HIGHLIGHT)};
        return;
    }
    g_palette = dark ? Palette{true, RGB(32, 32, 32), RGB(43, 43, 43), RGB(243, 243, 243), RGB(160, 160, 160),
                               RGB(58, 58, 58), RGB(55, 55, 55), RGB(66, 66, 66), RGB(96, 205, 255)}
                     : Palette{false, RGB(255, 255, 255), RGB(243, 243, 243), RGB(27, 27, 27), RGB(96, 96, 96),
                               RGB(224, 224, 224), RGB(233, 233, 233), RGB(218, 218, 218), RGB(0, 95, 184)};
    if (g_setMode) g_setMode(g_choice == ThemeChoice::System ? 1 : dark ? 2 : 3);
    if (g_flushMenus) g_flushMenus();
}

void setThemeChoice(ThemeChoice c) {
    g_choice = c;
    refreshPalette();
}
const Palette& palette() { return g_palette; }

void initDarkModeSupport() {
    OSVERSIONINFOW v{sizeof v};
    using RtlGetVersion = LONG(WINAPI*)(OSVERSIONINFOW*);
    auto rtl = reinterpret_cast<RtlGetVersion>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")));
    if (!rtl || rtl(&v) != 0 || v.dwBuildNumber < 18362) return;
    HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ux) return;
    auto get = [ux](int ordinal) { return reinterpret_cast<void*>(GetProcAddress(ux, MAKEINTRESOURCEA(ordinal))); };
    g_allowDark = reinterpret_cast<AllowDarkForWindow>(get(133));
    g_setMode = reinterpret_cast<SetPreferredAppMode>(get(135));
    g_flushMenus = reinterpret_cast<FlushMenuThemes>(get(136));
}

void applyWindowTheme(HWND top) {
    const BOOL dark = g_palette.dark;
    DwmSetWindowAttribute(top, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    if (g_allowDark) g_allowDark(top, dark);
}

void applyControlTheme(HWND control, const wchar_t* darkClass) {
    if (g_allowDark) g_allowDark(control, g_palette.dark);
    SetWindowTheme(control, g_palette.dark ? darkClass : L"Explorer", nullptr);
    SendMessageW(control, WM_THEMECHANGED, 0, 0);
}

namespace {
void drawHeaderItem(HWND header, const NMCUSTOMDRAW& cd) {
    const Palette& p = palette();
    HDC dc = cd.hdc;
    RECT r = cd.rc;
    wchar_t text[64] = L"";
    HDITEMW item{};
    item.mask = HDI_TEXT | HDI_FORMAT;
    item.pszText = text;
    item.cchTextMax = 64;
    Header_GetItem(header, static_cast<int>(cd.dwItemSpec), &item);

    SetDCBrushColor(dc, cd.uItemState & CDIS_SELECTED ? p.pressed : p.window);
    FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    RECT edge{r.right - 1, r.top, r.right, r.bottom};
    SetDCBrushColor(dc, p.border);
    FillRect(dc, &edge, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));

    const int pad = scaled(header, 10);
    RECT t{r.left + pad, r.top, r.right - pad, r.bottom};
    if (item.fmt & (HDF_SORTUP | HDF_SORTDOWN)) {
        const int x = (r.left + r.right) / 2, y = r.top + scaled(header, 3), s = scaled(header, 4);
        const int dir = item.fmt & HDF_SORTUP ? -1 : 1, mid = y + s / 2;
        HPEN pen = CreatePen(PS_SOLID, 1, p.subtle);
        HGDIOBJ old = SelectObject(dc, pen);
        MoveToEx(dc, x - s, mid - dir * s / 2, nullptr);
        LineTo(dc, x, mid + dir * s / 2);
        LineTo(dc, x + s + 1, mid - dir * s / 2 - dir);
        SelectObject(dc, old);
        DeleteObject(pen);
    }
    HGDIOBJ oldFont = SelectObject(dc, reinterpret_cast<HGDIOBJ>(SendMessageW(header, WM_GETFONT, 0, 0)));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, p.text);
    const UINT align = (item.fmt & HDF_JUSTIFYMASK) == HDF_RIGHT ? DT_RIGHT : DT_LEFT;
    DrawTextW(dc, text, -1, &t, align | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(dc, oldFont);
}

// The header reports to the list view, so it is drawn from a subclass of the list.
LRESULT CALLBACK themedListProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_NOTIFY && reinterpret_cast<NMHDR*>(lp)->code == NM_CUSTOMDRAW &&
        reinterpret_cast<NMHDR*>(lp)->hwndFrom == ListView_GetHeader(h)) {
        auto* cd = reinterpret_cast<NMCUSTOMDRAW*>(lp);
        if (cd->dwDrawStage == CDDS_PREPAINT) {
            RECT all;
            GetClientRect(cd->hdr.hwndFrom, &all);
            SetDCBrushColor(cd->hdc, palette().window);
            FillRect(cd->hdc, &all, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            return CDRF_NOTIFYITEMDRAW;
        }
        if (cd->dwDrawStage == CDDS_ITEMPREPAINT) {
            drawHeaderItem(cd->hdr.hwndFrom, *cd);
            return CDRF_SKIPDEFAULT;
        }
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(h, themedListProc, id);
    return DefSubclassProc(h, msg, wp, lp);
}
} // namespace

void themeList(HWND list) {
    const Palette& p = palette();
    SetWindowSubclass(list, themedListProc, 7, 0); // a repeat call only updates it
    applyControlTheme(list, L"DarkMode_Explorer");
    applyControlTheme(ListView_GetHeader(list), L"DarkMode_ItemsView");
    ListView_SetBkColor(list, p.window);
    ListView_SetTextBkColor(list, p.window);
    ListView_SetTextColor(list, p.text);
}

bool Canvas::init() {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_d2d))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(&g_dwrite))))
        return false;
    // Software rendering keeps memory low and behaves the same with broken display drivers.
    auto props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
    return SUCCEEDED(g_d2d->CreateDCRenderTarget(&props, &g_target)) &&
           SUCCEEDED(g_target->CreateSolidColorBrush(D2D1::ColorF(0), &g_brush));
}

void Canvas::shutdown() {
    if (g_brush) g_brush->Release();
    if (g_target) g_target->Release();
    if (g_dwrite) g_dwrite->Release();
    if (g_d2d) g_d2d->Release();
    g_brush = nullptr;
    g_target = nullptr;
    g_dwrite = nullptr;
    g_d2d = nullptr;
}

Canvas::Canvas(HWND hwnd) : hwnd_(hwnd) {
    HDC dc = BeginPaint(hwnd, &ps_);
    RECT rc;
    GetClientRect(hwnd, &rc);
    const int w = rc.right > 0 ? rc.right : 1, h = rc.bottom > 0 ? rc.bottom : 1;
    mem_ = CreateCompatibleDC(dc);
    bitmap_ = CreateCompatibleBitmap(dc, w, h);
    old_ = static_cast<HBITMAP>(SelectObject(mem_, bitmap_));
    const float dpi = static_cast<float>(GetDpiForWindow(hwnd));
    width_ = w * 96.0f / dpi;
    height_ = h * 96.0f / dpi;
    RECT bounds{0, 0, w, h};
    g_target->BindDC(mem_, &bounds);
    g_target->SetDpi(dpi, dpi);
    g_target->BeginDraw();
    g_target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
}

Canvas::~Canvas() {
    g_target->EndDraw();
    RECT rc;
    GetClientRect(hwnd_, &rc);
    BitBlt(ps_.hdc, 0, 0, rc.right, rc.bottom, mem_, 0, 0, SRCCOPY);
    SelectObject(mem_, old_);
    DeleteObject(bitmap_);
    DeleteDC(mem_);
    EndPaint(hwnd_, &ps_);
}

void Canvas::clear(COLORREF c) { g_target->Clear(d2d(c)); }
void Canvas::fill(D2D1_RECT_F r, COLORREF c, float radius) {
    g_brush->SetColor(d2d(c));
    g_target->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), g_brush);
}
void Canvas::outline(D2D1_RECT_F r, COLORREF c, float radius, float stroke) {
    g_brush->SetColor(d2d(c));
    g_target->DrawRoundedRectangle(D2D1::RoundedRect(r, radius, radius), g_brush, stroke);
}
void Canvas::line(float x1, float y1, float x2, float y2, COLORREF c, float stroke) {
    g_brush->SetColor(d2d(c));
    g_target->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), g_brush, stroke);
}
void Canvas::circle(float x, float y, float radius, COLORREF c, float stroke) {
    g_brush->SetColor(d2d(c));
    g_target->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), radius, radius), g_brush, stroke);
}
void Canvas::text(const std::wstring& s, D2D1_RECT_F r, COLORREF c, bool center, float size) {
    IDWriteTextFormat* f = format(size, center);
    if (!f) return;
    g_brush->SetColor(d2d(c));
    g_target->DrawText(s.c_str(), static_cast<UINT32>(s.size()), f, r, g_brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
float Canvas::measure(const std::wstring& s, float size) {
    IDWriteTextFormat* f = format(size, false);
    IDWriteTextLayout* layout = nullptr;
    if (!f || FAILED(g_dwrite->CreateTextLayout(s.c_str(), static_cast<UINT32>(s.size()), f, 4000, 100, &layout)))
        return 0;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    layout->Release();
    return m.widthIncludingTrailingWhitespace;
}

void drawIcon(Canvas& c, Icon icon, float x, float y, COLORREF col) {
    auto L = [&](float a, float b, float d, float e) { c.line(x + a, y + b, x + d, y + e, col); };
    auto R = [&](float a, float b, float d, float e, float radius) {
        c.outline({x + a, y + b, x + d, y + e}, col, radius, 1.5f);
    };
    switch (icon) {
        case Icon::Add: R(2, 2, 18, 18, 3); L(10, 6, 10, 14); L(6, 10, 14, 10); break;
        case Icon::Extract: L(10, 12, 10, 2); L(6, 6, 10, 2); L(14, 6, 10, 2);
            L(3, 11, 3, 18); L(3, 18, 17, 18); L(17, 18, 17, 11); break;
        case Icon::Test: c.circle(x + 10, y + 10, 8, col); L(6, 10, 9, 13); L(9, 13, 14, 7); break;
        case Icon::View: L(2, 10, 6, 6); L(6, 6, 10, 5); L(10, 5, 14, 6); L(14, 6, 18, 10);
            L(2, 10, 6, 14); L(6, 14, 10, 15); L(10, 15, 14, 14); L(14, 14, 18, 10);
            c.circle(x + 10, y + 10, 2.5f, col); break;
        case Icon::Delete: L(3, 5, 17, 5); L(7, 5, 8, 2); L(8, 2, 12, 2); L(12, 2, 13, 5);
            L(5, 5, 6, 18); L(6, 18, 14, 18); L(14, 18, 15, 5); L(8.5f, 8, 8.5f, 15); L(11.5f, 8, 11.5f, 15); break;
        case Icon::Find: c.circle(x + 8.5f, y + 8.5f, 6, col); L(13, 13, 18, 18); break;
        case Icon::Info: c.circle(x + 10, y + 10, 8, col); L(10, 9, 10, 14.5f); L(10, 5.5f, 10, 7); break;
        case Icon::Settings: c.circle(x + 10, y + 10, 3, col); c.circle(x + 10, y + 10, 6, col);
            L(10, 1, 10, 4); L(10, 16, 10, 19); L(1, 10, 4, 10); L(16, 10, 19, 10);
            L(3.6f, 3.6f, 5.8f, 5.8f); L(14.2f, 14.2f, 16.4f, 16.4f); L(16.4f, 3.6f, 14.2f, 5.8f);
            L(5.8f, 14.2f, 3.6f, 16.4f); break;
        case Icon::Scan: L(10, 2, 17, 5); L(17, 5, 16, 12); L(16, 12, 10, 18); L(10, 18, 4, 12); L(4, 12, 3, 5);
            L(3, 5, 10, 2); L(7, 10, 9, 12); L(9, 12, 13, 8); break;
        case Icon::Lock: R(5, 9, 15, 17, 1.5f); L(7, 9, 7, 6); L(7, 6, 10, 3.5f); L(10, 3.5f, 13, 6); L(13, 6, 13, 9);
            break;
    }
}

int scaled(HWND hwnd, int value) { return MulDiv(value, static_cast<int>(GetDpiForWindow(hwnd)), 96); }
}
