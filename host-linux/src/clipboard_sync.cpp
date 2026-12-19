#include "clipboard_sync.hpp"
#include "config.hpp"
#include "mutter_backend.hpp"
#include <openssl/evp.h>
#include <openssl/sha.h>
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
    uint64_t totalData = 0;
    std::string manifestSig;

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
            manifestSig += "D:" + rel + "|";
            std::vector<std::filesystem::path> children;
            for (const auto& de : std::filesystem::directory_iterator(p, ec)) {
                std::string fn = de.path().filename().string();
                if (!fn.empty() && fn[0] != '.') children.push_back(de.path());
            }
            std::sort(children.begin(), children.end());
            for (const auto& c : children) {
                self(self, c, rel + "/" + c.filename().string(), depth + 1);
            }
        } else if (std::filesystem::is_regular_file(st)) {
            uint64_t sz = std::filesystem::file_size(p, ec);
            if (ec || totalData + sz > MAX_TOTAL_BYTES) return;
            totalData += sz;
            entries.push_back(Entry{rel, false, p, sz, ticks});
            manifestSig += "F:" + rel + ":" + std::to_string(sz) + ":" + std::to_string(ticks) + "|";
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

    uint8_t digest[32]{};
    std::string fullSig = "F:" + manifestSig;
    SHA256(reinterpret_cast<const uint8_t*>(fullSig.data()), fullSig.size(), digest);
    std::string h;
    for (int i = 0; i < 8; ++i) {
        char buf[3];
        std::snprintf(buf, sizeof(buf), "%02x", digest[i]);
        h += buf;
    }
    return D2xfBundleResult{std::move(out), totalData, static_cast<int>(entries.size()), h};
}

std::optional<std::vector<std::filesystem::path>> decodeAndStage(const uint8_t* data, size_t len) {
    if (len < 16) return std::nullopt;
    uint32_t m = readLE32(data);
    uint32_t v = readLE32(data + 4);
    uint32_t count = readLE32(data + 8);
    if (m != WireMagic::D2XF || v != 1 || count == 0 || count > MAX_ENTRIES) return std::nullopt;

    const char* home = std::getenv("HOME");
    std::filesystem::path base = home ? std::filesystem::path(home) : std::filesystem::temp_directory_path();
    std::filesystem::path stageRoot = base / ".cache/Desk2XRHost/clip-stage" / ConfigStore::randomHex(8);
    std::error_code ec;
    std::filesystem::create_directories(stageRoot, ec);

    size_t offset = 16;
    std::vector<std::string> topNames;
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
        } else {
            std::filesystem::create_directories(dest.parent_path(), ec);
            std::ofstream ofs(dest, std::ios::binary | std::ios::trunc);
            if (!ofs) return std::nullopt;
            if (dataLen > 0) ofs.write(reinterpret_cast<const char*>(payload), static_cast<std::streamsize>(dataLen));
        }

        std::string top = rel.substr(0, rel.find('/'));
        if (std::find(topNames.begin(), topNames.end(), top) == topNames.end()) {
            topNames.push_back(top);
        }
    }

    std::vector<std::filesystem::path> out;
    for (const auto& t : topNames) out.push_back(stageRoot / t);
    return out;
}

} // namespace D2xfWire

namespace {
std::vector<uint8_t> readCmdBytes(const char* cmd, int* exitCodeOut = nullptr) {
    FILE* pipe = ::popen(cmd, "r");
    if (!pipe) {
        if (exitCodeOut) *exitCodeOut = -1;
        return {};
    }
    std::vector<uint8_t> out;
    uint8_t buf[4096];
    while (size_t n = std::fread(buf, 1, sizeof(buf), pipe)) {
        out.insert(out.end(), buf, buf + n);
    }
    int status = ::pclose(pipe);
    if (exitCodeOut) *exitCodeOut = status;
    return out;
}

bool writeCmdBytes(const char* cmd, const uint8_t* data, size_t len) {
    FILE* pipe = ::popen(cmd, "w");
    if (!pipe) return false;
    size_t written = 0;
    while (written < len) {
        size_t n = std::fwrite(data + written, 1, len - written, pipe);
        if (n == 0) break;
        written += n;
    }
    int rc = ::pclose(pipe);
    return (written == len) && (rc == 0);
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
} // namespace

ClipboardSyncManager& ClipboardSyncManager::shared() {
    static ClipboardSyncManager inst;
    return inst;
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
    if (thread_.joinable()) thread_.join();
}

ClipboardSnapshot ClipboardSyncManager::snapshot() {
    std::lock_guard<std::mutex> lk(mu_);
    return ClipboardSnapshot{seq_, kind_, hash_, filesBytes_, filesCount_};
}

void ClipboardSyncManager::pollLoop() {
    while (running_.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(450));
        if (!running_.load()) break;

        uint64_t nowUs = monotonicUs();
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (nowUs < suppressUntilUs_) continue;
        }

        if (auto fb = readCurrentFilesBundle()) {
            std::lock_guard<std::mutex> lk(mu_);
            if (fb->second != hash_) {
                seq_ += 1;
                kind_ = "files";
                hash_ = fb->second;
                filesBytes_ = fb->first.size();
                filesCount_ = 1;
            }
            continue;
        }

        if (auto p = readCurrentPayload(); p && !p->bytes.empty()) {
            std::lock_guard<std::mutex> lk(mu_);
            if (p->hash != hash_) {
                seq_ += 1;
                kind_ = p->kind;
                hash_ = p->hash;
                filesBytes_ = 0;
                filesCount_ = 0;
            }
        }
    }
}

std::optional<std::pair<std::vector<uint8_t>, std::string>> ClipboardSyncManager::readCurrentFilesBundle() {
    int rc = 0;
    auto typesRaw = readCmdBytes("wl-paste --list-types 2>/dev/null", &rc);
    std::string types(typesRaw.begin(), typesRaw.end());
    if (types.find("text/uri-list") == std::string::npos) return std::nullopt;
    auto urisRaw = readCmdBytes("wl-paste --no-newline --type text/uri-list 2>/dev/null", &rc);
    if (rc != 0 || urisRaw.empty()) return std::nullopt;
    auto paths = parseFileUriList(std::string(urisRaw.begin(), urisRaw.end()));
    if (paths.empty()) return std::nullopt;
    auto b = D2xfWire::encodeBundle(paths);
    if (!b) return std::nullopt;
    return std::make_pair(std::move(b->data), b->hash);
}

bool ClipboardSyncManager::writeFilesBundle(const uint8_t* data, size_t len, bool doPaste) {
    auto staged = D2xfWire::decodeAndStage(data, len);
    if (!staged || staged->empty()) return false;
    std::string uriList;
    for (const auto& p : *staged) {
        uriList += "file://" + p.string() + "\r\n";
    }
    bool ok = writeCmdBytes("wl-copy --type text/uri-list 2>/dev/null",
                            reinterpret_cast<const uint8_t*>(uriList.data()), uriList.size());
    if (ok) {
        std::lock_guard<std::mutex> lk(mu_);
        suppressUntilUs_ = monotonicUs() + 1500000ULL;
        kind_ = "files";
        hash_ = shortSha256("F:", data, len);
        filesCount_ = static_cast<int>(staged->size());
    }
    if (ok && doPaste) {
        usleep(40000);
        MutterDisplayManager::shared().executeDeckAction(ProtoV2::ACT_PASTE);
    }
    return ok;
}

std::optional<ClipboardSyncManager::Payload> ClipboardSyncManager::readCurrentPayload() {
    int rc = 0;
    auto typesRaw = readCmdBytes("wl-paste --list-types 2>/dev/null", &rc);
    std::string types(typesRaw.begin(), typesRaw.end());
    if (rc == 0 && !types.empty()) {
        if (types.find("image/png") != std::string::npos) {
            auto png = readCmdBytes("wl-paste --type image/png 2>/dev/null", &rc);
            if (rc == 0 && !png.empty()) {
                std::string h = shortSha256("I:", png.data(), png.size());
                return Payload{"image/png", std::move(png), h, "image"};
            }
        }
        if (types.find("text/plain") != std::string::npos || types.find("UTF8_STRING") != std::string::npos) {
            auto txt = readCmdBytes("wl-paste --no-newline 2>/dev/null", &rc);
            if (rc == 0 && !txt.empty()) {
                std::string h = shortSha256("T:", txt.data(), txt.size());
                return Payload{"text/plain; charset=utf-8", std::move(txt), h, "text"};
            }
        }
    }
    return std::nullopt;
}

std::string ClipboardSyncManager::readUtf8Text() {
    int rc = 0;
    auto txt = readCmdBytes("wl-paste --no-newline 2>/dev/null", &rc);
    if (rc != 0 || txt.empty()) return "";
    return std::string(txt.begin(), txt.end());
}

bool ClipboardSyncManager::writeUtf8Text(const std::string& text, bool doPaste) {
    bool ok = writeCmdBytes("wl-copy --type 'text/plain;charset=utf-8' 2>/dev/null",
                            reinterpret_cast<const uint8_t*>(text.data()), text.size());
    if (ok) {
        std::lock_guard<std::mutex> lk(mu_);
        suppressUntilUs_ = monotonicUs() + 1500000ULL;
        kind_ = "text";
        hash_ = shortSha256("T:", reinterpret_cast<const uint8_t*>(text.data()), text.size());
        filesBytes_ = 0;
        filesCount_ = 0;
    }
    if (ok && doPaste) {
        usleep(40000);
        MutterDisplayManager::shared().executeDeckAction(ProtoV2::ACT_PASTE);
    }
    return ok;
}

bool ClipboardSyncManager::writePng(const std::vector<uint8_t>& pngData, bool doPaste) {
    if (pngData.size() < 8) return false;
    bool ok = writeCmdBytes("wl-copy --type image/png 2>/dev/null", pngData.data(), pngData.size());
    if (ok) {
        std::lock_guard<std::mutex> lk(mu_);
        suppressUntilUs_ = monotonicUs() + 1500000ULL;
        kind_ = "image";
        hash_ = shortSha256("I:", pngData.data(), pngData.size());
        filesBytes_ = 0;
        filesCount_ = 0;
    }
    if (ok && doPaste) {
        usleep(40000);
        MutterDisplayManager::shared().executeDeckAction(ProtoV2::ACT_PASTE);
    }
    return ok;
}

} // namespace d2x
