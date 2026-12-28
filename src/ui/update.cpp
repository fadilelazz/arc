#include "update.h"
#include "dialog.h"
#include "dialogs.h"
#include "fluent.h"
#include "../common/integration.h"
#include "../common/sha256.h"
#include "../common/shellnames.h"

#include <winhttp.h>
#include <atomic>
#include <chrono>
#include <functional>
#include <thread>
#include <vector>

namespace arc::ui::update {
namespace {
namespace fs = std::filesystem;
using release::Release;

const std::string kRepository = ARC_GITHUB_REPO; // "owner/name"; empty in a local build
const std::string kVersion = ARC_VERSION;
constexpr ULONGLONG kDay = 24ull * 60 * 60 * 10'000'000; // FILETIME units

ULONGLONG now() {
    FILETIME t;
    GetSystemTimeAsFileTime(&t);
    return (static_cast<ULONGLONG>(t.dwHighDateTime) << 32) | t.dwLowDateTime;
}
ULONGLONG lastCheck() {
    ULONGLONG v = 0;
    DWORD size = sizeof v;
    RegGetValueW(HKEY_CURRENT_USER, kUpdateSettingsKey, L"LastCheck", RRF_RT_REG_QWORD, nullptr, &v, &size);
    return v;
}
void rememberCheck() {
    const ULONGLONG v = now();
    RegSetKeyValueW(HKEY_CURRENT_USER, kUpdateSettingsKey, L"LastCheck", REG_QWORD, &v, sizeof v);
}
std::wstring skipped() {
    wchar_t v[64] = L"";
    DWORD size = sizeof v;
    RegGetValueW(HKEY_CURRENT_USER, kUpdateSettingsKey, L"Skipped", RRF_RT_REG_SZ, nullptr, v, &size);
    return v;
}
void skip(const std::wstring& version) {
    RegSetKeyValueW(HKEY_CURRENT_USER, kUpdateSettingsKey, L"Skipped", REG_SZ, version.c_str(),
                    static_cast<DWORD>((version.size() + 1) * sizeof(wchar_t)));
}

// HTTPS GET. Redirects are followed, never down to HTTP. `sink` returns false to stop.
bool httpGet(const std::string& url, DWORD& status, const std::function<bool(const char*, DWORD)>& sink) {
    const std::wstring address = widen(url);
    URL_COMPONENTS part{sizeof part};
    wchar_t host[256] = L"", path[2048] = L"";
    part.lpszHostName = host;
    part.dwHostNameLength = 256;
    part.lpszUrlPath = path;
    part.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(address.c_str(), 0, 0, &part) || part.nScheme != INTERNET_SCHEME_HTTPS) return false;

    struct Handle {
        HINTERNET h;
        ~Handle() { if (h) WinHttpCloseHandle(h); }
    };
    const std::wstring agent = L"ARC/" + widen(kVersion);
    const Handle session{WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.h) return false;
    WinHttpSetTimeouts(session.h, 5000, 5000, 10000, 10000);
    const Handle connection{WinHttpConnect(session.h, host, part.nPort, 0)};
    if (!connection.h) return false;
    const Handle request{WinHttpOpenRequest(connection.h, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
    if (!request.h || !WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr))
        return false;
    DWORD size = sizeof status;
    if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size,
                             nullptr))
        return false;
    if (status != 200) return true;
    std::vector<char> buffer(64 * 1024);
    for (;;) {
        DWORD got = 0;
        if (!WinHttpReadData(request.h, buffer.data(), static_cast<DWORD>(buffer.size()), &got)) return false;
        if (got == 0) return true;
        if (!sink(buffer.data(), got)) return false;
    }
}

std::optional<std::string> fetchText(const std::string& url, DWORD& status) {
    std::string out;
    const bool ok = httpGet(url, status, [&](const char* p, DWORD n) {
        out.append(p, n);
        return out.size() < (1u << 20);
    });
    if (!ok || status != 200) return std::nullopt;
    return out;
}

// Downloads of earlier updates; the setup that ran from one has long finished after a day.
void removeOldDownloads() {
    std::error_code ec;
    const auto cutoff = fs::file_time_type::clock::now() - std::chrono::hours(24);
    for (fs::directory_iterator i(fs::temp_directory_path(ec), ec), end; !ec && i != end; i.increment(ec)) {
        std::error_code e;
        if (i->path().filename().wstring().rfind(L"ARC-update-", 0) == 0 && i->is_directory(e) &&
            i->last_write_time(e) < cutoff && !e)
            fs::remove_all(i->path(), e);
    }
}

// ---- Download ----------------------------------------------------------------
struct Download {
    std::atomic<uint64_t> received{0};
    std::atomic<bool> cancel{false}, finished{false};
    // Written by the worker before `finished`, read after it.
    fs::path setup;
    HANDLE lock = INVALID_HANDLE_VALUE; // keeps the verified file from being changed until it has started
    std::wstring error;
};

void removeDownload(Download& d) {
    if (d.lock != INVALID_HANDLE_VALUE) CloseHandle(d.lock);
    d.lock = INVALID_HANDLE_VALUE;
    if (d.setup.empty()) return;
    DeleteFileW(d.setup.c_str());
    RemoveDirectoryW(d.setup.parent_path().c_str());
}

std::wstring fetchSetup(const Release& r, Download& d) {
    const std::wstring offline = L"The download failed. Check your connection and try again.";
    DWORD status = 0;
    const auto list = fetchText(r.checksums.url, status);
    if (!list) return offline;
    const auto expected = release::checksumFor(*list, r.setupName());
    if (!expected) return L"SHA256SUMS.txt does not list the setup, so it was not downloaded.";

    // A new folder with a fresh name: nothing can be waiting in it.
    std::error_code ec;
    const fs::path folder = fs::temp_directory_path(ec) /
                            (L"ARC-update-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                             std::to_wstring(GetTickCount64()));
    if (ec || !CreateDirectoryW(folder.c_str(), nullptr)) return L"ARC cannot write to the temporary folder.";
    d.setup = folder / widen(r.setupName());
    const HANDLE out = CreateFileW(d.setup.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL,
                                   nullptr);
    if (out == INVALID_HANDLE_VALUE) return L"ARC cannot write to the temporary folder.";
    const bool complete = httpGet(r.setup.url, status, [&](const char* p, DWORD n) {
        DWORD written = 0;
        d.received += n;
        return !d.cancel && d.received <= (256u << 20) && WriteFile(out, p, n, &written, nullptr) && written == n;
    });
    CloseHandle(out);
    if (!complete || status != 200) return offline;

    // Hash what is on disk, through the handle that stays open until the setup is running.
    d.lock = CreateFileW(d.setup.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (d.lock == INVALID_HANDLE_VALUE) return L"The downloaded file could not be opened.";
    Sha256 hash;
    std::vector<char> buffer(64 * 1024);
    for (DWORD got = 0; ReadFile(d.lock, buffer.data(), static_cast<DWORD>(buffer.size()), &got, nullptr) && got;)
        hash.update(buffer.data(), got);
    if (hash.hex() != *expected)
        return L"The download does not match its SHA-256 checksum. It was deleted and not run.";
    return {};
}

std::wstring megabytes(double bytes) {
    wchar_t s[32];
    swprintf(s, 32, L"%.1f MB", bytes / 1048576.0);
    return s;
}

// ---- Dialog ------------------------------------------------------------------
using fluent::Back;
using fluent::Bold;
using fluent::Title;
using fluent::Kind;

enum Id { idSkip = 20, idNotes };

class UpdateDialog final : public fluent::Window {
public:
    bool started = false;

    UpdateDialog(HWND owner, const Release& r) : Window(owner, L"Update ARC", 442), release_(r) {
        ready_ = true;
        std::wstring notes = widen(r.notes.empty() ? "No release notes were published." : r.notes);
        for (size_t at = 0; (at = notes.find(L'\n', at)) != std::wstring::npos; at += 2) notes.insert(at, 1, L'\r');
        addText(idNotes, notes, 40, 130, 486, 164);
        add(Kind::Link, idSkip, L"Skip this version", 16, 394, 140, 32, Back::Footer);
        add(Kind::Secondary, IDCANCEL, L"Remind me later", 264, 394, 144, 32, Back::Footer);
        add(Kind::Primary, IDOK, L"Update now", 418, 394, 118, 32, Back::Footer);
    }
    ~UpdateDialog() override {
        download_.cancel = true;
        if (worker_.joinable()) worker_.join();
        if (!started) removeDownload(download_);
        else CloseHandle(download_.lock);
    }

    void sample() { // screenshots only
        busy_ = true;
        download_.received = release_.setup.size * 62 / 100;
        speed_ = 2.4 * 1048576;
        repaint();
    }

private:
    Release release_;
    Download download_;
    std::thread worker_;
    bool busy_ = false;
    ULONGLONG since_ = 0;
    double speed_ = 0;

    void paint(HDC dc) override {
        const auto k = fluent::colors();
        footer(dc);
        icon(dc, 28, 22, 56);
        text(dc, L"A new version of ARC is available", 100, 24, 440, 30, k.text, Title, DT_SINGLELINE);
        text(dc, L"You have " + widen(kVersion) + L"  \x2192  New version " + widen(release_.version), 100, 58, 440,
             22, k.subtle);
        text(dc, L"What\x2019s new", 28, 98, 300, 22, k.text, Bold);
        fluent::roundRect(dc, box(28, 122, 504, 180), px(8), k.card, k.line);
        if (!busy_) {
            text(dc, L"Setup download: " + megabytes(static_cast<double>(release_.setup.size)) +
                         L". Checked against SHA-256 before it runs.",
                 28, 334, 504, 22, k.subtle);
            return;
        }
        const double total = static_cast<double>(max<uint64_t>(release_.setup.size, 1));
        const double got = static_cast<double>(download_.received);
        std::wstring status = megabytes(got) + L" of " + megabytes(total);
        if (speed_ > 0) status += L"  \x00B7  " + megabytes(speed_) + L"/s";
        zipper(dc, 28, 340, 504, min(1.0, got / total), status);
    }

    void closing() override {
        if (!busy_) return close();
        download_.cancel = true; // the dialog closes when the worker has stopped
        enable(IDCANCEL, false);
    }

    void command(int id) override {
        if (id == idSkip) {
            skip(widen(release_.version));
            close();
        }
        if (id != IDOK || busy_) return;
        if (worker_.joinable()) worker_.join();
        removeDownload(download_);
        download_.received = 0;
        download_.finished = false;
        busy_ = true;
        speed_ = 0;
        since_ = GetTickCount64();
        enable(IDOK, false);
        enable(idSkip, false);
        label(IDCANCEL, L"Cancel");
        SetTimer(hwnd, 1, 100, nullptr);
        worker_ = std::thread([this] {
            download_.error = fetchSetup(release_, download_);
            download_.finished = true;
        });
        repaint();
    }

    LRESULT other(UINT msg, WPARAM wp, LPARAM lp) override {
        if (msg != WM_TIMER) return DefWindowProcW(hwnd, msg, wp, lp);
        const ULONGLONG elapsed = GetTickCount64() - since_;
        if (elapsed > 500) speed_ = static_cast<double>(download_.received) * 1000 / static_cast<double>(elapsed);
        repaint();
        if (download_.finished) finish();
        return 0;
    }

    void finish() {
        KillTimer(hwnd, 1);
        worker_.join();
        busy_ = false;
        if (download_.cancel) return close();
        if (download_.error.empty()) {
            std::wstring line = L"\"" + download_.setup.wstring() + L"\"";
            STARTUPINFOW si{sizeof si};
            PROCESS_INFORMATION pi{};
            if (CreateProcessW(download_.setup.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr,
                               download_.setup.parent_path().c_str(), &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                started = true;
                return close();
            }
            download_.error = L"Windows did not start the setup. It may have been blocked by security software.";
        }
        removeDownload(download_);
        enable(IDOK, true);
        enable(idSkip, true);
        label(IDCANCEL, L"Remind me later");
        repaint();
        choose(hwnd, L"Update failed", download_.error, {L"OK"});
    }
};

struct GdiPlus {
    ULONG_PTR token = 0;
    GdiPlus() {
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&token, &input, nullptr);
    }
    ~GdiPlus() { Gdiplus::GdiplusShutdown(token); }
};
} // namespace

void check(HWND window, UINT message, bool manual) {
    if (!manual) {
        const ULONGLONG last = lastCheck(), t = now();
        if (kRepository.empty() || !integration::autoUpdateCheck() || (last <= t && t - last < kDay)) return;
    }
    rememberCheck(); // also when offline: the next try is tomorrow
    std::thread([window, message, manual] {
        auto result = std::make_unique<Result>();
        result->manual = manual;
        try {
            removeOldDownloads();
            DWORD status = 0;
            std::optional<std::string> json;
            if (!kRepository.empty())
                json = fetchText("https://api.github.com/repos/" + kRepository + "/releases/latest", status);
            const auto latest = json ? release::parse(*json, kRepository) : std::nullopt;
            const std::wstring upToDate = L"ARC is up to date.\nVersion " + widen(kVersion);
            if (kRepository.empty()) result->message = L"This build of ARC has no release page to check.";
            else if (status == 404) result->message = upToDate; // nothing released yet
            else if (!latest) result->message = L"ARC could not reach GitHub. Try again later.";
            else if (!release::newer(latest->version, kVersion)) result->message = upToDate;
            else if (latest->setup.url.empty() || latest->checksums.url.empty())
                result->message = L"Version " + widen(latest->version) +
                                  L" is being published. Try again in a few minutes.";
            else if (manual || widen(latest->version) != skipped()) result->found = latest;
        } catch (const std::exception&) {
            result->message = L"The check for updates failed.";
        }
        if ((manual || result->found) &&
            PostMessageW(window, message, 0, reinterpret_cast<LPARAM>(result.get())))
            result.release();
    }).detach();
}

bool offer(HWND owner, const Release& r) {
    const GdiPlus gdi;
    releaseMouse();
    UpdateDialog d(owner, r);
    d.run();
    return d.started;
}

bool screenshot(HWND owner, const std::filesystem::path& file) {
    const GdiPlus gdi;
    Release r;
    r.version = "9.9.9";
    r.setup.size = 6 * 1048576;
    r.notes = release::plainNotes("## Highlights\n- Faster extraction of large archives\n"
                                  "- A new example line to show how release notes wrap when they are long\n"
                                  "- Fixes\n\n## Also\n- More\n- Even more\n- And more, to show scrolling\n- Last");
    bool ok = true;
    for (const bool downloading : {false, true}) {
        UpdateDialog d(owner, r);
        if (downloading) d.sample();
        ShowWindow(d.hwnd, SW_SHOWNOACTIVATE);
        RedrawWindow(d.hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
        const ULONGLONG until = GetTickCount64() + 400;
        for (MSG m; GetTickCount64() < until; Sleep(10))
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        const std::wstring name = file.wstring() + (downloading ? L"-update-download.bmp" : L"-update.bmp");
        ok &= saveWindowBitmap(d.hwnd, name.c_str());
    }
    return ok;
}
}
