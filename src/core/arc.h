// Public engine API. No 7-Zip or Win32 types leak through here, so the UI (Phase 2) only needs this file.
// All calls are blocking: run them on a worker thread. Failures throw arc::Error.
#pragma once
#include "../common/platform.h"
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <thread>
#include <vector>

namespace arc {
namespace z { struct Rewrite; }

enum class Status { Failed, Cancelled, PasswordRequired, WrongPassword, Unsupported };

struct Error : std::runtime_error {
    Status status;
    Error(Status s, const std::string& what) : std::runtime_error(what), status(s) {}
};

// Shared with the UI thread. cancel/pause may be flipped at any time.
struct Control {
    std::atomic<bool> cancel{false};
    std::atomic<bool> pause{false};
    // Blocks while paused; returns false once cancelled.
    bool checkpoint() const {
        while (pause && !cancel) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        return !cancel;
    }
};

struct Progress {
    uint64_t done = 0, total = 0;      // bytes of work
    uint64_t inBytes = 0, outBytes = 0; // codec counters, 0 if the codec does not report them
};

enum class Overwrite { Ask, All, Skip, Rename };
enum class Answer { Yes, No, Rename, YesToAll, NoToAll, Cancel };

struct Callbacks {
    std::function<void(const Progress&)> progress;                      // may arrive from worker threads
    std::function<std::optional<std::wstring>(int attempt)> password;   // nullopt = user gave up
    std::function<Answer(const fs::path&)> overwrite;                   // used with Overwrite::Ask
    Control* control = nullptr;
};

struct Entry {
    uint32_t index = 0;
    std::wstring path, method;
    uint64_t size = 0, packed = 0, mtime = 0;
    std::optional<uint32_t> crc;
    bool isDir = false, encrypted = false, isLink = false;
};

struct Problem {
    std::wstring path;
    std::string reason;
};
struct Digest {
    std::wstring path;
    uint64_t size = 0;
    std::string sha256;
    bool ok = false;
};
struct Report {
    std::vector<Digest> digests; // only filled by test(true)
    uint64_t ok = 0, skipped = 0;
    std::vector<Problem> problems; // empty means success
};

// Loads 7z.dll. Call once. An empty path means "next to the executable".
void initEngine(const fs::path& library = {});

class Archive {
public:
    // Opens any format 7z.dll can read, including RAR4/RAR5 and .001 split sets.
    // .tar.gz / .tar.xz / .tar.bz2 / .tar.zst are unwrapped so that list() shows the files.
    static std::unique_ptr<Archive> open(const fs::path& file, const Callbacks& cb);
    ~Archive();

    std::wstring format() const;
    std::vector<Entry> list() const;
    Report test(bool withSha256 = false);
    std::wstring comment() const; // archive comment, if the format has one
    // True if extracting these items (empty = all) would first need a password that is not yet checked.
    bool needsPassword(const std::vector<uint32_t>& indices) const;
    // Asks for the password and checks it without writing anything.
    void unlock(const std::vector<uint32_t>& indices);
    // indices empty = everything. basePrefix ("a/b") is removed from the front of the extracted paths.
    Report extract(const fs::path& destination, Overwrite policy, const std::vector<uint32_t>& indices = {},
                   const std::wstring& basePrefix = {});
    // True for plain .7z / .zip / .tar files (not split, not wrapped, not RAR).
    bool editable() const;

    // Rewrites an editable archive: removes entries and/or adds files under `folder` ("" = root).
    // Added files replace entries with the same name. The original is replaced only on success.
    // No Archive object for the same file may be open while this runs (Windows cannot replace it).
    static Report update(const fs::path& file, const std::vector<uint32_t>& remove,
                         const std::vector<fs::path>& add, const std::wstring& folder, const Callbacks& cb);

    // Renames one file or folder of an editable archive. `from` is its path inside the archive (a folder
    // may exist only as the prefix of other entries); `newName` is the new last component.
    // Nothing is recompressed. Refuses names that are invalid on Windows or already taken.
    static void rename(const fs::path& file, const std::wstring& from, const std::wstring& newName,
                       const Callbacks& cb);

private:
    struct Impl;
    static Report rewriteFile(const fs::path& file, const std::function<void(Impl&, z::Rewrite&)>& plan,
                              const Callbacks& cb);
    explicit Archive(std::unique_ptr<Impl>);
    std::unique_ptr<Impl> p_;
};

enum class Format { SevenZip, Zip, Tar, GZip, XZ, Zstd };
enum class Level { Store, Fastest, Fast, Normal, Maximum, Ultra };

struct CreateOptions {
    Format format = Format::SevenZip;
    bool tarFirst = false;       // .tar.gz / .tar.xz / .tar.zst
    Level level = Level::Normal;
    std::wstring password;       // AES-256; 7z and zip only
    bool encryptNames = false;   // 7z only
    uint64_t volumeSize = 0;     // 0 = single file; 7z, zip, tar only
    uint32_t threads = 0;        // 0 = auto
    uint64_t dictionary = 0;     // 0 = auto; 7z and xz
    bool deleteAfter = false;    // only after the new archive passes a full test
    std::wstring comment;        // zip only, not with splitting
};

// Picks format/tarFirst from the file name (x.7z, x.zip, x.tar.zst, ...).
bool formatFromName(const fs::path& out, CreateOptions& options);

// Never overwrites an existing archive.
Report createArchive(const fs::path& out, const std::vector<fs::path>& inputs,
                     const CreateOptions& options, const Callbacks& cb);

// The sanitised relative path an archive entry is extracted to; nullopt if it must be refused.
std::optional<fs::path> safeRelativePath(const std::wstring& entryPath);

// True if `name` can be a single file or folder name on Windows.
bool validEntryName(const std::wstring& name);

std::string sha256File(const fs::path& file, const Callbacks& cb);
std::wstring readZipComment(const fs::path& zip);
void writeZipComment(const fs::path& zip, const std::wstring& comment);   // edits the file in place
void replaceZipComment(const fs::path& zip, const std::wstring& comment); // via a copy; safe on failure

struct Tuning { uint32_t threads; uint64_t dictionary; };
Tuning autoTune(Level level, uint32_t cpus, uint64_t freeMemory);
}
