#pragma once
// Login/patch/CDN flow (docs/02 §4.13, roadmap 70): manifest patch (version + danh sach file: duong dan, kich thuoc,
// BLAKE2b-256) -> so voi manifest cuc bo -> ke hoach tai/xoa -> PatchJob tai theo khuc tu IPatchSource (file cuc bo /
// CDN qua HTTP do app cung cap), tiep tuc tu `.part` khi dut, kiem tra hash, thay file nguyen tu, ghi manifest cuc bo.
// Khong chan: step() lam 1 khuc moi lan (goi moi frame hoac trong thread rieng).
#include <te/core/containers/vector.h>
#include <te/core/types.h>

namespace te::framework {

struct PatchFile {
    static constexpr usize kPathMax = 160;
    char path[kPathMax] = {}; // tuong doi, phan cach '/'
    u64 size = 0;
    u8 hash[32] = {};
};

// Van ban: dong 1 "tepatch 1 <version>", moi dong sau "<hex64> <size> <path>". '#' dau dong = ghi chu.
struct PatchManifest {
    u32 version = 0;
    Vector<PatchFile> files;
    TE_API bool parse(Span<const u8> text);
    TE_API void write(Vector<u8>& out) const;
    TE_API const PatchFile* find(const char* path) const noexcept;
    TE_API u64 totalBytes() const noexcept;
    TE_API void clear();
};

// Nguon du lieu (CDN). fetch tra <= maxBytes tu offset; out rong = het file. false = loi (job thu lai 1 lan).
class IPatchSource {
public:
    virtual ~IPatchSource() = default;
    virtual bool fetchManifest(Vector<u8>& out) = 0;
    virtual bool fetch(const char* path, u64 offset, u32 maxBytes, Vector<u8>& out) = 0;
};

// Thu muc cuc bo lam CDN gia (test, LAN): <dir>/patch_manifest.txt + file.
class FilePatchSource final : public IPatchSource {
public:
    TE_API explicit FilePatchSource(const char* dir);
    TE_API bool fetchManifest(Vector<u8>& out) override;
    TE_API bool fetch(const char* path, u64 offset, u32 maxBytes, Vector<u8>& out) override;
    u32 fetchCalls() const noexcept { return m_fetchCalls; }

private:
    char m_dir[260] = {};
    u32 m_fetchCalls = 0;
};

struct PatchPlan {
    Vector<u32> download;  // chi so vao remote.files
    Vector<u32> remove;    // chi so vao local.files (khong con o remote)
    u64 bytesToDownload = 0;
    u32 unchanged = 0;
};
// So local vs remote: khac hash/size hoac thieu -> tai; co o local ma remote khong -> xoa.
TE_API void computePatchPlan(const PatchManifest& local, const PatchManifest& remote, PatchPlan& out);

enum class PatchState : u8 { Idle = 0, FetchingManifest, Downloading, Finishing, UpToDate, Done, Failed };
TE_API const char* patchStateName(PatchState s) noexcept;

struct PatchProgress {
    PatchState state = PatchState::Idle;
    u32 filesTotal = 0, filesDone = 0;
    u64 bytesTotal = 0, bytesDone = 0;
    u32 resumedBytesKb = 0;  // tiep tuc tu .part
    u32 retries = 0, hashFailures = 0, removed = 0;
    u32 localVersion = 0, remoteVersion = 0;
    char currentFile[PatchFile::kPathMax] = {};
    char error[128] = {};
};

class PatchJob {
public:
    PatchJob() = default;
    TE_NONCOPYABLE(PatchJob);
    // localDir: noi chua file + "patch_manifest.txt". chunkBytes: moi step tai bay nhieu.
    TE_API bool begin(IPatchSource& source, const char* localDir, u32 chunkBytes = 256 * 1024);
    // 1 buoc (1 khuc). Tra state sau buoc; Done/UpToDate/Failed = xong.
    TE_API PatchState step();
    // Chay toi xong (test/tool). false = Failed.
    TE_API bool runToCompletion(u32 maxSteps = 1u << 20);
    bool finished() const noexcept {
        return m_progress.state == PatchState::Done || m_progress.state == PatchState::UpToDate ||
               m_progress.state == PatchState::Failed;
    }
    const PatchProgress& progress() const noexcept { return m_progress; }
    const PatchManifest& remote() const noexcept { return m_remote; }
    const PatchManifest& local() const noexcept { return m_local; }

    static constexpr const char* kManifestName = "patch_manifest.txt";

private:
    void fail(const char* what, const char* arg = "");
    bool openCurrentFile();   // chuan bi file ke tiep (resume .part)
    bool finishCurrentFile(); // kiem hash + replace
    void fullPath(const char* rel, const char* suffix, char* out, usize cap) const;

    IPatchSource* m_source = nullptr;
    char m_dir[260] = {};
    u32 m_chunk = 256 * 1024;
    PatchManifest m_local, m_remote;
    PatchPlan m_plan;
    PatchProgress m_progress;
    u32 m_planCursor = 0;
    u64 m_fileOffset = 0;
    bool m_fileOpen = false;
    u32 m_fileRetries = 0;
    bool m_truncated = false;
    alignas(8) u8 m_hashCtx[320]; // net::Blake2b (placement new)
    void* m_out = nullptr; // FILE*
};

// Tao manifest tu thu muc (tool/test): duyet de quy, bam BLAKE2b-256 moi file (bo qua patch_manifest.txt va *.part).
TE_API bool buildPatchManifest(const char* dir, u32 version, PatchManifest& out);

} // namespace te::framework
