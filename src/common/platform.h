// Thin OS layer. Windows is the product; the POSIX branch exists so the engine can be tested on Linux.
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>

namespace arc {
namespace fs = std::filesystem;

// Minimal 64-bit file handle (RAII). All methods report failure by return value.
class File {
public:
    File() = default;
    ~File() { close(); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    bool openRead(const fs::path& p);
    bool create(const fs::path& p);              // create or truncate, read/write
    bool openUpdate(const fs::path& p);          // existing file, read/write, no truncate
    bool isOpen() const { return h_ != -1; }
    bool read(void* data, uint32_t size, uint32_t& done);
    bool write(const void* data, uint32_t size); // writes everything or fails
    bool seek(int64_t offset, int origin, uint64_t* newPos = nullptr); // SEEK_SET/CUR/END
    bool truncate(uint64_t size);
    uint64_t size() const;
    bool close();

private:
    intptr_t h_ = -1;
};

// Times are Windows FILETIME ticks (100 ns since 1601-01-01 UTC).
uint64_t fileMTime(const fs::path& p);
void setFileMTime(const fs::path& p, uint64_t ticks);

uint32_t cpuCount();
uint64_t availableMemory();
void enterBackgroundPriority();

// Copies the "downloaded from the internet" mark (Windows only) from src to dst.
void propagateMarkOfTheWeb(const fs::path& src, const fs::path& dst);

// Loads the 7-Zip library from a full path, never from the DLL search path.
void* loadLibrary(const fs::path& p);
void* findSymbol(void* lib, const char* name);
fs::path executableDir();

std::string utf8(const fs::path& p);
}
