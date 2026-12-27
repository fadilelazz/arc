// arc-gui: the main window.
#include "bars.h"
#include "dialogs.h"
#include "dragdrop.h"
#include "model.h"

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
    cmdAdd = 1, cmdExtract, cmdTest, cmdView, cmdDelete, cmdFind, cmdInfo, cmdSettings,
    cmdOpen = 100, cmdClose, cmdThemeSystem, cmdThemeLight, cmdThemeDark, cmdLowPriority
};
constexpr int kSearchId = 50;
constexpr UINT kDropped = WM_APP + 10;
constexpr UINT_PTR kSearchTimer = 1, kStatusTimer = 2;
const wchar_t* kRegKey = L"Software\\arc";

std::wstring number(uint64_t n) {
    std::wstring s = std::to_wstring(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), L",");
    return s;
}
std::wstring bytes(uint64_t n) {
    wchar_t b[64] = L"";
    StrFormatByteSizeW(static_cast<LONGLONG>(n), b, 64);
    return b;
}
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
std::wstring stemOf(const fs::path& p) {
    fs::path name = p.filename().stem();
    if (p.extension() == L".001") name = name.stem();
    if (name.extension() == L".tar") name = name.stem();
    return name.wstring();
}
bool looksLikeArchive(const fs::path& p) {
    static const wchar_t* kExt[] = {L".7z", L".zip", L".rar", L".tar", L".gz", L".tgz", L".bz2", L".tbz2", L".xz",
                                    L".txz", L".zst", L".tzst", L".iso", L".cab", L".001"};
    const std::wstring e = lowerCase(p.extension().wstring());
    std::error_code ec;
    return fs::is_regular_file(p, ec) && std::any_of(std::begin(kExt), std::end(kExt), [&](auto k) { return e == k; });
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
    void open(const fs::path& file);
    int selfTest(const fs::path& archive, const fs::path& screenshot, bool dark);

private:
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK listProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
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
    void extractTo(const fs::path& destination, const std::vector<int>& nodes);
    void testArchive();
    void viewSelected();
    void deleteSelected();
    void showInfo();
    void showSettings();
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
};

// ---- Window setup -----------------------------------------------------------
bool App::create(int show) {
    setThemeChoice(static_cast<ThemeChoice>((std::min)(readSetting(L"Theme", 0), DWORD{2})));
    runner_.lowPriority = readSetting(L"LowPriority", 0) != 0;
    runner_.password = [this](int attempt) -> std::optional<std::wstring> {
        if (attempt == 0 && password_) return password_;
        if (quiet_) return std::nullopt;
        auto p = askPassword(hwnd_, attempt > 0);
        if (p) password_ = p;
        return p;
    };

    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.lpszClassName = L"ArcMain";
    RegisterClassW(&wc);
    const UINT dpi = GetDpiForSystem();
    hwnd_ = CreateWindowExW(0, L"ArcMain", L"arc", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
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
    SendMessageW(search_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Search  (* and ? work)"));

    list_ = CreateWindowExW(0, WC_LISTVIEWW, L"",
                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS |
                                LVS_SHAREIMAGELISTS,
                            0, 0, 0, 0, hwnd_, nullptr, wc.hInstance, nullptr);
    ListView_SetExtendedListViewStyle(list_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
    SetWindowSubclass(list_, listProc, 1, reinterpret_cast<DWORD_PTR>(this));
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
    applyControlTheme(list_, L"DarkMode_Explorer");
    applyControlTheme(ListView_GetHeader(list_), L"DarkMode_ItemsView");
    applyControlTheme(search_, L"DarkMode_CFD");
    ListView_SetBkColor(list_, p.window);
    ListView_SetTextBkColor(list_, p.window);
    ListView_SetTextColor(list_, p.text);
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
    SetWindowTextW(hwnd_, open ? (displayName(file_.filename().wstring()) + L" - arc").c_str() : L"arc");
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
        case LVN_ITEMACTIVATE: {
            const int i = reinterpret_cast<NMITEMACTIVATE*>(hdr)->iItem;
            if (i < 0 || static_cast<size_t>(i) >= rows_.size()) return 0;
            const int node = rows_[static_cast<size_t>(i)];
            if (model_.node(node).isDir) {
                SetWindowTextW(search_, L"");
                KillTimer(hwnd_, kSearchTimer);
                navigate(node);
            } else command(cmdView);
            return 0;
        }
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

// The header reports to the list view, so its dark text colour is set here.
LRESULT CALLBACK App::listProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_NOTIFY && reinterpret_cast<NMHDR*>(lp)->code == NM_CUSTOMDRAW) {
        auto* cd = reinterpret_cast<NMCUSTOMDRAW*>(lp);
        if (cd->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
        if (cd->dwDrawStage == CDDS_ITEMPREPAINT) {
            SetTextColor(cd->hdc, palette().text);
            return CDRF_DODEFAULT;
        }
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(h, listProc, id);
    return DefSubclassProc(h, msg, wp, lp);
}

// ---- Actions ----------------------------------------------------------------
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
    std::wstring text;
    for (size_t i = 0; i < r.problems.size() && i < 12; ++i)
        text += displayName(r.problems[i].path) + L": " + widen(r.problems[i].reason) + L"\n";
    if (r.problems.size() > 12) text += L"... and " + number(r.problems.size() - 12) + L" more";
    choose(hwnd_, number(r.problems.size()) + L" problem(s)", text, {L"OK"});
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

void App::open(const fs::path& file) {
    const auto previous = password_;
    password_.reset();
    SetWindowTextW(search_, L"");
    KillTimer(hwnd_, kSearchTimer);
    if (!guard([&] { load(file); })) password_ = previous;
    updateChrome();
    refill();
}

void App::createNew(const std::vector<fs::path>& inputs) {
    if (inputs.empty()) return;
    const std::wstring name = (inputs.size() == 1 ? stemOf(inputs[0]) : inputs[0].parent_path().filename().wstring());
    const auto out = pickSaveArchive(hwnd_, (name.empty() ? L"archive" : name) + L".7z");
    if (!out) return;
    CreateOptions options;
    if (!formatFromName(*out, options)) throw Error(Status::Unsupported, "unknown archive extension");
    Report r;
    runner_.run(hwnd_, L"Compressing", [&] { r = createArchive(*out, inputs, options, runner_.callbacks()); });
    open(*out);
    report(r, L"");
}

void App::addInto(const std::vector<fs::path>& inputs) {
    const std::wstring folder = model_.path(folder_);
    const fs::path file = file_;
    Report r;
    archive_.reset(); // Windows cannot replace a file that is still open
    std::exception_ptr failure;
    try {
        runner_.run(hwnd_, L"Adding", [&] { r = Archive::update(file, {}, inputs, folder, runner_.callbacks()); });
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
void App::extractTo(const fs::path& destination, const std::vector<int>& nodes) {
    if (!archive_) return;
    const std::vector<uint32_t> indices = model_.indices(nodes);
    if (!nodes.empty() && indices.empty()) return;
    const std::wstring base = nodes.empty() ? L"" : model_.path(folder_);
    Report r;
    runner_.run(hwnd_, L"Extracting",
                [&] { r = archive_->extract(destination, Overwrite::Ask, indices, base); });
    report(r, L"");
}

void App::extractCommand() {
    if (!archive_) return;
    const auto nodes = selection();
    const std::wstring name = stemOf(file_);
    const std::wstring what = nodes.empty() ? L"Extract everything" : L"Extract " + number(nodes.size()) + L" item(s)";
    const int c = choose(hwnd_, what, file_.parent_path().wstring(),
                         {L"Extract here", L"Extract to " + name + L"\\", L"Extract to..."});
    if (c == 0) extractTo(file_.parent_path(), nodes);
    if (c == 1) extractTo(file_.parent_path() / name, nodes);
    if (c == 2)
        if (auto f = pickFolder(hwnd_, L"Extract to")) extractTo(*f, nodes);
}

void App::testArchive() {
    if (!archive_) return;
    Report r;
    runner_.run(hwnd_, L"Testing", [&] { r = archive_->test(); });
    report(r, L"No errors found in " + number(r.ok) + L" item(s).");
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
    const fs::path file = file_;
    const std::wstring folder = model_.path(folder_);
    std::error_code ec;
    // Item numbers are only valid for the file that was listed.
    if (fs::file_size(file, ec) != fileSize_ || fileMTime(file) != fileTime_) {
        open(file);
        throw Error(Status::Failed, "the archive changed on disk and was reloaded; select the items again");
    }
    Report r;
    archive_.reset();
    std::exception_ptr failure;
    try {
        runner_.run(hwnd_, L"Deleting", [&] { r = Archive::update(file, indices, {}, L"", runner_.callbacks()); });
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
    report(r, L"");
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
    std::wstring t = L"Format: " + format_ + L"\nFiles: " + number(model_.fileCount()) + L"\nFolder entries: " +
                     number(folders) + L"\nUnpacked size: " + bytes(total) + L"\nPacked size: " + bytes(packed) +
                     L"\nSize on disk: " + bytes(onDisk);
    if (total) t += L"\nRatio: " + std::to_wstring(onDisk * 100 / total) + L"%";
    t += L"\nEncrypted items: " + number(encrypted);
    t += L"\nMethod: ";
    for (size_t i = 0; i < methods.size(); ++i) t += (i ? L", " : L"") + displayName(methods[i]);
    const auto nodes = selection();
    if (nodes.size() == 1) {
        const Node& n = model_.node(nodes[0]);
        t += L"\n\nSelected: " + displayName(n.name) + L"\nSize: " + bytes(n.size) + L"\nCRC32: " +
             (n.crc ? cell(n, Column::Crc) : L"not stored");
    }
    choose(hwnd_, displayName(file_.filename().wstring()), t, {L"Close"});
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
    POINT p;
    GetCursorPos(&p);
    const int id = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    if (id) command(id);
}

void App::beginDrag() {
    const auto nodes = selection();
    if (!archive_ || nodes.empty() || runner_.busy()) return;
    guard([&] {
        const fs::path dir = newTempDir();
        const std::wstring base = model_.path(folder_);
        const fs::path safeBase = safeRelativePath(base).value_or(fs::path());
        std::vector<fs::path> files;
        for (int n : nodes)
            if (auto rel = safeRelativePath(model_.path(n)))
                files.push_back(dir / (safeBase.empty() ? *rel : rel->lexically_relative(safeBase)));
        if (files.empty()) return;
        const auto indices = model_.indices(nodes);
        // Nothing is extracted until the user actually drops.
        const std::function<bool()> materialize = [&] {
            return guard([&] {
                Report r;
                runner_.run(hwnd_, L"Extracting",
                            [&] { r = archive_->extract(dir, Overwrite::All, indices, base); });
                if (!r.problems.empty()) {
                    report(r, L"");
                    throw Error(Status::Cancelled, "incomplete"); // never hand over a partial set
                }
            });
        };
        dragging_ = true;
        dragFilesOut(files, materialize);
        dragging_ = false;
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
            case cmdView: viewSelected(); break;
            case cmdDelete: deleteSelected(); break;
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
            if (LOWORD(wp) == kSearchId && HIWORD(wp) == EN_CHANGE) SetTimer(hwnd_, kSearchTimer, 120, nullptr);
            return 0;
        case WM_TIMER:
            KillTimer(hwnd_, wp);
            if (wp == kSearchTimer) refill();
            if (wp == kStatusTimer) updateStatus();
            return 0;
        case WM_NOTIFY: {
            auto* hdr = reinterpret_cast<NMHDR*>(lp);
            return hdr->hwndFrom == list_ ? listNotify(hdr) : 0;
        }
        case WM_SETFOCUS: SetFocus(list_); return 0;
        case kDropped: dropped(std::move(pendingDrop_)); return 0;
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
bool saveBitmap(HWND h, const fs::path& out) {
    RECT r;
    GetWindowRect(h, &r);
    const int w = r.right - r.left, ht = r.bottom - r.top;
    HDC screen = GetDC(nullptr), mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, ht, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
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
        ok = f.create(out) && f.write(&fh, sizeof fh) && f.write(&bi.bmiHeader, sizeof(BITMAPINFOHEADER)) &&
             f.write(pixels, size);
        SelectObject(mem, old);
        DeleteObject(bmp);
    }
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return ok;
}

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
    return screenshot.empty() || saveBitmap(hwnd_, screenshot) ? 0 : 4;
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
        if (!testing) MessageBoxW(nullptr, widen(e.what()).c_str(), L"arc", MB_ICONERROR);
        result = 1;
    }
    Canvas::shutdown();
    OleUninitialize();
    return result;
}
