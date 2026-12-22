#include "config.hpp"
#include "gui_linux.hpp"
#include "http_server.hpp"
#include "mcp_core.hpp"
#include "mutter_backend.hpp"
#include "self_test.hpp"
#include "watchdog.hpp"
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

namespace {
std::atomic<bool> gQuit{false};

void onSignal(int) {
    gQuit.store(true);
}
} // namespace

int main(int argc, char** argv) {
    // Handle --mcp before watchdog or server startup so stdout stays pure JSON-RPC.
    {
        bool mcpFlag = false;
        uint16_t mcpMediaPort = 0;
        for (int i = 1; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg == "--mcp") {
                mcpFlag = true;
            } else if (arg == "--media-port" && i + 1 < argc) {
                mcpMediaPort = static_cast<uint16_t>(std::atoi(argv[++i]));
            }
        }
        if (mcpFlag) {
            desk2xr_mcp::McpServer mcp(d2x::DESK2XR_HOST_VERSION, mcpMediaPort);
            return mcp.run_stdio();
        }
    }

    uint16_t port = d2x::DESK2XR_DEFAULT_TCP_PORT;
    bool showQr = true;
    std::string nameOverride;
    std::string pinOverride;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--watchdog" && i + 2 < argc) {
            int readFd = std::atoi(argv[i + 1]);
            std::string statePath = argv[i + 2];
            return d2x::WatchdogClient::runWatchdogProcess(readFd, statePath);
        } else if (arg == "--show-ui") {
            return d2x::runLinuxCompanionUi(port);
        } else if (arg == "--install") {
            return d2x::installUserAutostart();
        } else if (arg == "--uninstall") {
            return d2x::uninstallUserAutostart();
        } else if (arg == "--e2e-test") {
            return d2x::runE2eTest();
        } else if (arg == "--self-test") {
            int rc = d2x::runSelfTest();
            return (rc == 0) ? d2x::runE2eTest() : rc;
        } else if (arg == "--no-qr" || arg == "--minimized") {
            showQr = false;
        } else if (arg == "--show-qr") {
            showQr = true;
        } else if (arg == "--port" && i + 1 < argc) {
            port = static_cast<uint16_t>(std::atoi(argv[++i]));
        } else if (arg == "--name" && i + 1 < argc) {
            nameOverride = argv[++i];
        } else if (arg == "--pin" && i + 1 < argc) {
            pinOverride = argv[++i];
        } else if (arg == "--help" || arg == "-h") {
            std::printf("Desk2XR Linux Host v%s\n"
                        "Usage: desk2xr-host [options]\n"
                        "  --port <port>     Preferred TCP port (default 49152)\n"
                        "  --name <name>     Override server display name\n"
                        "  --pin <6-digits>  Override 6-digit pairing PIN\n"
                        "  --no-qr           Suppress terminal ANSI QR banner\n"
                        "  --show-ui         Open GTK4 desktop QR pairing window\n"
                        "  --install         Enable user systemd autostart\n"
                        "  --uninstall       Disable user systemd autostart\n"
                        "  --self-test       Run automated self-tests and exit\n",
                        d2x::DESK2XR_HOST_VERSION);
            return 0;
        }
    }

    if (!nameOverride.empty() || !pinOverride.empty()) {
        d2x::ConfigStore::shared().setOverrides(nameOverride, pinOverride);
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    d2x::WatchdogClient::shared().start();

    d2x::Desk2XRHttpServer server;
    if (!server.start(port)) {
        d2x::WatchdogClient::shared().stopClean();
        return 1;
    }

    auto snap = d2x::ConfigStore::shared().snapshot();
    std::string qrUrl = d2x::makePairingQrUrl(server.tcpPort());
    auto ips = d2x::getLocalIPv4Addresses();
    std::string primaryIp = ips.empty() ? "127.0.0.1" : ips.front();

    std::printf("\n============================================================\n");
    std::printf("  Desk2XR Linux Host v%s\n", d2x::DESK2XR_HOST_VERSION);
    std::printf("  Host Name : %s\n", snap.config.server_name.c_str());
    std::printf("  Address   : %s:%u\n", primaryIp.c_str(), server.tcpPort());
    std::printf("  Pair PIN  : %s\n", snap.config.pairing_pin.c_str());
    std::printf("  QR URI    : %s\n", qrUrl.c_str());
    std::printf("============================================================\n");
    if (showQr) {
        d2x::printAnsiQrToTerminal(qrUrl);
    }

    while (!gQuit.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }

    d2x::HostLogger::shared().info("[main] Shutting down Desk2XR Linux Host...");
    server.stop();
    d2x::MutterDisplayManager::shared().shutdown();
    d2x::WatchdogClient::shared().stopClean();
    return 0;
}
