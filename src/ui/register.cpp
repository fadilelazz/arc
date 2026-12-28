#include "register.h"
#include "../common/shellnames.h"
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <cwctype>

namespace arc::ui {
namespace {

const std::wstring kClasses = L"Software\\Classes\\";
const std::wstring kPrevious = L"Software\\arc\\Previous";
const std::wstring kCapabilities = L"Software\\arc\\Capabilities";
const wchar_t* kRegisteredApps = L"Software\\RegisteredApplications";
const std::wstring kApplication = kClasses + L"Applications\\ARC.exe";
const std::wstring kOldApplication = kClasses + L"Applications\\arc-gui.exe";

fs::path exePath() {
    std::wstring s(32768, L'\0');
    s.resize(GetModuleFileNameW(nullptr, s.data(), static_cast<DWORD>(s.size())));
    return s;
}

// The installer adds the version to the DLL name, so an update never has to replace a DLL that
// Explorer still has loaded.
fs::path shellDll() {
    const fs::path folder = exePath().parent_path();
    std::error_code ec;
    const fs::path versioned = folder / (L"arcshell-" ARC_VERSION_W L".dll");
    return fs::exists(versioned, ec) ? versioned : folder / L"arcshell.dll";
}

void set(const std::wstring& key, const wchar_t* name, const std::wstring& value) {
    const LSTATUS s = RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(),
                                      static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    if (s != ERROR_SUCCESS) throw Error(Status::Failed, "cannot write to the registry");
}
std::optional<std::wstring> get(const std::wstring& key, const wchar_t* name) {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS)
        return std::nullopt;
    std::wstring v(size / sizeof(wchar_t), L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_SZ, nullptr, v.data(), &size) != ERROR_SUCCESS)
        return std::nullopt;
    v.resize(wcsnlen(v.c_str(), v.size()));
    return v;
}
void removeValue(const std::wstring& key, const wchar_t* name) {
    RegDeleteKeyValueW(HKEY_CURRENT_USER, key.c_str(), name);
}
void removeTree(const std::wstring& key) { RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str()); }
// Other programs share these keys, so they are only removed when nothing is left in them.
void removeIfEmpty(const std::wstring& key) {
    HKEY h = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_QUERY_VALUE, &h) != ERROR_SUCCESS) return;
    DWORD subkeys = 0, values = 0;
    const LSTATUS s = RegQueryInfoKeyW(h, nullptr, nullptr, nullptr, &subkeys, nullptr, nullptr, &values, nullptr,
                                       nullptr, nullptr, nullptr);
    RegCloseKey(h);
    if (s == ERROR_SUCCESS && !subkeys && !values) RegDeleteKeyW(HKEY_CURRENT_USER, key.c_str());
}

std::wstring progId(const FileType& t) { return std::wstring(L"Arc") + t.extension; }

// SHCNF_FLUSH: wait until Explorer has the message, as the process may exit straight afterwards.
void refreshShell() { SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, nullptr, nullptr); }

std::wstring lowered(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

std::vector<std::wstring> valueNames(const std::wstring& key) {
    std::vector<std::wstring> out;
    HKEY h = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_QUERY_VALUE, &h) != ERROR_SUCCESS) return out;
    std::wstring name(16384, L'\0');
    for (DWORD i = 0;; ++i) {
        DWORD size = static_cast<DWORD>(name.size());
        if (RegEnumValueW(h, i, name.data(), &size, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        out.emplace_back(name.c_str(), size);
    }
    RegCloseKey(h);
    return out;
}

// The "Open with" entry, so that Windows shows the name "ARC".
void writeApplication() {
    const std::wstring exe = exePath().wstring();
    set(kApplication, L"FriendlyAppName", L"ARC");
    set(kApplication + L"\\DefaultIcon", nullptr, L"\"" + exe + L"\",0");
    set(kApplication + L"\\shell\\open", L"FriendlyAppName", L"ARC");
    set(kApplication + L"\\shell\\open\\command", nullptr, L"\"" + exe + L"\" \"%1\"");
    for (auto& t : fileTypes()) set(kApplication + L"\\SupportedTypes", t.extension, L"");
}

void associate(const FileType& t) {
    const std::wstring exe = exePath().wstring(), id = progId(t), root = kClasses + id;
    set(root, nullptr, t.description);
    set(root + L"\\DefaultIcon", nullptr, L"\"" + exe + L"\",0"); // one icon for every type
    set(root + L"\\shell\\open\\command", nullptr, L"\"" + exe + L"\" \"%1\"");

    const std::wstring extension = kClasses + t.extension;
    const auto current = get(extension, nullptr);
    if (current && *current != id) set(kPrevious, t.extension, *current);
    set(extension, nullptr, id);
    set(extension + L"\\OpenWithProgids", id.c_str(), L"");
    set(kCapabilities + L"\\FileAssociations", t.extension, id);
}

void dissociate(const FileType& t) {
    const std::wstring id = progId(t), extension = kClasses + t.extension;
    if (!get(kClasses + id, nullptr)) return; // never ours, so nothing to take back
    if (get(extension, nullptr) == id) { // leave it alone if another program has taken over
        if (const auto previous = get(kPrevious, t.extension)) set(extension, nullptr, *previous);
        else removeValue(extension, nullptr);
    }
    removeValue(kPrevious, t.extension);
    removeValue(extension + L"\\OpenWithProgids", id.c_str());
    removeIfEmpty(extension + L"\\OpenWithProgids");
    removeIfEmpty(extension);
    removeValue(kCapabilities + L"\\FileAssociations", t.extension);
    removeTree(kClasses + id);
}

void writeContextMenu(bool on) {
    const std::wstring clsid = kShellClsid, server = kClasses + L"CLSID\\" + clsid;
    const std::wstring handlers[] = {kClasses + L"*\\shellex\\ContextMenuHandlers\\ARC",
                                     kClasses + L"Directory\\shellex\\ContextMenuHandlers\\ARC"};
    const fs::path dll = shellDll();
    std::error_code ec;
    if (on && !fs::exists(dll, ec)) throw Error(Status::Failed, "arcshell.dll is missing next to ARC.exe");
    for (auto& h : handlers) removeTree(h); // also renames a key written as "arc"
    if (!on) {
        removeTree(server);
        return;
    }
    set(server, nullptr, L"ARC context menu");
    set(server + L"\\InprocServer32", nullptr, dll.wstring());
    set(server + L"\\InprocServer32", L"ThreadingModel", L"Apartment");
    for (auto& h : handlers) set(h, nullptr, clsid);
}

void writeAssociations(const std::set<std::wstring>& extensions) {
    // Value names keep the case they were first written with, so the old "arc" has to go first.
    removeValue(kRegisteredApps, L"ARC");
    if (!extensions.empty()) {
        set(kCapabilities, L"ApplicationName", L"ARC");
        set(kCapabilities, L"ApplicationDescription", L"Lightweight free archiver");
        set(kCapabilities, L"ApplicationIcon", L"\"" + exePath().wstring() + L"\",0");
    }
    for (auto& t : fileTypes()) {
        if (extensions.count(t.extension)) associate(t);
        else dissociate(t);
    }
    if (extensions.empty()) {
        removeTree(kApplication);
        removeTree(kCapabilities);
        removeIfEmpty(kPrevious);
    } else {
        writeApplication();
        set(kRegisteredApps, L"ARC", kCapabilities);
    }
}
} // namespace

const std::vector<FileType>& fileTypes() {
    static const std::vector<FileType> types = {
        {L".7z", L"7z archive", true},             {L".zip", L"ZIP archive", true},
        {L".rar", L"RAR archive", true},           {L".tar", L"TAR archive", true},
        {L".gz", L"GZip archive", true},           {L".tgz", L"Compressed TAR archive", true},
        {L".bz2", L"BZip2 archive", true},         {L".tbz2", L"Compressed TAR archive", true},
        {L".xz", L"XZ archive", true},             {L".txz", L"Compressed TAR archive", true},
        {L".zst", L"Zstandard archive", true},     {L".tzst", L"Compressed TAR archive", true},
        {L".iso", L"Disc image", true},            {L".cab", L"Cabinet archive", true},
        {L".001", L"Split archive volume", false},
    };
    return types;
}

bool contextMenuRegistered() {
    return get(kClasses + L"CLSID\\" + kShellClsid + L"\\InprocServer32", nullptr).has_value();
}
std::set<std::wstring> associatedTypes() {
    std::set<std::wstring> out;
    for (auto& t : fileTypes())
        if (get(kClasses + progId(t) + L"\\shell\\open\\command", nullptr)) out.insert(t.extension);
    return out;
}

void setContextMenu(bool on) {
    writeContextMenu(on);
    refreshShell();
}
void setAssociations(const std::set<std::wstring>& extensions) {
    writeAssociations(extensions);
    refreshShell();
}
void removeLegacyEntries() {
    removeTree(kOldApplication);
    removeTree(kClasses + L"CLSID\\" + kOldShellClsid);
    // Explorer's own memory of the old program, which also feeds the "Open with" list.
    const std::wstring explorer = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\";
    for (auto& t : fileTypes()) {
        const std::wstring list = explorer + t.extension + L"\\OpenWithList";
        for (auto& name : valueNames(list)) {
            if (name.size() != 1 || lowered(get(list, name.c_str()).value_or(L"")) != L"arc-gui.exe") continue;
            removeValue(list, name.c_str());
            if (auto order = get(list, L"MRUList")) {
                order->erase(std::remove(order->begin(), order->end(), name[0]), order->end());
                set(list, L"MRUList", *order);
            }
        }
        removeValue(explorer + t.extension + L"\\OpenWithProgids", L"Applications\\arc-gui.exe");
    }
    // Cached program names, keyed by full path. The current path is included because the old
    // command-line tool was called arc.exe, which Windows treats as the same file name as ARC.exe.
    const std::wstring cache = kClasses + L"Local Settings\\Software\\Microsoft\\Windows\\Shell\\MuiCache";
    const std::wstring current = lowered(exePath().wstring()) + L".";
    for (auto& name : valueNames(cache)) {
        const std::wstring low = lowered(name);
        if (low.find(L"\\arc-gui.exe.") != std::wstring::npos || low.rfind(current, 0) == 0)
            removeValue(cache, name.c_str());
    }
}

void unregisterAll() {
    removeLegacyEntries();
    writeContextMenu(false);
    writeAssociations({});
    removeIfEmpty(L"Software\\arc"); // settings, if any, are kept
    refreshShell();
}

void showIntegrationDialog(HWND owner) {
    constexpr int kMenu = 100, kAll = 101, kNone = 102, kDefaults = 103, kType = 200;
    const auto& types = fileTypes();
    const auto current = associatedTypes();
    Dialog d(owner, L"Explorer integration", 440, 362);
    d.check(kMenu, L"Show ARC in the right-click menu", 20, 16, 400, contextMenuRegistered());
    d.label(L"Open these file types with ARC:", 20, 52, 400);
    for (size_t i = 0; i < types.size(); ++i)
        d.check(kType + static_cast<int>(i), types[i].extension, 20 + static_cast<int>(i % 5) * 82,
                76 + static_cast<int>(i / 5) * 28, 78, current.count(types[i].extension) != 0);
    d.button(kAll, L"All", 20, 164, 72);
    d.button(kNone, L"None", 100, 164, 72);
    d.label(L"Windows does not let a program make itself the default. If a type still opens in another "
            L"app, choose ARC for it in Windows Settings.",
            20, 208, 400, 48);
    d.button(kDefaults, L"Windows default apps...", 20, 266, 210);
    d.button(IDOK, L"Apply", 236, 318, 88, true);
    d.button(IDCANCEL, L"Cancel", 332, 318, 88);
    d.onCommand = [&](int id, int) {
        if (id == kAll || id == kNone)
            for (size_t i = 0; i < types.size(); ++i) {
                d.setChecked(kType + static_cast<int>(i), id == kAll);
                InvalidateRect(d.control(kType + static_cast<int>(i)), nullptr, TRUE);
            }
        if (id == kDefaults)
            ShellExecuteW(d.window(), nullptr, L"ms-settings:defaultapps?registeredAppUser=ARC", nullptr, nullptr,
                          SW_SHOWNORMAL);
        if (id == IDOK) {
            std::set<std::wstring> wanted;
            for (size_t i = 0; i < types.size(); ++i)
                if (d.checked(kType + static_cast<int>(i))) wanted.insert(types[i].extension);
            try {
                setAssociations(wanted);
                setContextMenu(d.checked(kMenu));
                d.close(IDOK);
            } catch (const std::exception& e) {
                showError(d.window(), widen(e.what()));
            }
        }
        if (id == IDCANCEL) d.close(IDCANCEL);
    };
    d.run();
}
}
