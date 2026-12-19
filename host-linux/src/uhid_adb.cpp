#include "uhid_adb.hpp"
#include "config.hpp"
#include "vk_keymap.hpp"
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace d2x {

namespace {

bool isSafeIp(const std::string& s) {
    if (s.empty() || s.size() > 64) return false;
    return std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '.' || c == ':' || c == '-';
    });
}

bool isSafeSerial(const std::string& s) {
    if (s.empty() || s.size() > 96) return false;
    return std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '.' || c == ':' || c == '-' || c == '_';
    });
}

bool isSafeCode(const std::string& s) {
    if (s.empty() || s.size() > 16) return false;
    return std::all_of(s.begin(), s.end(), [](unsigned char c) {
        return std::isdigit(c);
    });
}

std::string runAdbCapture(const std::vector<std::string>& args, int* exitOut = nullptr) {
    int pipefd[2]{-1, -1};
    if (::pipe2(pipefd, O_CLOEXEC) != 0) {
        if (exitOut) *exitOut = -1;
        return "";
    }
    pid_t pid = ::fork();
    if (pid == 0) {
        ::close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        int devnull = ::open("/dev/null", O_RDONLY);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            if (devnull > 2) ::close(devnull);
        }
        std::vector<char*> argv;
        argv.push_back(const_cast<char*>("adb"));
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        ::execvp("adb", argv.data());
        _exit(127);
    }
    ::close(pipefd[1]);
    std::string out;
    if (pid > 0) {
        char buf[512];
        ssize_t n;
        while ((n = ::read(pipefd[0], buf, sizeof(buf))) > 0) {
            out.append(buf, static_cast<size_t>(n));
            if (out.size() > 16384) break;
        }
        int st = 0;
        while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        if (exitOut) *exitOut = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    } else if (exitOut) {
        *exitOut = -1;
    }
    ::close(pipefd[0]);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ')) out.pop_back();
    return out;
}

} // namespace

bool isAndroidXrSerial(const std::string& serial) {
    if (!isSafeSerial(serial)) return false;
    int rc = 0;
    runAdbCapture({"-s", serial, "shell", "test -f /system_ext/framework/com.android.extensions.xr.jar || [ \"$(getprop ro.product.brand)\" = \"androidxr\" ]"}, &rc);
    return rc == 0;
}

std::vector<std::string> listConnectedXrSerials(bool usbOnly) {
    std::vector<std::string> out;
    int rc = 0;
    std::string devs = runAdbCapture({"devices"}, &rc);
    if (rc != 0) return out;
    std::istringstream iss(devs);
    std::string line;
    while (std::getline(iss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (line.empty() || line.rfind("List of devices", 0) == 0) continue;
        size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        std::string serial = line.substr(0, tab);
        std::string state = line.substr(tab + 1);
        if (state != "device" || !isSafeSerial(serial)) continue;
        bool isWifi = (serial.find(':') != std::string::npos ||
                       serial.find("_adb-tls-") != std::string::npos ||
                       serial.find("._tcp") != std::string::npos);
        if (usbOnly && isWifi) continue;
        if (isAndroidXrSerial(serial)) out.push_back(serial);
    }
    return out;
}

AdbPairOutcome pairWirelessAdb(const std::string& clientIp, int pairPort, const std::string& code, int connectPort) {
    AdbPairOutcome res;
    if (!isSafeIp(clientIp) || clientIp == "127.0.0.1" || pairPort < 1024 || pairPort > 65535 || !isSafeCode(code)) {
        res.detail = "invalid_pair_params";
        return res;
    }
    int rc = 0;
    std::string pairTarget = clientIp + ":" + std::to_string(pairPort);
    std::string pairOut = runAdbCapture({"pair", pairTarget, code}, &rc);
    if (rc != 0 || (pairOut.find("Successfully paired") == std::string::npos && pairOut.find("paired to") == std::string::npos)) {
        res.ok = false;
        res.detail = (rc == 127) ? "adb_not_found" : (pairOut.empty() ? "adb_pair_failed" : pairOut);
        return res;
    }
    res.ok = true;
    res.detail = pairOut;

    if (connectPort >= 1024 && connectPort <= 65535) {
        std::string connTarget = clientIp + ":" + std::to_string(connectPort);
        int crc = 0;
        std::string connOut = runAdbCapture({"connect", connTarget}, &crc);
        if (crc == 0 && (connOut.find("connected to") != std::string::npos || connOut.find("already connected") != std::string::npos)) {
            res.connected = true;
            res.detail += " | " + connOut;
        }
    }
    return res;
}

std::string UhidAdbInjector::resolveSerial(const std::string& clientIp, int adbPort) {
    auto usb = listConnectedXrSerials(true);
    if (!usb.empty()) return usb.front();

    if (adbPort >= 1024 && adbPort <= 65535 && isSafeIp(clientIp) && clientIp != "127.0.0.1") {
        std::string target = clientIp + ":" + std::to_string(adbPort);
        int rc = 0;
        runAdbCapture({"connect", target}, &rc);
        if (rc == 0 && isAndroidXrSerial(target)) return target;
    }

    auto all = listConnectedXrSerials(false);
    if (!all.empty()) return all.front();
    return "";
}

bool UhidAdbInjector::start(const std::string& clientIp, int adbPort) {
    stop();
    std::string ser = resolveSerial(clientIp, adbPort);
    if (ser.empty()) return false;

    std::lock_guard<std::mutex> lk(mu_);
    serial_ = ser;
    if (!openShellLocked(ser)) return false;

    running_.store(true);
    connected_.store(true);
    worker_ = std::thread(&UhidAdbInjector::workerLoop, this);
    HostLogger::shared().info("[uhid] Spatial Mouse + Keyboard registered via ADB (" + ser + ")");
    return true;
}

void UhidAdbInjector::stop() {
    running_.store(false);
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
    std::lock_guard<std::mutex> lk(mu_);
    closeShellLocked();
    connected_.store(false);
}

bool UhidAdbInjector::openShellLocked(const std::string& serial) {
    int pipefd[2]{-1, -1};
    if (::pipe2(pipefd, O_CLOEXEC) != 0) return false;

    pid_t pid = ::fork();
    if (pid == 0) {
        ::close(pipefd[1]);
        dup2(pipefd[0], STDIN_FILENO);
        int devnull = ::open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > 2) ::close(devnull);
        }
        execlp("adb", "adb", "-s", serial.c_str(), "shell", "hid", "-", static_cast<char*>(nullptr));
        _exit(127);
    }
    ::close(pipefd[0]);
    if (pid < 0) {
        ::close(pipefd[1]);
        return false;
    }
    writeFd_ = pipefd[1];
    adbPid_ = pid;

    const std::string regJson =
        "{\"id\":1,\"command\":\"register\",\"name\":\"Desk2XR Spatial Mouse\",\"vid\":6353,\"pid\":20479,\"bus\":\"usb\","
        "\"descriptor\":[5,1,9,2,161,1,9,1,161,0,5,9,25,1,41,5,21,0,37,1,149,5,117,1,129,2,149,1,117,3,129,1,"
        "5,1,9,48,9,49,22,1,128,38,255,127,117,16,149,2,129,6,9,56,21,129,37,127,117,8,149,1,129,6,"
        "5,12,10,56,2,21,129,37,127,117,8,149,1,129,6,192,192]}\n"
        "{\"id\":2,\"command\":\"register\",\"name\":\"Desk2XR Spatial Keyboard\",\"vid\":6353,\"pid\":20480,\"bus\":\"usb\","
        "\"descriptor\":[5,1,9,6,161,1,5,7,25,224,41,231,21,0,37,1,117,1,149,8,129,2,149,1,117,8,129,1,"
        "149,6,117,8,21,0,38,255,0,5,7,25,0,42,255,0,129,0,192]}\n";

    if (!writeCmdLocked(regJson)) {
        closeShellLocked();
        return false;
    }
    return true;
}

void UhidAdbInjector::closeShellLocked() {
    if (writeFd_ >= 0) {
        const char* rel =
            "{\"id\":1,\"command\":\"report\",\"report\":[0,0,0,0,0,0,0]}\n"
            "{\"id\":2,\"command\":\"report\",\"report\":[0,0,0,0,0,0,0,0]}\n";
        ssize_t n = ::write(writeFd_, rel, std::strlen(rel));
        (void)n;
        ::close(writeFd_);
        writeFd_ = -1;
    }
    if (adbPid_ > 0) {
        ::kill(adbPid_, SIGTERM);
        int st = 0;
        ::waitpid(adbPid_, &st, 0);
        adbPid_ = -1;
    }
}

bool UhidAdbInjector::writeCmdLocked(const std::string& line) {
    if (writeFd_ < 0) return false;
    size_t sent = 0;
    while (sent < line.size()) {
        ssize_t n = ::write(writeFd_, line.data() + sent, line.size() - sent);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

void UhidAdbInjector::pushMouseDelta(int dx, int dy, int wheelSteps, int hwheelSteps) {
    if (!running_.load()) return;
    std::lock_guard<std::mutex> lk(mu_);
    pendingDx_ = std::clamp(pendingDx_ + dx, -32767, 32767);
    pendingDy_ = std::clamp(pendingDy_ + dy, -32767, 32767);
    pendingWheel_ = std::clamp(pendingWheel_ + wheelSteps, -5, 5);
    pendingHwheel_ = std::clamp(pendingHwheel_ + hwheelSteps, -5, 5);
    mouseDirty_ = true;
    cv_.notify_one();
}

void UhidAdbInjector::setMouseButtons(uint8_t buttonsMask) {
    if (!running_.load()) return;
    std::lock_guard<std::mutex> lk(mu_);
    if (mouseButtons_ != buttonsMask) {
        mouseButtons_ = buttonsMask;
        mouseDirty_ = true;
        cv_.notify_one();
    }
}

void UhidAdbInjector::setKeyEvdev(int evdevCode, bool isDown) {
    if (!running_.load()) return;
    std::lock_guard<std::mutex> lk(mu_);
    uint8_t mod = mapLinuxKeyToHidModifier(evdevCode);
    bool changed = false;
    if (mod != 0) {
        uint8_t next = isDown ? static_cast<uint8_t>(kbMods_ | mod) : static_cast<uint8_t>(kbMods_ & ~mod);
        if (next != kbMods_) { kbMods_ = next; changed = true; }
    } else {
        uint8_t usage = mapLinuxKeyToHidUsage(evdevCode);
        if (usage != 0) {
            if (isDown) {
                if (std::find(kbKeys_.begin(), kbKeys_.end(), usage) == kbKeys_.end()) {
                    for (uint8_t& slot : kbKeys_) {
                        if (slot == 0) { slot = usage; changed = true; break; }
                    }
                }
            } else {
                for (uint8_t& slot : kbKeys_) {
                    if (slot == usage) { slot = 0; changed = true; }
                }
            }
        }
    }
    if (changed) {
        std::array<uint8_t, 8> rep{};
        rep[0] = kbMods_;
        for (size_t i = 0; i < 6; ++i) rep[2 + i] = kbKeys_[i];
        kbQueue_.push_back(rep);
        if (kbQueue_.size() > 64) kbQueue_.pop_front();
        cv_.notify_one();
    }
}

void UhidAdbInjector::releaseAll() {
    std::lock_guard<std::mutex> lk(mu_);
    pendingDx_ = pendingDy_ = pendingWheel_ = pendingHwheel_ = 0;
    mouseButtons_ = 0;
    mouseDirty_ = true;
    kbMods_ = 0;
    kbKeys_.fill(0);
    kbQueue_.clear();
    kbQueue_.push_back(std::array<uint8_t, 8>{});
    cv_.notify_one();
}

void UhidAdbInjector::workerLoop() {
    while (running_.load()) {
        int dx = 0, dy = 0, wh = 0, hwh = 0;
        uint8_t btns = 0;
        bool sendMouse = false;
        std::deque<std::array<uint8_t, 8>> kbs;
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait_for(lk, std::chrono::milliseconds(16), [this]() {
                return !running_.load() || mouseDirty_ || !kbQueue_.empty();
            });
            if (!running_.load()) break;
            if (mouseDirty_ || pendingWheel_ != 0 || pendingHwheel_ != 0) {
                dx = std::clamp(pendingDx_, -32767, 32767);
                dy = std::clamp(pendingDy_, -32767, 32767);
                pendingDx_ = 0;
                pendingDy_ = 0;
                if (pendingWheel_ > 0) { wh = 1; --pendingWheel_; }
                else if (pendingWheel_ < 0) { wh = -1; ++pendingWheel_; }
                if (pendingHwheel_ > 0) { hwh = 1; --pendingHwheel_; }
                else if (pendingHwheel_ < 0) { hwh = -1; ++pendingHwheel_; }
                btns = mouseButtons_;
                sendMouse = (dx != 0 || dy != 0 || wh != 0 || hwh != 0 || btns != lastSentButtons_);
                lastSentButtons_ = btns;
                mouseDirty_ = false;
            }
            if (!kbQueue_.empty()) kbs.swap(kbQueue_);
        }

        std::string batch;
        if (sendMouse) {
            int16_t sdx = static_cast<int16_t>(dx);
            int16_t sdy = static_cast<int16_t>(dy);
            char line[160];
            std::snprintf(line, sizeof(line),
                          "{\"id\":1,\"command\":\"report\",\"report\":[%u,%u,%u,%u,%u,%u,%u]}\n",
                          btns & 0x1F,
                          static_cast<unsigned>(sdx & 0xFF),
                          static_cast<unsigned>((sdx >> 8) & 0xFF),
                          static_cast<unsigned>(sdy & 0xFF),
                          static_cast<unsigned>((sdy >> 8) & 0xFF),
                          static_cast<unsigned>(static_cast<uint8_t>(static_cast<int8_t>(wh))),
                          static_cast<unsigned>(static_cast<uint8_t>(static_cast<int8_t>(hwh))));
            batch += line;
        }
        for (const auto& r : kbs) {
            char line[160];
            std::snprintf(line, sizeof(line),
                          "{\"id\":2,\"command\":\"report\",\"report\":[%u,%u,%u,%u,%u,%u,%u,%u]}\n",
                          r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]);
            batch += line;
        }
        if (!batch.empty()) {
            std::lock_guard<std::mutex> lk(mu_);
            if (!writeCmdLocked(batch)) {
                connected_.store(false);
                running_.store(false);
                break;
            }
        }
    }
}

} // namespace d2x
