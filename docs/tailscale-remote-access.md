# Built-in Tailscale Remote Access & Public Wi-Fi Guide

Desk2XR includes optional, zero-VPN built-in Tailscale (`tsnet`, BSD-3-Clause) support across all four supported platforms (Windows Host, macOS Host, Ubuntu Linux Host, and Android XR client) so you can stream remotely even when neither device has the OS-wide Tailscale app installed.

---

## 1. Architecture Overview

| Layer | Component | Transport / Notes |
| --- | --- | --- |
| Shared Go core | `tsbridge/internal/tscore/` | `tailscale.com/tsnet` node lifecycle, persistent `tsnet-state/`, peer list, health diagnostics |
| Windows Host sidecar | `tsbridge/cmd/desk2xr-tsbridge/` + `host-windows/src/tsbridge_win.hpp` | Userspace TCP (`:49152`) & UDP (`:49153`) relay spawned automatically by `desk2xr-host.exe` when enabled and OS Tailscale is absent; injects a per-boot random-secret verified `X-Desk2XR-TsBridge-Peer` header (`100.x.y.z`) so WAN/Tailscale ABR is never spoofed as USB loopback |
| macOS Host sidecar | `tsbridge/cmd/desk2xr-tsbridge/` + `host-macos/src/TsBridgeSupervisor.swift` | Bundled inside `Desk2XRHost.app/Contents/Resources/tsbridge/desk2xr-tsbridge` (signed with the app bundle); state persisted under `~/Library/Application Support/Desk2XRHost/tsnet-state`; controlled from the menu bar or `/api/tailscale/*` |
| Ubuntu Linux Host sidecar | `tsbridge/cmd/desk2xr-tsbridge/` + `host-linux/src/tsbridge_linux.hpp/.cpp` | Installed at `/usr/lib/desk2xr/tsbridge/desk2xr-tsbridge` (`.deb`) or `~/.local/lib/desk2xr/tsbridge/desk2xr-tsbridge` (`.tar.gz`); `prctl(PR_SET_PDEATHSIG, SIGTERM)` lifecycle guard; state persisted under `~/.local/share/Desk2XRHost/tsnet-state`; controlled from the GTK4 UI or `/api/tailscale/*` |
| Android XR embedded lib | `tsbridge/cmd/android-jni/` + `EmbeddedTailscaleManager.kt` + `Desk2XRNet.kt` | 16 KB page-aligned `libdesk2xr_tsnet.so` (`arm64-v8a`) running completely in userspace (`gVisor netstack`) with zero `VpnService` permission and zero VPN slot conflict; exposes localhost authenticated SOCKS5, HTTP gateway, and UDP relay sockets |
| Staging scripts | `scripts/Stage-TsBridge.ps1` / `scripts/stage_tsbridge.sh` | Cross-compiles slimmed Go binaries (`-trimpath -ldflags="-s -w"` + expanded `ts_omit_*` tags including `ts_omit_logtail`) and bundles `NOTICE.txt` |

### OS Tailscale Coexistence

- All hosts (Windows, macOS, Linux) and Android XR automatically detect if OS-level Tailscale is already active (an UP interface carrying a `100.64.0.0/10` CGNAT address).
- When OS Tailscale is running, Desk2XR yields immediately to the OS route (`mode: "os_tailscale"` / `OS_ACTIVE`) for zero double-encapsulation overhead.
- When OS Tailscale is absent or stopped, Desk2XR uses its built-in `tsnet` node automatically.

### One-Time Sign-In & Persistence

- Sign in once from Settings (`PC Connection -> Tailscale Remote Access`) on Android XR or from the host tray / menu bar / GTK4 companion UI / API (`/api/tailscale/config`).
- Node credentials are stored locally:
  - Windows: `{dataDir}\tsnet-state`
  - macOS: `~/Library/Application Support/Desk2XRHost/tsnet-state`
  - Linux: `~/.local/share/Desk2XRHost/tsnet-state`
  - Android XR: `files/tsnet-state` (app private storage)
- Subsequent app restarts, sleeps, and host updates reconnect automatically without re-authentication.
- Pairing QR codes include both local LAN (`192.168.x.x`) and Tailscale (`100.x.y.z`) addresses when available.
- Cold startup note: when reconnecting from persisted state on a new network, `tsnet` typically takes 4–15 seconds (bootstrap DNS + control-plane registration + netmap sync) before peers appear online.

### Binary Size Pruning

`scripts/Stage-TsBridge.ps1` and `scripts/stage_tsbridge.sh` build with an expanded `ts_omit_*` tag set (omitting unused CLI, cloud, SSH, Serve, Taildrop, Drive, WebClient, and `logtail` telemetry packages) while preserving `netstack`, NAT traversal, port mapping, DNS, caching, and Android `netmon` support:

- `windows/amd64` `desk2xr-tsbridge.exe`: `21.54 MB` -> `16.53 MB` (`-23.3%`)
- `android/arm64` `libdesk2xr_tsnet.so`: `21.11 MB` -> `16.75 MB` (`-20.7%`)
- `darwin/arm64` `desk2xr-tsbridge`: `15.29 MB`
- `linux/amd64` `desk2xr-tsbridge`: `16.26 MB`
- `linux/arm64` `desk2xr-tsbridge`: `15.13 MB`

---

## 2. Public Wi-Fi, CGNAT & DERP Relay Limitations

Real-world testing on public Wi-Fi hotspots (captive-portal / shared AP networks) exposed structural behaviors that affect any remote streaming protocol built on WireGuard/Tailscale:

### A. Aggressive UDP NAT Expiry & UDP Blocking
- Many public Wi-Fi gateways expire idle UDP mappings after ~20–30 seconds or block direct peer-to-peer UDP hole punching altogether (symmetric NAT / AP client isolation).
- Tailscale automatically falls back from direct P2P UDP to a DERP relay over TCP `443`.
- While functional for desktop work, TCP-443 DERP adds relay latency, jitter, and TCP-over-TCP head-of-line blocking compared to direct WireGuard UDP.

### B. Multi-WAN / Captive Gateway DERP Home-Region Flapping
- Observed on real public Wi-Fi: during active streaming, the gateway briefly changed outbound UDP reachability (`udp=true -> false -> true`), causing `tsnet` to re-probe and switch DERP regions (for example `#7 -> #3 -> #5` and reconnecting the primary DERP socket).
- During that 3–10 second control/relay transition, brand-new TCP dials (`fetchSources`, `pingHost`, or secondary `/input` socket opens) can hit `context deadline exceeded` or `SocketTimeoutException` even though the peer itself is still online on the tailnet.
- Note that simultaneous USB-wired connections (`adb reverse` over `127.0.0.1`) remain completely unaffected during Wi-Fi/DERP flaps.

### C. Cold-Start Bootstrap DNS Latency
- On networks where public DNS is slow or filtered, `tsnet` falls back to its built-in DERP bootstrap DNS before completing `RegisterReq`, adding several seconds on cold app launch.

---

## 3. Built-in Mitigations in Desk2XR

- **Tailscale/WAN-aware Adaptive Bitrate (ABR)**: Loopback sidecar headers carry the real `100.x.y.z` peer IP on Windows, macOS, and Linux so hosts properly engage Tailscale direct vs. WAN relay ABR tiers instead of misclassifying remote clients as USB wired.
- **Deduplicated & USB-First Discovery**: `HostDiscovery` probes USB loopback first so USB-connected hosts never waste DERP dials on themselves, skips dialing Tailscale addresses while the embedded node is still in `NoState`/`STARTING`, skips peers already reported offline in the netmap, and deduplicates `SavedHost` addresses against `EmbeddedTailscaleManager.onlinePeerIps()`.
- **Heartbeat Miss Grace & Rescan Queueing**: Background 36-second heartbeats keep online Tailscale peer tabs alive for up to 3 consecutive missed probes during transient DERP flaps, and queue `pendingOnlineRescan` when peers come online mid-scan.
- **Retry & Timeout Tuning**: `fetchSources` (7.5s), `pingHost` (5.5s), `StreamPanelMediaNet` TCP connect (7.0s), and UDP `KUI1OK` probe (650ms) use Tailscale-specific timeouts, with up to 3 connection attempts before showing an error while keeping online Tailscale tabs visible.
- **Zero-Packet Codec Guard**: A transient 0-packet network stall never falsely downgrades `hevc10` / `av1` to `h264`.
- **Android `netmon` Default-Route Sync**: Android's `ConnectivityManager.getLinkProperties` feeds the active interface and IPv4 gateway directly to `tailscale.com/net/netmon` so Wi-Fi/hotspot switches trigger fast rebinding without `/proc/net/route`.
- **Encrypted Input & Correct Relay Port**: AES-256-GCM UDP mouse/gamepad/ABR feedback packets route through the embedded `nativeOpenUdpRelay` loopback port (`effectiveUdpPort`), backed by an automatic TCP `/input` lane over SOCKS5 (`Dedicated Tailscale TCP input lane`).
- **Explicit Host Audio Preference Respected**: An explicit per-host `speaker_on_<hostKey> = false` preference is honored even when connecting to an `AR Only` host.
- **35-Language Tailscale UI**: All Tailscale settings strings are localized across all 35 supported UI languages in `AppI18nTailscaleTranslations.kt`.

---

## 4. Recommendations for Best Remote Performance

1. **Prefer a 5 GHz mobile hotspot or private Wi-Fi** over shared public Wi-Fi whenever possible — mobile hotspots typically avoid aggressive DERP flapping and shared AP congestion.
2. **Allow UDP port mapping on the home router** (UPnP / NAT-PMP / standard outbound UDP `41641`) so peers establish direct WireGuard P2P instead of TCP-443 DERP relay.
3. **Expect lower effective bitrate on DERP relays**: Desk2XR's ABR automatically adapts on static desktops (`0.1–1.5 Mbps`) and scales up during motion while keeping low decode latency.
4. **Host scope**: On Windows, built-in `desk2xr-tsbridge.exe` runs inside the logged-in user session and auto-starts via `HKCU\...\Run`. On macOS and Linux, the sidecar runs alongside `Desk2XRHost`. Cold pre-logon access (before OS sign-in) is outside this sidecar's scope.
5. **Security & firewall**: On Windows, the installer adds a firewall allow rule for `{app}\tsbridge\desk2xr-tsbridge.exe`. All host sidecar control APIs and the Android XR SOCKS5/HTTP gateways bind strictly to `127.0.0.1` and require a per-boot random secret.
