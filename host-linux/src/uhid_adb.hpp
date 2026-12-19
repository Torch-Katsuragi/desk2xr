#pragma once
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace d2x {

struct AdbPairOutcome {
    bool ok = false;
    bool connected = false;
    std::string detail;
};

AdbPairOutcome pairWirelessAdb(const std::string& clientIp, int pairPort, const std::string& code, int connectPort);
bool isAndroidXrSerial(const std::string& serial);
std::vector<std::string> listConnectedXrSerials(bool usbOnly = false);

class UhidAdbInjector {
public:
    UhidAdbInjector() = default;
    ~UhidAdbInjector() { stop(); }

    bool start(const std::string& clientIp, int adbPort);
    void stop();
    bool isConnected() const { return connected_.load(); }

    void pushMouseDelta(int dx, int dy, int wheelSteps, int hwheelSteps);
    void setMouseButtons(uint8_t buttonsMask);
    void setKeyEvdev(int evdevCode, bool isDown);
    void releaseAll();

private:
    void workerLoop();
    bool openShellLocked(const std::string& serial);
    void closeShellLocked();
    bool writeCmdLocked(const std::string& line);
    std::string resolveSerial(const std::string& clientIp, int adbPort);

    std::mutex mu_;
    std::condition_variable cv_;
    std::atomic<bool> running_{false};
    std::atomic<bool> connected_{false};
    std::thread worker_;

    int writeFd_ = -1;
    pid_t adbPid_ = -1;
    std::string serial_;

    int pendingDx_ = 0;
    int pendingDy_ = 0;
    int pendingWheel_ = 0;
    int pendingHwheel_ = 0;
    uint8_t mouseButtons_ = 0;
    uint8_t lastSentButtons_ = 0;
    bool mouseDirty_ = false;

    uint8_t kbMods_ = 0;
    std::array<uint8_t, 6> kbKeys_{};
    std::deque<std::array<uint8_t, 8>> kbQueue_;
};

} // namespace d2x
