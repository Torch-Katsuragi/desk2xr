#include "clipboard_sync.hpp"
#include "config.hpp"
#include "mutter_backend.hpp"
#include <openssl/evp.h>
#include <openssl/sha.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace d2x {

namespace D2xfWire {

static constexpr size_t MAX_ENTRIES = 256;
static constexpr uint64_t MAX_TOTAL_BYTES = 256ULL * 1024ULL * 1024ULL;

bool isSafeRelPath(const std::string& rel) {
    if (rel.empty() || rel.size() > 240) return false;
    if (rel.front() == '/' || rel.back() == '/' || rel.find('\\') != std::string::npos || rel.find('\0') != std::string::npos) {
        return false;
    }
    size_t start = 0;
    while (start < rel.size()) {
        size_t slash = rel.find('/', start);
        std::string seg = rel.substr(start, slash == std::string::npos ? std::string::npos : (slash - start));
        if (seg.empty() || seg == "." || seg == ".." || seg.find(':') != std::string::npos) return false;
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    return true;
}

struct CanonicalDigestItem {
    bool isDir = false;
    std::string relPath;
    uint64_t size = 0;
};

static std::string computeCanonicalFilesHash(std::vector<CanonicalDigestItem> items) {
    std::sort(items.begin(), items.end(), [](const CanonicalDigestItem& a, const CanonicalDigestItem& b) {
        return a.relPath < b.relPath;
    });
    std::vector<uint8_t> digestInput;
    for (const auto& di : items) {
        digestInput.push_back(static_cast<uint8_t>(di.isDir ? 'D' : 'F'));
        digestInput.insert(digestInput.end(), di.relPath.begin(), di.relPath.end());
        digestInput.push_back(0x00);
        appendLE64(digestInput, di.size);
    }
    uint8_t digest[32]{};
    unsigned int outLen = 0;
    EVP_MD_CTX* md = EVP_MD_CTX_new();
    if (md) {
        EVP_DigestInit_ex(md, EVP_sha256(), nullptr);
        EVP_DigestUpdate(md, "F:", 2);
        if (!digestInput.empty()) EVP_DigestUpdate(md, digestInput.data(), digestInput.size());
        EVP_DigestFinal_ex(md, digest, &outLen);
        EVP_MD_CTX_free(md);
    }
    std::string h;
    for (int i = 0; i < 8; ++i) {
        char buf[3];
        std::snprintf(buf, sizeof(buf), "%02x", digest[i]);
        h += buf;
    }
    return h;
}

static void pruneOldStageDirs(const std::filesystem::path& stageBase, size_t keepCount = 5) {
    std::error_code ec;
    std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> dirs;
    for (const auto& de : std::filesystem::directory_iterator(stageBase, ec)) {
        if (ec) break;
        std::error_code sec;
        if (!de.is_directory(sec) || sec) continue;
        auto mtime = de.last_write_time(sec);
        dirs.emplace_back(sec ? std::filesystem::file_time_type::min() : mtime, de.path());
    }
    if (dirs.size() <= keepCount) return;
    std::sort(dirs.begin(), dirs.end(), [](const auto& a, const auto& b) {
        return a.first > b.first;
    });
    for (size_t i = keepCount; i < dirs.size(); ++i) {
        std::error_code rec;
        std::filesystem::remove_all(dirs[i].second, rec);
    }
}

std::string urlEncodePath(const std::string& absPath) {
    std::string out;
    out.reserve(absPath.size() + 16);
    for (unsigned char c : absPath) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '.' || c == '_' || c == '~' || c == '/' || c == '-') {
            out.push_back(static_cast<char>(c));
        } else {
            char buf[4];
            std::snprintf(buf, sizeof(buf), "%%%02X", c);
            out += buf;
        }
    }
    return out;
}

static uint64_t unixToFiletimeTicks(double unixSec) {
    double clamped = std::max(0.0, unixSec + 11644473600.0);
    return static_cast<uint64_t>(clamped * 10000000.0);
}

std::optional<D2xfBundleResult> encodeBundle(const std::vector<std::filesystem::path>& rootPaths) {
    struct Entry {
        std::string relPath;
        bool isDir = false;
        std::filesystem::path fsPath;
        uint64_t size = 0;
        uint64_t mtimeTicks = 0;
    };
    std::vector<Entry> entries;
    std::vector<CanonicalDigestItem> digestItems;
    uint64_t totalData = 0;

    auto walk = [&](auto& self, const std::filesystem::path& p, const std::string& rel, int depth) -> void {
        if (depth > 16 || entries.size() >= MAX_ENTRIES) return;
        std::error_code ec;
        auto st = std::filesystem::symlink_status(p, ec);
        if (ec || std::filesystem::is_symlink(st)) return;
        if (!isSafeRelPath(rel)) return;

        auto ftime = std::filesystem::last_write_time(p, ec);
        double sec = 0.0;
        if (!ec) {
            auto sysTp = std::chrono::clock_cast<std::chrono::system_clock>(ftime);
            sec = std::chrono::duration<double>(sysTp.time_since_epoch()).count();
        }
        uint64_t ticks = unixToFiletimeTicks(sec);

        if (std::filesystem::is_directory(st)) {
            entries.push_back(Entry{rel, true, p, 0, ticks});
            digestItems.push_back(CanonicalDigestItem{true, rel, 0});
            std::vector<std::filesystem::path> children;
            for (const auto& de : std::filesystem::directory_iterator(p, ec)) {
                std::string fn = de.path().filename().string();
                if (!fn.empty() && fn[0] != '.') children.push_back(de.path());
            }
            std::sort(children.begin(), children.end());
            for (const auto& c : children) self(self, c, rel + "/" + c.filename().string(), depth + 1);
        } else if (std::filesystem::is_regular_file(st)) {
            uint64_t sz = std::filesystem::file_size(p, ec);
            if (ec || totalData + sz > MAX_TOTAL_BYTES) return;
            totalData += sz;
            entries.push_back(Entry{rel, false, p, sz, ticks});
            digestItems.push_back(CanonicalDigestItem{false, rel, sz});
        }
    };

    for (const auto& r : rootPaths) {
        std::string name = r.filename().string();
        if (!name.empty()) walk(walk, r, name, 0);
    }
    if (entries.empty()) return std::nullopt;

    std::vector<uint8_t> out;
    out.reserve(static_cast<size_t>(std::min<uint64_t>(totalData + 4096, 32ULL * 1024ULL * 1024ULL)));
    appendLE32(out, WireMagic::D2XF);
    appendLE32(out, 1);
    appendLE32(out, static_cast<uint32_t>(entries.size()));
    appendLE32(out, 0);

    for (const auto& e : entries) {
        std::vector<uint8_t> fileBytes;
        if (!e.isDir) {
            std::ifstream ifs(e.fsPath, std::ios::binary);
            if (!ifs) return std::nullopt;
            fileBytes.assign(std::istreambuf_iterator<char>(ifs), std::istreambuf_iterator<char>());
        }
        out.push_back(e.isDir ? 1 : 0);
        out.push_back(0);
        appendLE16(out, static_cast<uint16_t>(e.relPath.size()));
        appendLE64(out, e.mtimeTicks);
        appendLE64(out, static_cast<uint64_t>(fileBytes.size()));
        out.insert(out.end(), e.relPath.begin(), e.relPath.end());
        if (!fileBytes.empty()) out.insert(out.end(), fileBytes.begin(), fileBytes.end());
        appendLE32(out, WireMagic::ENDF);
    }

    std::string h = computeCanonicalFilesHash(std::move(digestItems));
    return D2xfBundleResult{std::move(out), totalData, static_cast<int>(entries.size()), h};
}

std::optional<StagedFilesResult> decodeAndStage(const uint8_t* data, size_t len) {
    if (len < 16) return std::nullopt;
    uint32_t m = readLE32(data);
    uint32_t v = readLE32(data + 4);
    uint32_t count = readLE32(data + 8);
    if (m != WireMagic::D2XF || v != 1 || count == 0 || count > MAX_ENTRIES) return std::nullopt;

    const char* home = std::getenv("HOME");
    std::filesystem::path base = home ? std::filesystem::path(home) : std::filesystem::temp_directory_path();
    std::filesystem::path stageBase = base / ".cache/Desk2XRHost/clip-stage";
    std::filesystem::path stageRoot = stageBase / ConfigStore::randomHex(8);
    std::error_code ec;
    std::filesystem::create_directories(stageRoot, ec);

    size_t offset = 16;
    std::vector<std::string> topNames;
    std::vector<CanonicalDigestItem> digestItems;
    uint64_t totalBytes = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (offset + 20 > len) return std::nullopt;
        uint8_t typ = data[offset];
        uint16_t pathLen = readLE16(data + offset + 2);
        uint64_t dataLen = readLE64(data + offset + 12);
        offset += 20;
        if (pathLen == 0 || dataLen > MAX_TOTAL_BYTES || offset + pathLen + dataLen + 4 > len) return std::nullopt;

        std::string rel(reinterpret_cast<const char*>(data + offset), pathLen);
        offset += pathLen;
        if (!isSafeRelPath(rel)) return std::nullopt;

        const uint8_t* payload = data + offset;
        offset += static_cast<size_t>(dataLen);
        if (readLE32(data + offset) != WireMagic::ENDF) return std::nullopt;
        offset += 4;

        std::filesystem::path dest = stageRoot / rel;
        if (typ == 1) {
            std::filesystem::create_directories(dest, ec);
            digestItems.push_back(CanonicalDigestItem{true, rel, dataLen});
        } else {
            std::filesystem::create_directories(dest.parent_path(), ec);
            std::ofstream ofs(dest, std::ios::binary | std::ios::trunc);
            if (!ofs) return std::nullopt;
            if (dataLen > 0) ofs.write(reinterpret_cast<const char*>(payload), static_cast<std::streamsize>(dataLen));
            totalBytes += dataLen;
            digestItems.push_back(CanonicalDigestItem{false, rel, dataLen});
        }

        std::string top = rel.substr(0, rel.find('/'));
        if (std::find(topNames.begin(), topNames.end(), top) == topNames.end()) {
            topNames.push_back(top);
        }
    }

    pruneOldStageDirs(stageBase, 5);
    std::vector<std::filesystem::path> out;
    for (const auto& t : topNames) out.push_back(stageRoot / t);
    std::string hash = computeCanonicalFilesHash(std::move(digestItems));
    return StagedFilesResult{std::move(out), std::move(hash), totalBytes, static_cast<int>(count)};
}

} // namespace D2xfWire

namespace {

bool isWaylandSession() {
    const char* wl = std::getenv("WAYLAND_DISPLAY");
    return wl && *wl;
}

// Direct fork/execvp without /bin/sh overhead
std::vector<uint8_t> execReadBytes(const std::vector<std::string>& args, int* exitCodeOut = nullptr, size_t maxBytes = 24ULL * 1024 * 1024) {
    if (args.empty()) {
        if (exitCodeOut) *exitCodeOut = -1;
        return {};
    }
    int pipefd[2]{-1, -1};
    if (::pipe2(pipefd, O_CLOEXEC) != 0) {
        if (exitCodeOut) *exitCodeOut = -1;
        return {};
    }
    pid_t pid = ::fork();
    if (pid == 0) {
        ::close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > 2) ::close(devnull);
        }
        std::vector<char*> argv;
        argv.reserve(args.size() + 1);
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        ::execvp(argv[0], argv.data());
        _exit(127);
    }
    ::close(pipefd[1]);
    std::vector<uint8_t> out;
    if (pid > 0) {
        uint8_t buf[8192];
        while (out.size() < maxBytes) {
            ssize_t n = ::read(pipefd[0], buf, std::min(sizeof(buf), maxBytes - out.size()));
            if (n <= 0) {
                if (n < 0 && errno == EINTR) continue;
                break;
            }
            out.insert(out.end(), buf, buf + n);
        }
        int status = 0;
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
        if (exitCodeOut) *exitCodeOut = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    } else if (exitCodeOut) {
        *exitCodeOut = -1;
    }
    ::close(pipefd[0]);
    return out;
}

bool execWriteBytes(const std::vector<std::string>& args, const uint8_t* data, size_t len) {
    if (args.empty()) return false;
    int pipefd[2]{-1, -1};
    if (::pipe2(pipefd, O_CLOEXEC) != 0) return false;
    pid_t pid = ::fork();
    if (pid == 0) {
        ::close(pipefd[1]);
        dup2(pipefd[0], STDIN_FILENO);
        int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            // Note: wl-copy forks a background owner; redirecting stdout/stderr prevents hanging
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > 2) ::close(devnull);
        }
        std::vector<char*> argv;
        argv.reserve(args.size() + 1);
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        ::execvp(argv[0], argv.data());
        _exit(127);
    }
    ::close(pipefd[0]);
    if (pid < 0) {
        ::close(pipefd[1]);
        return false;
    }
    size_t written = 0;
    while (written < len) {
        ssize_t n = ::write(pipefd[1], data + written, len - written);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            break;
        }
        written += static_cast<size_t>(n);
    }
    ::close(pipefd[1]);
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return (written == len) && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

std::string urlDecodePath(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            char hex[3] = {s[i + 1], s[i + 2], 0};
            out.push_back(static_cast<char>(std::strtol(hex, nullptr, 16)));
            i += 2;
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

bool hasFileClipboardMime(const std::string& types) {
    return types.find("x-special/gnome-copied-files") != std::string::npos ||
           types.find("text/uri-list") != std::string::npos ||
           types.find("application/vnd.portal.files") != std::string::npos ||
           types.find("application/vnd.portal.filetransfer") != std::string::npos;
}

std::vector<std::filesystem::path> parseFileUriList(const std::string& text) {
    std::vector<std::filesystem::path> out;
    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (line.rfind("file://", 0) == 0) {
            std::string p = urlDecodePath(line.substr(7));
            if (!p.empty() && std::filesystem::exists(p)) out.emplace_back(p);
        }
    }
    return out;
}

bool matchesLocalFilePathsText(const std::string& text, const std::vector<std::filesystem::path>& cachedPaths) {
    if (cachedPaths.empty() || text.empty()) return false;
    std::vector<std::string> lines;
    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        size_t start = 0;
        while (start < line.size() && (line[start] == ' ' || line[start] == '\t')) ++start;
        if (start > 0) line.erase(0, start);
        if (!line.empty()) lines.push_back(line);
    }
    if (lines.size() != cachedPaths.size()) return false;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::error_code ec;
        if (!std::filesystem::exists(cachedPaths[i], ec) || ec) return false;
        std::string normLine = lines[i];
        if (normLine.rfind("file://", 0) == 0) {
            normLine = urlDecodePath(normLine.substr(7));
        }
        if (normLine != cachedPaths[i].string()) return false;
    }
    return true;
}

std::vector<uint8_t> readClipTypes(int* rcOut) {
    if (MutterDisplayManager::shared().hasNativeClipboard()) {
        auto mimes = MutterDisplayManager::shared().currentMutterMimeTypes();
        std::string joined;
        for (const auto& m : mimes) {
            if (!joined.empty()) joined.push_back('\n');
            joined += m;
        }
        if (rcOut) *rcOut = 0;
        return std::vector<uint8_t>(joined.begin(), joined.end());
    }
    if (isWaylandSession()) {
        if (rcOut) *rcOut = -1;
        return {};
    }
    return execReadBytes({"xclip", "-selection", "clipboard", "-t", "TARGETS", "-o"}, rcOut, 65536);
}

std::vector<uint8_t> readClipType(const std::string& mime, bool noNewline, int* rcOut) {
    if (MutterDisplayManager::shared().hasNativeClipboard()) {
        std::string chosen = mime;
        if (chosen.empty()) {
            auto mimes = MutterDisplayManager::shared().currentMutterMimeTypes();
            static const char* kTextPrefs[] = {
                "text/plain;charset=utf-8",
                "text/plain; charset=utf-8",
                "text/plain",
                "UTF8_STRING",
                "STRING",
                "TEXT"
            };
            for (const char* pref : kTextPrefs) {
                if (std::find(mimes.begin(), mimes.end(), pref) != mimes.end()) {
                    chosen = pref;
                    break;
                }
            }
            if (chosen.empty()) chosen = "text/plain;charset=utf-8";
        }
        auto res = MutterDisplayManager::shared().readMutterClipboard(chosen);
        if (res) {
            if (rcOut) *rcOut = 0;
            return std::move(*res);
        }
        if (rcOut) *rcOut = -1;
        return {};
    }
    if (isWaylandSession()) {
        if (mime.empty()) {
            return noNewline ? execReadBytes({"wl-paste", "--no-newline"}, rcOut)
                             : execReadBytes({"wl-paste"}, rcOut);
        }
        return noNewline ? execReadBytes({"wl-paste", "--no-newline", "--type", mime}, rcOut)
                         : execReadBytes({"wl-paste", "--type", mime}, rcOut);
    }
    if (mime.empty()) {
        return execReadBytes({"xclip", "-selection", "clipboard", "-o"}, rcOut);
    }
    return execReadBytes({"xclip", "-selection", "clipboard", "-t", mime, "-o"}, rcOut);
}

bool writeClipType(const std::string& mime, const uint8_t* data, size_t len) {
    if (MutterDisplayManager::shared().hasNativeClipboard()) {
        std::vector<std::string> mimes;
        if (mime.rfind("text/plain", 0) == 0) {
            mimes = {"text/plain;charset=utf-8", "text/plain", "UTF8_STRING"};
        } else {
            mimes = {mime};
        }
        std::vector<uint8_t> buf(data, data + len);
        return MutterDisplayManager::shared().setMutterClipboard(mimes, std::move(buf));
    }
    if (isWaylandSession()) {
        return execWriteBytes({"wl-copy", "--type", mime}, data, len);
    }
    return execWriteBytes({"xclip", "-selection", "clipboard", "-t", mime, "-i"}, data, len);
}

} // namespace

ClipboardSyncManager& ClipboardSyncManager::shared() {
    static ClipboardSyncManager inst;
    return inst;
}

void ClipboardSyncManager::setHasActiveClientsCallback(std::function<bool()> fn) {
    std::lock_guard<std::mutex> lk(mu_);
    hasActiveClients_ = std::move(fn);
}

void ClipboardSyncManager::setOnChangedCallback(std::function<void(const std::string&, const std::string&)> fn) {
    std::lock_guard<std::mutex> lk(mu_);
    onChanged_ = std::move(fn);
}

void ClipboardSyncManager::notifySelectionChanged() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        dirty_ = true;
    }
    wakeCv_.notify_one();
}

void ClipboardSyncManager::onMutterSelectionChanged(const std::vector<std::string>& mimes) {
    if (mimes.empty()) return;
    notifySelectionChanged();
}

std::string ClipboardSyncManager::shortSha256(const std::string& prefix, const uint8_t* data, size_t len) {
    uint8_t digest[32]{};
    unsigned int outLen = 0;
    EVP_MD_CTX* md = EVP_MD_CTX_new();
    if (md) {
        EVP_DigestInit_ex(md, EVP_sha256(), nullptr);
        EVP_DigestUpdate(md, prefix.data(), prefix.size());
        if (len > 0 && data) EVP_DigestUpdate(md, data, len);
        EVP_DigestFinal_ex(md, digest, &outLen);
        EVP_MD_CTX_free(md);
    }
    std::string out;
    for (int i = 0; i < 8; ++i) {
        char buf[3];
        std::snprintf(buf, sizeof(buf), "%02x", digest[i]);
        out += buf;
    }
    return out;
}

void ClipboardSyncManager::start() {
    if (running_.exchange(true)) return;
    thread_ = std::thread(&ClipboardSyncManager::pollLoop, this);
}

void ClipboardSyncManager::stop() {
    if (!running_.exchange(false)) return;
    wakeCv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

ClipboardSnapshot ClipboardSyncManager::snapshot() {
    std::lock_guard<std::mutex> lk(mu_);
    return ClipboardSnapshot{seq_, kind_, hash_, filesBytes_, filesCount_};
}

void ClipboardSyncManager::checkClipboardOnce() {
    const bool nativeClip = MutterDisplayManager::shared().hasNativeClipboard();
    if (nativeClip) {
        if (MutterDisplayManager::shared().isMutterClipboardOwner()) return;
    } else {
        uint64_t nowUs = monotonicUs();
        std::lock_guard<std::mutex> lk(mu_);
        if (nowUs < suppressUntilUs_) {
            dirty_ = true;
            return;
        }
    }

    std::string notifyKind, notifyHash;
    std::function<void(const std::string&, const std::string&)> cb;

    if (auto fb = readCurrentFilesBundle()) {
        std::lock_guard<std::mutex> lk(mu_);
        if (fb->hash != hash_) {
            seq_ += 1;
            kind_ = "files";
            hash_ = fb->hash;
            filesBytes_ = fb->totalBytes;
            filesCount_ = fb->count;
            notifyKind = kind_;
            notifyHash = hash_;
            cb = onChanged_;
        }
    } else if (auto p = readCurrentPayload(); p && !p->bytes.empty()) {
        std::lock_guard<std::mutex> lk(mu_);
        if (p->hash != hash_) {
            seq_ += 1;
            kind_ = p->kind;
            hash_ = p->hash;
            filesBytes_ = 0;
            filesCount_ = 0;
            lastLocalFilePaths_.clear();
            lastLocalFilesHash_.clear();
            notifyKind = kind_;
            notifyHash = hash_;
            cb = onChanged_;
        }
    }

    if (cb && !notifyHash.empty()) {
        cb(notifyKind, notifyHash);
    }
}

void ClipboardSyncManager::pollLoop() {
    while (running_.load()) {
        bool shouldCheck = false;
        const bool nativeOrWayland = MutterDisplayManager::shared().hasNativeClipboard() || isWaylandSession();
        {
            std::unique_lock<std::mutex> lk(mu_);
            if (nativeOrWayland) {
                // Windowless event-driven wait on Wayland/Mutter: never spawn wl-paste on a timer
                wakeCv_.wait_for(lk, std::chrono::seconds(30), [this]() {
                    return !running_.load() || dirty_;
                });
            } else {
                const bool hasClients = hasActiveClients_ && hasActiveClients_();
                if (hasClients) {
                    wakeCv_.wait_for(lk, std::chrono::milliseconds(2000), [this]() {
                        return !running_.load() || dirty_;
                    });
                } else {
                    wakeCv_.wait_for(lk, std::chrono::seconds(30), [this]() {
                        return !running_.load() || dirty_;
                    });
                }
            }
            if (!running_.load()) break;
            if (dirty_) {
                dirty_ = false;
                shouldCheck = true;
            } else if (!nativeOrWayland && hasActiveClients_ && hasActiveClients_()) {
                shouldCheck = true;
            }
        }
        if (shouldCheck) {
            checkClipboardOnce();
        }
    }
}

std::optional<D2xfBundleResult> ClipboardSyncManager::readCurrentFilesBundle() {
    for (int pass = 0; pass < 2; ++pass) {
        int rc = 0;
        auto typesRaw = readClipTypes(&rc);
        if (rc != 0 || typesRaw.empty()) return std::nullopt;
        std::string types(typesRaw.begin(), typesRaw.end());
        if (!hasFileClipboardMime(types)) {
            std::vector<std::filesystem::path> cachedPaths;
            {
                std::lock_guard<std::mutex> lk(mu_);
                if (kind_ == "files" && !lastLocalFilePaths_.empty()) {
                    cachedPaths = lastLocalFilePaths_;
                }
            }
            if (!cachedPaths.empty() &&
                (types.find("text/plain") != std::string::npos || types.find("UTF8_STRING") != std::string::npos)) {
                auto txtRaw = readClipType("", true, &rc);
                if (rc == 0 && !txtRaw.empty()) {
                    std::string txtStr(txtRaw.begin(), txtRaw.end());
                    if (matchesLocalFilePathsText(txtStr, cachedPaths)) {
                        return D2xfWire::encodeBundle(cachedPaths);
                    }
                }
            }
            return std::nullopt;
        }

        std::vector<std::string> candidates;
        if (types.find("x-special/gnome-copied-files") != std::string::npos) {
            candidates.emplace_back("x-special/gnome-copied-files");
        }
        if (types.find("text/uri-list") != std::string::npos) {
            candidates.emplace_back("text/uri-list");
        }
        for (const auto& chosenMime : candidates) {
            auto urisRaw = readClipType(chosenMime, true, &rc);
            if (rc != 0 || urisRaw.empty()) continue;
            auto paths = parseFileUriList(std::string(urisRaw.begin(), urisRaw.end()));
            if (!paths.empty()) {
                auto bundle = D2xfWire::encodeBundle(paths);
                if (bundle) {
                    std::lock_guard<std::mutex> lk(mu_);
                    lastLocalFilePaths_ = std::move(paths);
                    lastLocalFilesHash_ = bundle->hash;
                }
                return bundle;
            }
        }
        if (pass == 0) {
            usleep(45000);
        }
    }
    return std::nullopt;
}

bool ClipboardSyncManager::writeFilesBundle(const uint8_t* data, size_t len, bool doPaste) {
    auto staged = D2xfWire::decodeAndStage(data, len);
    if (!staged || staged->topPaths.empty()) return false;

    std::string gnomePayload = "copy";
    std::string uriListPayload;
    for (size_t i = 0; i < staged->topPaths.size(); ++i) {
        const std::string absPath = staged->topPaths[i].string();
        const std::string fileUri = "file://" + D2xfWire::urlEncodePath(absPath);
        gnomePayload += "\n" + fileUri;
        uriListPayload += fileUri + "\r\n";
    }

    bool ok = false;
    if (MutterDisplayManager::shared().hasNativeClipboard()) {
        std::vector<uint8_t> gnomeBytes(gnomePayload.begin(), gnomePayload.end());
        std::vector<uint8_t> uriBytes(uriListPayload.begin(), uriListPayload.end());
        ok = MutterDisplayManager::shared().setMutterClipboardMulti({
            {"x-special/gnome-copied-files", std::move(gnomeBytes)},
            {"text/uri-list", std::move(uriBytes)},
        });
    } else {
        ok = writeClipType("x-special/gnome-copied-files", reinterpret_cast<const uint8_t*>(gnomePayload.data()), gnomePayload.size());
    }
    if (ok) {
        std::lock_guard<std::mutex> lk(mu_);
        suppressUntilUs_ = monotonicUs() + 1500000ULL;
        kind_ = "files";
        hash_ = staged->hash;
        filesBytes_ = staged->totalBytes;
        filesCount_ = staged->count;
        lastLocalFilePaths_.clear();
        lastLocalFilesHash_.clear();
    }
    if (ok && doPaste) {
        usleep(40000);
        MutterDisplayManager::shared().executeDeckAction(ProtoV2::ACT_PASTE);
    }
    return ok;
}

std::optional<ClipboardSyncManager::Payload> ClipboardSyncManager::readCurrentPayload() {
    int rc = 0;
    auto typesRaw = readClipTypes(&rc);
    if (rc != 0 || typesRaw.empty()) return std::nullopt;
    std::string types(typesRaw.begin(), typesRaw.end());
    if (hasFileClipboardMime(types)) return std::nullopt;
    if (types.find("image/png") != std::string::npos) {
        auto png = readClipType("image/png", false, &rc);
        if (rc == 0 && !png.empty()) {
            std::string h = shortSha256("I:", png.data(), png.size());
            return Payload{"image/png", std::move(png), h, "image"};
        }
    }
    if (types.find("text/plain") != std::string::npos || types.find("UTF8_STRING") != std::string::npos) {
        auto txt = readClipType("", true, &rc);
        if (rc == 0 && !txt.empty()) {
            std::string h = shortSha256("T:", txt.data(), txt.size());
            return Payload{"text/plain; charset=utf-8", std::move(txt), h, "text"};
        }
    }
    return std::nullopt;
}

std::string ClipboardSyncManager::readUtf8Text() {
    int rc = 0;
    auto typesRaw = readClipTypes(&rc);
    if (rc == 0 && !typesRaw.empty() && hasFileClipboardMime(std::string(typesRaw.begin(), typesRaw.end()))) {
        return "";
    }
    auto txt = readClipType("", true, &rc);
    if (rc != 0 || txt.empty()) return "";
    return std::string(txt.begin(), txt.end());
}

bool ClipboardSyncManager::writeUtf8Text(const std::string& text, bool doPaste) {
    bool ok = writeClipType("text/plain;charset=utf-8", reinterpret_cast<const uint8_t*>(text.data()), text.size());
    if (ok) {
        std::lock_guard<std::mutex> lk(mu_);
        suppressUntilUs_ = monotonicUs() + 1500000ULL;
        kind_ = "text";
        hash_ = shortSha256("T:", reinterpret_cast<const uint8_t*>(text.data()), text.size());
        filesBytes_ = 0;
        filesCount_ = 0;
        lastLocalFilePaths_.clear();
        lastLocalFilesHash_.clear();
    }
    if (ok && doPaste) {
        usleep(40000);
        MutterDisplayManager::shared().executeDeckAction(ProtoV2::ACT_PASTE);
    }
    return ok;
}

bool ClipboardSyncManager::writePng(const std::vector<uint8_t>& pngData, bool doPaste) {
    if (pngData.size() < 8) return false;
    bool ok = writeClipType("image/png", pngData.data(), pngData.size());
    if (ok) {
        std::lock_guard<std::mutex> lk(mu_);
        suppressUntilUs_ = monotonicUs() + 1500000ULL;
        kind_ = "image";
        hash_ = shortSha256("I:", pngData.data(), pngData.size());
        filesBytes_ = 0;
        filesCount_ = 0;
        lastLocalFilePaths_.clear();
        lastLocalFilesHash_.clear();
    }
    if (ok && doPaste) {
        usleep(40000);
        MutterDisplayManager::shared().executeDeckAction(ProtoV2::ACT_PASTE);
    }
    return ok;
}

} // namespace d2x
