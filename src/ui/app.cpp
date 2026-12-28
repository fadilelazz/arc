// ARC.exe: the main window.
#include "bars.h"
#include "commands.h"
#include "dialogs.h"
#include "register.h"
#include "update.h"
#include "../common/integration.h"
#include "../common/shellnames.h"
#include "dragdrop.h"
#include "model.h"
#include "scan.h"

#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <uxtheme.h>
#include <algorithm>
#include <cwchar>
#include <exception>
#include <map>
#include <random>

namespace arc::ui {
namespace {

enum Command {
    cmdAdd = 1, cmdExtract, cmdTest, cmdView, cmdDelete, cmdFind, cmdInfo, cmdSettings, cmdScan,
    cmdOpen = 100, cmdClose, cmdThemeSystem, cmdThemeLight, cmdThemeDark, cmdLowPriority, cmdIntegration, cmdRename,
    cmdCheckUpdates, cmdAutoUpdates
};
constexpr int kSearchId = 50;
constexpr UINT kDropped = WM_APP + 10, kActivate = WM_APP + 11, kUnlockDrag = WM_APP + 12;
constexpr UINT kUpdateResult = WM_APP + 13;
constexpr UINT_PTR kUpdateTimer = 77;
constexpr UINT_PTR kSearchTimer = 1, kStatusTimer = 2;
const wchar_t* kRegKey = L"Software\\arc";

std::wstring dateText(uint64_t ticks) {
    if (!ticks) return {};
    FILETIME ft{static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32)};
    SYSTEMTIME utc, local;
    if (!FileTimeToSystemTime(&ft, &utc) || !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local)) return {};
    wchar_t d[64] = L"", t[64] = L"";
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &local, nullptr, d, 64, nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &local, nullptr, t, 64);
    return std::wstring(d) + L" " + t;
}
bool looksLikeArchive(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec) && hasArchiveName(p);
}
DWORD readSetting(const wchar_t* name, DWORD fallback) {
    DWORD v = 0, size = sizeof v;
    return RegGetValueW(HKEY_CURRENT_USER, kRegKey, name, RRF_RT_REG_DWORD, nullptr, &v, &size) == ERROR_SUCCESS
               ? v : fallback;
}
void writeSetting(const wchar_t* name, DWORD v) {
    RegSetKeyValueW(HKEY_CURRENT_USER, kRegKey, name, REG_DWORD, &v, sizeof v);
}

struct TypeInfo { int icon; std::wstring name; };

class App {
public:
    bool create(int show);
    HWND window() const { return hwnd_; }
    bool handleKey(const MSG& m);
    void open(const fs::path& file, std::optional<std::wstring> password = std::nullopt);
    int selfTest(const fs::path& archive, const fs::path& screenshot, bool dark);
    void checkForUpdates(bool manual) { update::check(hwnd_, kUpdateResult, manual); }

private:
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK searchProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    LRESULT message(UINT, WPARAM, LPARAM);
    LRESULT listNotify(NMHDR*);

    void command(int id);
    void layout();
    void applyTheme();
    void applyFonts();
    void refill();
    void navigate(int folder);
    void updateChrome();
    void updateStatus();
    void load(const fs::path& file);
    void unload();
    bool guard(const std::function<void()>& work); // runs UI actions, reports errors
    void report(const Report& r, const std::wstring& success);
    fs::path newTempDir();
    std::vector<int> selection() const;
    const TypeInfo& typeOf(const Node& n);
    std::wstring cell(const Node& n, Column column);
    void drawLock(NMLVCUSTOMDRAW* cd);

    void add(std::vector<fs::path> inputs);
    void addInto(const std::vector<fs::path>& inputs);
    void createNew(const std::vector<fs::path>& inputs);
    void extractCommand();
    void extractTo(const fs::path& destination, const std::vector<int>& nodes, Overwrite overwrite);
    void testArchive();
    void scanFiles();
    bool saveComment(HWND from, const std::wstring& text);
    void viewSelected();
    void deleteSelected();
    void renameSelected();
    void modify(const wchar_t* title, const std::function<void(const fs::path&)>& work);
    void listMenu(LPARAM position);
    void activate(int row);
    void unlockForDrag();
    void showInfo();
    void showSettings();
    void showUpdate();
    void beginDrag();
    void dropped(std::vector<fs::path> paths);

    HWND hwnd_ = nullptr, list_ = nullptr, search_ = nullptr;
    Bar toolbar_, crumbs_, status_;
    HFONT font_ = nullptr;
    HBRUSH editBrush_ = nullptr;

    Runner runner_;
    std::unique_ptr<Archive> archive_;
    Model model_;
    fs::path file_;
    uint64_t fileTime_ = 0, fileSize_ = 0;
    std::wstring format_;
    bool editable_ = false, dragging_ = false, quiet_ = false, theming_ = false;
    int folder_ = Model::kRoot;
    UINT columnDpi_ = 96;
    std::vector<int> rows_;
    Column sort_ = Column::Name;
    bool ascending_ = true;
    std::optional<std::wstring> password_;
    std::map<std::wstring, TypeInfo> types_;
    std::vector<fs::path> temps_;
    std::vector<fs::path> pendingDrop_;
    std::unique_ptr<update::Result> update_; // waiting to be shown
};

// ---- Window setup -----------------------------------------------------------
bool App::create(int show) {
    setThemeChoice(static_cast<ThemeChoice>((std::min)(readSetting(L"Theme", 0), DWORD{2})));
    runner_.lowPriority = readSetting(L"LowPriority", 0) != 0;
    runner_.onLowPriority = [](bool low) { writeSetting(L"LowPriority", low); };
    runner_.password = [this](HWND owner, int attempt) -> std::optional<std::wstring> {
        if (attempt == 0 && password_) return password_;
        if (quiet_) return std::nullopt;
        auto p = askPassword(owner, attempt > 0);
        if (p) password_ = p;
        return p;
    };

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    auto icon = [&](int metric) {
        const int size = GetSystemMetrics(metric);
        return static_cast<HICON>(LoadImageW(wc.hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, LR_SHARED));
    };
    wc.hIcon = icon(SM_CXICON);
    wc.hIconSm = icon(SM_CXSMICON);
    wc.lpszClassName = L"ArcMain";
    RegisterClassExW(&wc);
    const UINT dpi = GetDpiForSystem();
    hwnd_ = CreateWindowExW(0, L"ArcMain", L"ARC", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                            MulDiv(980, dpi, 96), MulDiv(620, dpi, 96), nullptr, nullptr, wc.hInstance, this);
    if (!hwnd_) return false;

    toolbar_.create(hwnd_, Bar::Kind::Toolbar, [this](int id) { command(id); });
    crumbs_.create(hwnd_, Bar::Kind::Breadcrumbs, [this](int node) {
        SetWindowTextW(search_, L"");
        navigate(node);
    });
    status_.create(hwnd_, Bar::Kind::Status, [](int) {});

    search_ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, 0, 0, 0,
                              0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kSearchId)), wc.hInstance, nullptr);
    SetWindowSubclass(search_, searchProc, 2, 0);

    list_ = CreateWindowExW(0, WC_LISTVIEWW, L"",
                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS |
                                LVS_SHAREIMAGELISTS,
                            0, 0, 0, 0, hwnd_, nullptr, wc.hInstance, nullptr);
    ListView_SetExtendedListViewStyle(list_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
    columnDpi_ = GetDpiForWindow(hwnd_);
    SHFILEINFOW info{};
    auto images = reinterpret_cast<HIMAGELIST>(SHGetFileInfoW(L"x", FILE_ATTRIBUTE_NORMAL, &info, sizeof info,
                                               SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES));
    ListView_SetImageList(list_, images, LVSIL_SMALL);

    const wchar_t* names[] = {L"Name", L"Size", L"Packed", L"Ratio", L"Type", L"Modified", L"CRC32"};
    const int widths[] = {300, 90, 90, 60, 140, 130, 80};
    for (int i = 0; i < 7; ++i) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        c.pszText = const_cast<wchar_t*>(names[i]);
        c.cx = scaled(hwnd_, widths[i]);
        c.fmt = i >= 1 && i <= 3 ? LVCFMT_RIGHT : LVCFMT_LEFT;
        ListView_InsertColumn(list_, i, &c);
    }

    registerDropTarget(
        hwnd_, [this] { return !runner_.busy() && !dragging_ && IsWindowEnabled(hwnd_); },
        [this](std::vector<fs::path> p) {
            pendingDrop_ = std::move(p);
            PostMessageW(hwnd_, kDropped, 0, 0); // return to the drag source before doing slow work
        });

    applyFonts();
    applyTheme();
    updateChrome();
    layout();
    ShowWindow(hwnd_, show);
    UpdateWindow(hwnd_);
    SetFocus(list_);
    return true;
}

void App::applyFonts() {
    NONCLIENTMETRICSW m{sizeof m};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof m, &m, 0, GetDpiForWindow(hwnd_));
    HFONT old = font_;
    font_ = CreateFontIndirectW(&m.lfMessageFont);
    SendMessageW(list_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    SendMessageW(search_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    if (old) DeleteObject(old);
}

void App::applyTheme() {
    if (theming_) return; // changing menu themes can send WM_THEMECHANGED back to us
    theming_ = true;
    refreshPalette();
    const Palette& p = palette();
    applyWindowTheme(hwnd_);
    themeList(list_);
    applyControlTheme(search_, L"DarkMode_CFD");
    if (editBrush_) DeleteObject(editBrush_);
    editBrush_ = CreateSolidBrush(p.window);
    RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
    theming_ = false;
}

void App::layout() {
    if (!list_) return;
    RECT rc;
    GetClientRect(hwnd_, &rc);
    const int w = rc.right, h = rc.bottom;
    const int bar = scaled(hwnd_, 60), crumb = scaled(hwnd_, 36), status = scaled(hwnd_, 26);
    const int searchW = (std::min)(scaled(hwnd_, 260), w / 3), searchH = scaled(hwnd_, 24), pad = scaled(hwnd_, 6);
    MoveWindow(toolbar_.window(), 0, 0, w, bar, TRUE);
    MoveWindow(crumbs_.window(), 0, bar, w - searchW - 2 * pad, crumb, TRUE);
    MoveWindow(search_, w - searchW - pad, bar + pad, searchW, searchH, TRUE);
    MoveWindow(list_, 0, bar + crumb, w, (std::max)(0, h - bar - crumb - status), TRUE);
    MoveWindow(status_.window(), 0, h - status, w, status, TRUE);
}

// ---- Listing ----------------------------------------------------------------
std::vector<int> App::selection() const {
    std::vector<int> nodes;
    for (int i = -1; (i = ListView_GetNextItem(list_, i, LVNI_SELECTED)) >= 0;)
        if (static_cast<size_t>(i) < rows_.size()) nodes.push_back(rows_[static_cast<size_t>(i)]);
    return nodes;
}

void App::refill() {
    wchar_t query[256] = L"";
    GetWindowTextW(search_, query, 256);
    ListView_SetItemState(list_, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    rows_ = model_.view(folder_, query, sort_, ascending_);
    ListView_SetItemCountEx(list_, static_cast<int>(rows_.size()), 0);
    ListView_Scroll(list_, 0, -0x3FFFFFFF);
    HWND header = ListView_GetHeader(list_);
    for (int i = 0; i < 7; ++i) {
        HDITEMW item{};
        item.mask = HDI_FORMAT;
        Header_GetItem(header, i, &item);
        item.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (i == static_cast<int>(sort_)) item.fmt |= ascending_ ? HDF_SORTUP : HDF_SORTDOWN;
        Header_SetItem(header, i, &item);
    }
    InvalidateRect(list_, nullptr, TRUE);
    updateStatus();
}

void App::navigate(int folder) {
    folder_ = folder;
    updateChrome();
    refill();
}

void App::updateChrome() {
    const bool open = !file_.empty();
    toolbar_.set({{L"Add", cmdAdd, Icon::Add, true},
                  {L"Extract", cmdExtract, Icon::Extract, open},
                  {L"Test", cmdTest, Icon::Test, open},
                  {L"Scan", cmdScan, Icon::Scan, open},
                  {L"View", cmdView, Icon::View, open},
                  {L"Delete", cmdDelete, Icon::Delete, open && editable_},
                  {L"Find", cmdFind, Icon::Find, open},
                  {L"Info", cmdInfo, Icon::Info, open},
                  {L"Settings", cmdSettings, Icon::Settings, true}});
    std::vector<Bar::Item> path;
    if (open) {
        for (int n = folder_; n > 0; n = model_.node(n).parent)
            path.push_back({displayName(model_.node(n).name), n});
        path.push_back({displayName(file_.filename().wstring()), Model::kRoot});
        std::reverse(path.begin(), path.end());
    }
    crumbs_.set(std::move(path));
    SetWindowTextW(hwnd_, open ? (displayName(file_.filename().wstring()) + L" - ARC").c_str() : L"ARC");
}

void App::updateStatus() {
    if (file_.empty()) {
        status_.set({{L"No archive open", 0}});
        status_.setRightText(L"");
        return;
    }
    const auto selected = selection();
    uint64_t size = 0;
    for (int n : selected) size += model_.node(n).size;
    std::wstring left = selected.empty() ? number(rows_.size()) + L" items shown"
                                         : number(selected.size()) + L" selected, " + bytes(size);
    status_.set({{left, 0}, {number(model_.fileCount()) + L" files, " + bytes(model_.totalSize()) + L" unpacked", 1}});
    std::wstring right = format_;
    right += model_.anyEncrypted() ? L"  |  Encrypted" : L"  |  Not encrypted";
    right += editable_ ? L"  |  Editable" : L"  |  Read-only";
    status_.setRightText(right);
}

const TypeInfo& App::typeOf(const Node& n) {
    const size_t dot = n.lower.rfind(L'.');
    const std::wstring key = n.isDir ? L"<dir>" : dot == std::wstring::npos ? L"" : n.lower.substr(dot);
    auto it = types_.find(key);
    if (it != types_.end()) return it->second;
    SHFILEINFOW info{};
    const std::wstring probe = L"x" + (n.isDir ? L"" : key);
    SHGetFileInfoW(probe.c_str(), n.isDir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &info, sizeof info,
                   SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_TYPENAME | SHGFI_USEFILEATTRIBUTES);
    return types_.emplace(key, TypeInfo{info.iIcon, info.szTypeName}).first->second;
}

std::wstring App::cell(const Node& n, Column column) {
    switch (column) {
        case Column::Name: {
            // Search results come from different folders, so show where each one lives.
            if (!GetWindowTextLengthW(search_)) return displayName(n.name);
            return displayName(model_.path(static_cast<int>(&n - &model_.node(Model::kRoot))));
        }
        case Column::Size: return bytes(n.size);
        case Column::Packed: return n.packed || !n.size ? bytes(n.packed) : L""; // solid blocks report 0
        case Column::Ratio:
            return n.size && n.packed ? std::to_wstring((n.packed * 100 + n.size / 2) / n.size) + L"%" : L"";
        case Column::Type: return n.isLink ? L"Link" : typeOf(n).name;
        case Column::Modified: return dateText(n.mtime);
        case Column::Crc: {
            wchar_t b[16] = L"";
            if (n.crc) swprintf(b, 16, L"%08X", *n.crc);
            return b;
        }
    }
    return {};
}

void App::drawLock(NMLVCUSTOMDRAW* cd) {
    const size_t row = cd->nmcd.dwItemSpec;
    if (row >= rows_.size() || !model_.node(rows_[row]).encrypted) return;
    RECT r;
    ListView_GetSubItemRect(list_, static_cast<int>(row), 0, LVIR_LABEL, &r);
    const int s = scaled(hwnd_, 1);
    const int x = r.right - 14 * s, y = (r.top + r.bottom) / 2 - 6 * s;
    HDC dc = cd->nmcd.hdc;
    HPEN pen = CreatePen(PS_SOLID, s, palette().subtle);
    HGDIOBJ oldPen = SelectObject(dc, pen), oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Arc(dc, x + 2 * s, y, x + 8 * s, y + 8 * s, x + 8 * s, y + 4 * s, x + 2 * s, y + 4 * s);
    Rectangle(dc, x, y + 4 * s, x + 10 * s, y + 12 * s);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(pen);
}

LRESULT App::listNotify(NMHDR* hdr) {
    switch (hdr->code) {
        case LVN_GETDISPINFOW: {
            auto* d = reinterpret_cast<NMLVDISPINFOW*>(hdr);
            const size_t row = static_cast<size_t>(d->item.iItem);
            if (row >= rows_.size()) return 0;
            const Node& n = model_.node(rows_[row]);
            if (d->item.mask & LVIF_TEXT)
                lstrcpynW(d->item.pszText, cell(n, static_cast<Column>(d->item.iSubItem)).c_str(), d->item.cchTextMax);
            if (d->item.mask & LVIF_IMAGE) d->item.iImage = typeOf(n).icon;
            return 0;
        }
        case LVN_ODFINDITEMW: { // type-to-select in a virtual list
            auto* f = reinterpret_cast<NMLVFINDITEMW*>(hdr);
            if (!(f->lvfi.flags & (LVFI_STRING | LVFI_PARTIAL)) || rows_.empty()) return -1;
            const std::wstring want = lowerCase(f->lvfi.psz);
            for (size_t k = 0; k < rows_.size(); ++k) {
                const size_t i = (static_cast<size_t>((std::max)(f->iStart, 0)) + k) % rows_.size();
                if (model_.node(rows_[i]).lower.rfind(want, 0) == 0) return static_cast<LRESULT>(i);
            }
            return -1;
        }
        case LVN_COLUMNCLICK: {
            const auto column = static_cast<Column>(reinterpret_cast<NMLISTVIEW*>(hdr)->iSubItem);
            ascending_ = column == sort_ ? !ascending_ : true;
            sort_ = column;
            refill();
            return 0;
        }
        case LVN_ITEMACTIVATE:
            // Not handled here: the list still has the mouse, which would freeze any dialog opened now.
            PostMessageW(hwnd_, kActivate, static_cast<WPARAM>(reinterpret_cast<NMITEMACTIVATE*>(hdr)->iItem), 0);
            return 0;
        case LVN_ITEMCHANGED:
        case LVN_ODSTATECHANGED:
            SetTimer(hwnd_, kStatusTimer, 30, nullptr); // batches "select all"
            return 0;
        case LVN_BEGINDRAG: beginDrag(); return 0;
        case LVN_GETEMPTYMARKUP: {
            auto* m = reinterpret_cast<NMLVEMPTYMARKUP*>(hdr);
            m->dwFlags = EMF_CENTERED;
            lstrcpynW(m->szMarkup,
                      file_.empty() ? L"Drop an archive here to open it, or files to compress. Ctrl+O opens."
                                    : L"Nothing to show.",
                      L_MAX_URL_LENGTH);
            return TRUE;
        }
        case NM_CUSTOMDRAW: {
            auto* cd = reinterpret_cast<NMLVCUSTOMDRAW*>(hdr);
            if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) return CDRF_NOTIFYPOSTPAINT;
            if (cd->nmcd.dwDrawStage == CDDS_ITEMPOSTPAINT) drawLock(cd);
            return CDRF_DODEFAULT;
        }
    }
    return 0;
}

// The cue banner's grey cannot be changed and is faint in dark mode, so the hint is drawn here.
LRESULT CALLBACK App::searchProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(h, searchProc, id);
    const LRESULT r = DefSubclassProc(h, msg, wp, lp);
    if (msg == WM_PAINT && !GetWindowTextLengthW(h)) {
        HDC dc = GetDC(h);
        RECT rc;
        GetClientRect(h, &rc);
        rc.left += scaled(h, 4);
        HGDIOBJ old = SelectObject(dc, reinterpret_cast<HGDIOBJ>(SendMessageW(h, WM_GETFONT, 0, 0)));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, palette().dark ? RGB(190, 190, 190) : RGB(96, 96, 96));
        DrawTextW(dc, L"Search  (* and ? work)", -1, &rc, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        SelectObject(dc, old);
        ReleaseDC(h, dc);
    }
    return r;
}

// ---- Actions ----------------------------------------------------------------
void App::activate(int row) {
    if (row < 0 || static_cast<size_t>(row) >= rows_.size() || runner_.busy()) return;
    const int node = rows_[static_cast<size_t>(row)];
    if (model_.node(node).isDir) {
        SetWindowTextW(search_, L"");
        KillTimer(hwnd_, kSearchTimer);
        navigate(node);
    } else
        command(cmdView);
}

bool App::guard(const std::function<void()>& work) {
    try {
        work();
        return true;
    } catch (const Error& e) {
        if (!quiet_ && e.status != Status::Cancelled && e.status != Status::PasswordRequired)
            showError(hwnd_, widen(e.what()));
        if (e.status == Status::WrongPassword) password_.reset();
    } catch (const std::exception& e) {
        if (!quiet_) showError(hwnd_, widen(e.what()));
    }
    return false;
}

void App::report(const Report& r, const std::wstring& success) {
    if (r.problems.empty()) {
        if (!success.empty()) choose(hwnd_, success, L"", {L"OK"});
        return;
    }
    std::vector<Row> rows;
    for (auto& p : r.problems) rows.push_back({{displayName(p.path), widen(p.reason)}});
    showReport(hwnd_, L"Problems", number(r.problems.size()) + L" item(s) had problems.",
               {{L"File", 430}, {L"Problem", 420}}, rows);
}

fs::path App::newTempDir() {
    std::random_device rd;
    fs::path dir = fs::temp_directory_path() / (L"arc-ui-" + std::to_wstring(rd()) + std::to_wstring(rd()));
    if (!fs::create_directory(dir)) throw Error(Status::Failed, "cannot create a temporary folder");
    temps_.push_back(dir);
    return dir;
}

// Opens `file` and replaces the current listing. Throws on failure, leaving the old view intact.
void App::load(const fs::path& file) {
    std::unique_ptr<Archive> next;
    Model model;
    std::wstring format;
    bool editable = false;
    runner_.run(hwnd_, L"Opening", [&] {
        next = Archive::open(file, runner_.callbacks());
        model.build(next->list());
        format = next->format();
        editable = next->editable();
    });
    archive_ = std::move(next);
    model_ = std::move(model);
    format_ = format;
    editable_ = editable;
    file_ = fs::absolute(file);
    std::error_code ec;
    fileSize_ = fs::file_size(file_, ec);
    fileTime_ = fileMTime(file_);
    folder_ = Model::kRoot;
}

void App::unload() {
    archive_.reset();
    model_.clear();
    file_.clear();
    format_.clear();
    editable_ = false;
    folder_ = Model::kRoot;
}

void App::open(const fs::path& file, std::optional<std::wstring> password) {
    const auto previous = password_;
    password_ = std::move(password);
    SetWindowTextW(search_, L"");
    KillTimer(hwnd_, kSearchTimer);
    if (!guard([&] { load(file); })) password_ = previous;
    updateChrome();
    refill();
}

void App::createNew(const std::vector<fs::path>& inputs) {
    if (inputs.empty()) return;
    const std::wstring name = inputs.size() == 1 ? archiveStem(inputs[0]) : inputs[0].parent_path().filename().wstring();
    const fs::path suggested = inputs[0].parent_path() / ((name.empty() ? L"archive" : name) + L".7z");
    const auto request = showAddDialog(hwnd_, inputs, suggested);
    if (!request) return;
    Report r;
    runner_.run(hwnd_, L"Compressing",
                [&] { r = createArchive(request->out, inputs, request->options, runner_.callbacks()); });
    fs::path made = request->out;
    if (request->options.volumeSize) made += L".001";
    std::optional<std::wstring> known; // do not ask again for the password just chosen
    if (!request->options.password.empty()) known = request->options.password;
    open(made, known);
    report(r, L"");
}

// Changes the open archive on disk, then lists it again (also after a failure).
void App::modify(const wchar_t* title, const std::function<void(const fs::path&)>& work) {
    const fs::path file = file_;
    const std::wstring folder = model_.path(folder_);
    archive_.reset(); // Windows cannot replace a file that is still open
    std::exception_ptr failure;
    try {
        runner_.run(hwnd_, title, [&] { work(file); });
    } catch (...) { failure = std::current_exception(); }
    try {
        load(file);
        folder_ = model_.find(folder);
    } catch (...) {
        unload();
        if (!failure) failure = std::current_exception();
    }
    updateChrome();
    refill();
    if (failure) std::rethrow_exception(failure);
}

void App::addInto(const std::vector<fs::path>& inputs) {
    const std::wstring folder = model_.path(folder_);
    Report r;
    modify(L"Adding", [&](const fs::path& file) { r = Archive::update(file, {}, inputs, folder, runner_.callbacks()); });
    report(r, L"");
}

void App::add(std::vector<fs::path> inputs) {
    bool into = false;
    if (archive_ && editable_) {
        const int c = choose(hwnd_, L"Add files", L"Where should they go?",
                             {L"Into this archive", L"Into a new archive"});
        if (c < 0) return;
        into = c == 0;
    }
    if (inputs.empty()) {
        const int c = choose(hwnd_, L"What do you want to add?", L"", {L"Files", L"A folder"});
        if (c == 0) inputs = pickFiles(hwnd_, L"Add files", true);
        if (c == 1)
            if (auto f = pickFolder(hwnd_, L"Add a folder")) inputs.push_back(*f);
    }
    if (inputs.empty()) return;
    if (into) addInto(inputs);
    else createNew(inputs);
}

// Extracts the given nodes (empty = everything), relative to the folder being viewed.
void App::extractTo(const fs::path& destination, const std::vector<int>& nodes, Overwrite overwrite) {
    if (!archive_) return;
    const std::vector<uint32_t> indices = model_.indices(nodes);
    if (!nodes.empty() && indices.empty()) return;
    const std::wstring base = nodes.empty() ? L"" : model_.path(folder_);
    Report r;
    runner_.run(hwnd_, L"Extracting", [&] { r = archive_->extract(destination, overwrite, indices, base); });
    report(r, L"");
}

void App::extractCommand() {
    if (!archive_) return;
    const auto nodes = selection();
    const auto request = showExtractDialog(hwnd_, file_, archiveStem(file_), nodes.size());
    if (!request) return;
    extractTo(request->destination, request->selectedOnly ? nodes : std::vector<int>{}, request->overwrite);
    if (request->openAfter)
        ShellExecuteW(hwnd_, L"explore", request->destination.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void App::testArchive() {
    if (!archive_) return;
    const int mode = choose(hwnd_, L"Test the archive",
                            L"A full report also calculates the SHA-256 of every file, which takes a little longer.",
                            {L"Quick test (CRC)", L"Full report (SHA-256)", L"Cancel"});
    if (mode != 0 && mode != 1) return;
    Report r;
    runner_.run(hwnd_, L"Testing", [&] { r = archive_->test(mode == 1); });

    std::map<std::wstring, std::string> reasons;
    for (auto& p : r.problems) reasons[p.path] = p.reason;
    std::vector<Row> rows;
    for (auto& d : r.digests) {
        const auto bad = reasons.find(d.path);
        rows.push_back({{displayName(d.path), d.ok ? L"OK" : L"FAILED" + (bad == reasons.end() ? L"" : L": " + widen(bad->second)),
                         bytes(d.size), widen(d.sha256)}});
        reasons.erase(d.path);
    }
    for (auto& [path, why] : reasons) rows.push_back({{displayName(path), L"FAILED: " + widen(why), L"", L""}});
    if (mode == 0) // the quick test keeps no per-file digest; list what was checked
        for (auto& e : model_.entries())
            if (!e.isDir && !std::any_of(r.problems.begin(), r.problems.end(), [&](auto& p) { return p.path == e.path; })) {
                wchar_t crc[16] = L"";
                if (e.crc) swprintf(crc, 16, L"%08X", *e.crc);
                rows.push_back({{displayName(e.path), L"OK", bytes(e.size), crc}});
            }
    const std::wstring verdict =
        r.problems.empty() ? L"PASSED: " + number(r.ok) + L" item(s) verified, no errors found."
                           : L"FAILED: " + number(r.problems.size()) + L" problem(s), " + number(r.ok) + L" item(s) passed.";
    showReport(hwnd_, L"Test report", verdict,
               {{L"File", 250}, {L"Result", 110}, {L"Size", 80}, {mode == 1 ? L"SHA-256" : L"CRC32", 440}}, rows);
}

void App::scanFiles() {
    if (!archive_) return;
    const auto nodes = selection();
    const auto indices = model_.indices(nodes);
    if (!nodes.empty() && indices.empty()) return;
    const std::wstring base = nodes.empty() ? L"" : model_.path(folder_);
    const fs::path dir = newTempDir();
    // Files are removed again however the scan ends.
    struct Cleanup {
        fs::path dir;
        ~Cleanup() { std::error_code ec; fs::remove_all(dir, ec); }
    } cleanup{dir};

    Report r;
    ScanResult scan;
    size_t expected = 0, missing = 0;
    runner_.run(hwnd_, L"Extracting for the scan",
                [&] { r = archive_->extract(dir, Overwrite::Rename, indices, base); });
    runner_.run(hwnd_, L"Scanning with Microsoft Defender", [&] { scan = defenderScan(dir, runner_.control); });

    // Real-time protection may delete a threat as soon as it is written.
    std::error_code ec;
    size_t present = 0;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        present += it->is_regular_file(ec);
    const auto& entries = model_.entries();
    if (indices.empty())
        expected = static_cast<size_t>(std::count_if(entries.begin(), entries.end(), [](auto& e) { return !e.isDir; }));
    else
        for (uint32_t i : indices)
            for (auto& e : entries)
                if (e.index == i) { expected += !e.isDir; break; }
    missing = expected > present ? expected - present : 0;

    std::vector<Row> rows;
    for (auto& p : r.problems) rows.push_back({{L"Not scanned: " + displayName(p.path) + L" (" + widen(p.reason) + L")"}});
    std::wstring line;
    for (wchar_t c : scan.output + L"\n") {
        if (c == L'\r') continue;
        if (c != L'\n') { line += c; continue; }
        if (!line.empty()) rows.push_back({{displayName(line)}});
        line.clear();
    }
    std::wstring verdict;
    if (scan.exitCode != 0)
        verdict = L"WARNING: Defender found a threat or could not finish. Do not open these files before reading the details.";
    else if (missing || !r.problems.empty())
        verdict = L"INCOMPLETE: " + number((std::max)(missing, r.problems.size())) +
                  L" file(s) could not be scanned (blocked, removed or not extractable). Treat the archive as unsafe.";
    else
        verdict = L"No threats found by Microsoft Defender in " + number(present) + L" file(s).";
    showReport(hwnd_, L"Virus scan", verdict, {{L"Details", 1200}}, rows);
}

void App::viewSelected() {
    const auto nodes = selection();
    if (!archive_ || nodes.size() != 1 || model_.node(nodes[0]).isDir) return;
    const auto rel = safeRelativePath(model_.path(nodes[0]));
    if (!rel) throw Error(Status::Failed, "this file has an unsafe name and cannot be opened");
    const fs::path name = rel->filename();
    if (AssocIsDangerous(name.extension().c_str()) &&
        !confirm(hwnd_, L"Run this file?",
                 displayName(name.wstring()) + L" can run code on your PC. Open it only if you trust this archive."))
        return;
    const fs::path dir = newTempDir();
    const std::wstring base = model_.path(model_.node(nodes[0]).parent);
    const auto indices = model_.indices(nodes);
    Report r;
    runner_.run(hwnd_, L"Opening file", [&] { r = archive_->extract(dir, Overwrite::All, indices, base); });
    if (!r.problems.empty()) return report(r, L"");
    const fs::path file = dir / name;
    const auto code = reinterpret_cast<INT_PTR>(
        ShellExecuteW(hwnd_, nullptr, file.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL));
    if (code == SE_ERR_NOASSOC) ShellExecuteW(hwnd_, L"openas", file.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
}

void App::deleteSelected() {
    const auto nodes = selection();
    if (!archive_ || !editable_ || nodes.empty()) return;
    const auto indices = model_.indices(nodes);
    if (indices.empty()) return;
    if (!confirm(hwnd_, L"Delete from archive?",
                 number(indices.size()) + L" item(s) will be removed from the archive. This cannot be undone."))
        return;
    std::error_code ec;
    // Item numbers are only valid for the file that was listed.
    if (fs::file_size(file_, ec) != fileSize_ || fileMTime(file_) != fileTime_) {
        open(file_);
        throw Error(Status::Failed, "the archive changed on disk and was reloaded; select the items again");
    }
    Report r;
    modify(L"Deleting", [&](const fs::path& file) { r = Archive::update(file, indices, {}, L"", runner_.callbacks()); });
    report(r, L"");
}

void App::renameSelected() {
    const auto nodes = selection();
    if (!archive_ || !editable_ || nodes.size() != 1) return;
    const Node& node = model_.node(nodes[0]);
    const std::wstring from = model_.path(nodes[0]), old = node.name;
    const auto name = askName(hwnd_, old, node.isDir); // `node` is stale after modify()
    if (!name || *name == old) return;
    modify(L"Renaming", [&](const fs::path& file) { Archive::rename(file, from, *name, runner_.callbacks()); });
    for (size_t i = 0; i < rows_.size(); ++i)
        if (model_.node(rows_[i]).name == *name) {
            ListView_SetItemState(list_, static_cast<int>(i), LVIS_SELECTED | LVIS_FOCUSED,
                                  LVIS_SELECTED | LVIS_FOCUSED);
            ListView_EnsureVisible(list_, static_cast<int>(i), FALSE);
            break;
        }
}

void App::listMenu(LPARAM position) {
    const auto nodes = selection();
    if (!archive_ || nodes.empty()) return;
    POINT p{GET_X_LPARAM(position), GET_Y_LPARAM(position)};
    if (position == -1) { // opened from the keyboard
        RECT r{};
        ListView_GetItemRect(list_, ListView_GetNextItem(list_, -1, LVNI_SELECTED), &r, LVIR_LABEL);
        p = {r.left, r.bottom};
        ClientToScreen(list_, &p);
    }
    const bool one = nodes.size() == 1;
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | (one ? 0 : MF_GRAYED), cmdView, L"Open");
    AppendMenuW(menu, MF_STRING, cmdExtract, L"Extract...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (one && editable_ ? 0 : MF_GRAYED), cmdRename, L"Rename\tF2");
    AppendMenuW(menu, MF_STRING | (editable_ ? 0 : MF_GRAYED), cmdDelete, L"Delete\tDel");
    const int id = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    if (id == cmdView && one && model_.node(nodes[0]).isDir) navigate(nodes[0]);
    else if (id) command(id);
}

bool App::saveComment(HWND from, const std::wstring& text) {
    const fs::path file = file_;
    const std::wstring folder = model_.path(folder_);
    bool saved = false;
    archive_.reset(); // the file must be closed before it can be replaced
    guard([&] {
        runner_.run(from, L"Saving comment", [&] { replaceZipComment(file, text); });
        saved = true;
    });
    if (!guard([&] { load(file); folder_ = model_.find(folder); })) unload();
    updateChrome();
    refill();
    return saved;
}

void App::showInfo() {
    if (!archive_) return;
    const auto& entries = model_.entries();
    uint64_t packed = 0, folders = 0, encrypted = 0;
    std::vector<std::wstring> methods;
    for (auto& e : entries) {
        packed += e.packed;
        folders += e.isDir;
        encrypted += e.encrypted;
        if (!e.method.empty() && methods.size() < 6 &&
            std::find(methods.begin(), methods.end(), e.method) == methods.end())
            methods.push_back(e.method);
    }
    std::error_code ec;
    const uint64_t onDisk = fs::file_size(file_, ec), total = model_.totalSize();
    std::wstring method;
    for (size_t i = 0; i < methods.size(); ++i) method += (i ? L", " : L"") + displayName(methods[i]);

    InfoRequest info;
    info.title = L"Archive info - " + displayName(file_.filename().wstring());
    info.properties = {{L"Location", file_.parent_path().wstring()},
                       {L"Format", format_},
                       {L"Files", number(model_.fileCount())},
                       {L"Folder entries", number(folders)},
                       {L"Unpacked size", bytes(total)},
                       {L"Packed size", bytes(packed)},
                       {L"Size on disk", bytes(onDisk)},
                       {L"Ratio", total ? std::to_wstring(onDisk * 100 / total) + L"%" : L""},
                       {L"Encrypted items", number(encrypted)},
                       {L"Method", method}};
    const auto nodes = selection();
    if (nodes.size() == 1) {
        const Node& n = model_.node(nodes[0]);
        info.properties.push_back({L"Selected", displayName(n.name)});
        info.properties.push_back({L"Selected size", bytes(n.size)});
        info.properties.push_back({L"Selected CRC32", n.crc ? cell(n, Column::Crc) : L"not stored"});
    }
    info.comment = archive_->comment();
    info.canEditComment = editable_ && format_ == L"zip";
    info.sha256 = [this](HWND from) -> std::optional<std::wstring> {
        std::string hash;
        const fs::path file = file_;
        if (!guard([&] { runner_.run(from, L"Calculating SHA-256",
                                     [&] { hash = sha256File(file, runner_.callbacks()); }); }))
            return std::nullopt;
        return widen(hash);
    };
    info.saveComment = [this](HWND from, const std::wstring& text) { return saveComment(from, text); };
    showInfoDialog(hwnd_, info);
}

void App::showSettings() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, cmdOpen, L"Open archive...\tCtrl+O");
    AppendMenuW(menu, MF_STRING | (file_.empty() ? MF_GRAYED : 0), cmdClose, L"Close archive\tCtrl+W");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    const DWORD theme = readSetting(L"Theme", 0);
    AppendMenuW(menu, MF_STRING, cmdThemeSystem, L"Theme: follow Windows");
    AppendMenuW(menu, MF_STRING, cmdThemeLight, L"Theme: light");
    AppendMenuW(menu, MF_STRING, cmdThemeDark, L"Theme: dark");
    CheckMenuRadioItem(menu, cmdThemeSystem, cmdThemeDark, cmdThemeSystem + (std::min)(theme, DWORD{2}), MF_BYCOMMAND);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (runner_.lowPriority ? MF_CHECKED : 0), cmdLowPriority, L"Work at low priority");
    AppendMenuW(menu, MF_STRING, cmdIntegration, L"Explorer integration...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, cmdCheckUpdates, L"Check for updates");
    AppendMenuW(menu, MF_STRING | (integration::autoUpdateCheck() ? MF_CHECKED : 0), cmdAutoUpdates,
                L"Check for updates automatically");
    POINT p;
    GetCursorPos(&p);
    const int id = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    if (id) command(id);
}

// Never interrupts: while something else is going on, it waits.
void App::showUpdate() {
    KillTimer(hwnd_, kUpdateTimer);
    if (!update_) return;
    if (runner_.busy() || dragging_ || !IsWindowEnabled(hwnd_) || GetCapture()) {
        SetTimer(hwnd_, kUpdateTimer, 3000, nullptr);
        return;
    }
    const auto result = std::move(update_);
    guard([&] {
        if (!result->found) choose(hwnd_, L"Check for updates", result->message, {L"OK"});
        else if (update::offer(hwnd_, *result->found)) PostMessageW(hwnd_, WM_CLOSE, 0, 0); // the setup is running
    });
}

// Windows' drag loop owns the mouse, so nothing clickable may appear inside it. A password is asked
// for before the drag starts, and errors are shown after it ends.
void App::beginDrag() {
    const auto nodes = selection();
    if (!archive_ || nodes.empty() || runner_.busy()) return;
    guard([&] {
        const auto indices = model_.indices(nodes);
        if (!indices.empty() && archive_->needsPassword(indices)) {
            PostMessageW(hwnd_, kUnlockDrag, 0, 0);
            return;
        }
        const fs::path dir = newTempDir();
        const std::wstring base = model_.path(folder_);
        const fs::path safeBase = safeRelativePath(base).value_or(fs::path());
        std::vector<fs::path> files;
        for (int n : nodes)
            if (auto rel = safeRelativePath(model_.path(n)))
                files.push_back(dir / (safeBase.empty() ? *rel : rel->lexically_relative(safeBase)));
        if (files.empty()) return;
        Report r;
        std::exception_ptr failure;
        // Nothing is extracted until the user actually drops.
        const std::function<bool()> materialize = [&] {
            try {
                runner_.duringDrag = true;
                runner_.run(hwnd_, L"Extracting",
                            [&] { r = archive_->extract(dir, Overwrite::All, indices, base); });
            } catch (...) { failure = std::current_exception(); }
            runner_.duringDrag = false;
            return !failure && r.problems.empty(); // never hand over a partial set
        };
        dragging_ = true;
        dragFilesOut(files, materialize);
        dragging_ = false;
        if (failure) std::rethrow_exception(failure);
        report(r, L"");
    });
}

void App::unlockForDrag() {
    if (!archive_ || runner_.busy()) return;
    const auto indices = model_.indices(selection());
    guard([&] {
        runner_.run(hwnd_, L"Checking the password", [&] { archive_->unlock(indices); });
        choose(hwnd_, L"Password accepted", L"Drag the files again to copy them out.", {L"OK"});
    });
}

void App::dropped(std::vector<fs::path> paths) {
    if (runner_.busy() || paths.empty()) return;
    SetForegroundWindow(hwnd_);
    const bool oneArchive = paths.size() == 1 && looksLikeArchive(paths[0]);
    guard([&] {
        if (oneArchive && !(archive_ && editable_)) return open(paths[0]);
        if (archive_ && editable_) {
            std::vector<std::wstring> buttons{L"Add to this archive", L"Make a new archive"};
            if (oneArchive) buttons.push_back(L"Open it instead");
            const int c = choose(hwnd_, L"Dropped files", number(paths.size()) + L" item(s)", buttons);
            if (c == 0) addInto(paths);
            if (c == 1) createNew(paths);
            if (c == 2) open(paths[0]);
            return;
        }
        createNew(paths);
    });
}

void App::command(int id) {
    if (runner_.busy()) return;
    guard([&] {
        switch (id) {
            case cmdAdd: add({}); break;
            case cmdExtract: extractCommand(); break;
            case cmdTest: testArchive(); break;
            case cmdScan: scanFiles(); break;
            case cmdView: viewSelected(); break;
            case cmdDelete: deleteSelected(); break;
            case cmdRename: renameSelected(); break;
            case cmdIntegration: showIntegrationDialog(hwnd_); break;
            case cmdCheckUpdates: checkForUpdates(true); break;
            case cmdAutoUpdates: integration::setAutoUpdateCheck(!integration::autoUpdateCheck()); break;
            case cmdFind: SetFocus(search_); SendMessageW(search_, EM_SETSEL, 0, -1); break;
            case cmdInfo: showInfo(); break;
            case cmdSettings: showSettings(); break;
            case cmdOpen: {
                const auto f = pickFiles(hwnd_, L"Open archive", false);
                if (!f.empty()) open(f[0]);
                break;
            }
            case cmdClose:
                unload();
                SetWindowTextW(search_, L"");
                updateChrome();
                refill();
                break;
            case cmdThemeSystem:
            case cmdThemeLight:
            case cmdThemeDark:
                writeSetting(L"Theme", static_cast<DWORD>(id - cmdThemeSystem));
                setThemeChoice(static_cast<ThemeChoice>(id - cmdThemeSystem));
                applyTheme();
                break;
            case cmdLowPriority:
                runner_.lowPriority = !runner_.lowPriority;
                writeSetting(L"LowPriority", runner_.lowPriority);
                break;
        }
    });
}

bool App::handleKey(const MSG& m) {
    if (m.message != WM_KEYDOWN || (m.hwnd != hwnd_ && !IsChild(hwnd_, m.hwnd))) return false;
    const bool ctrl = GetKeyState(VK_CONTROL) < 0, inSearch = m.hwnd == search_;
    if (ctrl && m.wParam == 'O') command(cmdOpen);
    else if (ctrl && m.wParam == 'W') command(cmdClose);
    else if (ctrl && m.wParam == 'F') command(cmdFind);
    else if (inSearch && m.wParam == VK_ESCAPE) { SetWindowTextW(search_, L""); SetFocus(list_); }
    else if (inSearch && (m.wParam == VK_RETURN || m.wParam == VK_DOWN)) SetFocus(list_);
    else if (inSearch) return false;
    else if (ctrl && m.wParam == 'A') { ListView_SetItemState(list_, -1, LVIS_SELECTED, LVIS_SELECTED); }
    else if (m.wParam == VK_DELETE) command(cmdDelete);
    else if (m.wParam == VK_F2) command(cmdRename);
    else if (m.wParam == VK_BACK) { if (folder_ != Model::kRoot) navigate(model_.node(folder_).parent); }
    else return false;
    return true;
}

LRESULT App::message(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_SIZE: layout(); return 0;
        case WM_GETMINMAXINFO: {
            auto* m = reinterpret_cast<MINMAXINFO*>(lp);
            m->ptMinTrackSize = {scaled(hwnd_, 520), scaled(hwnd_, 320)};
            return 0;
        }
        case WM_ERASEBKGND: {
            RECT rc;
            GetClientRect(hwnd_, &rc);
            SetDCBrushColor(reinterpret_cast<HDC>(wp), palette().window);
            FillRect(reinterpret_cast<HDC>(wp), &rc, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            return 1;
        }
        case WM_CTLCOLOREDIT:
            SetTextColor(reinterpret_cast<HDC>(wp), palette().text);
            SetBkColor(reinterpret_cast<HDC>(wp), palette().window);
            return reinterpret_cast<LRESULT>(editBrush_);
        case WM_COMMAND:
            if (LOWORD(wp) == kSearchId && HIWORD(wp) == EN_CHANGE) {
                InvalidateRect(search_, nullptr, TRUE); // removes the painted hint
                SetTimer(hwnd_, kSearchTimer, 120, nullptr);
            }
            return 0;
        case WM_TIMER:
            KillTimer(hwnd_, wp);
            if (wp == kSearchTimer) refill();
            if (wp == kStatusTimer) updateStatus();
            if (wp == kUpdateTimer) showUpdate();
            return 0;
        case WM_NOTIFY: {
            auto* hdr = reinterpret_cast<NMHDR*>(lp);
            return hdr->hwndFrom == list_ ? listNotify(hdr) : 0;
        }
        case WM_SETFOCUS: SetFocus(list_); return 0;
        case kDropped: dropped(std::move(pendingDrop_)); return 0;
        case kActivate: activate(static_cast<int>(wp)); return 0;
        case kUnlockDrag: unlockForDrag(); return 0;
        case WM_CONTEXTMENU:
            if (reinterpret_cast<HWND>(wp) != list_) break;
            listMenu(lp);
            return 0;
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED:
        case WM_SYSCOLORCHANGE:
            if (msg != WM_SETTINGCHANGE || (lp && !wcscmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet")))
                applyTheme();
            return 0;
        case WM_DPICHANGED: {
            auto* r = reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            applyFonts();
            const UINT dpi = HIWORD(wp);
            for (int i = 0; i < 7; ++i)
                ListView_SetColumnWidth(list_, i, MulDiv(ListView_GetColumnWidth(list_, i), static_cast<int>(dpi),
                                                         static_cast<int>(columnDpi_)));
            columnDpi_ = dpi;
            layout();
            return 0;
        }
        case kUpdateResult: {
            std::unique_ptr<update::Result> r(reinterpret_cast<update::Result*>(lp));
            // A check the person asked for matters more than the automatic one.
            if (!update_ || r->manual) update_ = std::move(r);
            showUpdate();
            return 0;
        }
        case WM_CLOSE:
            if (runner_.busy()) { runner_.control.cancel = true; return 0; }
            DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY: {
            RevokeDragDrop(hwnd_);
            archive_.reset();
            std::error_code ec;
            for (auto& d : temps_) fs::remove_all(d, ec); // files still open elsewhere stay behind
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

LRESULT CALLBACK App::proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        app->hwnd_ = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    return app ? app->message(msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

// ---- Self test (used by CI) -------------------------------------------------
int App::selfTest(const fs::path& archive, const fs::path& screenshot, bool dark) {
    quiet_ = true;
    setThemeChoice(dark ? ThemeChoice::Dark : ThemeChoice::Light);
    applyTheme();
    open(archive);
    if (file_.empty() || rows_.empty()) return 2;
    // Drill into the first folder so the breadcrumbs and file rows are exercised.
    if (model_.node(rows_[0]).isDir) navigate(rows_[0]);
    MSG m;
    const uint64_t until = GetTickCount64() + 800;
    while (GetTickCount64() < until) {
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        Sleep(10);
    }
    if (ListView_GetItemCount(list_) != static_cast<int>(rows_.size())) return 3;
    if (screenshot.empty()) return 0;
    if (!saveWindowBitmap(hwnd_, screenshot.c_str())) return 4;

    // Every dialog is opened once and photographed, which also catches crashes in them.
    const fs::path folder = screenshot.parent_path(), mode = screenshot.stem();
    auto next = [&](const wchar_t* name) {
        Dialog::testShot = (folder / (mode.wstring() + L"-" + name + L".bmp")).wstring();
    };
    next(L"add");
    showAddDialog(hwnd_, {archive}, folder / L"example.7z");
    next(L"extract");
    showExtractDialog(hwnd_, file_, archiveStem(file_), 2);
    next(L"password");
    SetCapture(list_); // as during a double-click; the dialog must take the mouse back
    askPassword(hwnd_, false);
    if (Dialog::testCaptured) return 5;
    next(L"rename");
    askName(hwnd_, L"holiday photos.zip", false);
    next(L"integration");
    showIntegrationDialog(hwnd_);
    next(L"overwrite");
    askOverwrite(hwnd_, archive);
    next(L"progress");
    showProgressSample(hwnd_);
    next(L"info");
    showInfo();
    next(L"report");
    showReport(hwnd_, L"Test report", L"PASSED: 2 item(s) verified, no errors found.",
               {{L"File", 250}, {L"Result", 110}, {L"Size", 80}, {L"SHA-256", 440}},
               {{{L"readme.txt", L"OK", L"1 KB", std::wstring(64, L'a')}},
                {{L"src\\main.cpp", L"OK", L"4 KB", std::wstring(64, L'b')}}});
    Dialog::testShot.clear();
    if (!update::screenshot(hwnd_, folder / mode)) return 6;
    return 0;
}
} // namespace
} // namespace arc::ui

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int show) {
    using namespace arc;
    using namespace arc::ui;
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (FAILED(OleInitialize(nullptr))) return 1;
    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_LISTVIEW_CLASSES | ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    initDarkModeSupport();
    refreshPalette();

    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> args(argv + 1, argv + argc);
    LocalFree(argv);
    const bool testing = args.size() >= 2 && args[0] == L"--selftest";

    int result = 1;
    // Commands from the Explorer menu and the installer run without the main window.
    if (!args.empty() && args[0].rfind(L"--", 0) == 0 && !testing) {
        try {
            if (!Canvas::init()) throw Error(Status::Failed, "Direct2D is not available");
            if (!runCommandLine(args, result)) result = 2;
        } catch (const std::exception& e) {
            MessageBoxW(nullptr, widen(e.what()).c_str(), L"ARC", MB_ICONERROR);
        }
        Canvas::shutdown();
        OleUninitialize();
        return result;
    }
    try {
        initEngine();
        if (!Canvas::init()) throw Error(Status::Failed, "Direct2D is not available");
        App app;
        if (app.create(testing ? SW_SHOWNOACTIVATE : show)) {
            if (testing) {
                const fs::path shot = args.size() >= 3 ? fs::path(args[2]) : fs::path();
                result = app.selfTest(args[1], shot, args.size() >= 4 && args[3] == L"dark");
                DestroyWindow(app.window());
            } else {
                if (!args.empty()) app.open(args[0]);
                app.checkForUpdates(false);
                MSG m;
                while (GetMessageW(&m, nullptr, 0, 0) > 0) {
                    if (app.handleKey(m)) continue;
                    TranslateMessage(&m);
                    DispatchMessageW(&m);
                }
                result = 0;
            }
        }
    } catch (const std::exception& e) {
        if (!testing) MessageBoxW(nullptr, widen(e.what()).c_str(), L"ARC", MB_ICONERROR);
        result = 1;
    }
    Canvas::shutdown();
    OleUninitialize();
    return result;
}
