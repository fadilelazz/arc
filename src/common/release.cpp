#include "release.h"

#include <array>
#include <cctype>
#include <cstdlib>
#include <memory>
#include <vector>

namespace arc::release {
namespace {

// Just enough JSON for one API answer. Anything unexpected makes the whole document fail.
struct Value {
    std::string text; // strings, and numbers as written
    std::vector<std::string> keys; // of an object, in step with `array`
    std::vector<Value> array;
    const Value& at(const std::string& key) const {
        static const Value none;
        for (size_t i = 0; i < keys.size(); ++i)
            if (keys[i] == key) return array[i];
        return none;
    }
};

class Reader {
public:
    explicit Reader(std::string_view s) : s_(s) {}
    bool read(Value& v, int depth = 0) {
        if (depth > 16) return false;
        space();
        if (take('{')) {
            if (take('}')) return true;
            do {
                std::string key;
                space();
                if (!string(key) || !take(':')) return false;
                v.keys.push_back(key);
                v.array.emplace_back();
                if (!read(v.array.back(), depth + 1)) return false;
            } while (take(','));
            return take('}');
        }
        if (take('[')) {
            if (take(']')) return true;
            do {
                v.array.emplace_back();
                if (!read(v.array.back(), depth + 1)) return false;
            } while (take(','));
            return take(']');
        }
        if (at_ < s_.size() && s_[at_] == '"') return string(v.text);
        const size_t start = at_; // number, true, false, null
        while (at_ < s_.size() && (std::isalnum(static_cast<unsigned char>(s_[at_])) || s_[at_] == '-' ||
                                   s_[at_] == '+' || s_[at_] == '.'))
            ++at_;
        v.text = std::string(s_.substr(start, at_ - start));
        return at_ > start;
    }

private:
    std::string_view s_;
    size_t at_ = 0;

    void space() {
        while (at_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[at_]))) ++at_;
    }
    bool take(char c) {
        space();
        if (at_ >= s_.size() || s_[at_] != c) return false;
        ++at_;
        return true;
    }
    bool hex4(unsigned& out) {
        if (at_ + 4 > s_.size()) return false;
        const std::string h(s_.substr(at_, 4));
        char* end = nullptr;
        out = static_cast<unsigned>(std::strtoul(h.c_str(), &end, 16));
        at_ += 4;
        return end == h.c_str() + 4;
    }
    static void utf8(std::string& out, unsigned c) {
        if (c < 0x80) out += static_cast<char>(c);
        else {
            const int extra = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
            out += static_cast<char>((0xF00 >> (extra + 1) & 0xFF) | (c >> (6 * extra)));
            for (int i = extra - 1; i >= 0; --i) out += static_cast<char>(0x80 | ((c >> (6 * i)) & 0x3F));
        }
    }
    bool string(std::string& out) {
        if (at_ >= s_.size() || s_[at_] != '"') return false;
        for (++at_; at_ < s_.size();) {
            char c = s_[at_++];
            if (c == '"') return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (at_ >= s_.size()) return false;
            c = s_[at_++];
            if (c == 'u') {
                unsigned u = 0, low = 0;
                if (!hex4(u)) return false;
                if (u >= 0xD800 && u < 0xDC00 && s_.substr(at_, 2) == "\\u") {
                    at_ += 2;
                    if (!hex4(low)) return false;
                    u = 0x10000 + ((u - 0xD800) << 10) + (low - 0xDC00);
                }
                utf8(out, u);
            } else {
                out += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'b' || c == 'f' ? ' ' : c;
            }
        }
        return false;
    }
};

std::optional<std::array<unsigned long, 3>> numbers(const std::string& v) {
    std::array<unsigned long, 3> out{};
    size_t at = 0;
    for (int i = 0; i < 3; ++i) {
        const size_t start = at;
        while (at < v.size() && std::isdigit(static_cast<unsigned char>(v[at]))) ++at;
        if (at == start || at - start > 6) return std::nullopt;
        out[i] = std::stoul(v.substr(start, at - start));
        if (i < 2 && (at >= v.size() || v[at++] != '.')) return std::nullopt;
    }
    if (at != v.size()) return std::nullopt;
    return out;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
} // namespace

std::optional<Release> parse(std::string_view json, const std::string& repository) {
    Value root;
    if (!Reader(json).read(root)) return std::nullopt;
    Release r;
    r.version = root.at("tag_name").text;
    if (!r.version.empty() && r.version[0] == 'v') r.version.erase(0, 1);
    if (!numbers(r.version)) return std::nullopt;
    r.notes = plainNotes(root.at("body").text == "null" ? "" : root.at("body").text);
    const std::string prefix = lower("https://github.com/" + repository + "/releases/download/");
    for (const Value& a : root.at("assets").array) {
        const std::string name = a.at("name").text, url = a.at("browser_download_url").text;
        if (lower(url).rfind(prefix, 0) != 0) continue;
        const Asset asset{url, std::strtoull(a.at("size").text.c_str(), nullptr, 10)};
        if (name == r.setupName()) r.setup = asset;
        if (name == "SHA256SUMS.txt") r.checksums = asset;
    }
    return r;
}

bool newer(const std::string& candidate, const std::string& current) {
    const auto a = numbers(candidate), b = numbers(current);
    return a && b && *a > *b;
}

std::optional<std::string> checksumFor(std::string_view list, const std::string& file) {
    while (!list.empty()) {
        const size_t end = list.find('\n');
        std::string_view line = list.substr(0, end);
        list.remove_prefix(end == std::string_view::npos ? list.size() : end + 1);
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.remove_suffix(1);
        if (line.size() < 66 || line[64] != ' ') continue;
        const std::string hash = lower(std::string(line.substr(0, 64)));
        if (hash.find_first_not_of("0123456789abcdef") != std::string::npos) continue;
        std::string_view name = line.substr(65);
        if (!name.empty() && (name[0] == ' ' || name[0] == '*')) name.remove_prefix(1);
        if (name == file) return hash;
    }
    return std::nullopt;
}

std::string plainNotes(std::string_view md) {
    std::string out;
    while (!md.empty()) {
        const size_t end = md.find('\n');
        std::string line(md.substr(0, end));
        md.remove_prefix(end == std::string_view::npos ? md.size() : end + 1);
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
        if (line == "---") break;
        const size_t hashes = line.find_first_not_of('#');
        if (hashes > 0 && hashes != std::string::npos && line[hashes] == ' ') line.erase(0, hashes + 1);
        const size_t indent = line.find_first_not_of(' ');
        if (indent != std::string::npos && (line.compare(indent, 2, "- ") == 0 || line.compare(indent, 2, "* ") == 0))
            line.replace(indent, 2, "\xE2\x80\xA2 ");
        std::string clean;
        for (size_t i = 0; i < line.size(); ++i) {
            if (line.compare(i, 2, "**") == 0 || line.compare(i, 2, "__") == 0) { ++i; continue; }
            if (line[i] == '`') continue;
            if (line[i] == '[') { // [text](address) shows as text
                const size_t close = line.find("](", i), paren = close == std::string::npos ? close : line.find(')', close);
                if (paren != std::string::npos) {
                    clean += line.substr(i + 1, close - i - 1);
                    i = paren;
                    continue;
                }
            }
            clean += line[i];
        }
        if (!clean.empty() || (!out.empty() && out.back() == '\n' && !(out.size() > 1 && out[out.size() - 2] == '\n')))
            out += clean + "\n";
    }
    while (!out.empty() && out.back() == '\n') out.pop_back();
    return out;
}
}
