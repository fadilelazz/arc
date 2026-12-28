#include "register.h"
#include <shellapi.h>

namespace arc::ui {
using namespace arc::integration;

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
