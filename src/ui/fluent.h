// The window style shared by the setup, the uninstaller and ARC's update dialog: a header with the
// violet zipper box, content, and a footer with the buttons. Coordinates are 96-DPI units.
#pragma once
#include "theme.h"

#include <algorithm>
#include <map>
#include <string>
#include <objidl.h>
using std::max;
using std::min;
#include <gdiplus.h>
#include <commctrl.h>
#include <dwmapi.h>

namespace arc::ui::fluent {

constexpr int kWidth = 560, kFooter = 64;

struct Colors {
    COLORREF window, footer, card, line, text, subtle, accent, accentHot, accentDown, onAccent, hover;
};
Colors colors();
void roundRect(HDC dc, const RECT& r, int radius, COLORREF fill, COLORREF edge);
void solid(HDC dc, const RECT& r, COLORREF c);
Gdiplus::Color gp(COLORREF c);
const wchar_t* fontFace();

// ---- A themed window ---------------------------------------------------------
enum class Kind { Primary, Secondary, Link, Check, Switch };
enum class Back { Window, Card, Footer };
enum Font { Body, Bold, Title, Hero, FontCount };

class Window {
public:
    HWND hwnd = nullptr;

    Window(HWND owner, const wchar_t* title, int height) : owner_(owner), height_(height) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
        wc.lpszClassName = className_;
        RegisterClassW(&wc);
        dpi_ = owner ? GetDpiForWindow(owner) : GetDpiForSystem();
        CreateWindowExW(0, wc.lpszClassName, title, kStyle, CW_USEDEFAULT, CW_USEDEFAULT, 100, 100, owner, nullptr,
                        wc.hInstance, this);
        dpi_ = GetDpiForWindow(hwnd);
        makeFonts();
        resize(height, true);
        theme();
    }
    virtual ~Window() {
        if (hwnd) DestroyWindow(hwnd);
        for (auto f : fonts_) DeleteObject(f);
        if (brush_) DeleteObject(brush_);
    }

    int px(int v) const { return MulDiv(v, static_cast<int>(dpi_), 96); }
    RECT box(int x, int y, int w, int h) const { return {px(x), px(y), px(x + w), px(y + h)}; }

    HWND add(Kind kind, int id, const std::wstring& label, int x, int y, int w, int h, Back back = Back::Window) {
        DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
        if (kind == Kind::Check || kind == Kind::Switch) style |= BS_AUTOCHECKBOX;
        else style |= kind == Kind::Primary ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON;
        HWND c = CreateWindowExW(0, L"BUTTON", label.c_str(), style, 0, 0, 0, 0, hwnd,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        controls_[id] = {kind, back, {x, y, x + w, y + h}};
        if (kind == Kind::Primary) primary_ = id;
        place(id);
        return c;
    }
    HWND addEdit(int id, const std::wstring& text, int x, int y, int w, int h) {
        HWND c = CreateWindowExW(0, L"EDIT", text.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 0,
                                 0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                                 nullptr);
        controls_[id] = {Kind::Secondary, Back::Card, {x, y, x + w, y + h}};
        applyControlTheme(c, L"DarkMode_CFD");
        place(id);
        return c;
    }
    // Read-only text with its own scroll bar.
    HWND addText(int id, const std::wstring& text, int x, int y, int w, int h) {
        HWND c = CreateWindowExW(0, L"EDIT", text.c_str(),
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY, 0, 0, 0,
                                 0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                                 nullptr);
        controls_[id] = {Kind::Secondary, Back::Card, {x, y, x + w, y + h}};
        applyControlTheme(c, L"DarkMode_Explorer");
        place(id);
        return c;
    }
    void clearControls() {
        for (auto& [id, c] : controls_) DestroyWindow(GetDlgItem(hwnd, id));
        controls_.clear();
    }
    void place(int id) {
        const RECT& r = controls_[id].at;
        HWND c = GetDlgItem(hwnd, id);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_[Body]), TRUE);
        MoveWindow(c, px(r.left), px(r.top), px(r.right - r.left), px(r.bottom - r.top), TRUE);
    }

    bool checked(int id) const { return IsDlgButtonChecked(hwnd, id) == BST_CHECKED; }
    void check(int id, bool on) {
        CheckDlgButton(hwnd, id, on ? BST_CHECKED : BST_UNCHECKED);
        InvalidateRect(GetDlgItem(hwnd, id), nullptr, TRUE);
    }
    void enable(int id, bool on) {
        EnableWindow(GetDlgItem(hwnd, id), on);
        InvalidateRect(GetDlgItem(hwnd, id), nullptr, TRUE);
    }
    void label(int id, const wchar_t* text) {
        SetDlgItemTextW(hwnd, id, text);
        InvalidateRect(GetDlgItem(hwnd, id), nullptr, TRUE);
    }
    void repaint() { InvalidateRect(hwnd, nullptr, FALSE); }

    // Height of the client area, keeping the window centred where it is.
    void resize(int height, bool centre = false) {
        height_ = height;
        RECT r{0, 0, px(kWidth), px(height)};
        AdjustWindowRectExForDpi(&r, kStyle, FALSE, 0, dpi_);
        const int w = r.right - r.left, h = r.bottom - r.top;
        MONITORINFO mi{sizeof mi};
        GetMonitorInfoW(MonitorFromWindow(owner_ ? owner_ : hwnd, MONITOR_DEFAULTTOPRIMARY), &mi);
        RECT around = mi.rcWork;
        if (owner_) GetWindowRect(owner_, &around);
        else if (!centre) GetWindowRect(hwnd, &around);
        const int x = std::clamp<int>((around.left + around.right - w) / 2, mi.rcWork.left,
                                      max<int>(mi.rcWork.left, mi.rcWork.right - w));
        const int y = std::clamp<int>((around.top + around.bottom - h) / 2, mi.rcWork.top,
                                      max<int>(mi.rcWork.top, mi.rcWork.bottom - h));
        SetWindowPos(hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    void run() {
        const bool wasEnabled = owner_ && IsWindowEnabled(owner_);
        if (owner_) EnableWindow(owner_, FALSE);
        ShowWindow(hwnd, SW_SHOW);
        if (HWND first = GetDlgItem(hwnd, primary_)) SetFocus(first);
        MSG m;
        while (!done_) {
            const BOOL r = GetMessageW(&m, nullptr, 0, 0);
            if (r <= 0) {
                if (r == 0) PostQuitMessage(static_cast<int>(m.wParam));
                break;
            }
            if (!IsDialogMessageW(hwnd, &m)) {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
        }
        if (owner_) EnableWindow(owner_, wasEnabled); // before hiding, so focus comes back here
        ShowWindow(hwnd, SW_HIDE);
    }
    void close() {
        done_ = true;
        PostMessageW(hwnd, WM_NULL, 0, 0);
    }

    // Drawing helpers for paint().
    void text(HDC dc, const std::wstring& s, int x, int y, int w, int h, COLORREF c, Font font = Body,
              UINT format = DT_WORDBREAK) const {
        RECT r = box(x, y, w, h);
        SelectObject(dc, fonts_[font]);
        SetTextColor(dc, c);
        SetBkMode(dc, TRANSPARENT);
        DrawTextW(dc, s.c_str(), -1, &r, format | DT_NOPREFIX);
    }
    void icon(HDC dc, int x, int y, int size) const {
        HICON i = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, px(size),
                                                px(size), 0));
        if (!i) return;
        DrawIconEx(dc, px(x), px(y), i, px(size), px(size), 0, nullptr, DI_NORMAL);
        DestroyIcon(i);
    }
    void footer(HDC dc) const {
        solid(dc, box(0, height_ - kFooter, kWidth, kFooter + 1), colors().footer);
        solid(dc, box(0, height_ - kFooter, kWidth, 1), colors().line);
    }
    int height() const { return height_; }

    // Progress is a zip being closed: teeth mesh behind a yellow slider.
    void zipper(HDC dc, int x, int y, int w, double shown, const std::wstring& status) const {
        const Colors k = colors();
        const int head = x + static_cast<int>((w - 14) * shown);
        text(dc, status, x, y - 22, w - 60, 20, k.text, Body, DT_SINGLELINE | DT_END_ELLIPSIS);
        text(dc, std::to_wstring(static_cast<int>(shown * 100 + 0.5)) + L"%", x + w - 60, y - 22, 60, 20, k.subtle,
             Body, DT_SINGLELINE | DT_RIGHT);
        for (int at = x, i = 0; at + 6 <= x + w; at += 6, ++i) {
            const bool closed = at + 6 <= head;
            const int top = closed ? (i % 2 ? y + 6 : y + 3) : (i % 2 ? y + 12 : y);
            const RECT tooth = box(at + 1, top, 4, closed ? 9 : 6);
            roundRect(dc, tooth, px(2), closed ? k.accent : k.line, closed ? k.accent : k.line);
        }
        const COLORREF yellow = RGB(255, 214, 10), edge = RGB(150, 112, 0);
        roundRect(dc, box(head, y - 1, 14, 20), px(5), yellow, edge);
        roundRect(dc, box(head + 5, y + 5, 4, 8), px(2), edge, edge);
    }

    void draw(HDC dc) {
        RECT all;
        GetClientRect(hwnd, &all);
        solid(dc, all, colors().window);
        paint(dc);
    }

protected:
    virtual void paint(HDC dc) = 0;
    virtual void command(int id) = 0;
    virtual void closing() { close(); }
    virtual LRESULT other(UINT msg, WPARAM wp, LPARAM lp) { return DefWindowProcW(hwnd, msg, wp, lp); }

private:
    static constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    struct Control {
        Kind kind;
        Back back;
        RECT at; // 96-DPI units
    };
    HWND owner_;
    int height_, primary_ = 0;
    UINT dpi_ = 96;
    bool done_ = false;
    std::map<int, Control> controls_;
    HFONT fonts_[FontCount]{};
    HBRUSH brush_ = nullptr;

    void makeFonts() {
        const std::pair<int, int> spec[FontCount] = {{14, FW_NORMAL}, {14, FW_SEMIBOLD}, {20, FW_SEMIBOLD},
                                                     {30, FW_SEMIBOLD}};
        for (int i = 0; i < FontCount; ++i) {
            if (fonts_[i]) DeleteObject(fonts_[i]);
            fonts_[i] = CreateFontW(-px(spec[i].first), 0, 0, 0, spec[i].second, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                    OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                                    fontFace());
        }
    }
    void theme() {
        refreshPalette();
        applyWindowTheme(hwnd);
        const COLORREF caption = colors().window; // Windows 11: title bar and header are one surface
        DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof caption);
        for (auto& [id, c] : controls_) { // only the text box is drawn by Windows
            wchar_t cls[8] = L"";
            if (HWND h = GetDlgItem(hwnd, id); h && GetClassNameW(h, cls, 8) && !lstrcmpiW(cls, L"Edit"))
                applyControlTheme(h, GetWindowLongPtrW(h, GWL_STYLE) & ES_MULTILINE ? L"DarkMode_Explorer"
                                                                                   : L"DarkMode_CFD");
        }
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE | RDW_FRAME);
    }

    void drawButton(const NMCUSTOMDRAW& cd) {
        const Colors k = colors();
        HWND h = cd.hdr.hwndFrom;
        const Control& control = controls_[static_cast<int>(cd.hdr.idFrom)];
        HDC dc = cd.hdc;
        RECT r = cd.rc;
        const bool disabled = !IsWindowEnabled(h), hot = cd.uItemState & CDIS_HOT, down = cd.uItemState & CDIS_SELECTED;
        const bool focus = (cd.uItemState & CDIS_FOCUS) && !(SendMessageW(h, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
        const bool on = SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
        const COLORREF back = control.back == Back::Card ? k.card : control.back == Back::Footer ? k.footer : k.window;
        const COLORREF mark = disabled ? k.line : hot ? k.accentHot : k.accent;
        wchar_t s[128] = L"";
        GetWindowTextW(h, s, 128);
        solid(dc, r, back);
        SelectObject(dc, fonts_[control.kind == Kind::Primary ? Bold : Body]);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, disabled ? k.subtle : k.text);
        constexpr UINT line = DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX;

        if (control.kind == Kind::Primary) {
            const COLORREF fill = disabled ? k.line : down ? k.accentDown : hot ? k.accentHot : k.accent;
            roundRect(dc, r, px(6), fill, fill);
            SetTextColor(dc, disabled ? k.subtle : k.onAccent);
            DrawTextW(dc, s, -1, &r, DT_CENTER | line);
        } else if (control.kind == Kind::Secondary) {
            roundRect(dc, r, px(6), down ? k.line : hot ? k.hover : k.card, k.line);
            DrawTextW(dc, s, -1, &r, DT_CENTER | line);
        } else if (control.kind == Kind::Link) {
            if (hot) roundRect(dc, r, px(6), k.hover, k.hover);
            SetTextColor(dc, disabled ? k.subtle : k.accent);
            DrawTextW(dc, s, -1, &r, DT_CENTER | line);
        } else if (control.kind == Kind::Check) {
            const int size = px(18), top = (r.top + r.bottom - size) / 2;
            const RECT b{r.left + px(1), top, r.left + px(1) + size, top + size};
            roundRect(dc, b, px(4), on ? mark : hot ? k.hover : k.card, on ? mark : k.subtle);
            if (on) {
                Gdiplus::Graphics g(dc);
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                Gdiplus::Pen pen(gp(k.onAccent), size / 9.0f);
                const float x = static_cast<float>(b.left), y = static_cast<float>(b.top), u = size / 18.0f;
                const Gdiplus::PointF tick[] = {{x + 4 * u, y + 9 * u}, {x + 7.5f * u, y + 12.5f * u},
                                                {x + 13.5f * u, y + 5.5f * u}};
                g.DrawLines(&pen, tick, 3);
            }
            RECT t{b.right + px(9), r.top, r.right, r.bottom};
            DrawTextW(dc, s, -1, &t, line);
        } else { // a settings row: name on the left, switch on the right
            RECT t = r;
            DrawTextW(dc, s, -1, &t, line);
            const int w = px(40), hh = px(20), top = (r.top + r.bottom - hh) / 2;
            const RECT track{r.right - w, top, r.right, top + hh};
            roundRect(dc, track, hh, on ? mark : k.card, on ? mark : k.subtle);
            const int knob = px(hot && !disabled ? 14 : 12), cx = on ? track.right - hh / 2 : track.left + hh / 2,
                      cy = top + hh / 2;
            const RECT thumb{cx - knob / 2, cy - knob / 2, cx + knob / 2 + 1, cy + knob / 2 + 1};
            const COLORREF tone = on ? k.onAccent : k.subtle;
            roundRect(dc, thumb, knob, tone, tone);
        }
        if (focus) {
            RECT f = r;
            SelectObject(dc, GetStockObject(DC_PEN));
            SelectObject(dc, GetStockObject(NULL_BRUSH));
            SetDCPenColor(dc, control.kind == Kind::Primary ? k.onAccent : k.text);
            if (control.kind == Kind::Primary || control.kind == Kind::Secondary) InflateRect(&f, -px(3), -px(3));
            RoundRect(dc, f.left, f.top, f.right, f.bottom, px(6), px(6));
        }
    }

    LRESULT message(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_ERASEBKGND: return 1;
            case WM_PAINT: {
                PAINTSTRUCT ps;
                HDC dc = BeginPaint(hwnd, &ps);
                RECT r;
                GetClientRect(hwnd, &r);
                HDC mem = CreateCompatibleDC(dc);
                HBITMAP bitmap = CreateCompatibleBitmap(dc, max<int>(r.right, 1), max<int>(r.bottom, 1));
                HGDIOBJ old = SelectObject(mem, bitmap);
                draw(mem);
                BitBlt(dc, 0, 0, r.right, r.bottom, mem, 0, 0, SRCCOPY);
                SelectObject(mem, old);
                DeleteObject(bitmap);
                DeleteDC(mem);
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_PRINTCLIENT: draw(reinterpret_cast<HDC>(wp)); return 0;
            case WM_CTLCOLOREDIT:
            case WM_CTLCOLORSTATIC: {
                HDC dc = reinterpret_cast<HDC>(wp);
                SetTextColor(dc, colors().text);
                SetBkColor(dc, colors().card);
                if (brush_) DeleteObject(brush_);
                brush_ = CreateSolidBrush(colors().card);
                return reinterpret_cast<LRESULT>(brush_);
            }
            case DM_GETDEFID: {
                const HWND focus = GetFocus();
                int id = primary_;
                if (focus && GetParent(focus) == hwnd) {
                    const Kind k = controls_[GetDlgCtrlID(focus)].kind;
                    if (k == Kind::Secondary || k == Kind::Link) id = GetDlgCtrlID(focus);
                }
                return MAKELRESULT(id, DC_HASDEFID);
            }
            case WM_NOTIFY: {
                auto* cd = reinterpret_cast<NMCUSTOMDRAW*>(lp);
                if (cd->hdr.code != NM_CUSTOMDRAW || cd->dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
                drawButton(*cd);
                return CDRF_SKIPDEFAULT;
            }
            case WM_COMMAND:
                if (HIWORD(wp) == BN_CLICKED) {
                    const int id = LOWORD(wp);
                    if (id == IDCANCEL) closing();
                    else if (!lp || IsWindowEnabled(reinterpret_cast<HWND>(lp))) command(id);
                }
                return 0;
            case WM_CLOSE: closing(); return 0;
            case WM_SETTINGCHANGE:
            case WM_THEMECHANGED:
                if (msg == WM_THEMECHANGED || (lp && !lstrcmpiW(reinterpret_cast<LPCWSTR>(lp), L"ImmersiveColorSet")))
                    if (!theming_) {
                        theming_ = true; // applying a theme sends these messages again
                        if (!forced_) theme();
                        theming_ = false;
                    }
                return 0;
            case WM_DPICHANGED: {
                dpi_ = HIWORD(wp);
                makeFonts();
                const RECT* r = reinterpret_cast<RECT*>(lp);
                SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER);
                for (auto& [id, c] : controls_) place(id);
                repaint();
                return 0;
            }
        }
        return other(msg, wp, lp);
    }

    static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto* w = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            w->hwnd = h;
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(w));
        }
        auto* w = reinterpret_cast<Window*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (msg == WM_NCDESTROY && w) w->hwnd = nullptr;
        // Messages during creation arrive before the derived class exists.
        if (!w || msg == WM_NCCREATE || msg == WM_CREATE) return DefWindowProcW(h, msg, wp, lp);
        if (!w->ready_) return DefWindowProcW(h, msg, wp, lp);
        return w->message(msg, wp, lp);
    }

protected:
    bool ready_ = false, theming_ = false;

public:
    static inline bool forced_ = false; // screenshots choose the theme themselves
    static inline const wchar_t* className_ = L"ArcFluent";
};
}
