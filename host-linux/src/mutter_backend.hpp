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
#include <unordered_map>
#include <vector>

namespace d2x {

struct LinuxMonitorInfo {
    std::string id;          // e.g. "display_0" or "vdisplay_100"
    std::string connector;   // e.g. "Virtual-1" or "Meta-100"
    std::string name;
    std::string device;
    std::string mappingId;
    int x = 0;
    int y = 0;
    int width = 1920;        // logical UI width
    int height = 1080;       // logical UI height
    int pixelWidth = 1920;
    int pixelHeight = 1080;
    int refreshHz = 60;
    int dpiPercent = 100;
    bool isPrimary = false;
    bool isVirtual = false;
};

struct RawFrame {
    int width = 0;
    int height = 0;
    int stride = 0;
    bool isRgbOrder = false; // false = BGRx/BGRA, true = RGBx/RGBA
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
    bool isArOnlyMode() const;
    bool isBlackoutEnabled() const;

    std::vector<LinuxMonitorInfo> enumerateMonitors();
    std::optional<LinuxMonitorInfo> resolveDisplay(const std::string& id);

    std::string sourcesJson();
    std::string stateJson();

    // Capture subscription (returns subscription ID > 0)
    uint64_t subscribeMonitorFrames(const std::string& monitorId, FrameCallback cb, int* outW = nullptr, int* outH = nullptr);
    void unsubscribeMonitorFrames(const std::string& monitorId, uint64_t subId);

    std::vector<uint8_t> captureThumbnailJpeg(const std::string& monitorId, int maxW);

    // Virtual Display (VDD) operations
    std::pair<std::string, std::string> addVirtualMonitor(int width, int height, int hz);
    bool removeVirtualMonitor(const std::string& id);
    void setVirtualCount(int count, int width, int height, int hz);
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

    // Input injection via org.gnome.Mutter.RemoteDesktop.Session
    void injectMouseMove(const std::string& monitorId, float normX, float normY);
    void injectMouseButton(const std::string& monitorId, int16_t button, bool isDown, float normX, float normY);
    void injectWheel(const std::string& monitorId, int32_t delta, bool horizontal, float normX, float normY);
    void injectTouch(const std::string& monitorId, uint16_t cmd, float normX, float normY);
    void injectKeyVk(uint16_t winVk, bool isDown);
    void injectUnicodeUnit(uint16_t utf16Unit);
    void executeDeckAction(uint8_t actionId);
    void releaseAllInputs();

    static int mapWindowsVkToEvdev(uint16_t vk);

private:
    MutterDisplayManager() = default;
    void ensureEnvVars();
    std::shared_ptr<PipeWireCaptureStream> ensureMonitorStreamLocked(const LinuxMonitorInfo& mon);
    std::shared_ptr<PipeWireCaptureStream> createVirtualStreamLocked(uint32_t serial, const std::string& name, int width, int height, int hz);

    std::atomic<bool> initialized_{false};
    mutable std::mutex mu_;
    void* dbusConn_ = nullptr; // GDBusConnection*
    std::string rdSessionPath_;
    std::string scSessionPath_;
    std::string rdSessionId_;

    uint32_t nextVirtualSerial_ = 100;
    bool arOnlyMode_ = false;
    bool blackoutEnabled_ = false;
    int virtualCountBeforeAr_ = 0;

    struct VirtualDisplaySlot {
        std::string id;
        std::string name;
        uint32_t serial = 0;
        int width = 1920;
        int height = 1080;
        int hz = 60;
        int dpiPercent = 100;
        int x = 0;
        int y = 0;
        std::shared_ptr<PipeWireCaptureStream> stream;
    };
    std::vector<VirtualDisplaySlot> virtualSlots_;
    std::unordered_map<std::string, std::shared_ptr<PipeWireCaptureStream>> physStreams_;

    // Held input state for safe releaseAllInputs()
    std::mutex inputMu_;
    bool leftDown_ = false;
    bool rightDown_ = false;
    bool middleDown_ = false;
    bool touchActive_ = false;
    std::vector<int> heldKeycodes_;
};

} // namespace d2x
