// Archive creation: 7z/zip/tar/gz/xz through 7z.dll, zstd through libzstd.
#include "sevenzip.h"
#include <zstd.h>
#include <algorithm>
#include <cwctype>
#include <map>
#include <set>

namespace arc {
namespace {

struct Item {
    fs::path disk;
    std::wstring name; // path inside the archive
    uint64_t size = 0, mtime = 0;
    bool isDir = false;
};

void cancelled(const Callbacks& cb) {
    if (cb.control && !cb.control->checkpoint()) throw Error(Status::Cancelled, "cancelled");
}

// Walks the inputs. Links are never followed; anything not added is listed in the report.
std::vector<Item> collect(const std::vector<fs::path>& inputs, const fs::path& out, Report& report,
                          const Callbacks& cb) {
    std::vector<Item> items;
    std::set<std::wstring> roots;
    std::wstring outName = fs::weakly_canonical(out).wstring();

    auto add = [&](const fs::path& p, const std::wstring& name) {
        std::error_code ec;
        auto s = fs::symlink_status(p, ec);
        if (ec || (s.type() != fs::file_type::regular && s.type() != fs::file_type::directory)) {
            report.problems.push_back({p.wstring(), "not a regular file or folder, not added"});
            return false;
        }
        const bool dir = s.type() == fs::file_type::directory;
        // Never pack the archive being written (or its temporary and volume files).
        if (!dir && fs::weakly_canonical(p, ec).wstring().rfind(outName, 0) == 0) return false;
        uint64_t size = dir ? 0 : fs::file_size(p, ec);
        items.push_back({p, name, ec ? 0 : size, fileMTime(p), dir});
        return dir;
    };

    for (const fs::path& input : inputs) {
        fs::path root = fs::absolute(input).lexically_normal();
        if (!root.has_filename()) root = root.parent_path(); // trailing separator
        if (!fs::exists(fs::symlink_status(root))) throw Error(Status::Failed, "not found: " + utf8(input));
        std::wstring base = root.filename().wstring();
        if (base.empty()) throw Error(Status::Failed, "cannot add a drive root: " + utf8(input));
        if (!roots.insert(base).second) throw Error(Status::Failed, "two inputs share the name " + utf8(root.filename()));
        if (!add(root, base)) continue;
        std::vector<fs::path> pending{root};
        while (!pending.empty()) {
            cancelled(cb);
            fs::path dir = pending.back();
            pending.pop_back();
            std::error_code ec;
            fs::directory_iterator it(dir, ec), end;
            while (!ec && it != end) {
                fs::path child = it->path();
                std::wstring name = base + L"/" + child.lexically_relative(root).generic_wstring();
                if (add(child, name)) pending.push_back(child);
                it.increment(ec);
            }
            if (ec) report.problems.push_back({dir.wstring(), "cannot read folder"});
        }
    }
    return items;
}

class UpdateCallback final : public IArchiveUpdateCallback2,
                             public ICryptoGetTextPassword2,
                             public ICompressProgressInfo,
                             public ICryptoGetTextPassword,
                             public CMyUnknownImp {
    Z7_COM_UNKNOWN_IMP_4(IArchiveUpdateCallback2, ICryptoGetTextPassword2, ICompressProgressInfo,
                         ICryptoGetTextPassword)
    Z7_IFACE_COM7_IMP(ICryptoGetTextPassword)
    Z7_IFACE_COM7_IMP(IProgress)
    Z7_IFACE_COM7_IMP(IArchiveUpdateCallback)
    Z7_IFACE_COM7_IMP(IArchiveUpdateCallback2)
    Z7_IFACE_COM7_IMP(ICryptoGetTextPassword2)
    Z7_IFACE_COM7_IMP(ICompressProgressInfo)
public:
    const std::vector<Item>* items = nullptr;
    const Callbacks* cb = nullptr;
    std::wstring password;
    Report* report = nullptr;
    const std::vector<uint32_t>* keep = nullptr; // entries copied from the old archive, listed first
    const std::map<uint32_t, std::wstring>* renames = nullptr;
    IInArchive* source = nullptr;

private:
    Progress progress_;
};

Z7_COM7F_IMF(UpdateCallback::SetTotal(UInt64 total)) { progress_.total = total; return S_OK; }
Z7_COM7F_IMF(UpdateCallback::SetCompleted(const UInt64* done)) {
    if (done) progress_.done = *done;
    try { if (cb->progress) cb->progress(progress_); } catch (...) { return E_ABORT; }
    return !cb->control || cb->control->checkpoint() ? S_OK : E_ABORT;
}
Z7_COM7F_IMF(UpdateCallback::SetRatioInfo(const UInt64* in, const UInt64* out)) {
    if (in) progress_.inBytes = *in;
    if (out) progress_.outBytes = *out;
    return S_OK;
}
Z7_COM7F_IMF(UpdateCallback::GetUpdateItemInfo(UInt32 index, Int32* newData, Int32* newProps,
                                               UInt32* indexInArchive)) {
    const bool old = keep && index < keep->size();
    const bool renamed = old && renames && renames->count((*keep)[index]);
    if (newData) *newData = old ? 0 : 1;
    if (newProps) *newProps = old && !renamed ? 0 : 1;
    if (indexInArchive) *indexInArchive = old ? (*keep)[index] : static_cast<UInt32>(-1);
    return S_OK;
}
Z7_COM7F_IMF(UpdateCallback::GetProperty(UInt32 index, PROPID id, PROPVARIANT* value)) {
    try {
        if (keep && index < keep->size()) { // only asked for renamed entries
            const uint32_t old = (*keep)[index];
            const auto name = renames ? renames->find(old) : decltype(renames->end()){};
            if (renames && name != renames->end() && id == kpidPath) z::put(value, name->second);
            else if (id == kpidIsAnti) z::put(value, false);
            else if (source) return source->GetProperty(old, id, value); // unchanged
            return S_OK;
        }
        const Item& it = (*items)[index - (keep ? keep->size() : 0)];
        switch (id) {
            case kpidPath: z::put(value, it.name); break;
            case kpidIsDir: z::put(value, it.isDir); break;
            case kpidIsAnti: z::put(value, false); break;
            case kpidSize: z::put(value, it.size); break;
            case kpidMTime: z::putTime(value, it.mtime); break;
            case kpidAttrib: z::put(value, uint32_t(it.isDir ? 0x10 : 0x20)); break;
            case kpidPosixAttrib: z::put(value, uint32_t(it.isDir ? 040755 : 0100644)); break;
            default: break;
        }
        return S_OK;
    } catch (...) { return E_FAIL; }
}
Z7_COM7F_IMF(UpdateCallback::GetStream(UInt32 index, ISequentialInStream** stream)) {
    *stream = nullptr;
    try {
        const Item& it = (*items)[index - (keep ? keep->size() : 0)];
        if (it.isDir) return S_OK;
        try {
            CMyComPtr<ISequentialInStream> s = z::openInStream({it.disk}, cb->control).Interface();
            *stream = s.Detach();
        } catch (const Error&) {
            report->problems.push_back({it.disk.wstring(), "cannot open (in use?), not added"});
            return S_FALSE; // skip this file
        }
        return S_OK;
    } catch (...) { return E_FAIL; }
}
Z7_COM7F_IMF(UpdateCallback::SetOperationResult(Int32)) { return S_OK; }
Z7_COM7F_IMF(UpdateCallback::GetVolumeSize(UInt32, UInt64*)) { return S_FALSE; }
Z7_COM7F_IMF(UpdateCallback::GetVolumeStream(UInt32, ISequentialOutStream**)) { return S_FALSE; }
Z7_COM7F_IMF(UpdateCallback::CryptoGetTextPassword2(Int32* defined, BSTR* out)) {
    *defined = password.empty() ? 0 : 1;
    *out = SysAllocStringLen(password.data(), static_cast<UINT>(password.size()));
    return *out ? S_OK : E_OUTOFMEMORY;
}

Z7_COM7F_IMF(UpdateCallback::CryptoGetTextPassword(BSTR* out)) {
    *out = SysAllocStringLen(password.data(), static_cast<UINT>(password.size()));
    return *out ? S_OK : E_OUTOFMEMORY;
}

// Writes `items` with a 7z.dll handler into `target` (or target.001 ...). Returns the files made.
std::vector<fs::path> write7z(const fs::path& target, const std::vector<Item>& items, Format format,
                              const CreateOptions& o, const Callbacks& cb, Report& report,
                              IOutArchive* existing = nullptr, const std::vector<uint32_t>* keep = nullptr,
                              const z::Rewrite* job = nullptr) {
    const wchar_t* name = format == Format::SevenZip ? L"7z" : format == Format::Zip ? L"zip"
                          : format == Format::Tar    ? L"tar" : format == Format::GZip ? L"gzip" : L"xz";
    CMyComPtr<IOutArchive> arch = existing;
    if (!arch && z::createObject(z::formatId(name), IID_IOutArchive, reinterpret_cast<void**>(&arch)) != S_OK)
        throw Error(Status::Unsupported, "format cannot be created by this 7-Zip library");

    if (format != Format::Tar) {
        static const uint32_t kLevels[] = {0, 1, 3, 5, 7, 9};
        Tuning t = autoTune(o.level, o.threads ? o.threads : cpuCount(), availableMemory());
        if (o.dictionary) {
            // A chosen dictionary changes the memory cost per thread.
            t.dictionary = o.dictionary;
            const uint64_t blocks = std::max<uint64_t>(1, availableMemory() / 2 / (o.dictionary * 20));
            t.threads = static_cast<uint32_t>(std::min<uint64_t>(o.threads ? o.threads : cpuCount(), blocks * 2));
        }
        std::vector<const wchar_t*> names;
        std::vector<std::unique_ptr<z::Prop>> values;
        auto set = [&](const wchar_t* n, auto v) {
            names.push_back(n);
            values.push_back(std::make_unique<z::Prop>());
            z::put(values.back().get(), v);
        };
        set(L"x", kLevels[static_cast<int>(o.level)]);
        if (format != Format::GZip) set(L"mt", t.threads);
        if ((format == Format::SevenZip || format == Format::XZ) && o.level != Level::Store)
            set(L"d", std::to_wstring(t.dictionary) + L"b");
        if (format == Format::Zip) {
            set(L"cu", true); // UTF-8 file names
            if (!o.password.empty()) set(L"em", std::wstring(L"AES256"));
        }
        if (format == Format::SevenZip && !o.password.empty()) set(L"he", o.encryptNames);

        std::vector<PROPVARIANT> raw;
        for (auto& v : values) raw.push_back(*v); // shallow copies; `values` keeps ownership
        CMyComPtr<ISetProperties> props;
        arch->QueryInterface(IID_ISetProperties, reinterpret_cast<void**>(&props));
        if (!props || props->SetProperties(names.data(), raw.data(), static_cast<UInt32>(raw.size())) != S_OK)
            throw Error(Status::Failed, "7-Zip rejected the compression settings");
    }

    auto out = z::createOutStream(target, o.volumeSize, cb.control);
    auto* callback = new UpdateCallback;
    CMyComPtr<IArchiveUpdateCallback2> ref = callback;
    callback->items = &items;
    callback->cb = &cb;
    callback->password = o.password;
    callback->report = &report;
    callback->keep = keep;
    if (job) {
        callback->renames = &job->renames;
        callback->source = job->source;
    }

    HRESULT hr = arch->UpdateItems(out.stream,
                                   static_cast<UInt32>(items.size() + (keep ? keep->size() : 0)), ref);
    const bool flushed = out.finish();
    std::vector<fs::path> made = out.files();
    if (hr == S_OK && flushed) return made;
    std::error_code ec;
    for (auto& f : made) fs::remove(f, ec);
    if ((cb.control && cb.control->cancel) || hr == E_ABORT) throw Error(Status::Cancelled, "cancelled");
    throw Error(Status::Failed, flushed ? "compression failed: " + z::hresultText(hr) : "write failed (disk full?)");
}

void writeZstd(const fs::path& target, const fs::path& input, const CreateOptions& o, const Callbacks& cb) {
    File in, out;
    if (!in.openRead(input)) throw Error(Status::Failed, "cannot open " + utf8(input));
    if (!out.create(target)) throw Error(Status::Failed, "cannot create " + utf8(target));
    std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> ctx(ZSTD_createCCtx(), &ZSTD_freeCCtx);
    if (!ctx) throw Error(Status::Failed, "not enough memory");
    static const int kLevels[] = {1, 1, 3, 6, 15, 19};
    Progress progress;
    progress.total = in.size();
    ZSTD_CCtx_setParameter(ctx.get(), ZSTD_c_compressionLevel, kLevels[static_cast<int>(o.level)]);
    ZSTD_CCtx_setParameter(ctx.get(), ZSTD_c_checksumFlag, 1);
    // Fails harmlessly if libzstd was built without threads.
    ZSTD_CCtx_setParameter(ctx.get(), ZSTD_c_nbWorkers,
                           static_cast<int>(o.threads ? o.threads : std::min(cpuCount(), 16u)));
    ZSTD_CCtx_setPledgedSrcSize(ctx.get(), progress.total);

    std::vector<char> inBuf(ZSTD_CStreamInSize()), outBuf(ZSTD_CStreamOutSize());
    for (;;) {
        cancelled(cb);
        uint32_t got = 0;
        if (!in.read(inBuf.data(), static_cast<uint32_t>(inBuf.size()), got)) throw Error(Status::Failed, "read failed");
        const bool last = got == 0;
        ZSTD_inBuffer src{inBuf.data(), got, 0};
        bool finished = false;
        while (!finished) {
            ZSTD_outBuffer dst{outBuf.data(), outBuf.size(), 0};
            size_t left = ZSTD_compressStream2(ctx.get(), &dst, &src, last ? ZSTD_e_end : ZSTD_e_continue);
            if (ZSTD_isError(left)) throw Error(Status::Failed, ZSTD_getErrorName(left));
            if (!out.write(outBuf.data(), static_cast<uint32_t>(dst.pos))) throw Error(Status::Failed, "write failed (disk full?)");
            progress.outBytes += dst.pos;
            finished = last ? left == 0 : src.pos == src.size;
        }
        progress.done += got;
        progress.inBytes = progress.done;
        if (cb.progress) cb.progress(progress);
        if (last) break;
    }
    if (!out.close()) throw Error(Status::Failed, "write failed (disk full?)");
}

// Removes a temporary file or folder when the scope ends.
struct Cleanup {
    std::vector<fs::path> paths;
    ~Cleanup() {
        std::error_code ec;
        for (auto& p : paths) fs::remove_all(p, ec);
    }
};
} // namespace

Tuning autoTune(Level level, uint32_t cpus, uint64_t freeMemory) {
    static const uint64_t kDict[] = {0, 1u << 20, 4u << 20, 16u << 20, 32u << 20, 64u << 20};
    uint64_t dict = kDict[static_cast<int>(level)];
    cpus = std::max(1u, cpus);
    if (!dict) return {cpus, 0};
    const uint64_t budget = freeMemory / 2;
    // Rough LZMA2 cost: one block (two threads) is about 20 x dictionary.
    while (dict > (1u << 20) && dict * 12 > budget) dict /= 2;
    const uint64_t blocks = std::max<uint64_t>(1, budget / (dict * 20));
    const uint32_t threads = static_cast<uint32_t>(std::min<uint64_t>(cpus, blocks * 2));
    return {budget < dict * 20 ? 1u : threads, dict};
}

bool validEntryName(const std::wstring& name) {
    if (name.empty() || name.size() > 255 || name == L"." || name == L"..") return false;
    if (name.back() == L' ' || name.back() == L'.') return false;
    for (wchar_t c : name)
        if (c < 32 || std::wstring_view(L"<>:\"/\\|?*").find(c) != std::wstring_view::npos) return false;
    // safeRelativePath() alters reserved device names; a name it would change is not acceptable.
    const auto safe = safeRelativePath(name);
    return safe && *safe == fs::path(name);
}

bool formatFromName(const fs::path& out, CreateOptions& o) {
    auto low = [](std::wstring s) {
        for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c));
        return s;
    };
    const std::wstring ext = low(out.extension().wstring());
    if (ext == L".7z") o.format = Format::SevenZip;
    else if (ext == L".zip") o.format = Format::Zip;
    else if (ext == L".tar") o.format = Format::Tar;
    else if (ext == L".gz" || ext == L".tgz") o.format = Format::GZip;
    else if (ext == L".xz" || ext == L".txz") o.format = Format::XZ;
    else if (ext == L".zst" || ext == L".tzst") o.format = Format::Zstd;
    else return false;
    o.tarFirst = ext == L".tgz" || ext == L".txz" || ext == L".tzst" ||
                 (low(out.stem().extension().wstring()) == L".tar" && o.format != Format::Tar);
    return true;
}

Report createArchive(const fs::path& out, const std::vector<fs::path>& inputs, const CreateOptions& options,
                     const Callbacks& cb) {
    CreateOptions o = options;
    const bool container = o.format == Format::SevenZip || o.format == Format::Zip || o.format == Format::Tar;
    if (inputs.empty()) throw Error(Status::Failed, "nothing to add");
    if (!o.password.empty() && o.format != Format::SevenZip && o.format != Format::Zip)
        throw Error(Status::Unsupported, "only .7z and .zip can be encrypted");
    // ZIP stores no password encoding, so 7-Zip accepts printable ASCII only (max 99 for AES).
    if (o.format == Format::Zip && !o.password.empty() &&
        (o.password.size() > 99 || std::any_of(o.password.begin(), o.password.end(),
                                               [](wchar_t c) { return c < 0x20 || c > 0x7E; })))
        throw Error(Status::Unsupported, "ZIP passwords must be plain ASCII, up to 99 characters (use .7z otherwise)");
    if (o.encryptNames && (o.format != Format::SevenZip || o.password.empty()))
        throw Error(Status::Unsupported, "encrypting file names needs .7z and a password");
    if (o.volumeSize && (!container || o.volumeSize < 65536))
        throw Error(Status::Unsupported, "splitting needs .7z, .zip or .tar and volumes of at least 64 KB");

    if (!o.comment.empty() && (o.format != Format::Zip || o.volumeSize || o.tarFirst))
        throw Error(Status::Unsupported, "comments are only supported in unsplit .zip archives");
    if (utf8(fs::path(o.comment)).size() > 65535) throw Error(Status::Failed, "the comment is too long");

    const fs::path target = fs::absolute(out);
    fs::path first = target;
    if (o.volumeSize) first += ".001";
    if (fs::exists(first)) throw Error(Status::Failed, "already exists: " + utf8(first));

    Report report;
    std::vector<Item> items = collect(inputs, target, report, cb);
    if (items.empty()) throw Error(Status::Failed, "nothing to add");
    if (!container && !o.tarFirst && (items.size() != 1 || items[0].isDir))
        throw Error(Status::Unsupported, "this format holds one file; use a .tar.gz / .tar.xz / .tar.zst name");

    Cleanup temp;
    std::vector<Item> payload = items;
    if (o.tarFirst) {
        fs::path tar = target;
        tar += ".arc-tar";
        CreateOptions plain;
        plain.format = Format::Tar;
        temp.paths.push_back(tar);
        write7z(tar, items, Format::Tar, plain, cb, report);
        fs::path inner = out.filename().stem();
        if (inner.extension() != ".tar") inner += ".tar";
        payload = {{tar, inner.wstring(), fs::file_size(tar), fileMTime(tar), false}};
    }

    fs::path partial = target;
    partial += ".arc-part";
    std::vector<fs::path> made;
    if (o.format == Format::Zstd) {
        temp.paths.push_back(partial); // no-op once renamed
        writeZstd(partial, payload[0].disk, o, cb);
        made = {partial};
    } else {
        made = write7z(partial, payload, o.format, o, cb, report);
    }

    if (!o.comment.empty()) {
        try {
            writeZipComment(partial, o.comment);
        } catch (...) {
            std::error_code ec;
            fs::remove(partial, ec);
            throw;
        }
    }

    // Publish under the final names only after everything was written.
    std::vector<fs::path> published;
    for (auto& f : made) {
        fs::path dst = target;
        if (o.volumeSize) dst += f.extension();
        std::error_code ec;
        const bool taken = fs::exists(dst);
        if (!taken) fs::rename(f, dst, ec);
        if (taken || ec) {
            for (auto& p : published) fs::remove(p, ec);
            for (auto& p : made) fs::remove(p, ec);
            throw Error(Status::Failed, "cannot create " + utf8(dst));
        }
        published.push_back(dst);
    }
    report.ok = static_cast<uint64_t>(std::count_if(items.begin(), items.end(), [](const Item& i) { return !i.isDir; }));

    if (o.deleteAfter) {
        if (!report.problems.empty()) {
            report.problems.push_back({L"", "some items were not added, so no originals were deleted"});
            return report;
        }
        Callbacks verify = cb;
        verify.password = [&](int attempt) {
            return attempt == 0 && !o.password.empty() ? std::optional<std::wstring>(o.password) : std::nullopt;
        };
        auto archive = Archive::open(published.front(), verify);
        Report t = archive->test();
        if (!t.problems.empty() || archive->list().empty()) {
            report.problems.push_back({L"", "verification failed, so no originals were deleted"});
            return report;
        }
        std::error_code ec;
        // Files first, then folders from the deepest up; remove() only deletes empty folders.
        for (auto& i : items) {
            if (i.isDir) continue;
            if (fs::file_size(i.disk, ec) != i.size || fileMTime(i.disk) != i.mtime || !fs::remove(i.disk, ec))
                report.problems.push_back({i.disk.wstring(), "changed or locked, original kept"});
        }
        std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.name.size() > b.name.size(); });
        for (auto& i : items)
            if (i.isDir) fs::remove(i.disk, ec);
    }
    return report;
}

namespace z {
Report rewrite(const Rewrite& job, const fs::path& original, const fs::path& target, const Callbacks& cb) {
    auto key = [](std::wstring s) {
        for (auto& c : s) c = c == L'\\' ? L'/' : static_cast<wchar_t>(std::towlower(c));
        return s;
    };
    Report report;
    std::vector<Item> items = collect(job.add, original, report, cb);
    std::wstring prefix = job.folder;
    if (!prefix.empty() && prefix.back() != L'/') prefix += L'/';
    std::map<std::wstring, bool> added; // name -> is folder
    for (auto& i : items) {
        i.name = prefix + i.name;
        added[key(i.name)] = i.isDir;
    }
    const std::set<uint32_t> removed(job.remove.begin(), job.remove.end());
    std::vector<uint32_t> keep;
    for (auto& e : *job.entries) {
        if (removed.count(e.index)) continue;
        auto hit = added.find(key(e.path));
        if (hit != added.end()) {
            if (hit->second != e.isDir)
                throw Error(Status::Failed, "a file and a folder share the name " + utf8(fs::path(e.path)));
            continue; // replaced by the new item
        }
        keep.push_back(e.index);
    }

    CreateOptions o;
    o.format = job.format == L"7z" ? Format::SevenZip : job.format == L"zip" ? Format::Zip : Format::Tar;
    o.password = job.password;
    o.encryptNames = job.headerEncrypted;
    write7z(target, items, o.format, o, cb, report, job.handler, &keep, &job);
    report.ok = static_cast<uint64_t>(std::count_if(items.begin(), items.end(), [](const Item& i) { return !i.isDir; }));
    return report;
}
}
}
