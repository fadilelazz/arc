// The update check's reading of GitHub answers and checksum lists.
#include "../src/common/release.h"
#include <cstdio>

int main() {
    using namespace arc::release;
    int failures = 0;
    auto check = [&](const char* what, bool ok) {
        std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
        failures += !ok;
    };
    check("higher versions are newer", newer("0.6.1", "0.6.0") && newer("0.10.0", "0.9.9") && newer("1.0.0", "0.6.0"));
    check("same and lower are not", !newer("0.6.0", "0.6.0") && !newer("0.5.9", "0.6.0"));
    check("odd tags are ignored", !newer("0.7.0-beta", "0.6.0") && !newer("7", "0.6.0") && !newer("", "0.6.0"));

    const std::string base = "https://github.com/someone/arc/releases/download/v0.7.0/";
    const std::string json = R"({"tag_name":"v0.7.0","draft":false,"body":"## New\r\n- **Faster** \"zip\" \u00e9 \ud83d\ude00\r\n- [docs](http://x)\r\n\r\n---\r\nweb only",)"
        R"("assets":[{"name":"ARC-0.7.0-setup.exe","size":1234,"browser_download_url":")" + base +
        R"(ARC-0.7.0-setup.exe"},{"name":"SHA256SUMS.txt","size":90,"browser_download_url":")" + base +
        R"(SHA256SUMS.txt"}],"author":{"login":null,"ids":[1,2]}})";
    const auto r = parse(json, "Someone/ARC");
    check("a release is read", r && r->version == "0.7.0" && r->setup.size == 1234 && !r->checksums.url.empty());
    check("notes become plain text",
          r && r->notes == "New\n\xE2\x80\xA2 Faster \"zip\" \xC3\xA9 \xF0\x9F\x98\x80\n\xE2\x80\xA2 docs");
    const auto foreign = parse(json, "other/repo");
    check("downloads from elsewhere are refused", foreign && foreign->setup.url.empty());
    check("damaged answers are rejected", !parse("{\"tag_name\":", "a/b") && !parse("<html>", "a/b") &&
                                              !parse(std::string(100, '['), "a/b"));

    const std::string hash(64, 'A'), other(64, 'b');
    const std::string list = other + "  ARC.exe\r\n" + hash + " *ARC-0.7.0-setup.exe\r\n";
    check("the listed hash is found", checksumFor(list, "ARC-0.7.0-setup.exe") == std::string(64, 'a') &&
                                          checksumFor(list, "ARC.exe") == other);
    check("unlisted files and bad lines give nothing",
          !checksumFor(list, "setup.exe") && !checksumFor("zz  ARC.exe", "ARC.exe"));
    return failures ? 1 : 0;
}
