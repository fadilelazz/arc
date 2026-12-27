#include "scan.h"
#include <windows.h>
#include <algorithm>

namespace arc::ui {
namespace {

fs::path findMpCmdRun() {
    std::error_code ec;
    wchar_t dir[MAX_PATH] = L"";
    // The updated engine lives in a versioned folder under ProgramData; prefer the newest.
    if (GetEnvironmentVariableW(L"ProgramData", dir, MAX_PATH)) {
        fs::path best;
        const fs::path platform = fs::path(dir) / L"Microsoft\\Windows Defender\\Platform";
        for (fs::directory_iterator it(platform, ec), end; !ec && it != end; it.increment(ec)) {
            const fs::path exe = it->path() / L"MpCmdRun.exe";
            std::error_code e;
            if (fs::is_regular_file(exe, e) && (best.empty() || fs::last_write_time(exe, e) > fs::last_write_time(best, e)))
                best = exe;
        }
        if (!best.empty()) return best;
    }
    if (GetEnvironmentVariableW(L"ProgramW6432", dir, MAX_PATH) || GetEnvironmentVariableW(L"ProgramFiles", dir, MAX_PATH)) {
        const fs::path exe = fs::path(dir) / L"Windows Defender\\MpCmdRun.exe";
        if (fs::is_regular_file(exe, ec)) return exe;
    }
    return {};
}
} // namespace

ScanResult defenderScan(const fs::path& folder, const Control& control) {
    const fs::path exe = findMpCmdRun();
    if (exe.empty()) throw Error(Status::Unsupported, "Microsoft Defender was not found on this PC");

    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &inherit, 0)) throw Error(Status::Failed, "cannot start the scanner");
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);

    std::wstring command = L"\"" + exe.wstring() + L"\" -Scan -ScanType 3 -DisableRemediation -File \"" +
                           folder.wstring() + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = writeEnd;
    PROCESS_INFORMATION pi{};
    const BOOL started = CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                        nullptr, &si, &pi);
    CloseHandle(writeEnd);
    if (!started) {
        CloseHandle(readEnd);
        throw Error(Status::Failed, "cannot start the scanner");
    }

    std::string raw;
    bool cancelled = false;
    auto drain = [&] {
        DWORD waiting = 0;
        char buf[4096];
        while (PeekNamedPipe(readEnd, nullptr, 0, nullptr, &waiting, nullptr) && waiting) {
            DWORD got = 0;
            if (!ReadFile(readEnd, buf, (std::min<DWORD>)(waiting, sizeof buf), &got, nullptr) || !got) break;
            if (raw.size() < 65536) raw.append(buf, got);
        }
    };
    while (WaitForSingleObject(pi.hProcess, 100) == WAIT_TIMEOUT) {
        drain();
        if (control.cancel) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 5000);
            cancelled = true;
            break;
        }
    }
    drain();
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(readEnd);
    if (cancelled) throw Error(Status::Cancelled, "cancelled");

    ScanResult r;
    r.exitCode = static_cast<int>(code);
    const int n = MultiByteToWideChar(CP_OEMCP, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
    r.output.resize(static_cast<size_t>(n));
    MultiByteToWideChar(CP_OEMCP, 0, raw.data(), static_cast<int>(raw.size()), r.output.data(), n);
    return r;
}
}
