#pragma once
#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <sys/types.h>

namespace d2x {

class WatchdogClient {
public:
    static WatchdogClient& shared();

    void start();
    void stopClean();

    void setArOnly(bool enabled);
    void setSavedBrightness(int brightness);
    void clearSavedBrightness();
    void setMutedSink(const std::string& sinkName);
    void setSavedDefaultSink(const std::string& sinkName);
    void addPulseModule(int moduleId);
    void removePulseModule(int moduleId);

    static int runWatchdogProcess(int readFd, const std::string& statePath);

private:
    WatchdogClient() = default;
    void writeStateLocked();

    std::mutex mu_;
    int writeFd_ = -1;
    pid_t childPid_ = -1;
    std::filesystem::path statePath_;

    bool arOnly_ = false;
    int savedBrightness_ = -1;
    std::string mutedSink_;
    std::string savedDefaultSink_;
    std::set<int> pulseModules_;
};

} // namespace d2x
