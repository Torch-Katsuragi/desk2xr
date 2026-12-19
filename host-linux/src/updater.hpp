#pragma once
#include <mutex>
#include <string>

namespace d2x {

struct HostUpdateSnapshot {
    std::string currentVersion;
    std::string latestVersion;
    bool updateAvailable = false;
    bool manualUpdateRequired = false;
    std::string state = "idle";
    int progress = 0;
    std::string error;
    std::string releaseUrl = "https://github.com/Torch-Katsuragi/desk2xr/releases/latest";
    std::string hostArch;

    std::string toJsonFields() const;
};

class HostUpdater {
public:
    static HostUpdater& shared();

    HostUpdateSnapshot snapshot();
    HostUpdateSnapshot checkBlocking(int timeoutSec = 5);
    void checkAsync();

    static bool isNewerSemver(const std::string& candidate, const std::string& current);

private:
    HostUpdater();
    std::mutex mu_;
    HostUpdateSnapshot state_;
};

} // namespace d2x
