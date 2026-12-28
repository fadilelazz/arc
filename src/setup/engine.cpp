#include "engine.h"
#include "../common/shellnames.h"
#include "../core/arc.h"

#include <zstd.h>
#include <shlobj.h>
#include <cstring>
#include <fstream>

namespace arc::setup {
namespace {
using namespace arc::integration;

const std::wstring kUninstall = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\";
const std::wstring kKey = kUninstall + L"ARC";
// The entry written by the Inno Setup installer that this program replaces.
const std::wstring kInnoKey = kUninstall + L"{5E2B7C0D-93A1-4E55-8E0B-7A2C44D1F9B6}_is1";
const std::wstring kShellDll = L"arcshell-" ARC_VERSION_W L".dll";

[[noreturn]] void fail(const std::string& what) { throw Error(Status::Failed, what); }

fs::path known(REFKNOWNFOLDERID id) {
    PWSTR s = nullptr;
    fs::path p;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &s))) p = s;
    CoTaskMemFree(s);
    return p;
}

std::optional<std::wstring> readText(const std::wstring& key, const wchar_t* name) {
    wchar_t value[2048] = L"";
    DWORD size = sizeof value;
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS)
        return std::nullopt;
    return std::wstring(value);
}
bool keyExists(const std::wstring& key) {
    HKEY h = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_QUERY_VALUE, &h) != ERROR_SUCCESS) return false;
    RegCloseKey(h);
    return true;
}
void writeText(const wchar_t* name, const std::wstring& v) {
    if (RegSetKeyValueW(HKEY_CURRENT_USER, kKey.c_str(), name, REG_SZ, v.c_str(),
                        static_cast<DWORD>((v.size() + 1) * sizeof(wchar_t))) != ERROR_SUCCESS)
        fail("cannot write to the registry");
}
void writeNumber(const wchar_t* name, DWORD v) {
    if (RegSetKeyValueW(HKEY_CURRENT_USER, kKey.c_str(), name, REG_DWORD, &v, sizeof v) != ERROR_SUCCESS)
        fail("cannot write to the registry");
}

struct Item {
    std::wstring name;
    std::vector<char> data;
};

std::pair<const char*, size_t> payload() {
    const HRSRC r = FindResourceW(nullptr, L"PAYLOAD", RT_RCDATA);
    if (!r) return {nullptr, 0};
    return {static_cast<const char*>(LockResource(LoadResource(nullptr, r))), SizeofResource(nullptr, r)};
}

std::vector<Item> unpack() {
    auto [p, left] = payload();
    auto take = [&](size_t n) {
        if (n > left) fail("the setup file is damaged; download it again");
        const char* at = p;
        p += n;
        left -= n;
        return at;
    };
    auto number = [&](auto& v) { std::memcpy(&v, take(sizeof v), sizeof v); };
    if (!p || std::memcmp(take(4), "ARCP", 4) != 0) fail("this is not a setup file");
    uint32_t count = 0;
    number(count);
    std::vector<Item> items;
    for (uint32_t i = 0; i < count; ++i) {
        uint16_t length = 0;
        uint64_t size = 0, packed = 0;
        number(length);
        const char* name = take(length);
        number(size);
        number(packed);
        const char* data = take(static_cast<size_t>(packed));
        if (size > (256u << 20)) fail("the setup file is damaged; download it again");
        Item item{std::wstring(name, name + length), std::vector<char>(static_cast<size_t>(size))};
        const size_t got = ZSTD_decompress(item.data.data(), item.data.size(), data, static_cast<size_t>(packed));
        if (ZSTD_isError(got) || got != item.data.size()) fail("the setup file is damaged; download it again");
        if (item.name == L"arcshell.dll") item.name = kShellDll; // Explorer may still hold an older one
        items.push_back(std::move(item));
    }
    return items;
}

void removeFile(const fs::path& file) {
    if (DeleteFileW(file.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND) return;
    // Explorer keeps the menu DLL loaded. A loaded DLL cannot be deleted, but it can be moved away.
    std::error_code ec;
    const fs::path away = fs::temp_directory_path(ec) /
                          (L"arc-removed-" + std::to_wstring(GetTickCount64()) + L"-" + file.filename().wstring());
    MoveFileExW(file.c_str(), away.c_str(), 0);
}

// Every file name ARC has ever put into its folder. Nothing else there is touched.
bool ours(std::wstring name) {
    CharLowerBuffW(name.data(), static_cast<DWORD>(name.size()));
    // "x.new", "x.old" and "x.<number>.old" are left by an update that could not finish.
    if (name.ends_with(L".old") || name.ends_with(L".new")) {
        name.resize(name.size() - 4);
        const size_t dot = name.find_last_of(L'.');
        if (dot != std::wstring::npos && name.find_first_not_of(L"0123456789", dot + 1) == std::wstring::npos)
            name.resize(dot);
        if (name == L"uninstall.exe") return true; // the current one is deleted last, by itself
    }
    for (const wchar_t* exact : {L"arc.exe", L"arc-cli.exe", L"arc-gui.exe", L"7z.dll", L"7-zip-license.txt",
                                 L"readme.md", L"license.txt", L"third-party-notices.txt", L"unins000.exe", L"unins000.dat", L"unins000.msg"})
        if (name == exact) return true;
    return name.starts_with(L"arcshell") && name.ends_with(L".dll");
}

std::vector<fs::path> ownFiles(const fs::path& folder) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::directory_iterator i(folder, ec), end; !ec && i != end; i.increment(ec))
        if (i->is_regular_file(ec) && ours(i->path().filename().wstring())) out.push_back(i->path());
    return out;
}

// Versions up to 0.4.0 made shortcuts. This one makes none.
void removeShortcuts() {
    const fs::path group = known(FOLDERID_Programs) / L"arc";
    DeleteFileW((group / L"arc.lnk").c_str());
    RemoveDirectoryW(group.c_str());
    DeleteFileW((known(FOLDERID_Desktop) / L"arc.lnk").c_str());
}

void refreshIcons() {
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, nullptr, nullptr);
    wchar_t system[MAX_PATH] = L"";
    GetSystemDirectoryW(system, MAX_PATH);
    const fs::path tool = fs::path(system) / L"ie4uinit.exe"; // also rebuilds the icon cache
    std::wstring line = L"\"" + tool.wstring() + L"\" -show";
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(tool.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, system, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

// All files are written first and only then swapped in, so a failure leaves the old version working.
void writeFiles(const fs::path& folder, const std::vector<Item>& items, const std::function<void()>& step) {
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec) fail("ARC cannot create that folder. Choose one inside your user folder.");
    std::vector<fs::path> written, backups;
    size_t swapped = 0;
    try {
        for (auto& item : items) {
            const fs::path temp = folder / (item.name + L".new");
            std::ofstream out(temp, std::ios::binary | std::ios::trunc);
            written.push_back(temp);
            out.write(item.data.data(), static_cast<std::streamsize>(item.data.size()));
            out.close();
            if (!out) fail("ARC cannot write to that folder. Check the free space, or choose another folder.");
            step();
        }
        for (auto& item : items) {
            const fs::path target = folder / item.name, temp = folder / (item.name + L".new");
            fs::path backup;
            if (fs::exists(target, ec)) {
                backup = folder / (item.name + L".old");
                // A .old file that is still loaded cannot be replaced, so take a fresh name.
                if (!DeleteFileW(backup.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND)
                    backup = folder / (item.name + L"." + std::to_wstring(GetTickCount64()) + L".old");
                if (!MoveFileExW(target.c_str(), backup.c_str(), MOVEFILE_REPLACE_EXISTING))
                    fail("A file is in use. Close ARC and try again.");
            }
            backups.push_back(backup);
            if (!MoveFileExW(temp.c_str(), target.c_str(), 0)) fail("A file could not be replaced. Try again.");
            ++swapped;
        }
    } catch (...) {
        for (size_t i = 0; i < backups.size(); ++i) {
            const fs::path target = folder / items[i].name;
            if (i < swapped) DeleteFileW(target.c_str());
            if (!backups[i].empty()) MoveFileExW(backups[i].c_str(), target.c_str(), 0);
        }
        for (auto& f : written) DeleteFileW(f.c_str());
        throw;
    }
    for (auto& b : backups)
        if (!b.empty()) removeFile(b);
}

void registerUninstaller(const fs::path& folder, uint64_t bytes) {
    const std::wstring program = L"\"" + (folder / L"uninstall.exe").wstring() + L"\"";
    writeText(L"DisplayName", L"ARC");
    writeText(L"DisplayVersion", ARC_VERSION_W);
    writeText(L"Publisher", L"ARC project");
    writeText(L"DisplayIcon", L"\"" + (folder / L"ARC.exe").wstring() + L"\",0");
    writeText(L"InstallLocation", folder.wstring());
    writeText(L"UninstallString", program);
    writeText(L"QuietUninstallString", program + L" --quiet");
    writeText(L"ModifyPath", program + L" --modify");
    writeNumber(L"NoRepair", 1);
    writeNumber(L"EstimatedSize", static_cast<DWORD>(bytes / 1024));
    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t date[16];
    swprintf(date, 16, L"%04u%02u%02u", now.wYear, now.wMonth, now.wDay);
    writeText(L"InstallDate", date);
}
} // namespace

bool hasPayload() { return payload().first != nullptr; }

fs::path ownPath() {
    std::wstring s(32768, L'\0');
    s.resize(GetModuleFileNameW(nullptr, s.data(), static_cast<DWORD>(s.size())));
    return s;
}

fs::path defaultFolder() {
    fs::path base = known(FOLDERID_UserProgramFiles);
    if (base.empty()) base = known(FOLDERID_LocalAppData) / L"Programs";
    return base / L"ARC";
}

std::optional<fs::path> installedFolder() {
    for (auto& key : {kKey, kInnoKey})
        if (auto v = readText(key, L"InstallLocation"); v && !v->empty()) {
            fs::path p(*v);
            if (!p.has_filename()) p = p.parent_path(); // Inno adds a trailing backslash
            return p;
        }
    return std::nullopt;
}

bool sameFolder(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return fs::equivalent(a, b, ec) && !ec;
}

std::wstring folderProblem(const fs::path& folder) {
    std::error_code ec;
    if (folder.empty() || !folder.is_absolute()) return L"Enter a full folder path, such as C:\\Tools\\ARC.";
    if (folder == folder.root_path()) return L"Choose a folder, not a whole drive.";
    if (fs::exists(folder, ec)) {
        if (!fs::is_directory(folder, ec)) return L"That is a file. Choose a folder.";
        if (!fs::is_empty(folder, ec) && !fs::exists(folder / L"ARC.exe", ec))
            return L"That folder has other files in it. Choose a new or empty folder.";
    }
    return {};
}

bool programRunning(const fs::path& folder) {
    for (const wchar_t* name : {L"ARC.exe", L"arc-cli.exe", L"arc-gui.exe"}) {
        const HANDLE h = CreateFileW((folder / name).c_str(), GENERIC_WRITE,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                     0, nullptr);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        else if (GetLastError() == ERROR_SHARING_VIOLATION) return true;
    }
    return false;
}

Choices defaultChoices() {
    Choices c;
    for (auto& t : fileTypes())
        if (t.byDefault) c.types.insert(t.extension);
    c.options = menuOptions(); // preferences kept from an earlier installation
    return c;
}
Choices currentChoices() { return {associatedTypes(), contextMenuRegistered(), menuOptions()}; }
bool hasChoices() { return contextMenuRegistered() || !associatedTypes().empty() || keyExists(kMenuSettingsKey); }

void install(const fs::path& folder, const Steps& progress) {
    const auto previous = installedFolder();
    const auto items = unpack();
    const int total = static_cast<int>(items.size()) + 3;
    int done = 0;
    const auto step = [&] { progress(++done, total); };
    step();

    // Note what is switched on now, so an update keeps it working whatever happens in step 2.
    const bool hadMenu = contextMenuRegistered() || keyExists(std::wstring(L"Software\\Classes\\CLSID\\") + kOldShellClsid);
    const auto hadTypes = associatedTypes();

    writeFiles(folder, items, step);
    uint64_t bytes = 0;
    for (auto& i : items) bytes += i.data.size();

    useProgram(folder / L"ARC.exe");
    removeLegacyEntries();
    removeShortcuts();
    for (auto& f : ownFiles(folder)) { // leftovers of earlier versions
        bool current = false;
        for (auto& i : items) current |= lstrcmpiW(i.name.c_str(), f.filename().c_str()) == 0;
        if (!current && f.filename() != L"README.md") removeFile(f);
    }
    if (previous && !sameFolder(*previous, folder)) {
        for (auto& f : ownFiles(*previous)) removeFile(f);
        removeFile(*previous / L"uninstall.exe");
        RemoveDirectoryW(previous->c_str());
    }
    step();

    if (hadMenu) setContextMenu(true);
    if (!hadTypes.empty()) setAssociations(hadTypes);
    registerUninstaller(folder, bytes);
    RegDeleteTreeW(HKEY_CURRENT_USER, kInnoKey.c_str()); // one entry in Installed apps, not two
    step();
}

void apply(const fs::path& folder, const Choices& c) {
    useProgram(folder / L"ARC.exe");
    setMenuOptions(c.options);
    setContextMenu(c.menu);
    setAssociations(c.types);
    refreshIcons();
}

void uninstall(const fs::path& folder, bool removeIntegration, bool settings, const Steps& progress) {
    const auto files = ownFiles(folder);
    const int total = static_cast<int>(files.size()) + 3;
    int done = 0;
    const auto step = [&] { progress(++done, total); };

    useProgram(folder / L"ARC.exe");
    if (removeIntegration) unregisterAll();
    else removeLegacyEntries();
    step();
    if (settings) deleteSettings();
    removeShortcuts();
    step();
    for (auto& f : files) {
        removeFile(f);
        step();
    }
    RegDeleteTreeW(HKEY_CURRENT_USER, kKey.c_str());
    RegDeleteTreeW(HKEY_CURRENT_USER, kInnoKey.c_str());
    refreshIcons();
    step();
}

void deleteSelfAfterExit() {
    const fs::path self = ownPath();
    wchar_t system[MAX_PATH] = L"";
    GetSystemDirectoryW(system, MAX_PATH);
    const fs::path cmd = fs::path(system) / L"cmd.exe";
    // ping is the usual way to wait without a console. rmdir only removes an empty folder.
    std::wstring line = L"\"" + cmd.wstring() + L"\" /d /v:off /c ping -n 3 127.0.0.1 >nul & del /f /q \"" +
                        self.wstring() + L"\" & rmdir \"" + self.parent_path().wstring() + L"\"";
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(cmd.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, system, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}
}
