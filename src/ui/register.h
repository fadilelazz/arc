// Per-user Explorer integration: context menu and file associations. Everything lives under
// HKEY_CURRENT_USER, needs no administrator rights, and can be removed completely.
#pragma once
#include "dialogs.h"
#include <set>

namespace arc::ui {

struct FileType {
    const wchar_t* extension;   // ".7z"
    const wchar_t* description; // shown by Explorer
    bool byDefault;             // included by "--register"
};
const std::vector<FileType>& fileTypes();

bool contextMenuRegistered();
std::set<std::wstring> associatedTypes();

// These throw arc::Error on failure and tell Explorer to refresh its icons.
void setContextMenu(bool on);
void setAssociations(const std::set<std::wstring>& extensions); // exactly these; the rest are removed
void unregisterAll();
// Removes what versions before 0.5.0 wrote under the old program name, so nothing shows up twice.
void removeLegacyEntries();

void showIntegrationDialog(HWND owner);
}
