#include "register.h"
#include "../common/shellnames.h"
#include <shellapi.h>
#include <shlobj.h>

namespace arc::ui {
namespace {

const std::wstring kClasses = L"Software\\Classes\\";
const std::wstring kPrevious = L"Software\\arc\\Previous";
const std::wstring kCapabilities = L"Software\\arc\\Capabilities";
const wchar_t* kRegisteredApps = L"Software\\RegisteredApplications";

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

void refreshShell() { SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr); }

void associate(const FileType& t) {
    const std::wstring exe = exePath().wstring(), id = progId(t), root = kClasses + id;
    set(root, nullptr, t.description);
    set(root + L"\\DefaultIcon", nullptr, L"\"" + exe + L"\",-" + std::to_wstring(t.icon));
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
    const std::wstring handlers[] = {kClasses + L"*\\shellex\\ContextMenuHandlers\\arc",
                                     kClasses + L"Directory\\shellex\\ContextMenuHandlers\\arc"};
    if (!on) {
        for (auto& h : handlers) removeTree(h);
        removeTree(server);
        return;
    }
    const fs::path dll = shellDll();
    std::error_code ec;
    if (!fs::exists(dll, ec)) throw Error(Status::Failed, "arcshell.dll is missing next to arc-gui.exe");
    set(server, nullptr, L"arc context menu");
    set(server + L"\\InprocServer32", nullptr, dll.wstring());
    set(server + L"\\InprocServer32", L"ThreadingModel", L"Apartment");
    for (auto& h : handlers) set(h, nullptr, clsid);
}

void writeAssociations(const std::set<std::wstring>& extensions) {
    if (!extensions.empty()) {
        set(kCapabilities, L"ApplicationName", L"arc");
        set(kCapabilities, L"ApplicationDescription", L"Lightweight free archiver");
        set(kCapabilities, L"ApplicationIcon", L"\"" + exePath().wstring() + L"\",0");
    }
    for (auto& t : fileTypes()) {
        if (extensions.count(t.extension)) associate(t);
        else dissociate(t);
    }
    if (extensions.empty()) {
        removeValue(kRegisteredApps, L"arc");
        removeTree(kCapabilities);
        removeIfEmpty(kPrevious);
    } else
        set(kRegisteredApps, L"arc", kCapabilities);
}
} // namespace

const std::vector<FileType>& fileTypes() {
    static const std::vector<FileType> types = {
        {L".7z", L"7z archive", 101, true},           {L".zip", L"ZIP archive", 102, true},
        {L".rar", L"RAR archive", 103, true},         {L".tar", L"TAR archive", 104, true},
        {L".gz", L"GZip archive", 105, true},         {L".tgz", L"Compressed TAR archive", 105, true},
        {L".bz2", L"BZip2 archive", 106, true},       {L".tbz2", L"Compressed TAR archive", 106, true},
        {L".xz", L"XZ archive", 107, true},           {L".txz", L"Compressed TAR archive", 107, true},
        {L".zst", L"Zstandard archive", 108, true},   {L".tzst", L"Compressed TAR archive", 108, true},
        {L".iso", L"Disc image", 109, true},          {L".cab", L"Cabinet archive", 110, true},
        {L".001", L"Split archive volume", 1, false},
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
void unregisterAll() {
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
    d.check(kMenu, L"Show arc in the right-click menu", 20, 16, 400, contextMenuRegistered());
    d.label(L"Open these file types with arc:", 20, 52, 400);
    for (size_t i = 0; i < types.size(); ++i)
        d.check(kType + static_cast<int>(i), types[i].extension, 20 + static_cast<int>(i % 5) * 82,
                76 + static_cast<int>(i / 5) * 28, 78, current.count(types[i].extension) != 0);
    d.button(kAll, L"All", 20, 164, 72);
    d.button(kNone, L"None", 100, 164, 72);
    d.label(L"Windows does not let a program make itself the default. If a type still opens in another "
            L"app, choose arc for it in Windows Settings.",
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
            ShellExecuteW(d.window(), nullptr, L"ms-settings:defaultapps?registeredAppUser=arc", nullptr, nullptr,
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
