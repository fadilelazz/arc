#include "platform.h"
#include <algorithm>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdio>
#endif

namespace arc {

#ifdef _WIN32

static HANDLE H(intptr_t h) { return reinterpret_cast<HANDLE>(h); }

// "\\?\" prefix lifts the 260-character path limit.
static std::wstring longPath(const fs::path& p) {
    std::error_code ec;
    std::wstring s = fs::absolute(p, ec).lexically_normal().native();
    if (s.rfind(L"\\\\?\\", 0) == 0) return s;
    if (s.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + s.substr(2);
    return L"\\\\?\\" + s;
}

bool File::openRead(const fs::path& p) {
    close();
    HANDLE h = CreateFileW(longPath(p).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    h_ = reinterpret_cast<intptr_t>(h);
    return true;
}
bool File::create(const fs::path& p) {
    close();
    HANDLE h = CreateFileW(longPath(p).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    h_ = reinterpret_cast<intptr_t>(h);
    return true;
}
bool File::openUpdate(const fs::path& p) {
    close();
    HANDLE h = CreateFileW(longPath(p).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    h_ = reinterpret_cast<intptr_t>(h);
    return true;
}
bool File::read(void* data, uint32_t size, uint32_t& done) {
    DWORD n = 0;
    BOOL ok = ReadFile(H(h_), data, size, &n, nullptr);
    done = n;
    return ok != 0;
}
bool File::write(const void* data, uint32_t size) {
    DWORD n = 0;
    return WriteFile(H(h_), data, size, &n, nullptr) && n == size;
}
bool File::seek(int64_t offset, int origin, uint64_t* newPos) {
    LARGE_INTEGER in, out;
    in.QuadPart = offset;
    if (!SetFilePointerEx(H(h_), in, &out, static_cast<DWORD>(origin))) return false;
    if (newPos) *newPos = static_cast<uint64_t>(out.QuadPart);
    return true;
}
bool File::truncate(uint64_t size) {
    uint64_t old = 0;
    if (!seek(0, 1, &old) || !seek(static_cast<int64_t>(size), 0)) return false;
    bool ok = SetEndOfFile(H(h_)) != 0;
    return seek(static_cast<int64_t>(old), 0) && ok;
}
uint64_t File::size() const {
    LARGE_INTEGER s{};
    return GetFileSizeEx(H(h_), &s) ? static_cast<uint64_t>(s.QuadPart) : 0;
}
bool File::close() {
    if (h_ == -1) return true;
    bool ok = CloseHandle(H(h_)) != 0;
    h_ = -1;
    return ok;
}

uint64_t fileMTime(const fs::path& p) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (!GetFileAttributesExW(longPath(p).c_str(), GetFileExInfoStandard, &d)) return 0;
    return (uint64_t(d.ftLastWriteTime.dwHighDateTime) << 32) | d.ftLastWriteTime.dwLowDateTime;
}
void setFileMTime(const fs::path& p, uint64_t ticks) {
    HANDLE h = CreateFileW(longPath(p).c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    FILETIME ft{static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32)};
    SetFileTime(h, nullptr, nullptr, &ft);
    CloseHandle(h);
}

uint64_t availableMemory() {
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m;
    return GlobalMemoryStatusEx(&m) ? std::min<uint64_t>(m.ullAvailPhys, m.ullAvailVirtual) : 512u << 20;
}
void enterBackgroundPriority() {
    SetPriorityClass(GetCurrentProcess(), PROCESS_MODE_BACKGROUND_BEGIN);
}

void propagateMarkOfTheWeb(const fs::path& src, const fs::path& dst) {
    File in;
    if (!in.openRead(fs::path(longPath(src) + L":Zone.Identifier"))) return;
    char buf[4096];
    uint32_t n = 0;
    if (!in.read(buf, sizeof buf, n) || n == 0) return;
    File out;
    if (out.create(fs::path(longPath(dst) + L":Zone.Identifier"))) out.write(buf, n);
}

void* loadLibrary(const fs::path& p) {
    return LoadLibraryExW(fs::absolute(p).c_str(), nullptr,
                          LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
}
void* findSymbol(void* lib, const char* name) {
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(lib), name));
}
fs::path executableDir() {
    std::vector<wchar_t> buf(32768);
    DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    return fs::path(std::wstring(buf.data(), n)).parent_path();
}

#else  // POSIX (test builds)

static constexpr uint64_t kEpochDiff = 116444736000000000ULL;

bool File::openRead(const fs::path& p) {
    close();
    h_ = ::open(p.c_str(), O_RDONLY);
    return h_ != -1;
}
bool File::create(const fs::path& p) {
    close();
    h_ = ::open(p.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644);
    return h_ != -1;
}
bool File::openUpdate(const fs::path& p) {
    close();
    h_ = ::open(p.c_str(), O_RDWR);
    return h_ != -1;
}
bool File::read(void* data, uint32_t size, uint32_t& done) {
    ssize_t n = ::read(static_cast<int>(h_), data, size);
    done = n > 0 ? static_cast<uint32_t>(n) : 0;
    return n >= 0;
}
bool File::write(const void* data, uint32_t size) {
    auto* p = static_cast<const char*>(data);
    while (size) {
        ssize_t n = ::write(static_cast<int>(h_), p, size);
        if (n <= 0) return false;
        p += n;
        size -= static_cast<uint32_t>(n);
    }
    return true;
}
bool File::seek(int64_t offset, int origin, uint64_t* newPos) {
    off_t r = ::lseek(static_cast<int>(h_), offset, origin);
    if (r < 0) return false;
    if (newPos) *newPos = static_cast<uint64_t>(r);
    return true;
}
bool File::truncate(uint64_t size) { return ::ftruncate(static_cast<int>(h_), static_cast<off_t>(size)) == 0; }
uint64_t File::size() const {
    struct stat s{};
    return fstat(static_cast<int>(h_), &s) == 0 ? static_cast<uint64_t>(s.st_size) : 0;
}
bool File::close() {
    if (h_ == -1) return true;
    bool ok = ::close(static_cast<int>(h_)) == 0;
    h_ = -1;
    return ok;
}

uint64_t fileMTime(const fs::path& p) {
    struct stat s{};
    if (stat(p.c_str(), &s) != 0) return 0;
    return kEpochDiff + uint64_t(s.st_mtim.tv_sec) * 10000000u + uint64_t(s.st_mtim.tv_nsec) / 100u;
}
void setFileMTime(const fs::path& p, uint64_t ticks) {
    if (ticks < kEpochDiff) return;
    uint64_t t = ticks - kEpochDiff;
    timespec ts[2];
    ts[0].tv_sec = 0;
    ts[0].tv_nsec = UTIME_OMIT;
    ts[1].tv_sec = static_cast<time_t>(t / 10000000u);
    ts[1].tv_nsec = static_cast<long>(t % 10000000u) * 100;
    utimensat(AT_FDCWD, p.c_str(), ts, 0);
}

uint64_t availableMemory() {
    long pages = sysconf(_SC_AVPHYS_PAGES), size = sysconf(_SC_PAGESIZE);
    return pages > 0 && size > 0 ? uint64_t(pages) * uint64_t(size) : 512u << 20;
}
void enterBackgroundPriority() { setpriority(PRIO_PROCESS, 0, 10); }
void propagateMarkOfTheWeb(const fs::path&, const fs::path&) {}

void* loadLibrary(const fs::path& p) { return dlopen(fs::absolute(p).c_str(), RTLD_NOW | RTLD_LOCAL); }
void* findSymbol(void* lib, const char* name) { return dlsym(lib, name); }
fs::path executableDir() {
    std::error_code ec;
    return fs::read_symlink("/proc/self/exe", ec).parent_path();
}

#endif

uint32_t cpuCount() { return std::max(1u, std::thread::hardware_concurrency()); }

std::string utf8(const fs::path& p) {
    auto s = p.u8string();
    return std::string(s.begin(), s.end());
}
}
