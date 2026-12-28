// Reading what GitHub says about the newest release. Plain C++, no network, unit tested.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace arc::release {

struct Asset {
    std::string url;
    uint64_t size = 0;
};
struct Release {
    std::string version; // "0.7.0", without the "v"
    std::string notes;   // plain text, "\n" line ends
    Asset setup;         // ARC-<version>-setup.exe
    Asset checksums;     // SHA256SUMS.txt
    std::string setupName() const { return "ARC-" + version + "-setup.exe"; }
};

// The answer of /repos/<owner>/<name>/releases/latest. Assets must be downloads of that repository;
// a missing or foreign one is left empty. No value if the text or the version tag is not usable.
std::optional<Release> parse(std::string_view json, const std::string& repository);
// True only for two well-formed MAJOR.MINOR.PATCH versions with the first one higher.
bool newer(const std::string& candidate, const std::string& current);
// The hash (64 lower-case hex digits) listed for `file` in a sha256sum style list.
std::optional<std::string> checksumFor(std::string_view list, const std::string& file);
// Release notes as readable text. Stops at a "---" line: the install instructions below it are for the web.
std::string plainNotes(std::string_view markdown);
}
