#include "dialogs.h"
#include "theme.h"
#include <commctrl.h>
#include <process.h>
#include <shobjidl.h>
#include <cwchar>
#include <exception>
#include <functional>

namespace arc::ui {
namespace {
constexpr UINT kCall = WM_APP + 1, kFinished = WM_APP + 2;

// Modal loop for a small window: runs until it is destroyed.
void pumpWhile(HWND window) {
    MSG m;
    while (IsWindow(window)) {
        const BOOL r = GetMessageW(&m, nullptr, 0, 0);
        if (r == 0) { PostQuitMessage(static_cast<int>(m.wParam)); break; }
        if (r < 0) break;
        if (!IsDialogMessageW(window, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
}

HWND child(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, scaled(parent, x), scaled(parent, y),
                             scaled(parent, w), scaled(parent, h), parent,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    static HFONT font = nullptr;
    if (!font) {
        NONCLIENTMETRICSW m{sizeof m};
        SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof m, &m, 0, GetDpiForWindow(parent));
        font = CreateFontIndirectW(&m.lfMessageFont);
    }
    SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return c;
}

HWND popup(HWND owner, const wchar_t* cls, WNDPROC proc, const std::wstring& title, int w, int h, void* param) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = cls;
    RegisterClassW(&wc);
    RECT r{0, 0, scaled(owner, w), scaled(owner, h)}, o{};
    AdjustWindowRectExForDpi(&r, WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME, GetDpiForWindow(owner));
    GetWindowRect(owner, &o);
    const int width = r.right - r.left, height = r.bottom - r.top;
    return CreateWindowExW(WS_EX_DLGMODALFRAME, cls, title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU,
                           (o.left + o.right - width) / 2, (o.top + o.bottom - height) / 2, width, height, owner,
                           nullptr, wc.hInstance, param);
}

struct PasswordState {
    std::optional<std::wstring> result;
    HWND edit = nullptr;
};

LRESULT CALLBACK passwordProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto* s = reinterpret_cast<PasswordState*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(h, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    if (msg == WM_COMMAND && s) {
        const int id = LOWORD(wp);
        if (id == 10) { // show password
            const bool show = SendDlgItemMessageW(h, 10, BM_GETCHECK, 0, 0) == BST_CHECKED;
            SendMessageW(s->edit, EM_SETPASSWORDCHAR, show ? 0 : 0x2022, 0);
            InvalidateRect(s->edit, nullptr, TRUE);
            return 0;
        }
        if (id == IDOK || id == IDCANCEL) {
            if (id == IDOK) {
                std::wstring t(static_cast<size_t>(GetWindowTextLengthW(s->edit)) + 1, L'\0');
                t.resize(static_cast<size_t>(GetWindowTextW(s->edit, t.data(), static_cast<int>(t.size()))));
                s->result = t;
            }
            DestroyWindow(h);
            return 0;
        }
    }
    if (msg == WM_CLOSE) { DestroyWindow(h); return 0; }
    return DefWindowProcW(h, msg, wp, lp);
}

template <class T>
struct Com {
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T* operator->() const { return p; }
};

std::optional<fs::path> itemPath(IShellItem* item) {
    PWSTR s = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &s))) return std::nullopt;
    fs::path p(s);
    CoTaskMemFree(s);
    return p;
}
} // namespace

std::wstring widen(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

int choose(HWND owner, const std::wstring& title, const std::wstring& message,
           const std::vector<std::wstring>& buttons) {
    std::vector<TASKDIALOG_BUTTON> b;
    for (size_t i = 0; i < buttons.size(); ++i) b.push_back({static_cast<int>(100 + i), buttons[i].c_str()});
    TASKDIALOGCONFIG c{};
    c.cbSize = sizeof c;
    c.hwndParent = owner;
    c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW | TDF_SIZE_TO_CONTENT;
    c.pszWindowTitle = L"arc";
    c.pszMainInstruction = title.c_str();
    c.pszContent = message.c_str();
    c.cButtons = static_cast<UINT>(b.size());
    c.pButtons = b.data();
    int pressed = 0;
    if (FAILED(TaskDialogIndirect(&c, &pressed, nullptr, nullptr)) || pressed < 100) return -1;
    return pressed - 100;
}
void showError(HWND owner, const std::wstring& message) { choose(owner, L"Something went wrong", message, {L"OK"}); }
bool confirm(HWND owner, const std::wstring& title, const std::wstring& message) {
    return choose(owner, title, message, {L"Yes", L"No"}) == 0;
}

std::vector<fs::path> pickFiles(HWND owner, const wchar_t* title, bool multiple) {
    std::vector<fs::path> out;
    Com<IFileOpenDialog> d;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d.p)))) return out;
    DWORD opts = 0;
    d->GetOptions(&opts);
    d->SetOptions(opts | FOS_FORCEFILESYSTEM | (multiple ? FOS_ALLOWMULTISELECT : 0));
    d->SetTitle(title);
    if (FAILED(d->Show(owner))) return out;
    Com<IShellItemArray> items;
    if (FAILED(d->GetResults(&items.p))) return out;
    DWORD n = 0;
    items->GetCount(&n);
    for (DWORD i = 0; i < n; ++i) {
        Com<IShellItem> it;
        if (SUCCEEDED(items->GetItemAt(i, &it.p)))
            if (auto p = itemPath(it.p)) out.push_back(*p);
    }
    return out;
}

std::optional<fs::path> pickFolder(HWND owner, const wchar_t* title) {
    Com<IFileOpenDialog> d;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d.p))))
        return std::nullopt;
    DWORD opts = 0;
    d->GetOptions(&opts);
    d->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_PICKFOLDERS);
    d->SetTitle(title);
    Com<IShellItem> it;
    if (FAILED(d->Show(owner)) || FAILED(d->GetResult(&it.p))) return std::nullopt;
    return itemPath(it.p);
}

std::optional<fs::path> pickSaveArchive(HWND owner, const std::wstring& suggested) {
    Com<IFileSaveDialog> d;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d.p))))
        return std::nullopt;
    const COMDLG_FILTERSPEC types[] = {{L"7z archive", L"*.7z"},         {L"ZIP archive", L"*.zip"},
                                       {L"TAR archive", L"*.tar"},       {L"TAR + Zstandard", L"*.tar.zst"},
                                       {L"TAR + XZ", L"*.tar.xz"},       {L"TAR + gzip", L"*.tar.gz"}};
    d->SetFileTypes(ARRAYSIZE(types), types);
    d->SetDefaultExtension(L"7z");
    d->SetFileName(suggested.c_str());
    d->SetTitle(L"Create archive");
    DWORD opts = 0;
    d->GetOptions(&opts);
    d->SetOptions((opts | FOS_FORCEFILESYSTEM) & ~FOS_OVERWRITEPROMPT); // the engine never overwrites
    Com<IShellItem> it;
    if (FAILED(d->Show(owner)) || FAILED(d->GetResult(&it.p))) return std::nullopt;
    return itemPath(it.p);
}

std::optional<std::wstring> askPassword(HWND owner, bool wrong) {
    PasswordState s;
    HWND h = popup(owner, L"ArcPassword", passwordProc, L"Password required", 340, 132, &s);
    if (!h) return std::nullopt;
    child(h, L"STATIC", wrong ? L"Wrong password. Try again:" : L"Enter the archive password:", 0, 16, 12, 308, 18, 0);
    s.edit = child(h, L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL, 16, 36, 308, 24, 11);
    child(h, L"BUTTON", L"Show password", WS_TABSTOP | BS_AUTOCHECKBOX, 16, 68, 160, 20, 10);
    child(h, L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, 150, 96, 84, 26, IDOK);
    child(h, L"BUTTON", L"Cancel", WS_TABSTOP, 240, 96, 84, 26, IDCANCEL);
    const bool wasEnabled = IsWindowEnabled(owner) != 0;
    EnableWindow(owner, FALSE);
    ShowWindow(h, SW_SHOW);
    SetFocus(s.edit);
    pumpWhile(h);
    EnableWindow(owner, wasEnabled);
    SetForegroundWindow(owner);
    return s.result;
}

Answer askOverwrite(HWND owner, const fs::path& file) {
    switch (choose(owner, L"Replace this file?", file.wstring(),
                   {L"Replace", L"Skip", L"Keep both", L"Replace all", L"Skip all", L"Cancel"})) {
        case 0: return Answer::Yes;
        case 1: return Answer::No;
        case 2: return Answer::Rename;
        case 3: return Answer::YesToAll;
        case 4: return Answer::NoToAll;
        default: return Answer::Cancel;
    }
}

// ---- Runner -----------------------------------------------------------------
void Runner::onUi(const std::function<void()>& f) {
    SendMessageW(sink_, kCall, 0, reinterpret_cast<LPARAM>(&f));
}

Callbacks Runner::callbacks() {
    Callbacks cb;
    cb.control = &control;
    cb.progress = [this](const Progress& p) {
        done_ = p.done;
        total_ = p.total;
        in_ = p.inBytes;
        out_ = p.outBytes;
    };
    cb.password = [this](int attempt) {
        std::optional<std::wstring> r;
        onUi([&] { if (password) r = password(attempt); });
        return r;
    };
    cb.overwrite = [this](const fs::path& p) {
        Answer a = Answer::Cancel;
        onUi([&] { a = askOverwrite(window_ ? window_ : owner_, p); });
        return a;
    };
    return cb;
}

LRESULT CALLBACK Runner::proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(h, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    auto* self = reinterpret_cast<Runner*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (self) {
        if (msg == kCall) {
            (*reinterpret_cast<const std::function<void()>*>(lp))();
            return 0;
        }
        if (msg == WM_TIMER) { self->refresh(); return 0; }
        if (msg == WM_COMMAND && LOWORD(wp) == 20) {
            self->control.pause = !self->control.pause;
            SetWindowTextW(self->pause_, self->control.pause ? L"Resume" : L"Pause");
            return 0;
        }
        if ((msg == WM_COMMAND && LOWORD(wp) == IDCANCEL) || msg == WM_CLOSE) {
            self->control.cancel = true;
            return 0;
        }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void Runner::showWindow(HWND owner, const std::wstring& title) {
    window_ = popup(owner, L"ArcProgress", proc, title, 420, 112, this);
    if (!window_) return;
    bar_ = child(window_, PROGRESS_CLASSW, L"", 0, 16, 16, 388, 16, 0);
    SendMessageW(bar_, PBM_SETRANGE32, 0, 1000);
    label_ = child(window_, L"STATIC", L"", 0, 16, 42, 388, 20, 0);
    pause_ = child(window_, L"BUTTON", L"Pause", WS_TABSTOP, 224, 74, 86, 28, 20);
    child(window_, L"BUTTON", L"Cancel", WS_TABSTOP, 318, 74, 86, 28, IDCANCEL);
    applyWindowTheme(window_);
    refresh();
    ShowWindow(window_, SW_SHOW);
}

void Runner::refresh() {
    if (!window_) return;
    const uint64_t done = done_, total = total_;
    SendMessageW(bar_, PBM_SETPOS, total ? static_cast<WPARAM>(done * 1000.0 / total) : 0, 0);
    const double seconds = (GetTickCount64() - started_) / 1000.0;
    const double speed = seconds > 0 ? done / seconds : 0;
    const uint64_t left = speed > 0 && total > done ? static_cast<uint64_t>((total - done) / speed) : 0;
    wchar_t text[200];
    int n = swprintf(text, 200, L"%.1f MB/s    elapsed %llu s    remaining %llu s", speed / 1048576.0,
                     static_cast<unsigned long long>(seconds), static_cast<unsigned long long>(left));
    const uint64_t in = in_, out = out_;
    if (in && out && n > 0) swprintf(text + n, 200 - n, L"    ratio %.0f%%", 100.0 * out / in);
    SetWindowTextW(label_, text);
}

namespace {
struct Job {
    const std::function<void()>* work;
    std::exception_ptr error;
    HWND sink;
};
unsigned __stdcall jobThread(void* p) {
    auto* job = static_cast<Job*>(p);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    try { (*job->work)(); } catch (...) { job->error = std::current_exception(); }
    CoUninitialize();
    PostMessageW(job->sink, kFinished, 0, 0);
    return 0;
}
}

void Runner::run(HWND owner, const std::wstring& title, const std::function<void()>& work) {
    if (busy_) return;
    owner_ = owner;
    // A hidden window receives calls from the worker, even while a dialog is pumping messages.
    if (!sink_) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"ArcSink";
        RegisterClassW(&wc);
        sink_ = CreateWindowExW(0, L"ArcSink", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, this);
    }
    busy_ = true;
    control.cancel = false;
    control.pause = false;
    done_ = total_ = in_ = out_ = 0;
    started_ = GetTickCount64();
    if (lowPriority) SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    EnableWindow(owner, FALSE);

    Job job{&work, nullptr, sink_};
    HANDLE thread = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, jobThread, &job, 0, nullptr));
    bool finished = !thread;
    if (!thread) job.error = std::make_exception_ptr(Error(Status::Failed, "cannot start a worker thread"));
    // The timer wakes the loop so the progress window opens even if no other message arrives.
    SetTimer(sink_, 1, 100, nullptr);
    bool quit = false;
    MSG m;
    while (!finished) {
        const BOOL got = GetMessageW(&m, nullptr, 0, 0);
        if (got < 0) break;
        if (got == 0) { quit = true; control.cancel = true; continue; } // keep serving the worker
        if (m.hwnd == sink_ && m.message == kFinished) break;
        if (!window_ && GetTickCount64() - started_ > 400) showWindow(owner, title);
        if (window_ && IsDialogMessageW(window_, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    if (thread) {
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
    if (quit) PostQuitMessage(0);
    KillTimer(sink_, 1);
    EnableWindow(owner, TRUE);
    if (window_) {
        DestroyWindow(window_);
        window_ = nullptr;
    }
    SetForegroundWindow(owner);
    if (lowPriority) SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS);
    busy_ = false;
    if (job.error) std::rethrow_exception(job.error);
}
}
