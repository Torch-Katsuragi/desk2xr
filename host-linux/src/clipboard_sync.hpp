#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace d2x {

struct ClipboardSnapshot {
    uint64_t seq = 0;
    std::string kind; // "text", "image", "files"
    std::string hash;
    uint64_t filesBytes = 0;
    int filesCount = 0;
};

struct D2xfBundleResult {
    std::vector<uint8_t> data;
    uint64_t totalBytes = 0;
    int count = 0;
    std::string hash;
};

struct StagedFilesResult {
    std::vector<std::filesystem::path> topPaths;
    std::string hash;
    uint64_t totalBytes = 0;
    int count = 0;
};

namespace D2xfWire {
    bool isSafeRelPath(const std::string& rel);
    std::string urlEncodePath(const std::string& absPath);
    std::optional<D2xfBundleResult> encodeBundle(const std::vector<std::filesystem::path>& rootPaths);
    std::optional<StagedFilesResult> decodeAndStage(const uint8_t* data, size_t len);
}

class ClipboardSyncManager {
public:
    static ClipboardSyncManager& shared();

    void start();
    void stop();
    ClipboardSnapshot snapshot();

    void setHasActiveClientsCallback(std::function<bool()> fn);
    void setOnChangedCallback(std::function<void(const std::string& kind, const std::string& hash)> fn);
    void notifySelectionChanged();
    void onMutterSelectionChanged(const std::vector<std::string>& mimes);

    struct Payload {
        std::string mime;
        std::vector<uint8_t> bytes;
        std::string hash;
        std::string kind;
    };

    std::optional<Payload> readCurrentPayload();
    std::string readUtf8Text();
    bool writeUtf8Text(const std::string& text, bool doPaste);
    bool writePng(const std::vector<uint8_t>& pngData, bool doPaste);

    std::optional<D2xfBundleResult> readCurrentFilesBundle();
    bool writeFilesBundle(const uint8_t* data, size_t len, bool doPaste);

private:
    ClipboardSyncManager() = default;
    void pollLoop();
    void checkClipboardOnce();
    static std::string shortSha256(const std::string& prefix, const uint8_t* data, size_t len);

    std::mutex mu_;
    std::condition_variable wakeCv_;
    bool dirty_ = false;
    uint64_t seq_ = 0;
    std::string kind_;
    std::string hash_;
    uint64_t filesBytes_ = 0;
    int filesCount_ = 0;
    std::vector<std::filesystem::path> lastLocalFilePaths_;
    std::string lastLocalFilesHash_;
    uint64_t suppressUntilUs_ = 0;
    std::function<bool()> hasActiveClients_;
    std::function<void(const std::string&, const std::string&)> onChanged_;
    std::atomic<bool> running_{false};
    std::thread thread_;
};

} // namespace d2x
