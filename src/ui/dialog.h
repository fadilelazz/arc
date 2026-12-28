// A small themed dialog toolkit. Windows' own message and task dialogs have no dark mode,
// so every arc dialog is built from this. Coordinates are 96-DPI units.
#pragma once
#include "theme.h"
#include <commctrl.h>
#include <functional>
#include <string>
#include <vector>

namespace arc::ui {

class Dialog {
public:
    Dialog(HWND owner, const std::wstring& title, int width, int height);
    ~Dialog();
    Dialog(const Dialog&) = delete;
    Dialog& operator=(const Dialog&) = delete;

    HWND window() const { return hwnd_; }
    HWND control(int id) const { return GetDlgItem(hwnd_, id); }

    HWND label(const std::wstring& text, int x, int y, int w, int h = 18, int id = -1);
    HWND edit(int id, const std::wstring& text, int x, int y, int w, int h = 24, DWORD style = ES_AUTOHSCROLL);
    HWND combo(int id, const std::vector<std::wstring>& items, int selected, int x, int y, int w,
               bool editable = false);
    HWND check(int id, const std::wstring& text, int x, int y, int w, bool checked = false);
    HWND radio(int id, const std::wstring& text, int x, int y, int w, bool checked, bool first = false);
    HWND button(int id, const std::wstring& text, int x, int y, int w, bool primary = false);
    HWND progress(int id, int x, int y, int w, int h);
    HWND list(int id, const std::vector<std::pair<std::wstring, int>>& columns, int x, int y, int w, int h,
              DWORD style = 0);

    std::wstring text(int id) const;
    void setText(int id, const std::wstring& text);
    bool checked(int id) const;
    void setChecked(int id, bool on);
    int selected(int id) const;
    void enable(int id, bool on);

    // Buttons (including OK = IDOK, Cancel = IDCANCEL), edits (EN_CHANGE) and combos arrive here.
    // Without a handler, any button closes the dialog with its id.
    std::function<void(int id, int code)> onCommand;
    std::function<LRESULT(NMHDR*)> onNotify;

    void show();            // modeless
    int run();              // modal; returns the value given to close()
    void close(int result);

    // CI: when set, run() saves a picture of the dialog here and closes it.
    static inline std::wstring testShot;
    static inline bool testCaptured = false; // a dialog opened while something held the mouse

private:
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT message(UINT, WPARAM, LPARAM);
    HWND add(const wchar_t* cls, const std::wstring& text, DWORD style, int x, int y, int w, int h, int id);
    void drawButton(const NMCUSTOMDRAW& cd);

    HWND hwnd_ = nullptr, owner_ = nullptr;
    HFONT font_ = nullptr;
    HBRUSH back_ = nullptr, field_ = nullptr;
    UINT dpi_ = 96;
    int result_ = IDCANCEL, primary_ = IDOK;
    bool done_ = false;
};

// Ends any mouse capture on this thread. A control that still holds it (a list in the middle of a
// click) would otherwise receive every click meant for a new window.
void releaseMouse();

// Height in 96-DPI units that `text` needs when wrapped to `width` units.
int textHeight(HWND reference, const std::wstring& text, int width);
void copyToClipboard(HWND owner, const std::wstring& text);
bool saveWindowBitmap(HWND window, const wchar_t* path);
}
