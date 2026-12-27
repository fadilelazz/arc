#include "model.h"
#include <algorithm>
#include <cwctype>
#include <unordered_map>

namespace arc::ui {

std::wstring lowerCase(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

std::wstring displayName(std::wstring s) {
    for (auto& c : s)
        if (c < 32 || c == 0x200E || c == 0x200F || (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069))
            c = L'\xFFFD';
    return s;
}

bool matches(const std::wstring& name, const std::wstring& pat) {
    if (pat.find_first_of(L"*?") == std::wstring::npos) return name.find(pat) != std::wstring::npos;
    // Iterative glob with a single backtrack point: linear in practice, never exponential.
    size_t n = 0, p = 0, star = std::wstring::npos, mark = 0;
    while (n < name.size()) {
        if (p < pat.size() && (pat[p] == L'?' || (pat[p] != L'*' && pat[p] == name[n]))) { ++n; ++p; }
        else if (p < pat.size() && pat[p] == L'*') { star = p++; mark = n; }
        else if (star != std::wstring::npos) { p = star + 1; n = ++mark; }
        else return false;
    }
    while (p < pat.size() && pat[p] == L'*') ++p;
    return p == pat.size();
}

void Model::build(std::vector<Entry> entries) {
    entries_ = std::move(entries);
    nodes_.assign(1, Node{});
    nodes_[0].isDir = true;
    files_ = 0;
    encrypted_ = false;
    std::unordered_map<std::wstring, int> folders; // full path -> node
    folders.reserve(entries_.size() / 4 + 16);

    auto addNode = [&](int parent, const std::wstring& name, bool dir) {
        Node n;
        n.name = name;
        n.lower = lowerCase(name);
        n.parent = parent;
        n.isDir = dir;
        const int id = static_cast<int>(nodes_.size());
        nodes_.push_back(std::move(n));
        nodes_[static_cast<size_t>(parent)].children.push_back(id);
        return id;
    };

    for (size_t i = 0; i < entries_.size(); ++i) {
        const Entry& e = entries_[i];
        std::vector<std::wstring> parts;
        std::wstring part;
        for (wchar_t c : e.path) {
            if (c == L'/' || c == L'\\') {
                if (!part.empty() && part != L".") parts.push_back(part);
                part.clear();
            } else part += c;
        }
        if (!part.empty() && part != L".") parts.push_back(part);
        if (parts.empty()) continue;

        int parent = 0;
        std::wstring key;
        for (size_t k = 0; k < parts.size(); ++k) {
            key += L'/';
            key += parts[k];
            const bool last = k + 1 == parts.size();
            if (!last || e.isDir) {
                auto it = folders.find(key);
                if (it == folders.end()) it = folders.emplace(key, addNode(parent, parts[k], true)).first;
                parent = it->second;
                if (last) {
                    Node& n = nodes_[static_cast<size_t>(parent)];
                    n.entry = static_cast<int>(i);
                    n.mtime = e.mtime;
                    n.encrypted = n.encrypted || e.encrypted;
                }
            } else {
                Node& n = nodes_[static_cast<size_t>(addNode(parent, parts[k], false))];
                n.entry = static_cast<int>(i);
                n.size = e.size;
                n.packed = e.packed;
                n.mtime = e.mtime;
                n.crc = e.crc;
                n.encrypted = e.encrypted;
                n.isLink = e.isLink;
                ++files_;
            }
        }
        encrypted_ = encrypted_ || e.encrypted;
    }
    // Children are always created after their parent, so one backwards pass totals every folder.
    for (size_t i = nodes_.size(); i-- > 1;) {
        Node& p = nodes_[static_cast<size_t>(nodes_[i].parent)];
        p.size += nodes_[i].size;
        p.packed += nodes_[i].packed;
        p.encrypted = p.encrypted || nodes_[i].encrypted;
    }
}

std::vector<int> Model::view(int folder, const std::wstring& query, Column sort, bool ascending) const {
    std::vector<int> rows;
    if (query.empty()) {
        rows = node(folder).children;
    } else {
        const std::wstring q = lowerCase(query);
        std::vector<int> pending{folder};
        while (!pending.empty()) {
            const int at = pending.back();
            pending.pop_back();
            for (int c : node(at).children) {
                if (matches(node(c).lower, q)) rows.push_back(c);
                if (node(c).isDir) pending.push_back(c);
            }
        }
    }
    auto ext = [](const Node& n) {
        const size_t dot = n.lower.rfind(L'.');
        return n.isDir || dot == std::wstring::npos ? std::wstring() : n.lower.substr(dot);
    };
    auto ratio = [](const Node& n) { return n.size ? double(n.packed) / double(n.size) : 0.0; };
    auto cmp = [](auto a, auto b) { return a < b ? -1 : b < a ? 1 : 0; };
    std::sort(rows.begin(), rows.end(), [&](int x, int y) {
        const Node &a = node(x), &b = node(y);
        if (a.isDir != b.isDir) return a.isDir; // folders stay on top in both directions
        int r = 0;
        switch (sort) {
            case Column::Name: break;
            case Column::Size: r = cmp(a.size, b.size); break;
            case Column::Packed: r = cmp(a.packed, b.packed); break;
            case Column::Ratio: r = cmp(ratio(a), ratio(b)); break;
            case Column::Type: r = cmp(ext(a), ext(b)); break;
            case Column::Modified: r = cmp(a.mtime, b.mtime); break;
            case Column::Crc: r = cmp(a.crc.value_or(0), b.crc.value_or(0)); break;
        }
        if (r == 0) r = cmp(a.lower, b.lower);
        if (r == 0) return x < y;
        return ascending ? r < 0 : r > 0;
    });
    return rows;
}

std::vector<uint32_t> Model::indices(const std::vector<int>& nodes) const {
    std::vector<uint32_t> out;
    std::vector<int> pending = nodes;
    while (!pending.empty()) {
        const Node& n = node(pending.back());
        pending.pop_back();
        if (n.entry >= 0) out.push_back(entries_[static_cast<size_t>(n.entry)].index);
        pending.insert(pending.end(), n.children.begin(), n.children.end());
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::wstring Model::path(int i) const {
    std::wstring p;
    for (; i > 0; i = node(i).parent) p = p.empty() ? node(i).name : node(i).name + L"/" + p;
    return p;
}

int Model::find(const std::wstring& path) const {
    int at = 0;
    size_t start = 0;
    while (start < path.size()) {
        size_t end = path.find(L'/', start);
        if (end == std::wstring::npos) end = path.size();
        const std::wstring part = path.substr(start, end - start);
        int next = -1;
        for (int c : node(at).children)
            if (node(c).isDir && node(c).name == part) { next = c; break; }
        if (next < 0) return kRoot;
        at = next;
        start = end + 1;
    }
    return at;
}
}
