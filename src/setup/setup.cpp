// The setup and the uninstaller: one window, one look, following the Windows light or dark setting.
//   ARC-x.y.z-setup.exe [--quiet] [--dir <folder>] [--types default|none|zip,7z,...] [--menu on|off]
//   uninstall.exe       [--modify] [--quiet] [--keep-integration] [--delete-settings]
//   either             --shots <folder>     pictures of every page, light and dark (CI)
#include "engine.h"
#include "../ui/fluent.h"
#include "../common/shellnames.h"
#include "../ui/dialogs.h"

#include <objidl.h>
#include <algorithm>
using std::max;
using std::min;
#include <gdiplus.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <map>
#include <thread>

// The other dialogs of ARC.exe are not linked in, only this helper of theirs is needed.
namespace arc::ui {
std::wstring widen(const std::string& s) {
    std::wstring out(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), static_cast<int>(out.size()));
    return out;
}
}

namespace {
using namespace arc;
using namespace arc::setup;
using namespace arc::ui;
using namespace arc::ui::fluent;
namespace integration = arc::integration;

constexpr UINT kProgress = WM_APP + 1, kFinished = WM_APP + 2;

// ---- Messages ----------------------------------------------------------------
class Message final : public Window {
public:
    bool accepted = false;
    Message(HWND owner, const std::wstring& title, const std::wstring& body, const wchar_t* yes, bool cancel)
        : Window(owner, L"ARC", 200), title_(title), body_(body) {
        ready_ = true;
        add(Kind::Primary, IDOK, yes, cancel ? 340 : 448, 152, 92, 32, Back::Footer);
        if (cancel) add(Kind::Secondary, IDCANCEL, L"Cancel", 440, 152, 100, 32, Back::Footer);
    }

private:
    std::wstring title_, body_;
    void paint(HDC dc) override {
        footer(dc);
        text(dc, title_, 24, 18, 512, 30, colors().text, Title, DT_SINGLELINE);
        text(dc, body_, 24, 56, 512, 76, colors().text);
    }
    void command(int) override {
        accepted = true;
        close();
    }
};

void showProblem(HWND owner, const std::wstring& body) {
    Message(owner, L"Something went wrong", body, L"OK", false).run();
}
// False if the person gives up rather than closing ARC.
bool waitUntilClosed(HWND owner, const fs::path& folder) {
    while (programRunning(folder)) {
        Message m(owner, L"ARC is open", L"Close every ARC window, then try again.", L"Try again", true);
        m.run();
        if (!m.accepted) return false;
    }
    return true;
}

// ---- Customize right-click items ---------------------------------------------
const std::pair<unsigned, const wchar_t*> kActions[] = {
    {kMenuExtractHere, L"Extract Here"},       {kMenuExtractNamed, L"Extract to folder\\"},
    {kMenuExtractTo, L"Extract files..."},     {kMenuTest, L"Test archive"},
    {kMenuCompress7z, L"Compress to .7z"},     {kMenuCompressZip, L"Compress to .zip"},
    {kMenuAdd, L"Add to archive..."}};

class Customize final : public Window {
public:
    unsigned items;
    Customize(HWND owner, unsigned current) : Window(owner, L"Customize menu", 372), items(current) {
        ready_ = true;
        int y = 62;
        for (int i = 0; i < 7; ++i, y += i == 4 ? 44 : 32) {
            add(Kind::Check, 100 + i, kActions[i].second, 36, y, 300, 26);
            check(100 + i, current & kActions[i].first);
        }
        add(Kind::Primary, IDOK, L"OK", 340, 324, 92, 32, Back::Footer);
        add(Kind::Secondary, IDCANCEL, L"Cancel", 440, 324, 100, 32, Back::Footer);
    }

private:
    void paint(HDC dc) override {
        footer(dc);
        text(dc, L"Menu actions", 24, 16, 400, 30, colors().text, Title, DT_SINGLELINE);
        solid(dc, box(36, 192, 488, 1), colors().line); // extract above, compress below
    }
    void command(int id) override {
        if (id != IDOK) return;
        items = 0;
        for (int i = 0; i < 7; ++i)
            if (checked(100 + i)) items |= kActions[i].first;
        close();
    }
};

// ---- Setup and uninstaller ----------------------------------------------------
enum class Page { Install, Integrate, Uninstall, Removed };
enum Id {
    idFolder = 10, idBrowse, idAll, idUpdates, idMenu, idSubmenu, idIcon, idCustomize, idRemove, idSettings, idType = 100
};
// In the order shown: the common formats first.
const wchar_t* kTypes[] = {L".zip", L".rar", L".7z",  L".tar",  L".gz",  L".bz2", L".xz",  L".zst",
                           L".iso", L".cab", L".tgz", L".tbz2", L".txz", L".tzst", L".001"};
constexpr int kTypeCount = 15;

std::wstring upperName(const wchar_t* extension) {
    std::wstring s = extension + 1;
    CharUpperBuffW(s.data(), static_cast<DWORD>(s.size()));
    return s;
}

class Main final : public Window {
public:
    int exitCode = 1;
    bool removedSelf = false;

    Main(Page page, const fs::path& folder)
        : Window(nullptr, page == Page::Uninstall ? L"Uninstall ARC" : L"ARC Setup", 372), folder_(folder) {
        ready_ = true;
        show(page);
    }
    ~Main() override {
        if (worker_.joinable()) worker_.join();
    }

    void show(Page page) {
        clearControls();
        page_ = page;
        busy_ = false;
        const int h = page == Page::Integrate ? 510 : page == Page::Install ? 372 : 340;
        resize(h);
        const int buttons = h - kFooter + 16;
        if (page == Page::Install) {
            addEdit(idFolder, folder_.wstring(), 42, 151, 368, 20);
            add(Kind::Secondary, idBrowse, L"Browse...", 432, 144, 96, 34);
            add(Kind::Check, idUpdates, L"Check GitHub once a day for a new version", 28, 268, 420, 26);
            check(idUpdates, updates_);
            add(Kind::Primary, IDOK, L"Install", 340, buttons, 92, 32, Back::Footer);
            add(Kind::Secondary, IDCANCEL, L"Cancel", 440, buttons, 92, 32, Back::Footer);
        } else if (page == Page::Integrate) {
            add(Kind::Link, idAll, L"Select all", 436, 81, 96, 26);
            for (int i = 0; i < kTypeCount; ++i) {
                add(Kind::Check, idType + i, upperName(kTypes[i]), 46 + i % 5 * 98, 118 + i / 5 * 30, 82, 26, Back::Card);
                check(idType + i, choices_.types.count(kTypes[i]) != 0);
            }
            add(Kind::Switch, idMenu, L"Enable Explorer right-click menu", 44, 270, 472, 28, Back::Card);
            add(Kind::Switch, idSubmenu, L"Group actions under an ARC submenu", 44, 312, 472, 28, Back::Card);
            add(Kind::Switch, idIcon, L"Show ARC icon in menu", 44, 354, 472, 28, Back::Card);
            add(Kind::Secondary, idCustomize, L"Customize items...", 372, 395, 144, 30, Back::Card);
            add(Kind::Primary, IDOK, L"Finish", 440, buttons, 92, 32, Back::Footer);
            check(idMenu, choices_.menu);
            check(idSubmenu, choices_.options.submenu);
            check(idIcon, choices_.options.icon);
            refreshToggles();
        } else if (page == Page::Uninstall) {
            add(Kind::Check, idRemove, L"Remove file associations and right-click menu", 30, 108, 440, 26);
            add(Kind::Check, idSettings, L"Delete saved settings and preferences", 30, 160, 440, 26);
            check(idRemove, true);
            add(Kind::Primary, IDOK, L"Uninstall", 340, buttons, 92, 32, Back::Footer);
            add(Kind::Secondary, IDCANCEL, L"Cancel", 440, buttons, 92, 32, Back::Footer);
        } else {
            add(Kind::Primary, IDOK, L"Close", 440, buttons, 92, 32, Back::Footer);
        }
        if (HWND first = GetDlgItem(hwnd, IDOK); first && IsWindowVisible(hwnd)) SetFocus(first);
        repaint();
    }

    void load(const Choices& c) { choices_ = c; }

    // Screenshots only: a half-finished progress bar.
    void sampleProgress() {
        busy_ = true;
        shown_ = 0.62;
        repaint();
    }

private:
    Page page_ = Page::Install;
    fs::path folder_;
    Choices choices_;
    std::thread worker_;
    std::wstring error_;
    double target_ = 0, shown_ = 0;
    bool busy_ = false, finished_ = false;
    bool updates_ = integration::autoUpdateCheck();

    void refreshToggles() {
        const bool menu = checked(idMenu);
        for (int id : {idSubmenu, idIcon, idCustomize}) enable(id, menu);
        bool all = true;
        for (int i = 0; i < kTypeCount; ++i) all &= checked(idType + i);
        label(idAll, all ? L"Clear" : L"Select all");
    }

    void paint(HDC dc) override {
        const Colors k = colors();
        footer(dc);
        if (page_ == Page::Integrate) {
            icon(dc, 28, 22, 40);
            text(dc, L"Configure integration", 82, 18, 440, 28, k.text, Title, DT_SINGLELINE);
            text(dc, L"ARC is installed. Choose how it works with Explorer.", 82, 48, 450, 22, k.subtle);
            text(dc, L"File types", 28, 84, 200, 22, k.text, Bold);
            roundRect(dc, box(28, 108, 504, 104), px(8), k.card, k.line);
            text(dc, L"Windows may still ask you to choose ARC the first time you open some types.", 28, 216, 504, 20,
                 k.subtle);
            text(dc, L"Right-click menu", 28, 240, 200, 22, k.text, Bold);
            roundRect(dc, box(28, 263, 504, 170), px(8), k.card, k.line);
            for (int y : {305, 347, 389}) solid(dc, box(29, y, 502, 1), k.line);
            text(dc, L"Menu actions", 44, 400, 200, 22, k.text);
            return;
        }
        icon(dc, 28, 24, 56);
        if (page_ == Page::Install) {
            text(dc, L"ARC", 100, 20, 80, 42, k.text, Hero, DT_SINGLELINE);
            text(dc, L"Version " ARC_VERSION_W, 176, 36, 200, 22, k.subtle);
            text(dc, L"Fast, free, open-source archive manager", 101, 62, 420, 22, k.subtle);
            text(dc, L"Install location", 28, 118, 200, 22, k.text, Bold);
            roundRect(dc, box(28, 144, 394, 34), px(6), k.card, k.line);
            if (!busy_)
                text(dc, L"Free and open source, powered by 7-Zip and libzstd.\n"
                         L"No ads, no nag screens, no shortcuts.\n"
                         L"Installs for your account only; no administrator rights needed.",
                     28, 198, 504, 66, k.subtle);
            else
                zipper(dc, 28, 222, 504, shown_, L"Installing...");
        } else {
            const bool gone = page_ == Page::Removed;
            text(dc, gone ? L"ARC was removed" : L"Uninstall ARC", 100, 28, 420, 30, k.text, Title, DT_SINGLELINE);
            text(dc, L"Version " ARC_VERSION_W, 100, 60, 300, 22, k.subtle);
            if (gone) {
                text(dc, L"The program files have been deleted. Thank you for using ARC.", 28, 120, 504, 44, k.text);
            } else {
                text(dc, L"Leave ticked unless you will reinstall to the same folder.", 57, 135, 470, 20, k.subtle);
                text(dc, L"Theme, priority and menu choices.", 57, 187, 470, 20, k.subtle);
                if (busy_) zipper(dc, 28, 226, 504, shown_, L"Removing...");
            }
        }
    }

    void closing() override {
        if (busy_) return; // never stop half way
        if (page_ == Page::Integrate || page_ == Page::Removed) exitCode = 0;
        close();
    }

    void start(std::function<void(const Steps&)> work) {
        busy_ = true;
        finished_ = false;
        error_.clear();
        target_ = shown_ = 0;
        for (int id : std::initializer_list<int>{idFolder, idBrowse, idUpdates, idRemove, idSettings, IDOK, IDCANCEL})
            if (GetDlgItem(hwnd, id)) enable(id, false);
        SetTimer(hwnd, 1, 15, nullptr);
        if (worker_.joinable()) worker_.join();
        const HWND window = hwnd;
        worker_ = std::thread([this, window, work = std::move(work)] {
            try {
                work([window](int done, int total) { PostMessageW(window, kProgress, done, total); });
            } catch (const std::exception& e) {
                error_ = widen(e.what()); // read on the UI thread only after kFinished
            }
            PostMessageW(window, kFinished, 0, 0);
        });
        repaint();
    }

    LRESULT other(UINT msg, WPARAM wp, LPARAM lp) override {
        if (msg == kProgress) {
            target_ = static_cast<double>(wp) / max<double>(1.0, static_cast<double>(lp));
            return 0;
        }
        if (msg == kFinished) {
            finished_ = true;
            target_ = 1;
            return 0;
        }
        if (msg == WM_TIMER) {
            // Eases towards the real progress, so quick steps still move smoothly.
            shown_ = min(target_, shown_ + max(0.008, (target_ - shown_) * 0.18));
            repaint();
            if (finished_ && (shown_ >= 1 || !error_.empty())) {
                KillTimer(hwnd, 1);
                done();
            }
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    void done() {
        worker_.join();
        busy_ = false;
        if (!error_.empty()) {
            const std::wstring message = error_;
            const bool remove = page_ == Page::Uninstall && checked(idRemove);
            const bool settings = page_ == Page::Uninstall && checked(idSettings);
            show(page_);
            if (page_ == Page::Uninstall) {
                check(idRemove, remove);
                check(idSettings, settings);
            }
            showProblem(hwnd, message);
            return;
        }
        if (page_ == Page::Install) {
            choices_ = hadChoices_ ? currentChoices() : defaultChoices();
            show(Page::Integrate);
        } else {
            removedSelf = true;
            exitCode = 0;
            show(Page::Removed);
        }
    }
    bool hadChoices_ = false;

    void command(int id) override {
        if (id >= idType && id < idType + kTypeCount) refreshToggles();
        if (id == idMenu) refreshToggles();
        if (id == idAll) {
            bool all = true;
            for (int i = 0; i < kTypeCount; ++i) all &= checked(idType + i);
            for (int i = 0; i < kTypeCount; ++i) check(idType + i, !all);
            refreshToggles();
        }
        if (id == idCustomize) {
            Customize c(hwnd, choices_.options.items);
            c.run();
            choices_.options.items = c.items;
        }
        if (id == idBrowse)
            if (auto picked = pickFolder(hwnd, L"Install ARC in")) {
                // ARC gets a folder of its own inside whatever was picked.
                fs::path p = *picked;
                if (lstrcmpiW(p.filename().c_str(), L"ARC") != 0) p /= L"ARC";
                SetDlgItemTextW(hwnd, idFolder, p.c_str());
            }
        if (id != IDOK) return;

        if (page_ == Page::Install) {
            wchar_t text[1024] = L"";
            GetDlgItemTextW(hwnd, idFolder, text, 1024);
            const fs::path folder = fs::path(text).lexically_normal();
            if (const auto problem = folderProblem(folder); !problem.empty()) {
                showProblem(hwnd, problem);
                return;
            }
            const auto previous = installedFolder();
            if (!waitUntilClosed(hwnd, folder) || (previous && !waitUntilClosed(hwnd, *previous))) return;
            folder_ = folder;
            updates_ = checked(idUpdates);
            integration::setAutoUpdateCheck(updates_);
            hadChoices_ = previous && hasChoices();
            start([folder](const Steps& p) { install(folder, p); });
        } else if (page_ == Page::Integrate) {
            choices_.types.clear();
            for (int i = 0; i < kTypeCount; ++i)
                if (checked(idType + i)) choices_.types.insert(kTypes[i]);
            choices_.menu = checked(idMenu);
            choices_.options.submenu = checked(idSubmenu);
            choices_.options.icon = checked(idIcon);
            try {
                apply(folder_, choices_);
                exitCode = 0;
                close();
            } catch (const std::exception& e) {
                showProblem(hwnd, widen(e.what()));
            }
        } else if (page_ == Page::Uninstall) {
            if (!waitUntilClosed(hwnd, folder_)) return;
            const bool remove = checked(idRemove), settings = checked(idSettings);
            const fs::path folder = folder_;
            start([folder, remove, settings](const Steps& p) { uninstall(folder, remove, settings, p); });
        } else {
            close();
        }
    }
};

// ---- Screenshots --------------------------------------------------------------
bool savePng(HWND window, const fs::path& file) {
    RECT r;
    GetClientRect(window, &r);
    HDC screen = GetDC(nullptr), mem = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, r.right, r.bottom);
    HGDIOBJ old = SelectObject(mem, bitmap);
    PrintWindow(window, mem, 1 /* PW_CLIENTONLY */ | 2 /* PW_RENDERFULLCONTENT */);
    SelectObject(mem, old);
    const CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    bool ok;
    {
        Gdiplus::Bitmap image(bitmap, nullptr);
        ok = image.Save(file.c_str(), &png, nullptr) == Gdiplus::Ok;
    }
    DeleteObject(bitmap);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return ok;
}

void settle() {
    const ULONGLONG until = GetTickCount64() + 500;
    MSG m;
    while (GetTickCount64() < until) {
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        Sleep(10);
    }
}

// Changes nothing on the computer: pages are only drawn.
int screenshots(const fs::path& out) {
    fs::create_directories(out);
    Window::forced_ = true;
    bool ok = true;
    for (const bool dark : {false, true}) {
        setThemeChoice(dark ? ThemeChoice::Dark : ThemeChoice::Light);
        const std::wstring mode = dark ? L"setup-dark-" : L"setup-light-";
        Main w(Page::Install, defaultFolder());
        // The constructor follows the saved setting, so choose again.
        auto shot = [&](Window& target, const wchar_t* name) {
            setThemeChoice(dark ? ThemeChoice::Dark : ThemeChoice::Light);
            applyWindowTheme(target.hwnd);
            ShowWindow(target.hwnd, SW_SHOWNOACTIVATE);
            RedrawWindow(target.hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
            settle();
            ok &= savePng(target.hwnd, out / (mode + name + L".png"));
        };
        shot(w, L"1-install");
        w.sampleProgress();
        shot(w, L"2-installing");
        w.load(defaultChoices());
        w.show(Page::Integrate);
        shot(w, L"3-integration");
        Customize c(w.hwnd, kMenuAllItems);
        shot(c, L"4-customize");
        ShowWindow(c.hwnd, SW_HIDE);
        w.show(Page::Uninstall);
        shot(w, L"5-uninstall");
        w.show(Page::Removed);
        shot(w, L"6-removed");
    }
    return ok ? 0 : 1;
}

// ---- Start --------------------------------------------------------------------
struct Args {
    bool quiet = false, modify = false, keepIntegration = false, deleteSettings = false;
    std::optional<fs::path> folder, shots;
    std::wstring types, menu;
};

bool parse(Args& a) {
    int count = 0;
    wchar_t** v = CommandLineToArgvW(GetCommandLineW(), &count);
    bool ok = true;
    for (int i = 1; i < count; ++i) {
        const std::wstring s = v[i];
        const bool more = i + 1 < count;
        if (s == L"--quiet") a.quiet = true;
        else if (s == L"--modify") a.modify = true;
        else if (s == L"--keep-integration") a.keepIntegration = true;
        else if (s == L"--delete-settings") a.deleteSettings = true;
        else if (s == L"--dir" && more) a.folder = fs::path(v[++i]).lexically_normal();
        else if (s == L"--shots" && more) a.shots = fs::absolute(v[++i]);
        else if (s == L"--types" && more) a.types = v[++i];
        else if (s == L"--menu" && more) a.menu = v[++i];
        else ok = false;
    }
    LocalFree(v);
    return ok;
}

int quietInstall(const Args& a) {
    const auto previous = installedFolder();
    const fs::path folder = a.folder ? *a.folder : previous.value_or(defaultFolder());
    if (!folderProblem(folder).empty() || programRunning(folder)) return 1;
    const bool had = previous && hasChoices();
    install(folder, [](int, int) {});
    Choices c = had ? currentChoices() : defaultChoices();
    if (a.types == L"none") c.types.clear();
    else if (a.types == L"default") c.types = defaultChoices().types;
    else if (!a.types.empty()) {
        c.types.clear();
        for (auto& t : integration::fileTypes())
            if ((L"," + a.types + L",").find(L"," + std::wstring(t.extension + 1) + L",") != std::wstring::npos)
                c.types.insert(t.extension);
    }
    if (!a.menu.empty()) c.menu = a.menu == L"on";
    apply(folder, c);
    return 0;
}

int start(const Args& a) {
    if (a.shots) return screenshots(*a.shots);
    if (hasPayload()) {
        if (a.quiet) return quietInstall(a);
        Main w(Page::Install, a.folder ? *a.folder : installedFolder().value_or(defaultFolder()));
        w.run();
        return w.exitCode;
    }
    // uninstall.exe acts only on the folder it was installed into, never on wherever a copy ends up.
    const fs::path folder = ownPath().parent_path();
    const auto installed = installedFolder();
    if (!installed || !sameFolder(*installed, folder)) {
        if (!a.quiet) showProblem(nullptr, L"ARC is not installed in this folder. Run the ARC setup again to repair it.");
        return 1;
    }
    if (a.modify) {
        Main w(Page::Install, folder);
        w.load(hasChoices() ? currentChoices() : defaultChoices());
        w.show(Page::Integrate);
        w.run();
        return w.exitCode;
    }
    if (a.quiet) {
        if (programRunning(folder)) return 1;
        uninstall(folder, !a.keepIntegration, a.deleteSettings, [](int, int) {});
        deleteSelfAfterExit();
        return 0;
    }
    Main w(Page::Uninstall, folder);
    w.run();
    if (w.removedSelf) deleteSelfAfterExit();
    return w.exitCode;
}
} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    fluent::Window::className_ = L"ArcSetup";
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32); // setups run from Downloads
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR gdiplus = 0;
    Gdiplus::GdiplusStartup(&gdiplus, &input, nullptr);
    initDarkModeSupport();
    DWORD theme = 0, size = sizeof theme; // the choice made inside ARC, if any
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\arc", L"Theme", RRF_RT_REG_DWORD, nullptr, &theme, &size);
    setThemeChoice(static_cast<ThemeChoice>(min<DWORD>(theme, 2)));

    // Two setups at once would fight over the same files.
    const HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\ArcSetup");
    const bool second = GetLastError() == ERROR_ALREADY_EXISTS;
    int result = 1;
    Args a;
    try {
        if (!parse(a)) result = 2;
        else if (!second) result = start(a);
        else if (HWND other = FindWindowW(L"ArcSetup", nullptr)) SetForegroundWindow(other);
    } catch (const std::exception& e) {
        if (!a.quiet) showProblem(nullptr, widen(e.what()));
    }
    if (single) CloseHandle(single);
    Gdiplus::GdiplusShutdown(gdiplus);
    CoUninitialize();
    return result;
}
