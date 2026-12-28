// Open, list, test and extract.
#include "sevenzip.h"
#include "../common/sha256.h"
#include <algorithm>
#include <cwctype>
#include <random>

namespace arc {
namespace {
std::wstring lowerName(std::wstring s) {
    if (!s.empty()) {
#ifdef _WIN32
        LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE,
                      s.data(), static_cast<int>(s.size()),
                      s.data(), static_cast<int>(s.size()),
                      nullptr, nullptr, 0);
#else
        for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c));
#endif
    }
    return s;
}
}
// ---- Output path safety -----------------------------------------------------
// Turns an archive path into a relative path that cannot leave the destination.
std::optional<fs::path> safeRelativePath(const std::wstring& raw) {
    fs::path out;
    std::wstring part;
    auto flush = [&]() -> bool {
        if (part == L"..") return false;
        for (auto& c : part)
            if (c < 32 || std::wstring(L"<>:\"|?*").find(c) != std::wstring::npos) c = L'_';
        while (!part.empty() && (part.back() == L'.' || part.back() == L' ')) part.pop_back();
        if (!part.empty()) {
            std::wstring stem = lowerName(part.substr(0, part.find(L'.')));
            while (!stem.empty() && stem.back() == L' ') stem.pop_back();
            bool device = stem == L"con" || stem == L"prn" || stem == L"aux" || stem == L"nul" ||
                          (stem.size() == 4 && (stem.compare(0, 3, L"com") == 0 || stem.compare(0, 3, L"lpt") == 0) &&
                           std::iswdigit(stem[3]));
            out /= fs::path(device ? L"_" + part : part);
        }
        part.clear();
        return true;
    };
    for (wchar_t c : raw) {
        if (c == L'/' || c == L'\\') { if (!flush()) return std::nullopt; }
        else part += c;
    }
    if (!flush() || out.empty()) return std::nullopt;
    return out;
}

namespace {

constexpr int kPasswordAttempts = 3;
namespace Op = NArchive::NExtract::NOperationResult;

std::wstring lower(std::wstring s) {
    if (!s.empty()) {
#ifdef _WIN32
        LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE,
                      s.data(), static_cast<int>(s.size()),
                      s.data(), static_cast<int>(s.size()),
                      nullptr, nullptr, 0);
#else
        for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c));
#endif
    }
    return s;
}

// Password shared by the open and extract callbacks.
struct Secret {
    const Callbacks* cb = nullptr;
    std::optional<std::wstring> value;
    int attempt = 0;
    bool asked = false, refused = false;

    HRESULT give(BSTR* out) {
        asked = true;
        if (!value && cb->password) value = cb->password(attempt);
        if (!value) { refused = true; return E_ABORT; }
        *out = SysAllocStringLen(value->data(), static_cast<UINT>(value->size()));
        return *out ? S_OK : E_OUTOFMEMORY;
    }
    // The user stopped supplying passwords.
    [[noreturn]] void fail() const {
        if (attempt) throw Error(Status::WrongPassword, "wrong password, or archive is damaged");
        throw Error(Status::PasswordRequired, "password required");
    }
    // Forget a wrong password; false once attempts are exhausted.
    bool retry() {
        value.reset();
        return ++attempt < kPasswordAttempts;
    }
};

// ---- Open callback: password and multi-volume RAR ---------------------------
class OpenCallback final : public IArchiveOpenCallback,
                           public IArchiveOpenVolumeCallback,
                           public ICryptoGetTextPassword,
                           public CMyUnknownImp {
    Z7_COM_UNKNOWN_IMP_3(IArchiveOpenCallback, IArchiveOpenVolumeCallback, ICryptoGetTextPassword)
    Z7_IFACE_COM7_IMP(IArchiveOpenCallback)
    Z7_IFACE_COM7_IMP(IArchiveOpenVolumeCallback)
    Z7_IFACE_COM7_IMP(ICryptoGetTextPassword)
public:
    fs::path first;
    Secret* secret = nullptr;
};

Z7_COM7F_IMF(OpenCallback::SetTotal(const UInt64*, const UInt64*)) { return S_OK; }
Z7_COM7F_IMF(OpenCallback::SetCompleted(const UInt64*, const UInt64*)) {
    const Control* c = secret->cb->control;
    return !c || c->checkpoint() ? S_OK : E_ABORT;
}
Z7_COM7F_IMF(OpenCallback::GetProperty(PROPID id, PROPVARIANT* value)) {
    if (id == kpidName) z::put(value, first.filename().wstring());
    return S_OK;
}
Z7_COM7F_IMF(OpenCallback::GetStream(const wchar_t* name, IInStream** stream)) {
    *stream = nullptr;
    try {
        // Only siblings of the first volume: never follow a path taken from the archive.
        fs::path p = first.parent_path() / fs::path(std::wstring(name)).filename();
        std::error_code ec;
        if (!fs::is_regular_file(p, ec)) return S_FALSE;
        *stream = z::openInStream({p}, secret->cb->control).Detach();
        return S_OK;
    } catch (...) { return E_FAIL; }
}
Z7_COM7F_IMF(OpenCallback::CryptoGetTextPassword(BSTR* password)) {
    try { return secret->give(password); } catch (...) { return E_FAIL; }
}

// Rejects a target whose parent chain inside dest goes through a link or junction.
bool parentsArePlain(const fs::path& dest, const fs::path& rel) {
    fs::path p = dest;
    const fs::path parents = rel.parent_path();
    for (const auto& part : parents) {
        p /= part;
        std::error_code ec;
        auto s = fs::symlink_status(p, ec);
        if (!fs::exists(s)) return true;
        if (s.type() != fs::file_type::directory) return false;
    }
    return true;
}

fs::path freeName(const fs::path& p) {
    for (int i = 2;; ++i) {
        fs::path c = p.parent_path() / p.stem();
        c += " (" + std::to_string(i) + ")";
        c += p.extension();
        std::error_code ec;
        if (!fs::exists(fs::symlink_status(c, ec))) return c;
    }
}

std::string opText(Int32 r, bool encrypted) {
    if (r == Op::kWrongPassword) return "wrong password";
    if (r == Op::kUnsupportedMethod) return "unsupported compression method";
    if (r == Op::kUnavailable) return "data unavailable (missing volume?)";
    if (r == Op::kUnexpectedEnd) return "archive is truncated";
    std::string s = r == Op::kCRCError ? "CRC mismatch" : "data error";
    return encrypted ? s + " (damaged, or wrong password)" : s;
}

// Hashes what would have been written; nothing touches the disk.
Z7_CLASS_IMP_COM_1(HashSink, ISequentialOutStream)
public:
    Sha256 hash;
    uint64_t size = 0;
};
Z7_COM7F_IMF(HashSink::Write(const void* data, UInt32 n, UInt32* processed)) {
    hash.update(data, n);
    size += n;
    if (processed) *processed = n;
    return S_OK;
}

// ---- Extract callback -------------------------------------------------------
class ExtractCallback final : public IArchiveExtractCallback,
                              public ICryptoGetTextPassword,
                              public ICompressProgressInfo,
                              public CMyUnknownImp {
    Z7_COM_UNKNOWN_IMP_3(IArchiveExtractCallback, ICryptoGetTextPassword, ICompressProgressInfo)
    Z7_IFACE_COM7_IMP(IProgress)
    Z7_IFACE_COM7_IMP(IArchiveExtractCallback)
    Z7_IFACE_COM7_IMP(ICryptoGetTextPassword)
    Z7_IFACE_COM7_IMP(ICompressProgressInfo)
public:
    const std::vector<Entry>* entries = nullptr;
    Secret* secret = nullptr;
    const Callbacks* cb = nullptr;
    fs::path dest, source; // source = archive file, for Mark-of-the-Web
    fs::path base;         // sanitised prefix removed from extracted paths
    Overwrite policy = Overwrite::Ask;
    bool testing = false, hashing = false;
    Report report;

    ~ExtractCallback() { discard(); }

private:
    void discard() {
        sinkRef_.Release();
        sink_ = nullptr;
        if (out_.impl) { out_.finish(); out_ = {}; }
        if (!temp_.empty()) {
            std::error_code ec;
            fs::remove(temp_, ec);
            temp_.clear();
        }
    }
    void fail(const std::string& why) { report.problems.push_back({current_->path, why}); }
    HRESULT prepare(ISequentialOutStream** outStream);

    Progress progress_;
    const Entry* current_ = nullptr;
    HashSink* sink_ = nullptr;
    CMyComPtr<ISequentialOutStream> sinkRef_;
    z::OutHandle out_;
    fs::path target_, temp_;
};

Z7_COM7F_IMF(ExtractCallback::SetTotal(UInt64 total)) {
    progress_.total = total;
    return S_OK;
}
Z7_COM7F_IMF(ExtractCallback::SetCompleted(const UInt64* done)) {
    if (done) progress_.done = *done;
    try { if (cb->progress) cb->progress(progress_); } catch (...) { return E_ABORT; }
    return !cb->control || cb->control->checkpoint() ? S_OK : E_ABORT;
}
Z7_COM7F_IMF(ExtractCallback::SetRatioInfo(const UInt64* in, const UInt64* out)) {
    if (in) progress_.inBytes = *in;
    if (out) progress_.outBytes = *out;
    return S_OK;
}

HRESULT ExtractCallback::prepare(ISequentialOutStream** outStream) {
    auto rel = safeRelativePath(current_->path);
    if (!rel) { fail("unsafe path, not extracted"); return S_OK; }
    if (!base.empty()) {
        auto r = rel->begin();
        auto b = base.begin();
        while (b != base.end() && r != rel->end() && *b == *r) { ++b; ++r; }
        if (b == base.end()) {
            fs::path rest;
            for (; r != rel->end(); ++r) rest /= *r;
            if (rest.empty()) return S_OK; // the base folder itself
            *rel = rest;
        }
    }
    if (current_->isLink) { fail("link entry, not extracted"); return S_OK; }
    if (!parentsArePlain(dest, *rel)) { fail("destination folder is a link, not extracted"); return S_OK; }
    target_ = dest / *rel;
    std::error_code ec;
    if (current_->isDir) {
        fs::create_directories(target_, ec);
        if (ec) fail("cannot create folder");
        return S_OK;
    }
    fs::create_directories(target_.parent_path(), ec);
    auto status = fs::symlink_status(target_, ec);
    if (fs::exists(status)) {
        if (status.type() == fs::file_type::directory) { fail("a folder with this name exists"); return S_OK; }
        Answer a = policy == Overwrite::All      ? Answer::Yes
                   : policy == Overwrite::Skip   ? Answer::No
                   : policy == Overwrite::Rename ? Answer::Rename
                   : cb->overwrite               ? cb->overwrite(target_)
                                                 : Answer::No;
        if (a == Answer::Cancel) return E_ABORT;
        if (a == Answer::YesToAll) { policy = Overwrite::All; a = Answer::Yes; }
        if (a == Answer::NoToAll) { policy = Overwrite::Skip; a = Answer::No; }
        if (a == Answer::No) { ++report.skipped; return S_OK; }
        if (a == Answer::Rename) target_ = freeName(target_);
    }
    // Write to a temporary file first, so a failure never damages an existing file.
    static std::atomic<uint32_t> counter{std::random_device{}()};
    temp_ = target_.parent_path() / (".arc-" + std::to_string(++counter) + ".tmp");
    out_ = z::createOutStream(temp_, 0, cb->control);
    CMyComPtr<ISequentialOutStream> s = out_.stream.Interface();
    *outStream = s.Detach();
    return S_OK;
}

Z7_COM7F_IMF(ExtractCallback::GetStream(UInt32 index, ISequentialOutStream** outStream, Int32 askMode)) {
    *outStream = nullptr;
    discard();
    current_ = nullptr;
    try {
        if (index >= entries->size()) return E_FAIL;
        current_ = &(*entries)[index];
        if (askMode != NArchive::NExtract::NAskMode::kExtract) return S_OK;
        if (hashing && !current_->isDir) {
            sink_ = new HashSink;
            sinkRef_ = sink_;
            CMyComPtr<ISequentialOutStream> s = sinkRef_;
            *outStream = s.Detach();
        }
        if (testing) return S_OK;
        return prepare(outStream);
    } catch (const std::exception& e) {
        if (current_) fail(e.what());
        return S_OK;
    }
}

Z7_COM7F_IMF(ExtractCallback::PrepareOperation(Int32)) { return S_OK; }

Z7_COM7F_IMF(ExtractCallback::SetOperationResult(Int32 result)) {
    try {
        if (!current_) return S_OK;
        const bool hadFile = out_.impl != nullptr;
        const bool written = hadFile && out_.finish();
        out_ = {};
        if (sink_)
            report.digests.push_back({current_->path, sink_->size, sink_->hash.hex(), result == Op::kOK});
        if (result != Op::kOK) {
            fail(opText(result, current_->encrypted));
        } else if (testing) {
            ++report.ok;
        } else if (hadFile) {
            std::error_code ec;
            if (written) fs::rename(temp_, target_, ec);
            if (!written || ec) {
                fail("cannot write file (disk full, read-only or in use?)");
            } else {
                temp_.clear();
                setFileMTime(target_, current_->mtime);
                propagateMarkOfTheWeb(source, target_);
                ++report.ok;
            }
        }
        discard();
        current_ = nullptr;
        return S_OK;
    } catch (...) { return E_FAIL; }
}

Z7_COM7F_IMF(ExtractCallback::CryptoGetTextPassword(BSTR* password)) {
    try { return secret->give(password); } catch (...) { return E_FAIL; }
}
} // namespace

// ---- Archive ----------------------------------------------------------------
struct Archive::Impl {
    Callbacks cb;
    Secret secret;
    fs::path file;    // what 7z.dll reads (a temporary tar when unwrapped)
    fs::path source;  // what the user opened
    fs::path tempDir;
    std::wstring format;
    CMyComPtr<IInArchive> handler;
    std::vector<Entry> entries;
    bool verified = false, headerEncrypted = false;
    Report process(const fs::path& dest, Overwrite policy, std::vector<uint32_t> indices, bool test,
                   const fs::path& base = {}, bool hash = false);

    ~Impl() {
        if (handler) handler->Close();
        handler.Release();
        if (!tempDir.empty()) {
            std::error_code ec;
            fs::remove_all(tempDir, ec);
        }
    }

    void openFile();
    void readEntries();
    HRESULT run(const UInt32* idx, UInt32 count, bool test, ExtractCallback* cbk) {
        CMyComPtr<IArchiveExtractCallback> ref = cbk;
        return handler->Extract(idx, count, test ? 1 : 0, ref);
    }
    void verifyPassword(const std::vector<uint32_t>& indices);
};

void Archive::Impl::openFile() {
    std::vector<fs::path> parts{file};
    fs::path logical = file;
    if (file.extension() == ".001") {
        logical = file.parent_path() / file.stem();
        for (int i = 2; i <= 9999; ++i) {
            std::string n = std::to_string(i);
            fs::path p = logical;
            p += "." + std::string(n.size() < 3 ? 3 - n.size() : 0, '0') + n;
            std::error_code ec;
            if (!fs::is_regular_file(p, ec)) break;
            parts.push_back(p);
        }
    }
    std::wstring ext = lower(logical.extension().wstring());
    if (!ext.empty()) ext.erase(0, 1);

    // Handlers matching the extension go first, all others follow (misnamed files still open).
    std::vector<std::pair<const z::FormatInfo*, bool>> order;
    for (auto& f : z::formats())
        if ((L" " + f.extensions + L" ").find(L" " + ext + L" ") != std::wstring::npos) order.push_back({&f, true});
    size_t matched = order.size();
    for (auto& f : z::formats()) {
        bool seen = std::any_of(order.begin(), order.begin() + matched, [&](auto& o) { return o.first == &f; });
        if (!seen) order.push_back({&f, false});
    }

    for (;;) {
        secret.asked = false;
        for (auto& [info, byExt] : order) {
            CMyComPtr<IInArchive> a;
            if (z::createObject(info->clsid, IID_IInArchive, reinterpret_cast<void**>(&a)) != S_OK) continue;
            auto stream = z::openInStream(parts, cb.control);
            auto* open = new OpenCallback;
            CMyComPtr<IArchiveOpenCallback> ref = open;
            open->first = file;
            open->secret = &secret;
            const UInt64 scan = byExt ? 1u << 22 : 0;
            HRESULT hr = a->Open(stream, &scan, ref);
            if (cb.control && cb.control->cancel) throw Error(Status::Cancelled, "cancelled");
            if (secret.refused) secret.fail();
            if (hr == S_OK) {
                handler = a;
                format = info->name;
                headerEncrypted = secret.asked;
                return;
            }
            if (hr == E_OUTOFMEMORY) throw Error(Status::Failed, "not enough memory");
            if (secret.asked) break; // encrypted headers: this was the right format
        }
        if (!secret.asked) throw Error(Status::Unsupported, "not an archive, or damaged: " + utf8(source));
        if (!secret.retry()) throw Error(Status::WrongPassword, "wrong password, or archive is damaged");
    }
}

void Archive::Impl::readEntries() {
    entries.clear();
    UInt32 n = 0;
    if (handler->GetNumberOfItems(&n) != S_OK) throw Error(Status::Failed, "cannot read archive listing");
    entries.reserve(n);
    for (UInt32 i = 0; i < n; ++i) {
        auto get = [&](PROPID id, z::Prop& p) { p.clear(); handler->GetProperty(i, id, &p); };
        Entry e;
        e.index = i;
        z::Prop p;
        get(kpidPath, p);      e.path = p.str();
        get(kpidIsDir, p);     e.isDir = p.flag();
        get(kpidSize, p);      e.size = p.num();
        get(kpidPackSize, p);  e.packed = p.num();
        get(kpidMTime, p);     e.mtime = p.ticks();
        get(kpidEncrypted, p); e.encrypted = p.flag();
        get(kpidMethod, p);    e.method = p.str();
        get(kpidCRC, p);       if (p.vt == VT_UI4) e.crc = p.ulVal;
        get(kpidSymLink, p);   e.isLink = !p.str().empty();
        get(kpidHardLink, p);  e.isLink = e.isLink || !p.str().empty();
        get(kpidPosixAttrib, p);
        if (p.vt == VT_UI4 && (p.ulVal & 0xF000) == 0xA000) e.isLink = true;
        get(kpidAttrib, p); // Unix mode in the high word
        if (p.vt == VT_UI4 && (p.ulVal & 0x8000) && ((p.ulVal >> 16) & 0xF000) == 0xA000) e.isLink = true;
        // Single-stream formats (gz, zst ...) may store no name.
        if (e.path.empty()) e.path = source.stem().wstring();
        entries.push_back(std::move(e));
    }
}

// Tries the first encrypted item in memory before anything is written to disk.
void Archive::Impl::verifyPassword(const std::vector<uint32_t>& indices) {
    if (verified) return;
    secret.refused = false; // a previous operation may have been cancelled at the prompt
    secret.attempt = 0;
    UInt32 probe = 0;
    bool found = false;
    for (uint32_t i : indices)
        if (entries[i].encrypted && !entries[i].isDir && entries[i].size > 0) { probe = i; found = true; break; }
    if (!found) return;
    for (;;) {
        auto* c = new ExtractCallback;
        CMyComPtr<IArchiveExtractCallback> keep = c;
        c->entries = &entries;
        c->secret = &secret;
        c->cb = &cb;
        c->testing = true;
        HRESULT hr = run(&probe, 1, true, c);
        if (cb.control && cb.control->cancel) throw Error(Status::Cancelled, "cancelled");
        if (secret.refused) secret.fail();
        if (hr != S_OK) throw Error(Status::Failed, z::hresultText(hr));
        if (c->report.problems.empty()) { verified = true; return; }
        if (!secret.asked || !secret.retry())
            throw Error(Status::WrongPassword, "wrong password, or archive is damaged");
    }
}

Report Archive::Impl::process(const fs::path& dest, Overwrite policy, std::vector<uint32_t> indices, bool test,
                              const fs::path& base, bool hash) {
    if (indices.empty())
        for (auto& e : entries) indices.push_back(e.index);
    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
    if (!indices.empty() && indices.back() >= entries.size()) throw Error(Status::Failed, "bad item index");
    if (indices.empty()) return {};
    verifyPassword(indices);

    auto* c = new ExtractCallback;
    CMyComPtr<IArchiveExtractCallback> keep = c;
    c->entries = &entries;
    c->secret = &secret;
    c->cb = &cb;
    c->testing = test;
    c->hashing = hash;
    c->policy = policy;
    c->source = source;
    if (!base.empty()) c->base = base;
    if (!test) {
        std::error_code ec;
        fs::create_directories(dest, ec);
        if (ec) throw Error(Status::Failed, "cannot create " + utf8(dest));
        c->dest = fs::absolute(dest);
    }
    // Hashing needs the decoded bytes, so it runs as an extraction into HashSink.
    HRESULT hr = run(indices.data(), static_cast<UInt32>(indices.size()), test && !hash, c);
    if ((cb.control && cb.control->cancel) || hr == E_ABORT) throw Error(Status::Cancelled, "cancelled");
    if (hr != S_OK) throw Error(Status::Failed, z::hresultText(hr));
    return c->report;
}

Archive::Archive(std::unique_ptr<Impl> p) : p_(std::move(p)) {}
Archive::~Archive() = default;

std::unique_ptr<Archive> Archive::open(const fs::path& file, const Callbacks& cb) {
    auto p = std::make_unique<Impl>();
    p->cb = cb;
    p->secret.cb = &p->cb;
    p->file = p->source = fs::absolute(file);
    p->openFile();
    p->readEntries();

    const std::wstring ext = lower(file.extension().wstring());
    const bool stream = p->format == L"gzip" || p->format == L"xz" || p->format == L"bzip2" || p->format == L"zstd";
    const bool tarName = lower(file.stem().extension().wstring()) == L".tar" || ext == L".tgz" || ext == L".txz" ||
                         ext == L".tbz2" || ext == L".tzst";
    if (stream && tarName && p->entries.size() == 1) {
        std::random_device rd;
        fs::path dir = fs::temp_directory_path() / ("arc-" + std::to_string(rd()) + std::to_string(rd()));
        if (!fs::create_directory(dir)) throw Error(Status::Failed, "cannot create temporary folder");
        p->tempDir = dir;
        p->entries[0].path = L"inner.tar";
        Report r = p->process(dir, Overwrite::All, {0}, false);
        if (!r.problems.empty()) throw Error(Status::Failed, r.problems[0].reason);
        p->handler->Close();
        p->handler.Release();
        p->file = dir / "inner.tar";
        const std::wstring outer = p->format;
        p->openFile();
        p->readEntries();
        p->format = outer + L"+" + p->format;
    }
    return std::unique_ptr<Archive>(new Archive(std::move(p)));
}

std::wstring Archive::format() const { return p_->format; }
std::vector<Entry> Archive::list() const { return p_->entries; }
bool Archive::needsPassword(const std::vector<uint32_t>& indices) const {
    // An archive with encrypted names was already opened with the right password.
    if (p_->verified || (p_->headerEncrypted && p_->secret.value)) return false;
    // The same items verifyPassword() is able to test.
    auto testable = [](const Entry& e) { return e.encrypted && !e.isDir && e.size > 0; };
    if (indices.empty()) return std::any_of(p_->entries.begin(), p_->entries.end(), testable);
    return std::any_of(indices.begin(), indices.end(),
                       [&](uint32_t i) { return i < p_->entries.size() && testable(p_->entries[i]); });
}

void Archive::unlock(const std::vector<uint32_t>& indices) {
    std::vector<uint32_t> list = indices;
    if (list.empty())
        for (auto& e : p_->entries) list.push_back(e.index);
    for (uint32_t i : list)
        if (i >= p_->entries.size()) throw Error(Status::Failed, "bad item index");
    p_->verifyPassword(list);
}

Report Archive::test(bool withSha256) { return p_->process({}, Overwrite::Skip, {}, true, {}, withSha256); }

std::wstring Archive::comment() const {
    if (p_->format == L"zip") return readZipComment(p_->file);
    z::Prop c;
    p_->handler->GetArchiveProperty(kpidComment, &c);
    return c.str();
}
Report Archive::extract(const fs::path& destination, Overwrite policy, const std::vector<uint32_t>& indices,
                        const std::wstring& basePrefix) {
    fs::path base;
    if (!basePrefix.empty()) base = safeRelativePath(basePrefix).value_or(fs::path());
    return p_->process(destination, policy, indices, false, base);
}

bool Archive::editable() const {
    const std::wstring ext = lower(p_->source.extension().wstring());
    return p_->tempDir.empty() && ((p_->format == L"7z" && ext == L".7z") || (p_->format == L"zip" && ext == L".zip") ||
                                   (p_->format == L"tar" && ext == L".tar"));
}

Report Archive::rewriteFile(const fs::path& file, const std::function<void(Impl&, z::Rewrite&)>& plan,
                            const Callbacks& cb) {
    const fs::path original = fs::absolute(file);
    fs::path partial = original;
    partial += ".arc-part";
    Report report;
    try {
        auto archive = open(original, cb);
        Impl& p = *archive->p_;
        if (!archive->editable()) throw Error(Status::Unsupported, "this archive type cannot be changed");
        z::Rewrite job;
        CMyComPtr<IOutArchive> out;
        p.handler->QueryInterface(IID_IOutArchive, reinterpret_cast<void**>(&out));
        if (!out) throw Error(Status::Unsupported, "this archive cannot be changed");
        std::vector<uint32_t> encrypted;
        for (auto& e : p.entries)
            if (e.encrypted) encrypted.push_back(e.index);
        if (p.headerEncrypted || !encrypted.empty()) {
            // New files get the same password, so it must be known and correct first.
            p.verifyPassword(encrypted);
            if (!p.secret.value) {
                BSTR b = nullptr;
                if (p.secret.give(&b) != S_OK) p.secret.fail();
                SysFreeString(b);
            }
            job.password = *p.secret.value;
        }
        job.handler = out;
        job.format = p.format;
        job.entries = &p.entries;
        job.headerEncrypted = p.headerEncrypted;
        job.source = p.handler;
        plan(p, job);
        report = z::rewrite(job, original, partial, cb);
        out.Release();
        archive.reset(); // closes the original so it can be replaced
        propagateMarkOfTheWeb(original, partial);
        std::error_code ec;
        fs::rename(partial, original, ec);
        if (ec) throw Error(Status::Failed, "cannot replace " + utf8(original) + " (in use or read-only?)");
    } catch (...) {
        std::error_code ec;
        fs::remove(partial, ec);
        throw;
    }
    return report;
}

Report Archive::update(const fs::path& file, const std::vector<uint32_t>& remove, const std::vector<fs::path>& add,
                       const std::wstring& folder, const Callbacks& cb) {
    return rewriteFile(file, [&](Impl&, z::Rewrite& job) {
        job.remove = remove;
        job.add = add;
        job.folder = folder;
    }, cb);
}

void Archive::rename(const fs::path& file, const std::wstring& from, const std::wstring& newName,
                     const Callbacks& cb) {
    if (!validEntryName(newName)) throw Error(Status::Failed, "that is not a valid file name");
    // Archives may use either separator, a leading "./" or a trailing slash.
    auto clean = [](const std::wstring& path) {
        std::wstring out, part;
        for (wchar_t c : path + L"/") {
            if (c != L'/' && c != L'\\') { part += c; continue; }
            if (!part.empty() && part != L".") out += (out.empty() ? L"" : L"/") + part;
            part.clear();
        }
        return out;
    };
    const std::wstring old = clean(from);
    if (old.empty()) throw Error(Status::Failed, "nothing to rename");
    const size_t cut = old.rfind(L'/');
    const std::wstring target = (cut == std::wstring::npos ? L"" : old.substr(0, cut + 1)) + newName;
    if (target == old) return;
    rewriteFile(file, [&](Impl& p, z::Rewrite& job) {
        const std::wstring newKey = lower(target);
        for (auto& e : p.entries) {
            const std::wstring path = clean(e.path), key = lower(path);
            if (path == old || path.rfind(old + L"/", 0) == 0) {
                job.renames[e.index] = target + path.substr(old.size());
            } else if (key == newKey || key.rfind(newKey + L"/", 0) == 0) {
                // Also catches changing only the case onto a second, differently cased entry.
                throw Error(Status::Failed, "that name is already used in this folder");
            }
        }
        if (job.renames.empty()) throw Error(Status::Failed, "that item is no longer in the archive");
    }, cb);
}
}
