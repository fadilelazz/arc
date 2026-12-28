// Unit tests for the list model, including a 100,000-entry timing run.
#include "../src/common/shellnames.h"
#include "../src/ui/model.h"
#include <chrono>
#include <cstdio>

using namespace arc;
using namespace arc::ui;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static Entry entry(uint32_t i, const wchar_t* path, uint64_t size, bool dir = false) {
    Entry e;
    e.index = i;
    e.path = path;
    e.size = size;
    e.packed = size / 2;
    e.isDir = dir;
    return e;
}

int main() {
    Model m;
    m.build({entry(0, L"docs/b.txt", 20), entry(1, L"docs\\A.txt", 10), entry(2, L"docs", 0, true),
             entry(3, L"z.bin", 5), entry(4, L"deep/er/file.TXT", 7)});
    CHECK(m.fileCount() == 4);
    CHECK(m.totalSize() == 42);
    auto root = m.view(Model::kRoot, L"", Column::Name, true);
    CHECK(root.size() == 3);
    CHECK(m.node(root[0]).name == L"deep" && m.node(root[1]).name == L"docs" && m.node(root[2]).name == L"z.bin");
    CHECK(m.node(root[1]).size == 30);
    auto docs = m.view(root[1], L"", Column::Size, false);
    CHECK(docs.size() == 2 && m.node(docs[0]).name == L"b.txt");
    CHECK(m.view(Model::kRoot, L"*.txt", Column::Name, true).size() == 3);
    CHECK(m.view(Model::kRoot, L"a.t?t", Column::Name, true).size() == 1);
    CHECK(m.view(Model::kRoot, L"IL", Column::Name, true).size() == 1);
    CHECK((m.indices({root[1]}) == std::vector<uint32_t>{0, 1, 2}));
    CHECK(m.path(docs[0]) == L"docs/b.txt");
    CHECK(m.find(L"deep/er") != Model::kRoot && m.find(L"nope") == Model::kRoot);
    CHECK(displayName(L"a\x202Etxt.exe").find(L'\x202E') == std::wstring::npos);
    CHECK(!matches(L"aaaaaaaaaaaaaaaaaaaaaaaaab", L"*a*a*a*a*a*a*a*a*c"));

    std::vector<Entry> many;
    for (uint32_t i = 0; i < 100000; ++i)
        many.push_back(entry(i, (L"dir" + std::to_wstring(i % 3) + L"/file" + std::to_wstring(i) + L".dat").c_str(), i));
    auto t0 = std::chrono::steady_clock::now();
    m.build(std::move(many));
    auto t1 = std::chrono::steady_clock::now();
    auto found = m.view(Model::kRoot, L"999", Column::Name, true);
    auto big = m.view(m.find(L"dir0"), L"", Column::Size, false);
    auto t2 = std::chrono::steady_clock::now();
    CHECK(!found.empty() && big.size() == 33334);
    auto ms = [](auto d) { return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(d).count(); };
    std::printf("100k entries: build %lld ms, search + sort %lld ms\n", ms(t1 - t0), ms(t2 - t1));
    // Names shared by the Explorer menu and the commands it runs
    CHECK(hasArchiveName(L"a.ZIP") && hasArchiveName(L"a.tar.gz") && !hasArchiveName(L"a.txt"));
    CHECK(archiveStem(L"photos.tar.gz") == L"photos" && archiveStem(L"photos.7z.001") == L"photos");
    CHECK(newArchiveBase({L"d/report.docx"}, false) == L"report");
    CHECK(newArchiveBase({L"d/my.project"}, true) == L"my.project");
    CHECK(newArchiveBase({L"stuff/a.txt", L"stuff/b.txt"}, false) == L"stuff");
    CHECK(newArchiveBase({L"/a", L"/b"}, false) == L"archive");
    int taken = 2;
    CHECK(freeName(L"d", L"x", L".7z", [&](auto&) { return taken-- > 0; }).filename() == L"x (3).7z");
    std::printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
