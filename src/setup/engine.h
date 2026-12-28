// What the setup and the uninstaller do to the computer. No UI. Everything is per user.
#pragma once
#include "../common/integration.h"
#include <functional>
#include <optional>

namespace arc::setup {
namespace fs = std::filesystem;
using Steps = std::function<void(int done, int total)>;

bool hasPayload(); // true in the setup, false in uninstall.exe
fs::path ownPath();
fs::path defaultFolder();
std::optional<fs::path> installedFolder(); // of this or the earlier Inno Setup installer
bool sameFolder(const fs::path& a, const fs::path& b);

// Empty when ARC can be installed there, otherwise what to tell the person.
std::wstring folderProblem(const fs::path& folder);
bool programRunning(const fs::path& folder);

struct Choices {
    std::set<std::wstring> types;
    bool menu = true;
    integration::MenuOptions options;
};
Choices defaultChoices();
Choices currentChoices();
// True once somebody has made a choice that an update or "Modify" must show again.
bool hasChoices();

// These throw arc::Error.
void install(const fs::path& folder, const Steps& progress);
void apply(const fs::path& folder, const Choices& choices);
void uninstall(const fs::path& folder, bool removeIntegration, bool deleteSettings, const Steps& progress);
// uninstall.exe cannot delete itself: a hidden command does it once this process has ended.
void deleteSelfAfterExit();
}
