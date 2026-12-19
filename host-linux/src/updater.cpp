#include "updater.hpp"
#include "config.hpp"
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <cstdlib>
#include <sstream>
#include <thread>
#include <vector>

namespace d2x {

namespace {

std::string detectArch() {
#if defined(__aarch64__)
    return "arm64";
#elif defined(__x86_64__)
    return "x64";
#else
    return "linux";
#endif
}

std::string stripV(std::string s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
    if (!s.empty() && (s.front() == 'v' || s.front() == 'V')) s.erase(s.begin());
    return s;
}

std::vector<int> parseSemver(const std::string& raw) {
    std::string s = stripV(raw);
    std::vector<int> parts;
    std::istringstream iss(s);
    std::string tok;
    while (std::getline(iss, tok, '.')) {
        std::string num;
        for (char c : tok) {
            if (c >= '0' && c <= '9') num.push_back(c);
            else break;
        }
        parts.push_back(num.empty() ? 0 : std::atoi(num.c_str()));
    }
    return parts;
}

std::string fetchGithubLatestJson(int timeoutSec, int* exitOut) {
    int pipefd[2]{-1, -1};
    if (::pipe2(pipefd, O_CLOEXEC) != 0) {
        if (exitOut) *exitOut = -1;
        return "";
    }
    std::string maxTime = std::to_string(std::clamp(timeoutSec, 2, 15));
    std::string ua = std::string("Desk2XR-Linux-Host/") + DESK2XR_HOST_VERSION;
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
        execlp("curl", "curl", "-fsSL", "--max-time", maxTime.c_str(),
               "-H", "Accept: application/vnd.github+json",
               "-A", ua.c_str(),
               "https://api.github.com/repos/Torch-Katsuragi/desk2xr/releases/latest",
               static_cast<char*>(nullptr));
        _exit(127);
    }
    ::close(pipefd[1]);
    std::string out;
    if (pid > 0) {
        char buf[4096];
        ssize_t n;
        while ((n = ::read(pipefd[0], buf, sizeof(buf))) > 0) {
            out.append(buf, static_cast<size_t>(n));
            if (out.size() > 262144) break;
        }
        int st = 0;
        while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        if (exitOut) *exitOut = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    } else if (exitOut) {
        *exitOut = -1;
    }
    ::close(pipefd[0]);
    return out;
}

} // namespace

std::string HostUpdateSnapshot::toJsonFields() const {
    return "\"version\":\"" + jsonEscape(currentVersion) + "\","
           "\"update_available\":" + (updateAvailable ? "true" : "false") + ","
           "\"manual_update_required\":" + (manualUpdateRequired ? "true" : "false") + ","
           "\"latest_version\":\"" + jsonEscape(latestVersion) + "\","
           "\"state\":\"" + jsonEscape(state) + "\","
           "\"progress\":" + std::to_string(progress) + ","
           "\"error\":\"" + jsonEscape(error) + "\","
           "\"update_state\":\"" + jsonEscape(state) + "\","
           "\"update_progress\":" + std::to_string(progress) + ","
           "\"update_error\":\"" + jsonEscape(error) + "\","
           "\"host_arch\":\"" + jsonEscape(hostArch) + "\"";
}

HostUpdater::HostUpdater() {
    state_.currentVersion = DESK2XR_HOST_VERSION;
    state_.latestVersion = DESK2XR_HOST_VERSION;
    state_.hostArch = detectArch();
}

HostUpdater& HostUpdater::shared() {
    static HostUpdater inst;
    return inst;
}

bool HostUpdater::isNewerSemver(const std::string& candidate, const std::string& current) {
    auto a = parseSemver(candidate);
    auto b = parseSemver(current);
    size_t n = std::max(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        int va = (i < a.size()) ? a[i] : 0;
        int vb = (i < b.size()) ? b[i] : 0;
        if (va != vb) return va > vb;
    }
    return false;
}

HostUpdateSnapshot HostUpdater::snapshot() {
    std::lock_guard<std::mutex> lk(mu_);
    return state_;
}

void HostUpdater::checkAsync() {
    std::thread([this]() { checkBlocking(5); }).detach();
}

HostUpdateSnapshot HostUpdater::checkBlocking(int timeoutSec) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        state_.state = "checking";
        state_.error.clear();
    }

    int rc = 0;
    std::string body = fetchGithubLatestJson(timeoutSec, &rc);

    std::lock_guard<std::mutex> lk(mu_);
    if (rc != 0 || body.empty()) {
        state_.state = "idle";
        state_.error = (rc == 127) ? "curl_missing" : "fetch_failed";
        return state_;
    }

    std::string tag = jsonGetString(body, "tag_name");
    std::string htmlUrl = jsonGetString(body, "html_url");
    if (tag.empty()) {
        state_.state = "idle";
        state_.error = "invalid_response";
        return state_;
    }

    state_.latestVersion = stripV(tag);
    if (!htmlUrl.empty()) state_.releaseUrl = htmlUrl;
    bool newer = isNewerSemver(state_.latestVersion, state_.currentVersion);
    state_.updateAvailable = newer;
    state_.manualUpdateRequired = newer;
    state_.state = newer ? "available" : "idle";
    state_.error.clear();
    HostLogger::shared().info("[updater] Checked: current=" + state_.currentVersion +
                              " latest=" + state_.latestVersion +
                              " update=" + (newer ? "true" : "false"));
    return state_;
}

} // namespace d2x
