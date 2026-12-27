#include "bars.h"
#include <windowsx.h>
#include <algorithm>

namespace arc::ui {

HWND Bar::create(HWND parent, Kind kind, std::function<void(int)> onClick) {
    kind_ = kind;
    click_ = std::move(onClick);
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"ArcBar";
    wc.style = CS_HREDRAW | CS_VREDRAW;
    RegisterClassW(&wc); // fails harmlessly after the first time
    hwnd_ = CreateWindowExW(0, L"ArcBar", L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, parent, nullptr, wc.hInstance, this);
    return hwnd_;
}

void Bar::set(std::vector<Item> items) {
    items_ = std::move(items);
    hover_ = down_ = -1;
    InvalidateRect(hwnd_, nullptr, FALSE);
}
void Bar::setRightText(std::wstring text) {
    right_ = std::move(text);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// Rectangles in 96-DPI units, matching what paint() draws.
void Bar::layout() {
    RECT rc;
    GetClientRect(hwnd_, &rc);
    const float scale = 96.0f / static_cast<float>(GetDpiForWindow(hwnd_));
    const float w = rc.right * scale, h = rc.bottom * scale;
    rects_.clear();
    float x = 8;
    if (kind_ == Kind::Toolbar) {
        // Shrink the buttons when the window is narrow.
        const float step = items_.empty() ? 72.0f : (std::min)(72.0f, (w - 16) / items_.size());
        for (size_t i = 0; i < items_.size(); ++i, x += step) rects_.push_back({x, 6, x + step - 4, h - 6});
    } else {
        std::vector<float> widths;
        float total = 0;
        for (auto& it : items_) {
            widths.push_back((std::min)(Canvas::measure(it.label) + 16, 220.0f));
            total += widths.back() + 12;
        }
        // Deep paths: hide leading segments so the current folder stays visible.
        size_t first = 0;
        while (kind_ == Kind::Breadcrumbs && total > w - 16 && first + 1 < items_.size()) total -= widths[first++] + 12;
        for (size_t i = 0; i < items_.size(); ++i) {
            if (i < first) { rects_.push_back({0, 0, 0, 0}); continue; }
            rects_.push_back({x, 4, x + widths[i], h - 4});
            x += widths[i] + 12;
        }
    }
}

void Bar::paint() {
    Canvas c(hwnd_);
    layout();
    const Palette& p = palette();
    c.clear(kind_ == Kind::Breadcrumbs ? p.window : p.surface);
    for (size_t i = 0; i < items_.size(); ++i) {
        const Item& it = items_[i];
        const D2D1_RECT_F r = rects_[i];
        if (r.right <= r.left) continue;
        const bool hot = it.enabled && kind_ != Kind::Status && static_cast<int>(i) == hover_;
        if (hot) c.fill(r, static_cast<int>(i) == down_ ? p.pressed : p.hover, 5);
        const COLORREF col = it.enabled ? p.text : p.subtle;
        if (kind_ == Kind::Toolbar) {
            drawIcon(c, it.icon, (r.left + r.right) / 2 - 10, r.top + 5, it.enabled ? p.accent : p.border);
            c.text(it.label, {r.left, r.top + 28, r.right, r.bottom - 1}, col, true, 11.5f);
        } else {
            c.text(it.label, {r.left + 8, r.top, r.right - 4, r.bottom}, col);
            if (kind_ == Kind::Breadcrumbs && i + 1 < items_.size()) {
                const float mid = (r.top + r.bottom) / 2;
                c.line(r.right + 4, mid - 4, r.right + 8, mid, p.subtle, 1);
                c.line(r.right + 8, mid, r.right + 4, mid + 4, p.subtle, 1);
            }
        }
    }
    if (kind_ == Kind::Status && !right_.empty()) {
        const float w = Canvas::measure(right_);
        c.text(right_, {c.width() - w - 12, 0, c.width(), c.height()}, p.subtle);
    }
    c.line(0, kind_ == Kind::Status ? 0.5f : c.height() - 0.5f, c.width(),
           kind_ == Kind::Status ? 0.5f : c.height() - 0.5f, p.border, 1);
}

int Bar::hit(LPARAM lp) const {
    const float scale = 96.0f / static_cast<float>(GetDpiForWindow(hwnd_));
    const float x = GET_X_LPARAM(lp) * scale, y = GET_Y_LPARAM(lp) * scale;
    for (size_t i = 0; i < rects_.size() && i < items_.size(); ++i)
        if (items_[i].enabled && x >= rects_[i].left && x < rects_[i].right && y >= rects_[i].top && y < rects_[i].bottom)
            return static_cast<int>(i);
    return -1;
}

LRESULT CALLBACK Bar::proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<Bar*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->hwnd_ = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<Bar*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!self) return DefWindowProcW(h, msg, wp, lp);
    switch (msg) {
        case WM_PAINT: self->paint(); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEMOVE: {
            const int i = self->hit(lp);
            if (i != self->hover_) { self->hover_ = i; InvalidateRect(h, nullptr, FALSE); }
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE: self->hover_ = self->down_ = -1; InvalidateRect(h, nullptr, FALSE); return 0;
        case WM_LBUTTONDOWN: self->down_ = self->hit(lp); InvalidateRect(h, nullptr, FALSE); return 0;
        case WM_LBUTTONUP: {
            const int i = self->hit(lp), down = self->down_;
            self->down_ = -1;
            InvalidateRect(h, nullptr, FALSE);
            if (i >= 0 && i == down && self->kind_ != Kind::Status) {
                const int id = self->items_[static_cast<size_t>(i)].id;
                self->click_(id); // may replace items_, so nothing is touched afterwards
            }
            return 0;
        }
    }
    return DefWindowProcW(h, msg, wp, lp);
}
}
