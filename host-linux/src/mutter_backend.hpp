#pragma once
#include "config.hpp"
#include "wire_protocol.hpp"
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <sys/types.h>
#include <unordered_map>
#include <vector>

namespace d2x {

struct LinuxMonitorInfo {
    std::string id;          // e.g. "display_0" or "vdisplay_1"
    std::string connector;   // e.g. "Virtual-1" or "Meta-0"
    std::string name;
    std::string device;
    std::string streamPath;
    int x = 0;
    int y = 0;
    int width = 1920;        // physical pixel width
    int height = 1080;       // physical pixel height
    int pixelWidth = 1920;
    int pixelHeight = 1080;
    int refreshHz = 60;
    int dpiPercent = 100;
    bool isPrimary = false;
    bool isVirtual = false;
    bool isActive = true;
};

struct RawFrame {
    int width = 0;
    int height = 0;
    int stride = 0;
    bool isRgbOrder = false;
    uint64_t timestampUs = 0;
    std::vector<uint8_t> pixels;
};

using FrameCallback = std::function<void(const RawFrame&)>;

struct PipeWireCaptureStream;

class MutterDisplayManager {
public:
    static MutterDisplayManager& shared();

    bool init();
    void shutdown();

    bool isAvailable() const { return initialized_.load(); }
    bool isVddAvailable() const { return initialized_.load(); }
    bool hasNativeClipboard() const { return initialized_.load() && clipboardEnabled_.load(); }
    bool isArOnlyMode() const;
    bool isBlackoutEnabled() const;
    bool isScreenLocked() const;
    bool lockWorkstation();

    std::vector<std::string> currentMutterMimeTypes() const;
    bool isMutterClipboardOwner() const;
    std::optional<std::vector<uint8_t>> readMutterClipboard(const std::string& mime, size_t maxBytes = 24ULL * 1024 * 1024);
    bool setMutterClipboard(const std::vector<std::string>& mimes, std::vector<uint8_t> data);
    bool setMutterClipboardMulti(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& entries);
    void handleSelectionTransfer(const std::string& mime, uint32_t serial);
    void updateRemoteClipboardMimes(const std::vector<std::string>& mimes, bool isOwner = false);

    std::vector<LinuxMonitorInfo> enumerateMonitors();
    std::optional<LinuxMonitorInfo> resolveDisplay(const std::string& id);

    std::string sourcesJson();
    std::string stateJson(const std::string& extraId = "");

    uint64_t subscribeMonitorFrames(const std::string& monitorId, FrameCallback cb, int* outW = nullptr, int* outH = nullptr);
    void unsubscribeMonitorFrames(const std::string& monitorId, uint64_t subId);

    std::vector<uint8_t> captureThumbnailJpeg(const std::string& monitorId, int maxW);

    std::pair<std::string, std::string> addVirtualMonitor(int width, int height, int hz, int dpi = 0);
    bool removeVirtualMonitor(const std::string& id);
    void setVirtualCount(int count, int width, int height, int hz, int dpi = 0);
    bool updateVirtualResolution(const std::string& id, int width, int height, int hz);
    bool setDpi(const std::string& id, int dpi);

    struct AdaptResult {
        bool ok = false;
        int w = 0;
        int h = 0;
        int hz = 60;
        bool changed = false;
    };
    AdaptResult adaptAspect(const std::string& id, int ratioMilli, int areaKpix);

    bool setLayout(const std::vector<LayoutEntry>& entries);
    std::pair<bool, std::string> setBlackout(bool enabled);
    std::pair<bool, std::string> setArOnlyMode(bool arOnly, int virtualCount, int width, int height, int hz, int dpi);
    void restoreOnExit();
    void handleSessionClosed();
    void handleScreenCastStreamClosed(const std::string& streamPath);
    void handlePointerMotionAsyncError(
        const std::string& monitorId,
        const std::string& streamPath,
        double scale,
        bool usedLogical,
        const std::string& errMsg
    );

    bool probePointerMotionSync(const std::string& monitorId, float normX, float normY, std::string* errOut = nullptr);
    void injectMouseMove(const std::string& monitorId, float normX, float normY);
    void injectMouseButton(const std::string& monitorId, int16_t button, bool isDown, float normX, float normY);
    void injectMouseRelative(int16_t btnAndWheel, float dxF, float dyF);
    void injectWheel(const std::string& monitorId, int32_t delta, bool horizontal, float normX, float normY);
    void injectTouch(uint64_t sessionId, const std::string& monitorId, uint16_t cmd, int16_t rawParam, float normX, float normY);
    void cancelTouchSession(uint64_t sessionId);
    void injectKeyVk(uint16_t winVk, bool isDown, uint16_t rawScanCode = 0);
    void injectUnicodeUnit(uint16_t utf16Unit);
    void applyDeckState(uint8_t latchedMods, uint8_t lockedMods);
    void executeDeckAction(uint8_t actionId);
    void releaseAllInputs();

    static int mapWindowsVkToEvdev(uint16_t vk, uint16_t rawScanCode = 0);
    static double pickBestSupportedScale(int dpiPercent, const std::vector<double>& supported);

private:
    MutterDisplayManager() = default;
    void ensureEnvVars();
    bool initLocked();
    std::vector<std::string> listMetaConnectorsLocked();
    bool applyMutterLayoutLocked(bool forcePhysicalPrimary = false);
    uint32_t currentSerialLocked();
    void waitForSerialAdvanceLocked(uint32_t oldSerial, int timeoutMs = 1500);
    void waitForConnectorGoneLocked(const std::string& conn, int timeoutMs = 2000);
    void stopVirtualStreamLocked(const std::shared_ptr<PipeWireCaptureStream>& pw, const std::string& metaConn);
    bool isStreamObjectAliveLocked(const std::string& streamPath) const;
    void refreshPhysicalStreamsLocked();
    std::shared_ptr<PipeWireCaptureStream> ensureMonitorStreamLocked(const LinuxMonitorInfo& mon);
    std::shared_ptr<PipeWireCaptureStream> createVirtualStreamLocked(const std::string& name, int width, int height, int hz, std::string* outMetaConn);
    void releaseDeckLatchedIfAny();
    void stopBlackoutOverlayLocked();

    struct InputTargetCache {
        std::string streamPath;
        int width = 0;
        int height = 0;
        double scale = 1.0;
        bool useLogicalCoords = false;
        bool calibrated = false;
        uint64_t tsUs = 0;
    };
    InputTargetCache getOrRefreshInputTarget(const std::string& monitorId);
    std::pair<double, double> mapNormToStreamCoords(const InputTargetCache& tgt, float normX, float normY);

    std::atomic<bool> initialized_{false};
    std::atomic<bool> shuttingDown_{false};
    std::atomic<bool> clipboardEnabled_{false};
    std::atomic<uint64_t> lastStreamRecoverUs_{0};
    mutable std::mutex clipMu_;
    bool sessionIsOwner_ = false;
    std::vector<std::string> remoteClipMimes_;
    std::vector<std::string> ownedClipMimes_;
    std::unordered_map<std::string, std::vector<uint8_t>> ownedClipByMime_;
    mutable std::mutex mu_;
    void* dbusConn_ = nullptr; // GDBusConnection*
    std::string rdSessionPath_;
    std::string scSessionPath_;
    std::string rdSessionId_;
    bool supportsTouch_ = false;
    uint32_t layoutMode_ = 2;

    bool arOnlyMode_ = false;
    bool blackoutEnabled_ = false;
    int savedBrightness_ = -1;
    std::vector<pid_t> blackoutPids_;
    int virtualCountBeforeAr_ = 0;

    struct VirtualDisplaySlot {
        std::string id;            // "vdisplay_1" .. "vdisplay_4"
        std::string name;          // "Desk2XR Virtual 1"
        std::string metaConnector; // "Meta-0", "Meta-1", ...
        int slotIndex = 1;
        int width = 1920;
        int height = 1080;
        int hz = 60;
        int dpiPercent = 100;
        int x = 0;
        int y = 0;
        bool hasCustomPos = false;
        std::shared_ptr<PipeWireCaptureStream> stream;
    };
    std::vector<VirtualDisplaySlot> virtualSlots_;
    struct SavedPhysMode {
        std::string modeId;
        int width = 1920;
        int height = 1080;
        int hz = 60;
        double scale = 1.0;
    };
    std::unordered_map<std::string, SavedPhysMode> savedPhysModes_;
    std::vector<std::string> physOrder_;
    std::unordered_map<std::string, std::shared_ptr<PipeWireCaptureStream>> physStreams_;

    std::mutex inputMu_;
    std::unordered_map<std::string, InputTargetCache> inputCache_;
    void invalidateInputCache();
    bool leftDown_ = false;
    bool rightDown_ = false;
    bool middleDown_ = false;
    uint8_t relBtnMask_ = 0;
    bool touchFallbackActive_ = false;
    std::unordered_map<uint64_t, uint32_t> activeTouchSlots_; // (sessionId << 8 | clientSlot) -> mutterSlot
    uint32_t nextTouchSlot_ = 0;
    std::vector<int> heldKeycodes_;
    uint8_t deckLatchedMods_ = 0;
    uint8_t deckLockedMods_ = 0;
};

} // namespace d2x
