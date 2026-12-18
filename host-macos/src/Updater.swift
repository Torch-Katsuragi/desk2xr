import Foundation

struct HostUpdateSnapshot {
    var currentVersion: String = DESK2XR_HOST_VERSION
    var latestVersion: String = DESK2XR_HOST_VERSION
    var updateAvailable: Bool = false
    var manualUpdateRequired: Bool = false
    var state: String = "idle"
    var progress: Int = 0
    var error: String = ""
    var releaseUrl: String = "https://github.com/Torch-Katsuragi/desk2xr/releases/latest"
    var hostArch: String = {
        #if arch(arm64)
        return "arm64"
        #else
        return "x86_64"
        #endif
    }()

    func toJsonFields() -> String {
        return "\"version\":\"\(jsonEscape(currentVersion))\"," +
               "\"update_available\":\(updateAvailable ? "true" : "false")," +
               "\"manual_update_required\":\(manualUpdateRequired ? "true" : "false")," +
               "\"latest_version\":\"\(jsonEscape(latestVersion))\"," +
               "\"state\":\"\(jsonEscape(state))\"," +
               "\"progress\":\(progress)," +
               "\"error\":\"\(jsonEscape(error))\"," +
               "\"update_state\":\"\(jsonEscape(state))\"," +
               "\"update_progress\":\(progress)," +
               "\"update_error\":\"\(jsonEscape(error))\"," +
               "\"host_arch\":\"\(jsonEscape(hostArch))\""
    }
}

final class HostUpdater: @unchecked Sendable {
    static let shared = HostUpdater()

    private let lock = NSLock()
    private var state = HostUpdateSnapshot()

    func snapshot() -> HostUpdateSnapshot {
        lock.lock()
        defer { lock.unlock() }
        return state
    }

    static func stripPrefix(_ v: String) -> String {
        let s = v.trimmingCharacters(in: .whitespacesAndNewlines)
        if s.hasPrefix("v") || s.hasPrefix("V") {
            return String(s.dropFirst())
        }
        return s
    }

    static func isNewer(_ candidate: String, than current: String) -> Bool {
        let a = stripPrefix(candidate).split(separator: ".").map { Int($0.prefix(while: { $0.isNumber })) ?? 0 }
        let b = stripPrefix(current).split(separator: ".").map { Int($0.prefix(while: { $0.isNumber })) ?? 0 }
        let n = max(a.count, b.count)
        for i in 0..<n {
            let va = i < a.count ? a[i] : 0
            let vb = i < b.count ? b[i] : 0
            if va != vb { return va > vb }
        }
        return false
    }

    func checkAsync() {
        DispatchQueue.global(qos: .utility).async {
            _ = self.checkBlocking(timeoutSec: 5.0)
        }
    }

    @discardableResult
    func checkBlocking(timeoutSec: Double = 4.5) -> HostUpdateSnapshot {
        lock.lock()
        state.state = "checking"
        state.error = ""
        lock.unlock()

        guard let url = URL(string: "https://api.github.com/repos/Torch-Katsuragi/desk2xr/releases/latest") else {
            return snapshot()
        }
        var req = URLRequest(url: url, timeoutInterval: timeoutSec)
        req.setValue("Desk2XR-macOS-Host/\(DESK2XR_HOST_VERSION)", forHTTPHeaderField: "User-Agent")
        req.setValue("application/vnd.github+json", forHTTPHeaderField: "Accept")

        let sem = DispatchSemaphore(value: 0)
        var resultData: Data?
        var resultErr: Error?
        var statusCode = 0

        let task = URLSession.shared.dataTask(with: req) { data, resp, err in
            resultData = data
            resultErr = err
            statusCode = (resp as? HTTPURLResponse)?.statusCode ?? 0
            sem.signal()
        }
        task.resume()
        _ = sem.wait(timeout: .now() + timeoutSec + 0.5)

        lock.lock()
        defer { lock.unlock() }

        if let err = resultErr {
            state.state = "error"
            state.error = err.localizedDescription
            return state
        }
        guard statusCode == 200, let data = resultData,
              let obj = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any],
              let tag = obj["tag_name"] as? String else {
            state.state = "idle"
            state.error = statusCode > 0 ? "http_\(statusCode)" : "timeout"
            return state
        }

        let latest = Self.stripPrefix(tag)
        state.latestVersion = latest.isEmpty ? DESK2XR_HOST_VERSION : latest
        if let htmlUrl = obj["html_url"] as? String, !htmlUrl.isEmpty {
            state.releaseUrl = htmlUrl
        }
        let newer = Self.isNewer(state.latestVersion, than: state.currentVersion)
        state.updateAvailable = newer
        state.manualUpdateRequired = newer
        state.state = newer ? "available" : "idle"
        state.error = ""
        HostLogger.shared.info("[updater] Checked: current=\(state.currentVersion) latest=\(state.latestVersion) update=\(newer)")
        return state
    }
}
