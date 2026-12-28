// Per-user Explorer integration: context menu and file associations. Everything lives under
// HKEY_CURRENT_USER, needs no administrator rights, and can be removed completely.
// No UI here: ARC.exe, the setup and the uninstaller share it.
#pragma once
#include <windows.h>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace arc::integration {

struct FileType {
    const wchar_t* extension;   // ".7z"
    const wchar_t* description; // shown by Explorer
    bool byDefault;             // included by "--register" and ticked in a new installation
};
const std::vector<FileType>& fileTypes();

// How the right-click menu looks. arcshell.dll reads the same values each time a menu opens.
struct MenuOptions {
    bool submenu = true;   // grouped under "ARC"
    bool icon = true;
    unsigned items = 0x7F; // MenuItem bits (shellnames.h)
};
MenuOptions menuOptions();
void setMenuOptions(const MenuOptions& options);

// The ARC.exe to register. Without this call it is the running program.
void useProgram(const std::filesystem::path& arcExe);

bool contextMenuRegistered();
std::set<std::wstring> associatedTypes();

// These throw arc::Error on failure and tell Explorer to refresh its icons.
void setContextMenu(bool on);
void setAssociations(const std::set<std::wstring>& extensions); // exactly these; the rest are removed
void unregisterAll();
// Removes what versions before 0.5.0 wrote under the old program name, so nothing shows up twice.
void removeLegacyEntries();
// Whether ARC.exe looks for a new version by itself (at most once a day). On unless switched off.
bool autoUpdateCheck();
void setAutoUpdateCheck(bool on);
// Theme, priority, menu and update preferences.
void deleteSettings();
}
