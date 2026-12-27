// File hashing and ZIP comments. 7z.dll cannot write comments, so the ZIP end record is edited here.
#include "arc.h"
#include "../common/sha256.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace arc {
namespace {
std::string toUtf8(const std::wstring& s) { return utf8(fs::path(s)); }

// Lenient decoder: a byte that is not valid UTF-8 is read as Latin-1.
std::wstring fromBytes(const std::string& s) {
    std::wstring out;
    for (size_t i = 0; i < s.size();) {
        const uint8_t c = static_cast<uint8_t>(s[i]);
        int n = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
        uint32_t v = n <= 0 ? c : c & (0x3F >> n);
        bool ok = n >= 0 && i + static_cast<size_t>(n) < s.size();
        for (int k = 1; ok && k <= n; ++k) {
            const uint8_t d = static_cast<uint8_t>(s[i + static_cast<size_t>(k)]);
            ok = (d & 0xC0) == 0x80;
            v = (v << 6) | (d & 0x3F);
        }
        if (!ok || v > 0x10FFFF) { v = c; n = 0; }
        if (sizeof(wchar_t) == 2 && v > 0xFFFF) {
            v -= 0x10000;
            out += static_cast<wchar_t>(0xD800 + (v >> 10));
            out += static_cast<wchar_t>(0xDC00 + (v & 0x3FF));
        } else out += static_cast<wchar_t>(v);
        i += static_cast<size_t>(n < 0 ? 1 : n + 1);
    }
    return out;
}

// Offset of the end-of-central-directory record, or -1.
int64_t findEnd(File& f, std::string& tail) {
    const uint64_t size = f.size();
    const uint64_t n = std::min<uint64_t>(size, 22 + 65535);
    tail.assign(static_cast<size_t>(n), '\0');
    uint32_t got = 0;
    if (!f.seek(static_cast<int64_t>(size - n), SEEK_SET) || !f.read(tail.data(), static_cast<uint32_t>(n), got) ||
        got != n)
        return -1;
    for (int64_t i = static_cast<int64_t>(n) - 22; i >= 0; --i) {
        const auto* p = reinterpret_cast<const uint8_t*>(tail.data()) + i;
        if (std::memcmp(p, "PK\x05\x06", 4) == 0 && static_cast<uint64_t>(i) + 22 + (p[20] | p[21] << 8) == n)
            return static_cast<int64_t>(size - n) + i;
    }
    return -1;
}
} // namespace

std::wstring readZipComment(const fs::path& zip) {
    File f;
    std::string tail;
    if (!f.openRead(zip)) return {};
    const int64_t at = findEnd(f, tail);
    if (at < 0) return {};
    return fromBytes(tail.substr(static_cast<size_t>(at - static_cast<int64_t>(f.size() - tail.size())) + 22));
}

void writeZipComment(const fs::path& zip, const std::wstring& comment) {
    const std::string text = toUtf8(comment);
    if (text.size() > 65535) throw Error(Status::Failed, "the comment is too long (limit 65,535 bytes)");
    File f;
    std::string tail;
    if (!f.openUpdate(zip)) throw Error(Status::Failed, "cannot open " + utf8(zip) + " for writing");
    const int64_t at = findEnd(f, tail);
    if (at < 0) throw Error(Status::Unsupported, "not a ZIP file that can hold a comment");
    const uint8_t length[2] = {static_cast<uint8_t>(text.size()), static_cast<uint8_t>(text.size() >> 8)};
    const bool ok = f.seek(at + 20, SEEK_SET) && f.write(length, 2) &&
                    (text.empty() || f.write(text.data(), static_cast<uint32_t>(text.size()))) &&
                    f.truncate(static_cast<uint64_t>(at) + 22 + text.size()) && f.close();
    if (!ok) throw Error(Status::Failed, "writing the comment failed (disk full?)");
}

void replaceZipComment(const fs::path& zip, const std::wstring& comment) {
    fs::path copy = zip;
    copy += ".arc-part";
    std::error_code ec;
    try {
        if (!fs::copy_file(zip, copy, fs::copy_options::overwrite_existing, ec))
            throw Error(Status::Failed, "cannot make a working copy (disk full?)");
        writeZipComment(copy, comment);
        propagateMarkOfTheWeb(zip, copy);
        fs::rename(copy, zip, ec);
        if (ec) throw Error(Status::Failed, "cannot replace " + utf8(zip) + " (in use or read-only?)");
    } catch (...) {
        fs::remove(copy, ec);
        throw;
    }
}

std::string sha256File(const fs::path& file, const Callbacks& cb) {
    File f;
    if (!f.openRead(file)) throw Error(Status::Failed, "cannot open " + utf8(file));
    Progress p;
    p.total = f.size();
    Sha256 hash;
    std::string buf(1u << 20, '\0');
    for (;;) {
        if (cb.control && !cb.control->checkpoint()) throw Error(Status::Cancelled, "cancelled");
        uint32_t got = 0;
        if (!f.read(buf.data(), static_cast<uint32_t>(buf.size()), got)) throw Error(Status::Failed, "read failed");
        if (!got) break;
        hash.update(buf.data(), got);
        p.done += got;
        if (cb.progress) cb.progress(p);
    }
    return hash.hex();
}
}
