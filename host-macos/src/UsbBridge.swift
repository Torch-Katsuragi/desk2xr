import Foundation

final class UsbBridgeManager: @unchecked Sendable {
    static let shared = UsbBridgeManager()

    private let lock = NSLock()
    private var timer: DispatchSourceTimer?
    private var tcpPort: UInt16 = DESK2XR_DEFAULT_TCP_PORT
    private var wiredActive: Bool = false
    private var bridgedSerials: Set<String> = []
    private var resolvedAdbPath: String?

    var isUsbWired: Bool {
        lock.lock()
        defer { lock.unlock() }
        return wiredActive
    }

    func start(tcpPort: UInt16) {
        lock.lock()
        self.tcpPort = tcpPort
        if timer != nil {
            lock.unlock()
            return
        }
        let t = DispatchSource.makeTimerSource(queue: DispatchQueue.global(qos: .utility))
        t.schedule(deadline: .now() + 1.0, repeating: 3.0)
        t.setEventHandler { [weak self] in
            self?.tick()
        }
        timer = t
        lock.unlock()
        t.resume()
    }

    func stop() {
        lock.lock()
        let t = timer
        timer = nil
        wiredActive = false
        bridgedSerials.removeAll()
        lock.unlock()
        t?.cancel()
    }

    private func findAdbPath() -> String? {
        if let cached = resolvedAdbPath, FileManager.default.isExecutableFile(atPath: cached) {
            return cached
        }
        let home = FileManager.default.homeDirectoryForCurrentUser.path
        let candidates = [
            "/opt/homebrew/bin/adb",
            "/usr/local/bin/adb",
            "\(home)/Library/Android/sdk/platform-tools/adb",
            "/usr/bin/adb"
        ]
        for c in candidates {
            if FileManager.default.isExecutableFile(atPath: c) {
                resolvedAdbPath = c
                return c
            }
        }
        return nil
    }

    private func runAdb(_ adb: String, args: [String]) -> (status: Int32, output: String) {
        let p = Process()
        p.executableURL = URL(fileURLWithPath: adb)
        p.arguments = args
        let pipe = Pipe()
        p.standardOutput = pipe
        p.standardError = pipe
        do {
            try p.run()
            p.waitUntilExit()
            let data = pipe.fileHandleForReading.readDataToEndOfFile()
            return (p.terminationStatus, String(data: data, encoding: .utf8) ?? "")
        } catch {
            return (-1, "")
        }
    }

    private func tick() {
        guard let adb = findAdbPath() else {
            lock.lock()
            wiredActive = false
            lock.unlock()
            return
        }
        let res = runAdb(adb, args: ["devices"])
        guard res.status == 0 else {
            lock.lock()
            wiredActive = false
            lock.unlock()
            return
        }

        var usbSerials: [String] = []
        for line in res.output.split(separator: "\n") {
            let trimmed = line.trimmingCharacters(in: .whitespacesAndNewlines)
            if trimmed.isEmpty || trimmed.hasPrefix("List of devices") || trimmed.hasPrefix("*") { continue }
            let parts = trimmed.split(whereSeparator: { $0 == "\t" || $0 == " " })
            if parts.count >= 2 && parts[1] == "device" {
                let serial = String(parts[0])
                if !serial.contains(":") { // USB device (not adb over TCP/IP)
                    usbSerials.append(serial)
                }
            }
        }

        lock.lock()
        let port = tcpPort
        let prevSerials = bridgedSerials
        lock.unlock()

        var activeNow = false
        var nextBridged = Set<String>()
        for s in usbSerials {
            // Clients find the USB bridge on 49152, then connect to the port reported by /api/info.
            // After a port fallback both must be forwarded; expose 49152 only once the real port works.
            let devicePorts = (port == DESK2XR_DEFAULT_TCP_PORT) ? [port] : [port, DESK2XR_DEFAULT_TCP_PORT]
            let forwarded = devicePorts.allSatisfy { devicePort in
                runAdb(adb, args: ["-s", s, "reverse", "tcp:\(devicePort)", "tcp:\(port)"]).status == 0
            }
            if forwarded {
                activeNow = true
                nextBridged.insert(s)
                if !prevSerials.contains(s) {
                    HostLogger.shared.info("[usb] ADB reverse active for \(s) (\(devicePorts.map(String.init).joined(separator: ", ")) -> \(port))")
                }
            }
        }

        lock.lock()
        wiredActive = activeNow
        bridgedSerials = nextBridged
        lock.unlock()
    }
}
