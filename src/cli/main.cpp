// Command-line harness for the engine.
#include "../core/arc.h"
#include <csignal>
#include <cstdio>
#include <iostream>
#include <mutex>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace arc;

namespace {
Control g_control;

const char* kUsage = R"(arc-cli - ARC command line

  arc-cli l <archive>                      list
  arc-cli t <archive> [--sha256]           test integrity, optionally listing SHA-256 per file
  arc-cli sum <file>                       SHA-256 of a file
  arc-cli x <archive> [-o DIR] [--here]    extract (default: folder named after the archive)
        [--overwrite ask|all|skip|rename]
  arc-cli a <out.7z|zip|tar|gz|xz|zst|tar.gz|tar.xz|tar.zst> <files...>
        [--level store|fastest|fast|normal|maximum|ultra]
        [--comment TEXT] [--encrypt-names] [--split 100m] [--threads N] [--delete-after]
  arc-cli u <archive> <files...> [-o folder-inside]   add or replace
  arc-cli d <archive> <names...>           delete
  arc-cli r <archive> <path> <new-name>    rename a file or folder inside
Common: -p (ask for password)  -pSECRET  --low-priority  --lib PATH
)";

std::string text(const std::wstring& s) { return utf8(fs::path(s)); }

std::wstring readSecret(const char* prompt) {
    std::fprintf(stderr, "%s", prompt);
#ifdef _WIN32
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0, n = 0;
    wchar_t buf[512];
    std::wstring s;
    if (GetConsoleMode(in, &mode)) {
        SetConsoleMode(in, mode & ~ENABLE_ECHO_INPUT);
        if (ReadConsoleW(in, buf, 512, &n, nullptr)) s.assign(buf, n);
        SetConsoleMode(in, mode);
    } else {
        std::string line; // piped input is UTF-8
        std::getline(std::cin, line);
        s = fs::path(std::u8string(line.begin(), line.end())).wstring();
    }
    while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r')) s.pop_back();
#else
    std::string line;
    std::getline(std::cin, line);
    std::wstring s = fs::path(line).wstring();
#endif
    std::fprintf(stderr, "\n");
    return s;
}

int finish(const Report& r) {
    for (auto& p : r.problems) std::fprintf(stderr, "  ! %s: %s\n", text(p.path).c_str(), p.reason.c_str());
    std::fprintf(stderr, "\n%llu ok, %llu skipped, %zu problem(s)\n", (unsigned long long)r.ok,
                 (unsigned long long)r.skipped, r.problems.size());
    return r.problems.empty() ? 0 : 1;
}

uint64_t parseSize(const std::wstring& s) {
    size_t used = 0;
    uint64_t n = std::stoull(s, &used);
    std::wstring u = s.substr(used);
    if (u == L"k" || u == L"K") return n << 10;
    if (u == L"m" || u == L"M") return n << 20;
    if (u == L"g" || u == L"G") return n << 30;
    if (u.empty()) return n;
    throw Error(Status::Failed, "bad size");
}

int run(const std::vector<std::wstring>& args) {
    std::vector<std::wstring> pos;
    std::wstring dest, password, library;
    bool askPassword = false, havePassword = false, here = false, sha = false;
    Overwrite policy = Overwrite::Ask;
    CreateOptions create;

    for (size_t i = 0; i < args.size(); ++i) {
        const std::wstring& a = args[i];
        auto value = [&]() -> const std::wstring& {
            if (i + 1 >= args.size()) throw Error(Status::Failed, "missing value for " + text(a));
            return args[++i];
        };
        if (a == L"-o") dest = value();
        else if (a == L"--here") here = true;
        else if (a == L"--sha256") sha = true;
        else if (a == L"--comment") create.comment = value();
        else if (a == L"-p") askPassword = true;
        else if (a.rfind(L"-p", 0) == 0) { password = a.substr(2); havePassword = true; }
        else if (a == L"--lib") library = value();
        else if (a == L"--low-priority") enterBackgroundPriority();
        else if (a == L"--encrypt-names") create.encryptNames = true;
        else if (a == L"--delete-after") create.deleteAfter = true;
        else if (a == L"--split") create.volumeSize = parseSize(value());
        else if (a == L"--threads") create.threads = static_cast<uint32_t>(parseSize(value()));
        else if (a == L"--overwrite") {
            const std::wstring& v = value();
            if (v == L"all") policy = Overwrite::All;
            else if (v == L"skip") policy = Overwrite::Skip;
            else if (v == L"rename") policy = Overwrite::Rename;
            else if (v != L"ask") throw Error(Status::Failed, "bad --overwrite value");
        } else if (a == L"--level") {
            const std::wstring names[] = {L"store", L"fastest", L"fast", L"normal", L"maximum", L"ultra"};
            const std::wstring& v = value();
            int k = 0;
            while (k < 6 && names[k] != v) ++k;
            if (k == 6) throw Error(Status::Failed, "bad --level value");
            create.level = static_cast<Level>(k);
        } else if (a.rfind(L"-", 0) == 0) {
            throw Error(Status::Failed, "unknown option " + text(a));
        } else pos.push_back(a);
    }
    if (pos.size() < 2) { std::fputs(kUsage, stderr); return 2; }

    initEngine(fs::path(library));

    std::mutex lock;
    int lastPercent = -1;
    Callbacks cb;
    cb.control = &g_control;
    cb.progress = [&](const Progress& p) {
        std::lock_guard<std::mutex> g(lock);
        int pct = p.total ? static_cast<int>(p.done * 100 / p.total) : 0;
        if (pct != lastPercent) std::fprintf(stderr, "\r%3d%%", lastPercent = pct);
    };
    cb.password = [&](int attempt) -> std::optional<std::wstring> {
        if (havePassword) return attempt == 0 ? std::optional(password) : std::nullopt;
        if (attempt) std::fprintf(stderr, "Wrong password.\n");
        std::wstring s = readSecret("Password (empty to cancel): ");
        if (s.empty()) return std::nullopt;
        return s;
    };
    cb.overwrite = [](const fs::path& p) {
        std::fprintf(stderr, "\nReplace %s? [y]es [n]o [r]ename [a]ll [s]kip all [q]uit: ", utf8(p).c_str());
        std::string s;
        if (!std::getline(std::cin, s) || s.empty()) return Answer::No;
        switch (s[0]) {
            case 'y': return Answer::Yes;
            case 'r': return Answer::Rename;
            case 'a': return Answer::YesToAll;
            case 's': return Answer::NoToAll;
            case 'q': return Answer::Cancel;
            default: return Answer::No;
        }
    };

    const std::wstring& command = pos[0];
    const fs::path archive(pos[1]);

    if (command == L"sum") {
        std::printf("%s\n", sha256File(archive, cb).c_str());
        return 0;
    }
    if (command == L"a") {
        if (!formatFromName(archive, create)) throw Error(Status::Unsupported, "unknown output extension");
        if (askPassword) {
            password = readSecret("Password: ");
            if (password.empty() || password != readSecret("Confirm: "))
                throw Error(Status::Failed, "passwords are empty or do not match");
        }
        create.password = password;
        return finish(createArchive(archive, {pos.begin() + 2, pos.end()}, create, cb));
    }

    if (command == L"u") // add to / replace in an existing archive
        return finish(Archive::update(archive, {}, {pos.begin() + 2, pos.end()}, dest, cb));
    if (command == L"r") { // rename one file or folder
        if (pos.size() != 4) throw Error(Status::Failed, "usage: arc r <archive> <path> <new-name>");
        Archive::rename(archive, pos[2], pos[3], cb);
        return 0;
    }
    if (command == L"d") { // delete entries by exact name
        std::vector<uint32_t> remove;
        {
            auto a = Archive::open(archive, cb);
            for (auto& e : a->list())
                for (size_t i = 2; i < pos.size(); ++i) {
                    std::wstring path = fs::path(e.path).generic_wstring();
                    if (path == pos[i] || path.rfind(pos[i] + L"/", 0) == 0) remove.push_back(e.index);
                }
        }
        if (remove.empty()) throw Error(Status::Failed, "nothing matches");
        return finish(Archive::update(archive, remove, {}, L"", cb));
    }

    auto a = Archive::open(archive, cb);
    if (command == L"l") {
        if (!a->comment().empty()) std::printf("Comment: %s\n", text(a->comment()).c_str());
        std::printf("Format: %s\n%12s %12s %8s E  Name\n", text(a->format()).c_str(), "Size", "Packed", "CRC32");
        for (auto& e : a->list()) {
            char crc[9] = "";
            if (e.crc) std::snprintf(crc, sizeof crc, "%08X", *e.crc);
            std::printf("%12llu %12llu %8s %c  %s%s\n", (unsigned long long)e.size, (unsigned long long)e.packed,
                        crc, e.encrypted ? '*' : ' ', text(e.path).c_str(), e.isDir ? "/" : "");
        }
        return 0;
    }
    if (command == L"t") {
        const Report r = a->test(sha);
        for (auto& d : r.digests)
            std::printf("%s %s %s\n", d.sha256.c_str(), d.ok ? "OK " : "BAD", text(d.path).c_str());
        return finish(r);
    }
    if (command == L"x") {
        fs::path out = dest;
        if (out.empty()) {
            fs::path full = fs::absolute(archive);
            fs::path name = full.stem();
            if (full.extension() == ".001") name = name.stem();
            if (name.extension() == ".tar") name = name.stem();
            out = here ? full.parent_path() : full.parent_path() / name;
        }
        return finish(a->extract(out, policy));
    }
    std::fputs(kUsage, stderr);
    return 2;
}

int guarded(const std::vector<std::wstring>& args) {
    std::signal(SIGINT, [](int) { g_control.cancel = true; });
    try {
        return run(args);
    } catch (const Error& e) {
        std::fprintf(stderr, "\nerror: %s\n", e.what());
        return e.status == Status::Cancelled ? 255 : 2;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "\nerror: %s\n", e.what());
        return 2;
    }
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    return guarded({argv + 1, argv + argc});
}
#else
int main(int argc, char** argv) {
    std::setlocale(LC_ALL, "C.UTF-8");
    std::vector<std::wstring> args;
    for (int i = 1; i < argc; ++i) args.push_back(fs::path(argv[i]).wstring());
    return guarded(args);
}
#endif
