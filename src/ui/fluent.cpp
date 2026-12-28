#include "fluent.h"

namespace arc::ui::fluent {

Colors colors() {
    const Palette& p = palette(); // decides light or dark, and handles high contrast
    HIGHCONTRASTW hc{sizeof hc, 0, nullptr};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON))
        return {p.window, p.window, p.window, p.text, p.text, p.text, p.accent, p.accent, p.accent,
                GetSysColor(COLOR_HIGHLIGHTTEXT), p.window};
    if (p.dark)
        return {RGB(31, 30, 35), RGB(24, 23, 28), RGB(41, 40, 47), RGB(60, 58, 69), RGB(243, 242, 247),
                RGB(170, 167, 183), RGB(167, 139, 250), RGB(185, 162, 251), RGB(149, 117, 240), RGB(27, 11, 58),
                RGB(52, 50, 60)};
    return {RGB(255, 255, 255), RGB(243, 242, 247), RGB(249, 248, 252), RGB(227, 224, 236), RGB(27, 26, 32),
            RGB(95, 91, 107), RGB(109, 40, 217), RGB(124, 58, 237), RGB(91, 33, 182), RGB(255, 255, 255),
            RGB(237, 235, 244)};
}

Gdiplus::Color gp(COLORREF c) { return {255, GetRValue(c), GetGValue(c), GetBValue(c)}; }

void roundRect(HDC dc, const RECT& r, int radius, COLORREF fill, COLORREF edge) {
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    const float x = r.left + 0.5f, y = r.top + 0.5f, w = static_cast<float>(r.right - r.left - 1),
                h = static_cast<float>(r.bottom - r.top - 1), d = min(2.0f * radius, min(w, h));
    Gdiplus::GraphicsPath path;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
    Gdiplus::SolidBrush brush(gp(fill));
    g.FillPath(&brush, &path);
    Gdiplus::Pen pen(gp(edge));
    g.DrawPath(&pen, &path);
}

void solid(HDC dc, const RECT& r, COLORREF c) {
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

const wchar_t* fontFace() {
    // Windows 11's UI face, with Windows 10's as the fallback.
    static const wchar_t* face = [] {
        LOGFONTW want{};
        want.lfCharSet = DEFAULT_CHARSET;
        lstrcpyW(want.lfFaceName, L"Segoe UI Variable Text");
        bool found = false;
        HDC dc = GetDC(nullptr);
        EnumFontFamiliesExW(dc, &want, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM out) {
            *reinterpret_cast<bool*>(out) = true;
            return 0;
        }, reinterpret_cast<LPARAM>(&found), 0);
        ReleaseDC(nullptr, dc);
        return found ? L"Segoe UI Variable Text" : L"Segoe UI";
    }();
    return face;
}
}
