// Folder tree over a flat archive listing. No Win32 here, so it is unit-tested on any OS.
#pragma once
#include "../core/arc.h"
#include <string>
#include <vector>

namespace arc::ui {

enum class Column { Name, Size, Packed, Ratio, Type, Modified, Crc };

struct Node {
    std::wstring name, lower;
    int parent = -1;
    int entry = -1; // archive index, -1 for folders that exist only implicitly
    bool isDir = false, encrypted = false, isLink = false;
    uint64_t size = 0, packed = 0, mtime = 0; // folders: totals
    std::optional<uint32_t> crc;
    std::vector<int> children;
};

class Model {
public:
    void build(std::vector<Entry> entries);
    void clear() { build({}); }

    const Node& node(int i) const { return nodes_[static_cast<size_t>(i)]; }
    const std::vector<Entry>& entries() const { return entries_; }
    static constexpr int kRoot = 0;

    // Rows to show: the children of `folder`, or, with a query, every match below it.
    std::vector<int> view(int folder, const std::wstring& query, Column sort, bool ascending) const;
    // Archive indices of these nodes and everything inside them (sorted, unique).
    std::vector<uint32_t> indices(const std::vector<int>& nodes) const;
    std::wstring path(int node) const; // "a/b/c", root = ""
    int find(const std::wstring& path) const; // kRoot if not found

    size_t fileCount() const { return files_; }
    uint64_t totalSize() const { return nodes_.empty() ? 0 : nodes_[0].size; }
    bool anyEncrypted() const { return encrypted_; }

private:
    std::vector<Node> nodes_;
    std::vector<Entry> entries_;
    size_t files_ = 0;
    bool encrypted_ = false;
};

// Case-insensitive match; both arguments already lower-cased. '*' and '?' are wildcards,
// a pattern without them matches anywhere in the name.
bool matches(const std::wstring& lowerName, const std::wstring& lowerPattern);
std::wstring lowerCase(std::wstring s);
// Replaces control and bidirectional-override characters that can disguise a file name.
std::wstring displayName(std::wstring s);
}
