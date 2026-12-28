#include "commands.h"
#include "register.h"
#include "../common/shellnames.h"
#include <shellapi.h>
#include <algorithm>

namespace arc::ui {
namespace {

// The list written by arcshell.dll. It is deleted after reading, but only if it really is one.
std::vector<fs::path> readList(const fs::path& list) {
    std::vector<fs::path> paths;
    {
        File f;
        if (!f.openRead(list) || f.size() > (16u << 20)) throw Error(Status::Failed, "cannot read the file list");
        std::wstring text(static_cast<size_t>(f.size() / sizeof(wchar_t)), L'\0');
        uint32_t got = 0;
        if (!f.read(text.data(), static_cast<uint32_t>(text.size() * sizeof(wchar_t)), got))
            throw Error(Status::Failed, "cannot read the file list");
        std::wstring line;
        for (wchar_t c : text) {
            if (c != L'\n') line += c;
            else if (!line.empty()) {
                paths.emplace_back(line);
                line.clear();
            }
        }
    }
    std::error_code ec;
    if (list.filename().wstring().rfind(L"arc-list-", 0) == 0 && lowerExtension(list) == L".tmp" &&
        fs::equivalent(list.parent_path(), fs::temp_directory_path(ec), ec))
        fs::remove(list, ec);
    return paths;
}

struct Session {
    HWND owner = nullptr; // hidden; gives dialogs and the progress window a parent
    bool quiet = false;
    Runner runner;
    std::optional<std::wstring> password;
    std::vector<Row> problems;

    Session() {
        auto setting = [](const wchar_t* name) {
            DWORD v = 0, size = sizeof v;
            RegGetValueW(HKEY_CURRENT_USER, L"Software\\arc", name, RRF_RT_REG_DWORD, nullptr, &v, &size);
            return v;
        };
        setThemeChoice(static_cast<ThemeChoice>((std::min)(setting(L"Theme"), DWORD{2})));
        refreshPalette();
        runner.lowPriority = setting(L"LowPriority") != 0;
        owner = CreateWindowExW(0, L"STATIC", L"ARC", WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr,
                                GetModuleHandleW(nullptr), nullptr);
        runner.password = [this](HWND from, int attempt) -> std::optional<std::wstring> {
            if (attempt == 0 && password) return password;
            if (quiet) return std::nullopt;
            auto p = askPassword(from, attempt > 0);
            if (p) password = p;
            return p;
        };
    }
    ~Session() {
        if (owner) DestroyWindow(owner);
    }

    void note(const fs::path& item, const std::wstring& reason) {
        problems.push_back({{displayNameOf(item), reason}});
    }
    void note(const Report& r) {
        for (auto& p : r.problems) problems.push_back({{p.path, widen(p.reason)}});
    }
    static std::wstring displayNameOf(const fs::path& p) { return p.filename().wstring(); }

    // Runs `work` for one item; a failure is noted and the next item still runs. False once cancelled.
    bool each(const fs::path& item, const std::function<void()>& work) {
        try {
            work();
        } catch (const Error& e) {
            if (e.status == Status::Cancelled || e.status == Status::PasswordRequired) {
                if (quiet) note(item, widen(e.what()));
                return false;
            }
            note(item, widen(e.what()));
        } catch (const std::exception& e) {
            note(item, widen(e.what()));
        }
        return true;
    }

    int finish() {
        if (problems.empty()) return 0;
        if (!quiet)
            showReport(owner, L"Problems", number(problems.size()) + L" item(s) had problems.",
                       {{L"File", 300}, {L"Problem", 520}}, problems);
        return 1;
    }

    void extract(const fs::path& archive, const fs::path& destination, Overwrite policy) {
        Report r;
        runner.run(owner, L"Extracting " + archive.filename().wstring(), [&] {
            r = Archive::open(archive, runner.callbacks())->extract(destination, policy);
        });
        note(r);
    }

    void compress(const std::vector<fs::path>& inputs, const std::wstring& extension) {
        std::error_code ec;
        const std::wstring base = newArchiveBase(inputs, fs::is_directory(inputs[0], ec));
        const fs::path out = freeName(inputs[0].parent_path(), base, extension,
                                      [](const fs::path& p) { std::error_code e; return fs::exists(p, e); });
        CreateOptions options;
        formatFromName(out, options);
        each(out, [&] {
            Report r;
            runner.run(owner, L"Compressing to " + out.filename().wstring(),
                       [&] { r = createArchive(out, inputs, options, runner.callbacks()); });
            note(r);
        });
    }

    void add(const std::vector<fs::path>& inputs) {
        std::error_code ec;
        const fs::path suggested =
            inputs[0].parent_path() / (newArchiveBase(inputs, fs::is_directory(inputs[0], ec)) + L".7z");
        const auto request = showAddDialog(owner, inputs, suggested);
        if (!request) return;
        each(request->out, [&] {
            Report r;
            runner.run(owner, L"Compressing",
                       [&] { r = createArchive(request->out, inputs, request->options, runner.callbacks()); });
            note(r);
        });
    }

    // "Extract files...": one archive gets the full dialog, several share a destination folder.
    void extractTo(const std::vector<fs::path>& archives) {
        if (archives.size() == 1) {
            const auto request = showExtractDialog(owner, archives[0], archiveStem(archives[0]), 0);
            if (!request) return;
            each(archives[0], [&] { extract(archives[0], request->destination, request->overwrite); });
            if (request->openAfter)
                ShellExecuteW(nullptr, L"explore", request->destination.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }
        const auto folder = pickFolder(owner, L"Extract to");
        if (!folder) return;
        for (auto& a : archives) {
            password.reset();
            if (!each(a, [&] { extract(a, *folder / archiveStem(a), Overwrite::Ask); })) break;
        }
    }

    int test(const std::vector<fs::path>& archives) {
        std::vector<Row> rows;
        size_t failed = 0;
        for (auto& a : archives) {
            password.reset();
            const size_t before = problems.size();
            Report r;
            if (!each(a, [&] {
                    runner.run(owner, L"Testing " + a.filename().wstring(),
                               [&] { r = Archive::open(a, runner.callbacks())->test(); });
                    note(r);
                }))
                return finish();
            const bool ok = problems.size() == before;
            failed += !ok;
            rows.push_back({{a.filename().wstring(), ok ? L"OK" : L"FAILED",
                             ok ? number(r.ok) + L" item(s) verified" : problems.back().cells.back()}});
        }
        if (!quiet)
            showReport(owner, L"Test report",
                       failed ? L"FAILED: " + number(failed) + L" archive(s) have errors."
                              : L"PASSED: no errors found.",
                       {{L"Archive", 300}, {L"Result", 80}, {L"Details", 420}}, rows);
        return failed ? 1 : 0;
    }
};

int integrate(const std::vector<std::wstring>& args) {
    using namespace arc::integration;
    const bool unregister = args[0] == L"--unregister";
    std::wstring what;
    bool quiet = false;
    for (size_t i = 1; i < args.size(); ++i) {
        if (args[i] == L"--quiet") quiet = true;
        else what = args[i];
    }
    try {
        if (!what.empty() && what != L"menu" && what != L"assoc") return 2;
        removeLegacyEntries();
        if (unregister) {
            if (what.empty()) unregisterAll();
            if (what == L"menu") setContextMenu(false);
            if (what == L"assoc") setAssociations({});
        } else {
            if (what != L"assoc") setContextMenu(true);
            if (what != L"menu") {
                auto types = associatedTypes(); // keep what the user added before
                for (auto& t : fileTypes())
                    if (t.byDefault) types.insert(t.extension);
                setAssociations(types);
            }
        }
    } catch (const std::exception& e) {
        if (!quiet) showError(nullptr, widen(e.what()));
        return 1;
    }
    return 0;
}
} // namespace

bool runCommandLine(const std::vector<std::wstring>& args, int& exitCode) {
    if (args.empty()) return false;
    const std::wstring& verb = args[0];
    if (verb == L"--register" || verb == L"--unregister") {
        exitCode = integrate(args);
        return true;
    }
    static const wchar_t* kVerbs[] = {L"--add",        L"--compress", L"--extract-here", L"--extract-named",
                                      L"--extract-to", L"--test"};
    if (std::none_of(std::begin(kVerbs), std::end(kVerbs), [&](const wchar_t* v) { return verb == v; })) return false;

    Session s;
    exitCode = 2;
    try {
        std::wstring format;
        std::vector<fs::path> paths;
        size_t i = 1;
        if (verb == L"--compress") {
            if (i >= args.size() || (args[i] != L"7z" && args[i] != L"zip")) return true;
            format = L"." + args[i++];
        }
        for (; i < args.size(); ++i) {
            if (args[i] == L"--quiet") s.quiet = true;
            else if (args[i] == L"--list" && i + 1 < args.size()) {
                for (auto& p : readList(args[++i])) paths.push_back(p);
            } else
                paths.push_back(fs::absolute(args[i]));
        }
        if (paths.empty()) return true;
        initEngine();

        // Commands that need a dialog cannot run quietly.
        if (s.quiet && (verb == L"--add" || verb == L"--extract-to")) return true;
        if (verb == L"--add") s.add(paths);
        else if (verb == L"--extract-to") s.extractTo(paths);
        else if (verb == L"--compress") s.compress(paths, format);
        else if (verb == L"--test") {
            exitCode = s.test(paths);
            return true;
        } else
            for (auto& a : paths) {
                s.password.reset();
                const fs::path folder =
                    verb == L"--extract-here" ? a.parent_path() : a.parent_path() / archiveStem(a);
                const Overwrite policy = s.quiet ? Overwrite::Rename : Overwrite::Ask;
                if (!s.each(a, [&] { s.extract(a, folder, policy); })) break;
            }
        exitCode = s.finish();
    } catch (const std::exception& e) {
        if (!s.quiet) showError(s.owner, widen(e.what()));
    }
    return true;
}
}
