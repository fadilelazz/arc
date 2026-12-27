// The custom-drawn strips: toolbar, breadcrumb bar and status bar.
#pragma once
#include "theme.h"
#include <functional>
#include <vector>

namespace arc::ui {

// A row of clickable segments. Used for both the toolbar and the breadcrumbs.
class Bar {
public:
    enum class Kind { Toolbar, Breadcrumbs, Status };
    struct Item {
        std::wstring label;
        int id = 0;
        Icon icon = Icon::Add;
        bool enabled = true;
    };

    HWND create(HWND parent, Kind kind, std::function<void(int id)> onClick);
    HWND window() const { return hwnd_; }
    void set(std::vector<Item> items);
    void setRightText(std::wstring text); // status bar only

private:
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    void layout();
    void paint();
    int hit(LPARAM lp) const;

    HWND hwnd_ = nullptr;
    Kind kind_ = Kind::Toolbar;
    std::vector<Item> items_;
    std::vector<D2D1_RECT_F> rects_;
    std::wstring right_;
    std::function<void(int)> click_;
    int hover_ = -1, down_ = -1;
};
}
