// The worker thread and the progress window.
#include "dialogs.h"
#include <process.h>
#include <algorithm>
#include <cwchar>
#include <exception>

namespace arc::ui {
namespace {
constexpr UINT kCall = WM_APP + 1, kFinished = WM_APP + 2;
enum { idBar = 40, idSpeed, idTime, idData, idRatio, idLow, idPause };

std::wstring clockText(uint64_t seconds) {
    wchar_t b[32];
    if (seconds >= 3600)
        swprintf(b, 32, L"%llu:%02llu:%02llu", static_cast<unsigned long long>(seconds / 3600),
                 static_cast<unsigned long long>(seconds / 60 % 60), static_cast<unsigned long long>(seconds % 60));
    else
        swprintf(b, 32, L"%llu:%02llu", static_cast<unsigned long long>(seconds / 60),
                 static_cast<unsigned long long>(seconds % 60));
    return b;
}

std::unique_ptr<Dialog> progressWindow(HWND owner, const std::wstring& title, bool lowPriority) {
    auto d = std::make_unique<Dialog>(owner, title, 460, 184);
    d->progress(idBar, 20, 18, 420, 14);
    d->label(L"Working...", 20, 44, 210, 18, idSpeed);
    d->label(L"", 230, 44, 210, 18, idTime);
    d->label(L"", 20, 68, 260, 18, idData);
    d->label(L"", 310, 68, 130, 18, idRatio);
    d->check(idLow, L"Low priority (keeps the PC responsive)", 20, 100, 320, lowPriority);
    d->button(idPause, L"Pause", 256, 140, 88);
    d->button(IDCANCEL, L"Cancel", 352, 140, 88);
    return d;
}

void fillProgress(Dialog& d, uint64_t done, uint64_t total, uint64_t in, uint64_t out, double seconds) {
    SendMessageW(d.control(idBar), PBM_SETPOS, total ? static_cast<WPARAM>(done * 1000.0 / total) : 0, 0);
    const double speed = seconds > 0 ? done / seconds : 0;
    wchar_t text[96];
    if (done) swprintf(text, 96, L"Speed: %.1f MB/s", speed / 1048576.0);
    d.setText(idSpeed, done ? text : L"Working...");
    std::wstring time = L"Elapsed " + clockText(static_cast<uint64_t>(seconds));
    if (speed > 0 && total > done) time += L"   Left " + clockText(static_cast<uint64_t>((total - done) / speed));
    d.setText(idTime, time);
    d.setText(idData, total ? bytes(done) + L" of " + bytes(total) : L"");
    if (in && out) swprintf(text, 96, L"Ratio: %.0f%%", 100.0 * out / in);
    d.setText(idRatio, in && out ? text : L"");
}
} // namespace

void showProgressSample(HWND owner) {
    auto d = progressWindow(owner, L"Compressing", false);
    fillProgress(*d, 734003200, 1610612736, 734003200, 301989888, 14);
    d->run();
}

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
        onUi([&] { if (password) r = password(window_ ? window_->window() : owner_, attempt); });
        return r;
    };
    cb.overwrite = [this](const fs::path& p) {
        Answer a = Answer::Cancel;
        onUi([&] { a = askOverwrite(window_ ? window_->window() : owner_, p); });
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
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void Runner::applyPriority(bool low) {
    SetPriorityClass(GetCurrentProcess(), low ? BELOW_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);
}

void Runner::showWindow(HWND owner, const std::wstring& title) {
    window_ = progressWindow(owner, title, lowPriority);
    window_->onCommand = [this](int id, int) {
        if (id == idPause) {
            const bool paused = !control.pause;
            control.pause = paused;
            if (paused) pausedAt_ = GetTickCount64();
            else pausedFor_ += GetTickCount64() - pausedAt_;
            window_->setText(idPause, paused ? L"Resume" : L"Pause");
            InvalidateRect(window_->control(idPause), nullptr, TRUE);
        }
        if (id == idLow) {
            lowPriority = window_->checked(idLow);
            applyPriority(lowPriority);
            if (onLowPriority) onLowPriority(lowPriority);
        }
        if (id == IDCANCEL) control.cancel = true;
    };
    refresh();
    if (duringDrag) {
        for (int id : {int(idPause), int(IDCANCEL), int(idLow)}) ShowWindow(window_->control(id), SW_HIDE);
        window_->label(L"Press Esc to cancel.", 20, 144, 300, 18);
    } else
        releaseMouse();
    window_->show();
}

void Runner::refresh() {
    if (!window_) return;
    const uint64_t now = control.pause ? pausedAt_ : GetTickCount64();
    fillProgress(*window_, done_, total_, in_, out_, (now - started_ - pausedFor_) / 1000.0);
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
    pausedFor_ = 0;
    started_ = GetTickCount64();
    if (lowPriority) applyPriority(true);
    const bool wasEnabled = IsWindowEnabled(owner) != 0;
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
        if (duringDrag && (GetAsyncKeyState(VK_ESCAPE) & 0x8000)) control.cancel = true;
        if (window_ && IsDialogMessageW(window_->window(), &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    if (thread) {
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
    if (quit) PostQuitMessage(0);
    KillTimer(sink_, 1);
    EnableWindow(owner, wasEnabled);
    window_.reset();
    SetForegroundWindow(owner);
    applyPriority(false);
    busy_ = false;
    if (job.error) std::rethrow_exception(job.error);
}
}
