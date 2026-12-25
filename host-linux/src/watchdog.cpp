#include "watchdog.hpp"
#include "config.hpp"
#include <gio/gio.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace d2x {

namespace {

bool runExecWait(const std::vector<std::string>& args) {
    if (args.empty()) return false;
    pid_t pid = ::fork();
    if (pid == 0) {
        int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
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
    if (pid < 0) return false;
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

std::filesystem::path defaultStatePath() {
    if (const char* rt = std::getenv("XDG_RUNTIME_DIR"); rt && *rt) {
        return std::filesystem::path(rt) / "desk2xr-watchdog.state";
    }
    return std::filesystem::temp_directory_path() / ("desk2xr-watchdog-" + std::to_string(::getuid()) + ".state");
}

void ensureSessionBusEnv() {
    uid_t uid = ::getuid();
    std::string runDir = "/run/user/" + std::to_string(uid);
    if (!std::getenv("XDG_RUNTIME_DIR")) setenv("XDG_RUNTIME_DIR", runDir.c_str(), 0);
    if (!std::getenv("DBUS_SESSION_BUS_ADDRESS")) {
        std::string bus = "unix:path=" + runDir + "/bus";
        setenv("DBUS_SESSION_BUS_ADDRESS", bus.c_str(), 0);
    }
}

void restoreMutterPrimaryPhysical() {
    ensureSessionBusEnv();
    GError* err = nullptr;
    GDBusConnection* conn = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &err);
    if (!conn) {
        if (err) g_error_free(err);
        return;
    }

    GVariant* res = g_dbus_connection_call_sync(
        conn, "org.gnome.Mutter.DisplayConfig", "/org/gnome/Mutter/DisplayConfig",
        "org.gnome.Mutter.DisplayConfig", "GetCurrentState",
        nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE, 2500, nullptr, &err
    );
    if (!res) {
        if (err) g_error_free(err);
        g_object_unref(conn);
        return;
    }

    uint32_t serial = 0;
    g_variant_get_child(res, 0, "u", &serial);
    GVariant* monitorsVar = g_variant_get_child_value(res, 1);
    GVariant* logicalVar = g_variant_get_child_value(res, 2);
    GVariant* propsVar = (g_variant_n_children(res) >= 4) ? g_variant_get_child_value(res, 3) : nullptr;
    uint32_t layoutMode = 2;
    if (propsVar) {
        g_variant_lookup(propsVar, "layout-mode", "u", &layoutMode);
        g_variant_unref(propsVar);
    }

    std::unordered_map<std::string, double> scaleByConn;
    GVariantIter lIter;
    g_variant_iter_init(&lIter, logicalVar);
    GVariant* lChild = nullptr;
    while ((lChild = g_variant_iter_next_value(&lIter)) != nullptr) {
        double scale = 1.0;
        g_variant_get_child(lChild, 2, "d", &scale);
        GVariant* mList = g_variant_get_child_value(lChild, 5);
        if (mList) {
            GVariantIter mr;
            g_variant_iter_init(&mr, mList);
            GVariant* mi = nullptr;
            while ((mi = g_variant_iter_next_value(&mr)) != nullptr) {
                const gchar* c = nullptr;
                g_variant_get_child(mi, 0, "&s", &c);
                if (c) scaleByConn[c] = (scale > 0.1) ? scale : 1.0;
                g_variant_unref(mi);
            }
            g_variant_unref(mList);
        }
        g_variant_unref(lChild);
    }

    struct MonRec {
        std::string conn;
        std::string modeId;
        int w = 1920;
        double scale = 1.0;
        bool isMeta = false;
    };
    std::vector<MonRec> phys, metas;
    GVariantIter mIter;
    g_variant_iter_init(&mIter, monitorsVar);
    GVariant* mChild = nullptr;
    while ((mChild = g_variant_iter_next_value(&mIter)) != nullptr) {
        GVariant* spec = g_variant_get_child_value(mChild, 0);
        GVariant* modes = g_variant_get_child_value(mChild, 1);
        const gchar* c = nullptr;
        g_variant_get_child(spec, 0, "&s", &c);
        if (c) {
            MonRec r;
            r.conn = c;
            r.isMeta = (r.conn.rfind("Meta-", 0) == 0);
            if (auto it = scaleByConn.find(r.conn); it != scaleByConn.end()) r.scale = it->second;
            GVariantIter mi;
            g_variant_iter_init(&mi, modes);
            GVariant* modeItem = nullptr;
            bool gotCur = false;
            bool gotPref = false;
            while ((modeItem = g_variant_iter_next_value(&mi)) != nullptr) {
                const gchar* id = nullptr;
                int32_t mw = 0;
                g_variant_get_child(modeItem, 0, "&s", &id);
                g_variant_get_child(modeItem, 1, "i", &mw);
                GVariant* mp = g_variant_get_child_value(modeItem, 6);
                gboolean isCur = FALSE;
                gboolean isPref = FALSE;
                if (mp) {
                    g_variant_lookup(mp, "is-current", "b", &isCur);
                    g_variant_lookup(mp, "is-preferred", "b", &isPref);
                    g_variant_unref(mp);
                }
                const bool take = isCur || (!gotCur && (isPref || (!gotPref && r.modeId.empty())));
                if (take) {
                    r.modeId = id ? id : "";
                    r.w = mw > 0 ? mw : 1920;
                    if (isCur) gotCur = true;
                    if (isPref) gotPref = true;
                }
                g_variant_unref(modeItem);
            }
            if (!r.modeId.empty()) {
                if (r.isMeta) metas.push_back(std::move(r));
                else phys.push_back(std::move(r));
            }
        }
        g_variant_unref(spec);
        g_variant_unref(modes);
        g_variant_unref(mChild);
    }
    g_variant_unref(monitorsVar);
    g_variant_unref(logicalVar);
    g_variant_unref(res);

    if (!phys.empty()) {
        GVariantBuilder lm;
        g_variant_builder_init(&lm, G_VARIANT_TYPE("a(iiduba(ssa{sv}))"));
        int curX = 0;
        bool first = true;
        auto appendMon = [&](const MonRec& m) {
            GVariantBuilder arr;
            g_variant_builder_init(&arr, G_VARIANT_TYPE("a(ssa{sv})"));
            GVariantBuilder ep;
            g_variant_builder_init(&ep, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&arr, "(ssa{sv})", m.conn.c_str(), m.modeId.c_str(), &ep);
            g_variant_builder_add(&lm, "(iiduba(ssa{sv}))", curX, 0, m.scale, 0U, first ? TRUE : FALSE, &arr);
            int step = (layoutMode == 1) ? std::max(1, static_cast<int>(std::lround(m.w / m.scale))) : m.w;
            curX += step;
            first = false;
        };
        for (const auto& p : phys) appendMon(p);
        for (const auto& m : metas) appendMon(m);

        GVariantBuilder tp;
        g_variant_builder_init(&tp, G_VARIANT_TYPE("a{sv}"));
        GVariant* r2 = g_dbus_connection_call_sync(
            conn, "org.gnome.Mutter.DisplayConfig", "/org/gnome/Mutter/DisplayConfig",
            "org.gnome.Mutter.DisplayConfig", "ApplyMonitorsConfig",
            g_variant_new("(uua(iiduba(ssa{sv}))a{sv})", serial, 1U, &lm, &tp),
            nullptr, G_DBUS_CALL_FLAGS_NONE, 2500, nullptr, nullptr
        );
        if (r2) g_variant_unref(r2);
    }
    g_object_unref(conn);
}

void restoreBrightness(int pct) {
    if (pct < 0) return;
    ensureSessionBusEnv();
    GDBusConnection* conn = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (!conn) return;
    GVariant* r = g_dbus_connection_call_sync(
        conn, "org.gnome.SettingsDaemon.Power", "/org/gnome/SettingsDaemon/Power",
        "org.freedesktop.DBus.Properties", "Set",
        g_variant_new("(ssv)", "org.gnome.SettingsDaemon.Power.Screen", "Brightness", g_variant_new_int32(pct)),
        nullptr, G_DBUS_CALL_FLAGS_NONE, 1500, nullptr, nullptr
    );
    if (r) g_variant_unref(r);
    g_object_unref(conn);
}

} // namespace

WatchdogClient& WatchdogClient::shared() {
    static WatchdogClient inst;
    return inst;
}

void WatchdogClient::start() {
    std::lock_guard<std::mutex> lk(mu_);
    if (writeFd_ >= 0) return;

    statePath_ = defaultStatePath();
    std::error_code ec;
    std::filesystem::remove(statePath_, ec);

    int pipefd[2]{-1, -1};
    if (::pipe2(pipefd, O_CLOEXEC) != 0) return;

    pid_t pid = ::fork();
    if (pid == 0) {
        ::close(pipefd[1]);
        // Clear FD_CLOEXEC on read end so exec keeps it open as the parent-death tether
        int flags = ::fcntl(pipefd[0], F_GETFD, 0);
        if (flags >= 0) ::fcntl(pipefd[0], F_SETFD, flags & ~FD_CLOEXEC);
        std::string fdStr = std::to_string(pipefd[0]);
        std::string pathStr = statePath_.string();
        ::execl("/proc/self/exe", "desk2xr-host", "--watchdog", fdStr.c_str(), pathStr.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    ::close(pipefd[0]);
    if (pid > 0) {
        writeFd_ = pipefd[1];
        childPid_ = pid;
        HostLogger::shared().info("[watchdog] Started out-of-process recovery watchdog (pid=" + std::to_string(pid) + ")");
    } else {
        ::close(pipefd[1]);
    }
}

void WatchdogClient::stopClean() {
    pid_t pid = -1;
    int fd = -1;
    std::filesystem::path sp;
    {
        std::lock_guard<std::mutex> lk(mu_);
        arOnly_ = false;
        savedBrightness_ = -1;
        mutedSink_.clear();
        savedDefaultSink_.clear();
        pulseModules_.clear();
        fd = writeFd_;
        writeFd_ = -1;
        pid = childPid_;
        childPid_ = -1;
        sp = statePath_;
    }
    if (!sp.empty()) {
        std::error_code ec;
        std::filesystem::remove(sp, ec);
    }
    if (fd >= 0) {
        // Send explicit clean-exit byte before closing so watchdog skips recovery
        const char ok = 'Q';
        ssize_t n = ::write(fd, &ok, 1);
        (void)n;
        ::close(fd);
    }
    if (pid > 0) {
        int status = 0;
        ::waitpid(pid, &status, 0);
    }
}

void WatchdogClient::writeStateLocked() {
    if (statePath_.empty()) return;
    if (!arOnly_ && savedBrightness_ < 0 && mutedSink_.empty() && savedDefaultSink_.empty() && pulseModules_.empty()) {
        std::error_code ec;
        std::filesystem::remove(statePath_, ec);
        return;
    }
    std::filesystem::path tmp = statePath_;
    tmp += ".tmp";
    std::ofstream ofs(tmp, std::ios::trunc);
    if (!ofs) return;
    ofs << "ar_only=" << (arOnly_ ? 1 : 0) << "\n";
    ofs << "saved_brightness=" << savedBrightness_ << "\n";
    ofs << "muted_sink=" << mutedSink_ << "\n";
    ofs << "saved_default_sink=" << savedDefaultSink_ << "\n";
    ofs << "pulse_modules=";
    bool first = true;
    for (int id : pulseModules_) {
        if (!first) ofs << ",";
        ofs << id;
        first = false;
    }
    ofs << "\n";
    ofs.close();
    std::error_code ec;
    std::filesystem::rename(tmp, statePath_, ec);
}

void WatchdogClient::setArOnly(bool enabled) {
    std::lock_guard<std::mutex> lk(mu_);
    arOnly_ = enabled;
    writeStateLocked();
}

void WatchdogClient::setSavedBrightness(int brightness) {
    std::lock_guard<std::mutex> lk(mu_);
    savedBrightness_ = brightness;
    writeStateLocked();
}

void WatchdogClient::clearSavedBrightness() {
    std::lock_guard<std::mutex> lk(mu_);
    savedBrightness_ = -1;
    writeStateLocked();
}

void WatchdogClient::setMutedSink(const std::string& sinkName) {
    std::lock_guard<std::mutex> lk(mu_);
    mutedSink_ = sinkName;
    writeStateLocked();
}

void WatchdogClient::setSavedDefaultSink(const std::string& sinkName) {
    std::lock_guard<std::mutex> lk(mu_);
    savedDefaultSink_ = sinkName;
    writeStateLocked();
}

void WatchdogClient::addPulseModule(int moduleId) {
    if (moduleId <= 0) return;
    std::lock_guard<std::mutex> lk(mu_);
    pulseModules_.insert(moduleId);
    writeStateLocked();
}

void WatchdogClient::removePulseModule(int moduleId) {
    std::lock_guard<std::mutex> lk(mu_);
    pulseModules_.erase(moduleId);
    writeStateLocked();
}

int WatchdogClient::runWatchdogProcess(int readFd, const std::string& statePath) {
    bool cleanExit = false;
    struct pollfd pfd{};
    pfd.fd = readFd;
    pfd.events = POLLIN | POLLHUP | POLLERR;

    while (true) {
        int rc = ::poll(&pfd, 1, -1);
        if (rc < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (pfd.revents & POLLIN) {
            char ch = 0;
            ssize_t n = ::read(readFd, &ch, 1);
            if (n > 0 && ch == 'Q') {
                cleanExit = true;
                break;
            }
            if (n <= 0) break;
        } else if (pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) {
            break;
        }
    }
    ::close(readFd);
    if (cleanExit) return 0;

    // Parent died unexpectedly — parse recovery state and restore desktop & audio
    bool arOnly = false;
    int savedBrightness = -1;
    std::string mutedSink;
    std::string savedDefaultSink;
    std::vector<int> modules;

    std::ifstream ifs(statePath);
    if (!ifs) return 0;
    std::string line;
    while (std::getline(ifs, line)) {
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        while (!v.empty() && (v.back() == '\r' || v.back() == '\n')) v.pop_back();
        if (k == "ar_only") arOnly = (v == "1");
        else if (k == "saved_brightness") savedBrightness = std::atoi(v.c_str());
        else if (k == "muted_sink") mutedSink = v;
        else if (k == "saved_default_sink") savedDefaultSink = v;
        else if (k == "pulse_modules" && !v.empty()) {
            std::istringstream iss(v);
            std::string tok;
            while (std::getline(iss, tok, ',')) {
                int id = std::atoi(tok.c_str());
                if (id > 0) modules.push_back(id);
            }
        }
    }
    ifs.close();
    std::error_code ec;
    std::filesystem::remove(statePath, ec);

    // Give Mutter a moment to tear down dead D-Bus screencast/Meta-* connectors
    usleep(350000);

    if (!savedDefaultSink.empty()) {
        runExecWait({"pactl", "set-default-sink", savedDefaultSink});
    }
    if (!mutedSink.empty()) {
        runExecWait({"pactl", "set-sink-mute", mutedSink, "0"});
    }
    for (int id : modules) {
        runExecWait({"pactl", "unload-module", std::to_string(id)});
    }
    if (savedBrightness >= 0) {
        runExecWait({"loginctl", "lock-session"});
        usleep(60000);
        restoreBrightness(savedBrightness);
    }
    if (arOnly) {
        restoreMutterPrimaryPhysical();
        runExecWait({"loginctl", "lock-session"});
    }
    return 0;
}

} // namespace d2x
