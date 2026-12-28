// Finding, showing and installing a new version from GitHub Releases. There is no service: ARC.exe
// asks when its window opens, at most once a day, and stays silent unless there is something new.
#pragma once
#include "../common/release.h"
#include "theme.h"
#include <filesystem>
#include <memory>

namespace arc::ui::update {

struct Result {
    bool manual = false;
    std::optional<release::Release> found; // a newer version that can be installed
    std::wstring message;                  // for a manual check that found nothing
};

// Runs on its own thread and posts `message` with a Result* (lParam), which the receiver deletes.
// An automatic check posts nothing unless there is a new version that was not skipped.
void check(HWND window, UINT message, bool manual);

// The update dialog. True when a verified setup has been started and ARC should close.
bool offer(HWND owner, const release::Release& release);
// CI: draws the dialog with made-up data and saves a picture of it.
bool screenshot(HWND owner, const std::filesystem::path& file);
}
