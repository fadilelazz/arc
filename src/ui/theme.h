// Colours, dark-mode plumbing, fonts and the Direct2D drawing helpers.
#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <string>

namespace arc::ui {

enum class ThemeChoice { System, Light, Dark };

struct Palette {
    bool dark;
    COLORREF window, surface, text, subtle, border, hover, pressed, accent;
};

void setThemeChoice(ThemeChoice c);
const Palette& palette();
void refreshPalette();                 // after the Windows setting or our choice changes
void initDarkModeSupport();            // call once before creating windows
void applyWindowTheme(HWND top);       // title bar + menus
void applyControlTheme(HWND control, const wchar_t* darkClass);

// Colours a report-style list view and draws its header with side padding.
void themeList(HWND list);

// One Direct2D context per process, bound to each window's back buffer while painting.
class Canvas {
public:
    static bool init();
    static void shutdown();
    // Paints `hwnd` double-buffered. Coordinates are 96-DPI units.
    Canvas(HWND hwnd);
    ~Canvas();
    float width() const { return width_; }
    float height() const { return height_; }

    void clear(COLORREF c);
    void fill(D2D1_RECT_F r, COLORREF c, float radius = 0);
    void outline(D2D1_RECT_F r, COLORREF c, float radius = 0, float stroke = 1);
    void line(float x1, float y1, float x2, float y2, COLORREF c, float stroke = 1.5f);
    void circle(float x, float y, float radius, COLORREF c, float stroke = 1.5f);
    void text(const std::wstring& s, D2D1_RECT_F r, COLORREF c, bool center = false, float size = 12.0f);
    static float measure(const std::wstring& s, float size = 12.0f);

private:
    HWND hwnd_;
    PAINTSTRUCT ps_{};
    HDC mem_ = nullptr;
    HBITMAP bitmap_ = nullptr, old_ = nullptr;
    float width_ = 0, height_ = 0;
};

enum class Icon { Add, Extract, Test, View, Delete, Find, Info, Settings, Lock, Scan };
void drawIcon(Canvas& c, Icon icon, float x, float y, COLORREF color); // 20 x 20 box

int scaled(HWND hwnd, int value); // 96-DPI units -> pixels
}
