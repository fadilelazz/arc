#include "dialog.h"
#include "../common/platform.h"
#include <uxtheme.h>
#include <algorithm>

namespace arc::ui {
namespace {

NONCLIENTMETRICSW metrics(UINT dpi) {
    NONCLIENTMETRICSW m{sizeof m};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof m, &m, 0, dpi);
    return m;
}

bool isPushButton(HWND h) {
    wchar_t cls[16] = L"";
    GetClassNameW(h, cls, 16);
    const LONG type = GetWindowLongW(h, GWL_STYLE) & BS_TYPEMASK;
    return !lstrcmpiW(cls, L"Button") && (type == BS_PUSHBUTTON || type == BS_DEFPUSHBUTTON);
}
} // namespace

Dialog::Dialog(HWND owner, const std::wstring& title, int width, int height) : owner_(owner) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1)); // shown in the taskbar for Explorer commands
    wc.lpszClassName = L"ArcDialog";
    RegisterClassW(&wc);
    dpi_ = owner ? GetDpiForWindow(owner) : GetDpiForSystem();
    const auto m = metrics(dpi_);
    font_ = CreateFontIndirectW(&m.lfMessageFont);
    back_ = CreateSolidBrush(palette().surface);
    field_ = CreateSolidBrush(palette().window);

    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    // With no visible owner (commands from Explorer) the dialog needs its own taskbar button.
    const DWORD ex = WS_EX_DLGMODALFRAME | (owner && IsWindowVisible(owner) ? 0 : WS_EX_APPWINDOW);
    RECT r{0, 0, MulDiv(width, static_cast<int>(dpi_), 96), MulDiv(height, static_cast<int>(dpi_), 96)};
    AdjustWindowRectExForDpi(&r, style, FALSE, ex, dpi_);
    const int w = r.right - r.left, h = r.bottom - r.top;
    RECT o{};
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTOPRIMARY), &mi);
    if (!owner || !IsWindowVisible(owner) || IsIconic(owner) || !GetWindowRect(owner, &o)) o = mi.rcWork;
    const int x = std::clamp<int>((o.left + o.right - w) / 2, mi.rcWork.left,
                                  (std::max)(mi.rcWork.left, mi.rcWork.right - w));
    const int y = std::clamp<int>((o.top + o.bottom - h) / 2, mi.rcWork.top,
                                  (std::max)(mi.rcWork.top, mi.rcWork.bottom - h));
    hwnd_ = CreateWindowExW(ex, L"ArcDialog", title.c_str(), style, x, y, w, h, owner, nullptr, wc.hInstance, this);
    applyWindowTheme(hwnd_);
}

Dialog::~Dialog() {
    if (hwnd_) DestroyWindow(hwnd_);
    if (font_) DeleteObject(font_);
    if (back_) DeleteObject(back_);
    if (field_) DeleteObject(field_);
}

HWND Dialog::add(const wchar_t* cls, const std::wstring& text, DWORD style, int x, int y, int w, int h, int id) {
    auto s = [this](int v) { return MulDiv(v, static_cast<int>(dpi_), 96); };
    HWND c = CreateWindowExW(0, cls, text.c_str(), WS_CHILD | WS_VISIBLE | style, s(x), s(y), s(w), s(h), hwnd_,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    return c;
}

HWND Dialog::label(const std::wstring& text, int x, int y, int w, int h, int id) {
    return add(L"STATIC", text, SS_NOPREFIX | SS_EDITCONTROL, x, y, w, h, id);
}
HWND Dialog::edit(int id, const std::wstring& text, int x, int y, int w, int h, DWORD style) {
    HWND c = add(L"EDIT", text, WS_TABSTOP | WS_BORDER | style, x, y, w, h, id);
    applyControlTheme(c, style & ES_MULTILINE ? L"DarkMode_Explorer" : L"DarkMode_CFD");
    SendMessageW(c, EM_SETLIMITTEXT, 65535, 0);
    return c;
}
HWND Dialog::combo(int id, const std::vector<std::wstring>& items, int selected, int x, int y, int w, bool editable) {
    HWND c = add(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | (editable ? CBS_DROPDOWN | CBS_AUTOHSCROLL : CBS_DROPDOWNLIST),
                 x, y, w, 240, id);
    for (auto& item : items) SendMessageW(c, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.c_str()));
    SendMessageW(c, CB_SETCURSEL, static_cast<WPARAM>(selected), 0);
    applyControlTheme(c, L"DarkMode_CFD");
    COMBOBOXINFO info{sizeof info};
    if (GetComboBoxInfo(c, &info)) applyControlTheme(info.hwndList, L"DarkMode_Explorer");
    return c;
}
HWND Dialog::check(int id, const std::wstring& text, int x, int y, int w, bool checked) {
    HWND c = add(L"BUTTON", text, WS_TABSTOP | BS_AUTOCHECKBOX, x, y, w, 22, id);
    if (checked) SendMessageW(c, BM_SETCHECK, BST_CHECKED, 0);
    return c;
}
HWND Dialog::radio(int id, const std::wstring& text, int x, int y, int w, bool checked, bool first) {
    HWND c = add(L"BUTTON", text, BS_AUTORADIOBUTTON | (first ? WS_GROUP | WS_TABSTOP : 0), x, y, w, 22, id);
    if (checked) SendMessageW(c, BM_SETCHECK, BST_CHECKED, 0);
    return c;
}
HWND Dialog::button(int id, const std::wstring& text, int x, int y, int w, bool primary) {
    if (primary) primary_ = id;
    return add(L"BUTTON", text, WS_TABSTOP | WS_GROUP | (primary ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON), x, y, w, 28, id);
}
HWND Dialog::progress(int id, int x, int y, int w, int h) {
    HWND c = add(PROGRESS_CLASSW, L"", PBS_SMOOTH, x, y, w, h, id);
    SetWindowTheme(c, L"", L""); // the themed bar ignores custom colours
    SetWindowLongW(c, GWL_EXSTYLE, 0); // and the classic bar has a light 3D edge
    SetWindowPos(c, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    SendMessageW(c, PBM_SETRANGE32, 0, 1000);
    SendMessageW(c, PBM_SETBARCOLOR, 0, palette().accent);
    SendMessageW(c, PBM_SETBKCOLOR, 0, palette().window);
    return c;
}
HWND Dialog::list(int id, const std::vector<std::pair<std::wstring, int>>& columns, int x, int y, int w, int h,
                  DWORD style) {
    HWND c = add(WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SHOWSELALWAYS | style, x, y, w, h, id);
    ListView_SetExtendedListViewStyle(c, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    int i = 0;
    for (auto& [name, width] : columns) {
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = const_cast<wchar_t*>(name.c_str());
        col.cx = MulDiv(width, static_cast<int>(dpi_), 96);
        ListView_InsertColumn(c, i++, &col);
    }
    themeList(c);
    return c;
}

std::wstring Dialog::text(int id) const {
    HWND c = control(id);
    std::wstring t(static_cast<size_t>(GetWindowTextLengthW(c)) + 1, L'\0');
    t.resize(static_cast<size_t>(GetWindowTextW(c, t.data(), static_cast<int>(t.size()))));
    return t;
}
void Dialog::setText(int id, const std::wstring& t) {
    if (text(id) != t) SetDlgItemTextW(hwnd_, id, t.c_str()); // avoids flicker
}
bool Dialog::checked(int id) const { return IsDlgButtonChecked(hwnd_, id) == BST_CHECKED; }
void Dialog::setChecked(int id, bool on) { CheckDlgButton(hwnd_, id, on ? BST_CHECKED : BST_UNCHECKED); }
int Dialog::selected(int id) const { return static_cast<int>(SendMessageW(control(id), CB_GETCURSEL, 0, 0)); }
void Dialog::enable(int id, bool on) {
    EnableWindow(control(id), on);
    InvalidateRect(control(id), nullptr, TRUE);
}

void Dialog::show() { ShowWindow(hwnd_, SW_SHOW); }

void Dialog::close(int result) {
    result_ = result;
    done_ = true;
}

int Dialog::run() {
    if (!hwnd_) return IDCANCEL;
    const bool wasEnabled = owner_ && IsWindowEnabled(owner_);
    if (owner_) EnableWindow(owner_, FALSE);
    releaseMouse();
    show();
    if (HWND first = GetNextDlgTabItem(hwnd_, nullptr, FALSE)) SetFocus(first);
    if (!testShot.empty()) {
        const uint64_t until = GetTickCount64() + 500;
        MSG m;
        while (GetTickCount64() < until) {
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
            Sleep(10);
        }
        if (GetCapture()) testCaptured = true;
        saveWindowBitmap(hwnd_, testShot.c_str());
        close(IDCANCEL);
    }
    MSG m;
    while (!done_) {
        const BOOL r = GetMessageW(&m, nullptr, 0, 0);
        if (r == 0) { PostQuitMessage(static_cast<int>(m.wParam)); break; }
        if (r < 0) break;
        if (!IsDialogMessageW(hwnd_, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    // Re-enable before hiding, or Windows activates some other application.
    if (owner_) EnableWindow(owner_, wasEnabled);
    ShowWindow(hwnd_, SW_HIDE);
    if (owner_) SetForegroundWindow(owner_);
    return result_;
}

// Buttons, check boxes and radio buttons are drawn here so they match both themes.
void Dialog::drawButton(const NMCUSTOMDRAW& cd) {
    const Palette& p = palette();
    HWND h = cd.hdr.hwndFrom;
    HDC dc = cd.hdc;
    RECT r = cd.rc;
    const bool disabled = !IsWindowEnabled(h), hot = cd.uItemState & CDIS_HOT, pressed = cd.uItemState & CDIS_SELECTED;
    const bool focusRing = (cd.uItemState & CDIS_FOCUS) && !(SendMessageW(h, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
    const int u = (std::max)(1, static_cast<int>(dpi_) / 96);
    wchar_t text[256] = L"";
    GetWindowTextW(h, text, 256);
    SelectObject(dc, font_);
    SetBkMode(dc, TRANSPARENT);
    FillRect(dc, &r, back_);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH)), oldPen = SelectObject(dc, GetStockObject(DC_PEN));
    const LONG type = GetWindowLongW(h, GWL_STYLE) & BS_TYPEMASK;

    if (type == BS_PUSHBUTTON || type == BS_DEFPUSHBUTTON) {
        const bool primary = type == BS_DEFPUSHBUTTON && !disabled;
        const COLORREF fill = primary ? p.accent : pressed ? p.pressed : hot ? p.hover : p.window;
        SetDCBrushColor(dc, fill);
        SetDCPenColor(dc, primary ? p.accent : p.border);
        RoundRect(dc, r.left, r.top, r.right, r.bottom, 8 * u, 8 * u);
        SetTextColor(dc, disabled ? p.subtle : primary ? (p.dark ? RGB(0, 0, 0) : RGB(255, 255, 255)) : p.text);
        DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (focusRing) {
            RECT f = r;
            InflateRect(&f, -3 * u, -3 * u);
            SetDCPenColor(dc, primary ? p.window : p.accent);
            SelectObject(dc, GetStockObject(NULL_BRUSH));
            RoundRect(dc, f.left, f.top, f.right, f.bottom, 5 * u, 5 * u);
        }
    } else {
        const bool radio = type == BS_AUTORADIOBUTTON, on = SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
        const int box = MulDiv(16, static_cast<int>(dpi_), 96), top = (r.top + r.bottom - box) / 2;
        const COLORREF mark = disabled ? p.border : p.accent;
        SetDCBrushColor(dc, on && !radio ? mark : hot ? p.hover : p.window);
        SetDCPenColor(dc, on ? mark : p.subtle);
        if (radio) Ellipse(dc, r.left, top, r.left + box, top + box);
        else RoundRect(dc, r.left, top, r.left + box, top + box, 5 * u, 5 * u);
        if (on && radio) {
            SetDCBrushColor(dc, mark);
            SetDCPenColor(dc, mark);
            Ellipse(dc, r.left + box / 4, top + box / 4, r.left + box - box / 4, top + box - box / 4);
        } else if (on) {
            HPEN tick = CreatePen(PS_SOLID, 2 * u, p.window);
            HGDIOBJ before = SelectObject(dc, tick);
            MoveToEx(dc, r.left + box * 3 / 16, top + box / 2, nullptr);
            LineTo(dc, r.left + box * 7 / 16, top + box * 11 / 16);
            LineTo(dc, r.left + box * 13 / 16, top + box * 5 / 16);
            SelectObject(dc, before);
            DeleteObject(tick);
        }
        RECT t = r;
        t.left += box + 8 * u;
        SetTextColor(dc, disabled ? p.subtle : p.text);
        DrawTextW(dc, text, -1, &t, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (focusRing) {
            DrawTextW(dc, text, -1, &t, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
            const int height = t.bottom - t.top, mid = (r.top + r.bottom) / 2;
            RECT f{t.left - 2 * u, mid - height / 2 - u, t.right + 2 * u, mid + height / 2 + 2 * u};
            SetDCPenColor(dc, p.accent);
            SelectObject(dc, GetStockObject(NULL_BRUSH));
            Rectangle(dc, f.left, f.top, f.right, f.bottom);
        }
    }
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
}

LRESULT Dialog::message(UINT msg, WPARAM wp, LPARAM lp) {
    const Palette& p = palette();
    switch (msg) {
        case WM_ERASEBKGND: {
            RECT r;
            GetClientRect(hwnd_, &r);
            FillRect(reinterpret_cast<HDC>(wp), &r, back_);
            return 1;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            HDC dc = reinterpret_cast<HDC>(wp);
            wchar_t cls[16] = L"";
            GetClassNameW(reinterpret_cast<HWND>(lp), cls, 16);
            // Read-only and disabled edits also send WM_CTLCOLORSTATIC.
            const bool field = msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX || !lstrcmpiW(cls, L"Edit");
            SetTextColor(dc, p.text);
            SetBkColor(dc, field ? p.window : p.surface);
            return reinterpret_cast<LRESULT>(field ? field_ : back_);
        }
        case DM_GETDEFID: { // Enter presses the focused button, otherwise the primary one
            const HWND focus = GetFocus();
            const int id = focus && GetParent(focus) == hwnd_ && isPushButton(focus) ? GetDlgCtrlID(focus) : primary_;
            return MAKELRESULT(id, DC_HASDEFID);
        }
        case WM_NOTIFY: {
            auto* hdr = reinterpret_cast<NMHDR*>(lp);
            if (hdr->code == NM_CUSTOMDRAW) {
                wchar_t cls[16] = L"";
                GetClassNameW(hdr->hwndFrom, cls, 16);
                if (!lstrcmpiW(cls, L"Button")) {
                    auto* cd = reinterpret_cast<NMCUSTOMDRAW*>(lp);
                    if (cd->dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
                    drawButton(*cd);
                    return CDRF_SKIPDEFAULT;
                }
            }
            return onNotify ? onNotify(hdr) : 0;
        }
        case WM_COMMAND: {
            const int id = LOWORD(wp), code = HIWORD(wp);
            if (onCommand) onCommand(id, code);
            else if (code == BN_CLICKED && (id == IDCANCEL || isPushButton(reinterpret_cast<HWND>(lp)))) close(id);
            return 0;
        }
        case WM_CLOSE:
            if (onCommand) onCommand(IDCANCEL, BN_CLICKED);
            else close(IDCANCEL);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

LRESULT CALLBACK Dialog::proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* d = static_cast<Dialog*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        d->hwnd_ = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(d));
    }
    auto* d = reinterpret_cast<Dialog*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (msg == WM_NCDESTROY && d) d->hwnd_ = nullptr;
    return d ? d->message(msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

void releaseMouse() {
    if (HWND held = GetCapture()) {
        SendMessageW(held, WM_CANCELMODE, 0, 0);
        ReleaseCapture();
    }
}

int textHeight(HWND reference, const std::wstring& text, int width) {
    const UINT dpi = reference ? GetDpiForWindow(reference) : GetDpiForSystem();
    const auto m = metrics(dpi);
    HFONT font = CreateFontIndirectW(&m.lfMessageFont);
    HDC dc = GetDC(nullptr);
    HGDIOBJ old = SelectObject(dc, font);
    RECT r{0, 0, MulDiv(width, static_cast<int>(dpi), 96), 0};
    DrawTextW(dc, text.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX);
    SelectObject(dc, old);
    ReleaseDC(nullptr, dc);
    DeleteObject(font);
    return MulDiv(r.bottom, 96, static_cast<int>(dpi)) + 2;
}

void copyToClipboard(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        memcpy(GlobalLock(g), text.c_str(), bytes);
        GlobalUnlock(g);
        if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
    }
    CloseClipboard();
}

bool saveWindowBitmap(HWND h, const wchar_t* path) {
    RECT r;
    GetWindowRect(h, &r);
    const int w = r.right - r.left, ht = r.bottom - r.top;
    HDC screen = GetDC(nullptr), mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = ht;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* pixels = nullptr;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &pixels, nullptr, 0);
    bool ok = false;
    if (bmp) {
        HGDIOBJ old = SelectObject(mem, bmp);
        PrintWindow(h, mem, 2 /* PW_RENDERFULLCONTENT */);
        GdiFlush();
        const DWORD size = static_cast<DWORD>(w) * static_cast<DWORD>(ht) * 4;
        BITMAPFILEHEADER fh{};
        fh.bfType = 0x4D42;
        fh.bfOffBits = sizeof fh + sizeof(BITMAPINFOHEADER);
        fh.bfSize = fh.bfOffBits + size;
        File f;
        ok = f.create(path) && f.write(&fh, sizeof fh) && f.write(&bi.bmiHeader, sizeof(BITMAPINFOHEADER)) &&
             f.write(pixels, size);
        SelectObject(mem, old);
        DeleteObject(bmp);
    }
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return ok;
}
}
