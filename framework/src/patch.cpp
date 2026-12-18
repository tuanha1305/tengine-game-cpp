#include <te/framework/patch.h>

#include <te/core/log.h>
#include <te/net/crypto.h>
#include <te/platform/platform.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <new>
#include <string>

namespace te::framework {

namespace {

namespace fs = std::filesystem;

static_assert(sizeof(net::Blake2b) <= 320, "PatchJob::m_hashCtx qua nho");

bool ensureParentDirs(const char* path) {
    std::error_code ec;
    const fs::path p = fs::path(path).parent_path();
    if (p.empty()) return true;
    fs::create_directories(p, ec);
    return !ec || fs::is_directory(p, ec);
}

void joinPath(const char* dir, const char* rel, const char* suffix, char* out, usize cap) {
    std::snprintf(out, cap, "%s%s%s%s", dir, (dir[0] && dir[std::strlen(dir) - 1] != '/' && dir[std::strlen(dir) - 1] != '\\') ? "/" : "", rel,
                  suffix);
}

bool pathOk(const char* p) {
    // tuong doi, khong "..", khong tuyet doi
    if (!p || !p[0] || p[0] == '/' || p[0] == '\\') return false;
    if (std::strlen(p) > 1 && p[1] == ':') return false;
    if (std::strstr(p, "..")) return false;
    return true;
}

} // namespace

// --- PatchManifest ---

void PatchManifest::clear() {
    version = 0;
    files.clear();
}

bool PatchManifest::parse(Span<const u8> text) {
    clear();
    const char* s = reinterpret_cast<const char*>(text.data());
    const char* end = s + text.size();
    bool header = false;
    while (s < end) {
        const char* eol = s;
        while (eol < end && *eol != '\n') ++eol;
        usize len = static_cast<usize>(eol - s);
        while (len && (s[len - 1] == '\r' || s[len - 1] == ' ')) --len;
        if (len && s[0] != '#') {
            char line[PatchFile::kPathMax + 96];
            if (len >= sizeof(line)) return false;
            std::memcpy(line, s, len);
            line[len] = '\0';
            if (!header) {
                unsigned fmt = 0, ver = 0;
                if (std::sscanf(line, "tepatch %u %u", &fmt, &ver) != 2 || fmt != 1) return false;
                version = ver;
                header = true;
            } else {
                char hex[65];
                unsigned long long size = 0;
                int consumed = 0;
                if (std::sscanf(line, "%64s %llu %n", hex, &size, &consumed) != 2 || std::strlen(hex) != 64) return false;
                const char* path = line + consumed;
                if (!pathOk(path) || std::strlen(path) >= PatchFile::kPathMax) return false;
                PatchFile& f = files.emplaceBack();
                if (!net::fromHex(hex, f.hash, 32)) return false;
                f.size = size;
                std::strncpy(f.path, path, PatchFile::kPathMax - 1);
            }
        }
        s = eol + 1;
    }
    return header;
}

void PatchManifest::write(Vector<u8>& out) const {
    out.clear();
    char line[PatchFile::kPathMax + 96];
    int n = std::snprintf(line, sizeof(line), "tepatch 1 %u\n", version);
    out.append(Span<const u8>(reinterpret_cast<const u8*>(line), static_cast<usize>(n)));
    for (const PatchFile& f : files) {
        char hex[65];
        net::toHex(Span<const u8>(f.hash, 32), hex);
        n = std::snprintf(line, sizeof(line), "%s %llu %s\n", hex, static_cast<unsigned long long>(f.size), f.path);
        out.append(Span<const u8>(reinterpret_cast<const u8*>(line), static_cast<usize>(n)));
    }
}

const PatchFile* PatchManifest::find(const char* path) const noexcept {
    for (const PatchFile& f : files) {
        if (std::strcmp(f.path, path) == 0) return &f;
    }
    return nullptr;
}

u64 PatchManifest::totalBytes() const noexcept {
    u64 t = 0;
    for (const PatchFile& f : files) t += f.size;
    return t;
}

// --- FilePatchSource ---

FilePatchSource::FilePatchSource(const char* dir) { std::snprintf(m_dir, sizeof(m_dir), "%s", dir ? dir : "."); }

bool FilePatchSource::fetchManifest(Vector<u8>& out) {
    char p[520];
    joinPath(m_dir, PatchJob::kManifestName, "", p, sizeof(p));
    return platform::readFile(p, out);
}

bool FilePatchSource::fetch(const char* path, u64 offset, u32 maxBytes, Vector<u8>& out) {
    ++m_fetchCalls;
    out.clear();
    if (!pathOk(path)) return false;
    char p[520];
    joinPath(m_dir, path, "", p, sizeof(p));
    platform::FileHandle fh;
    u64 size = 0;
    if (!platform::openFileRead(p, fh, size)) return false;
    bool ok = true;
    if (offset < size) {
        const u64 n = size - offset < maxBytes ? size - offset : maxBytes;
        out.resize(static_cast<usize>(n));
        ok = platform::readFileAt(fh, offset, out.data(), static_cast<usize>(n));
        if (!ok) out.clear();
    }
    platform::closeFile(fh);
    return ok;
}

// --- plan ---

void computePatchPlan(const PatchManifest& local, const PatchManifest& remote, PatchPlan& out) {
    out.download.clear();
    out.remove.clear();
    out.bytesToDownload = 0;
    out.unchanged = 0;
    for (usize i = 0; i < remote.files.size(); ++i) {
        const PatchFile& r = remote.files[i];
        const PatchFile* l = local.find(r.path);
        if (l && l->size == r.size && std::memcmp(l->hash, r.hash, 32) == 0) {
            ++out.unchanged;
        } else {
            out.download.pushBack(static_cast<u32>(i));
            out.bytesToDownload += r.size;
        }
    }
    for (usize i = 0; i < local.files.size(); ++i) {
        if (!remote.find(local.files[i].path)) out.remove.pushBack(static_cast<u32>(i));
    }
}

const char* patchStateName(PatchState s) noexcept {
    switch (s) {
    case PatchState::Idle: return "Idle";
    case PatchState::FetchingManifest: return "FetchingManifest";
    case PatchState::Downloading: return "Downloading";
    case PatchState::Finishing: return "Finishing";
    case PatchState::UpToDate: return "UpToDate";
    case PatchState::Done: return "Done";
    case PatchState::Failed: return "Failed";
    }
    return "?";
}

// --- PatchJob ---

void PatchJob::fullPath(const char* rel, const char* suffix, char* out, usize cap) const {
    joinPath(m_dir, rel, suffix, out, cap);
}

void PatchJob::fail(const char* what, const char* arg) {
    if (arg && arg[0]) std::snprintf(m_progress.error, sizeof(m_progress.error), "%s '%s'", what, arg);
    else std::snprintf(m_progress.error, sizeof(m_progress.error), "%s", what);
    TE_LOG_WARN("framework", "patch: %s", m_progress.error);
    if (m_out) {
        std::fclose(static_cast<FILE*>(m_out));
        m_out = nullptr;
    }
    m_progress.state = PatchState::Failed;
}

bool PatchJob::begin(IPatchSource& source, const char* localDir, u32 chunkBytes) {
    if (m_out) {
        std::fclose(static_cast<FILE*>(m_out));
        m_out = nullptr;
    }
    m_source = &source;
    std::snprintf(m_dir, sizeof(m_dir), "%s", localDir ? localDir : ".");
    m_chunk = chunkBytes ? chunkBytes : 65536;
    m_progress = PatchProgress{};
    m_local.clear();
    m_remote.clear();
    m_planCursor = 0;
    m_fileOpen = false;
    m_fileRetries = 0;
    m_truncated = false;
    std::error_code ec;
    fs::create_directories(m_dir, ec);
    char mp[520];
    fullPath(kManifestName, "", mp, sizeof(mp));
    Vector<u8> text;
    if (platform::readFile(mp, text)) {
        if (!m_local.parse(text.span())) {
            TE_LOG_WARN("framework", "patch: manifest cuc bo hong -> coi nhu rong");
            m_local.clear();
        }
    }
    m_progress.localVersion = m_local.version;
    m_progress.state = PatchState::FetchingManifest;
    return true;
}

bool PatchJob::openCurrentFile() {
    const PatchFile& f = m_remote.files[m_plan.download[m_planCursor]];
    std::snprintf(m_progress.currentFile, sizeof(m_progress.currentFile), "%s", f.path);
    char part[520];
    fullPath(f.path, ".part", part, sizeof(part));
    if (!ensureParentDirs(part)) {
        fail("khong tao duoc thu muc cho", f.path);
        return false;
    }
    net::Blake2b* h = new (m_hashCtx) net::Blake2b(32);
    m_fileOffset = 0;
    // Tiep tuc tu .part neu nho hon kich thuoc dich: bam lai phan da co
    u64 partSize = 0, mtime = 0;
    if (m_fileRetries == 0 && platform::fileInfo(part, partSize, mtime) && partSize > 0 && partSize < f.size) {
        Vector<u8> have;
        if (platform::readFile(part, have) && have.size() == partSize) {
            h->update(have.span());
            m_fileOffset = partSize;
            m_progress.resumedBytesKb += static_cast<u32>(partSize / 1024);
            m_progress.bytesDone += partSize;
        }
    }
    FILE* fp = std::fopen(part, m_fileOffset ? "ab" : "wb");
    if (!fp) {
        fail("khong mo duoc .part cua", f.path);
        return false;
    }
    m_out = fp;
    m_fileOpen = true;
    return true;
}

bool PatchJob::finishCurrentFile() {
    const PatchFile& f = m_remote.files[m_plan.download[m_planCursor]];
    std::fclose(static_cast<FILE*>(m_out));
    m_out = nullptr;
    m_fileOpen = false;
    u8 hash[32];
    reinterpret_cast<net::Blake2b*>(m_hashCtx)->finish(hash);
    char part[520], dst[520];
    fullPath(f.path, ".part", part, sizeof(part));
    fullPath(f.path, "", dst, sizeof(dst));
    if (m_truncated || m_fileOffset != f.size || std::memcmp(hash, f.hash, 32) != 0) {
        ++m_progress.hashFailures;
        std::remove(part);
        m_progress.bytesDone -= m_fileOffset;
        m_truncated = false;
        if (m_fileRetries++ >= 1) {
            fail("hash sai (2 lan)", f.path);
            return false;
        }
        ++m_progress.retries;
        TE_LOG_WARN("framework", "patch: hash sai '%s' -> tai lai", f.path);
        return true; // cursor giu nguyen -> tai lai tu dau
    }
    if (!platform::replaceFile(part, dst)) {
        fail("khong thay duoc file", f.path);
        return false;
    }
    ++m_progress.filesDone;
    ++m_planCursor;
    m_fileRetries = 0;
    return true;
}

PatchState PatchJob::step() {
    switch (m_progress.state) {
    case PatchState::Idle:
    case PatchState::UpToDate:
    case PatchState::Done:
    case PatchState::Failed:
        return m_progress.state;
    case PatchState::FetchingManifest: {
        Vector<u8> text;
        if (!m_source->fetchManifest(text)) {
            fail("khong tai duoc manifest");
            return m_progress.state;
        }
        if (!m_remote.parse(text.span())) {
            fail("manifest tu nguon hong");
            return m_progress.state;
        }
        m_progress.remoteVersion = m_remote.version;
        computePatchPlan(m_local, m_remote, m_plan);
        m_progress.filesTotal = static_cast<u32>(m_plan.download.size());
        m_progress.bytesTotal = m_plan.bytesToDownload;
        TE_LOG_INFO("framework", "patch: v%u -> v%u: %u file tai (%.1f MB), %u giu, %u xoa", m_local.version,
                    m_remote.version, m_progress.filesTotal, static_cast<f64>(m_plan.bytesToDownload) / 1048576.0,
                    m_plan.unchanged, static_cast<u32>(m_plan.remove.size()));
        if (m_plan.download.empty() && m_plan.remove.empty() && m_local.version == m_remote.version) {
            m_progress.state = PatchState::UpToDate;
        } else {
            m_progress.state = m_plan.download.empty() ? PatchState::Finishing : PatchState::Downloading;
        }
        return m_progress.state;
    }
    case PatchState::Downloading: {
        if (m_planCursor >= m_plan.download.size()) {
            m_progress.state = PatchState::Finishing;
            return m_progress.state;
        }
        if (!m_fileOpen && !openCurrentFile()) return m_progress.state;
        const PatchFile& f = m_remote.files[m_plan.download[m_planCursor]];
        if (m_fileOffset >= f.size) {
            finishCurrentFile();
            return m_progress.state;
        }
        Vector<u8> chunk;
        const u64 want = f.size - m_fileOffset < m_chunk ? f.size - m_fileOffset : m_chunk;
        if (!m_source->fetch(f.path, m_fileOffset, static_cast<u32>(want), chunk)) {
            // loi mang: thu lai sau (giu .part de resume)
            ++m_progress.retries;
            if (++m_fileRetries > 3) {
                fail("tai loi nhieu lan", f.path);
            }
            return m_progress.state;
        }
        if (chunk.empty()) { // nguon het file som -> kich thuoc khac manifest
            m_truncated = true;
            finishCurrentFile();
            return m_progress.state;
        }
        if (std::fwrite(chunk.data(), 1, chunk.size(), static_cast<FILE*>(m_out)) != chunk.size()) {
            fail("ghi .part loi (het o dia?)", f.path);
            return m_progress.state;
        }
        reinterpret_cast<net::Blake2b*>(m_hashCtx)->update(chunk.span());
        m_fileOffset += chunk.size();
        m_progress.bytesDone += chunk.size();
        if (m_fileOffset >= f.size) finishCurrentFile();
        return m_progress.state;
    }
    case PatchState::Finishing: {
        for (const u32 i : m_plan.remove) {
            char p[520];
            fullPath(m_local.files[i].path, "", p, sizeof(p));
            if (std::remove(p) == 0) ++m_progress.removed;
        }
        char mp[520];
        fullPath(kManifestName, "", mp, sizeof(mp));
        Vector<u8> text;
        m_remote.write(text);
        if (!platform::writeFileAtomic(mp, text.span())) {
            fail("khong ghi duoc manifest cuc bo");
            return m_progress.state;
        }
        m_local.clear();
        m_local.version = m_remote.version;
        for (const PatchFile& f : m_remote.files) m_local.files.pushBack(f);
        m_progress.currentFile[0] = '\0';
        m_progress.state = PatchState::Done;
        TE_LOG_INFO("framework", "patch: xong v%u (%u file, %.1f MB, %u thu lai, %u xoa)", m_remote.version,
                    m_progress.filesDone, static_cast<f64>(m_progress.bytesDone) / 1048576.0, m_progress.retries,
                    m_progress.removed);
        return m_progress.state;
    }
    }
    return m_progress.state;
}

bool PatchJob::runToCompletion(u32 maxSteps) {
    for (u32 i = 0; i < maxSteps && !finished(); ++i) step();
    return m_progress.state == PatchState::Done || m_progress.state == PatchState::UpToDate;
}

bool buildPatchManifest(const char* dir, u32 version, PatchManifest& out) {
    out.clear();
    out.version = version;
    std::error_code ec;
    const fs::path root(dir);
    if (!fs::is_directory(root, ec)) return false;
    for (fs::recursive_directory_iterator it(root, ec), endIt; !ec && it != endIt; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const fs::path rel = fs::relative(it->path(), root, ec);
        std::string relStr = rel.generic_string();
        if (relStr == PatchJob::kManifestName || relStr.size() >= PatchFile::kPathMax) continue;
        if (relStr.size() > 5 && relStr.compare(relStr.size() - 5, 5, ".part") == 0) continue;
        Vector<u8> bytes;
        if (!platform::readFile(it->path().string().c_str(), bytes)) return false;
        PatchFile f;
        std::strncpy(f.path, relStr.c_str(), PatchFile::kPathMax - 1);
        f.size = bytes.size();
        net::blake2b32(bytes.span(), f.hash);
        out.files.pushBack(f);
    }
    // sap xep theo duong dan de manifest xac dinh
    for (usize i = 1; i < out.files.size(); ++i) {
        for (usize j = i; j > 0 && std::strcmp(out.files[j - 1].path, out.files[j].path) > 0; --j) {
            const PatchFile t = out.files[j];
            out.files[j] = out.files[j - 1];
            out.files[j - 1] = t;
        }
    }
    return true;
}

} // namespace te::framework
