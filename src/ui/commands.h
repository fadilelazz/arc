// What ARC.exe does when started by the Explorer menu or the installer, without the main window.
#pragma once
#include <string>
#include <vector>

namespace arc::ui {
// True if the arguments are a command ("--compress", "--register" ...). Sets `exitCode`.
bool runCommandLine(const std::vector<std::wstring>& args, int& exitCode);
}
