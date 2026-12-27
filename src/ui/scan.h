// Virus scanning with Microsoft Defender's command-line tool.
#pragma once
#include "../core/arc.h"

namespace arc::ui {
struct ScanResult {
    int exitCode = -1;
    std::wstring output;
};
// Scans a folder; nothing is removed or quarantined by the scan itself. Throws if Defender is missing.
ScanResult defenderScan(const fs::path& folder, const Control& control);
}
