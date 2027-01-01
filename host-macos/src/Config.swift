import Foundation
import Darwin

let DESK2XR_HOST_VERSION = "0.5.2"
let DESK2XR_DEFAULT_TCP_PORT: UInt16 = 49152
let DESK2XR_DEFAULT_UDP_PORT: UInt16 = 49153

final class HostLogger: @unchecked Sendable {
    static let shared = HostLogger()
    private let lock = NSLock()
    private var fileHandle: FileHandle?
    private let dateFormatter: DateFormatter

    private init() {
        dateFormatter = DateFormatter()
        dateFormatter.dateFormat = "yyyy-MM-dd HH:mm:ss.SSS"
        let logsDir = FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent("Library/Logs", isDirectory: true)
        try? FileManager.default.createDirectory(at: logsDir, withIntermediateDirectories: true)
        let logUrl = logsDir.appendingPathComponent("Desk2XRHost.log")
        if !FileManager.default.fileExists(atPath: logUrl.path) {
            FileManager.default.createFile(atPath: logUrl.path, contents: nil)
        }
        fileHandle = try? FileHandle(forWritingTo: logUrl)
        fileHandle?.seekToEndOfFile()
    }

    func log(_ level: String, _ message: String) {
        lock.lock()
        defer { lock.unlock() }
        let ts = dateFormatter.string(from: Date())
        let line = "[\(ts)] [\(level)] \(message)\n"
        fputs(line, stdout)
        fflush(stdout)
        if let data = line.data(using: .utf8) {
            fileHandle?.write(data)
        }
    }

    func info(_ msg: String) { log("INFO", msg) }
    func warn(_ msg: String) { log("WARN", msg) }
    func err(_ msg: String)  { log("ERR", msg) }
}

struct HostConfig: Codable {
    var host_id: String
    var server_name: String
    var pairing_pin: String
    var paired_tokens: [String]
    var tailscale_enabled: Bool?
}

final class ConfigStore: @unchecked Sendable {
    static let shared = ConfigStore()
    private let lock = NSLock()
    private var config: HostConfig
    private var oneTimeKey: String
    private var pairFailCount: Int = 0
    private var pairLockoutUntil: Date = .distantPast
    private let configUrl: URL

    private init() {
        let appSupport = FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent("Library/Application Support/Desk2XRHost", isDirectory: true)
        try? FileManager.default.createDirectory(at: appSupport, withIntermediateDirectories: true)
        configUrl = appSupport.appendingPathComponent("config.json")

        if let data = try? Data(contentsOf: configUrl),
           let loaded = try? JSONDecoder().decode(HostConfig.self, from: data),
           !loaded.host_id.isEmpty,
           !loaded.pairing_pin.isEmpty {
            config = loaded
        } else {
            let hostName = Host.current().localizedName ?? ProcessInfo.processInfo.hostName
            let cleanName = hostName.replacingOccurrences(of: ".local", with: "")
            config = HostConfig(
                host_id: Self.randomHex(bytes: 8),
                server_name: cleanName.isEmpty ? "Mac" : cleanName,
                pairing_pin: Self.randomPin6(),
                paired_tokens: [],
                tailscale_enabled: false
            )
            try? Self.save(config, to: configUrl)
        }
        oneTimeKey = Self.randomHex(bytes: 6)
    }

    static func randomHex(bytes: Int) -> String {
        var buf = [UInt8](repeating: 0, count: bytes)
        _ = SecRandomCopyBytes(kSecRandomDefault, bytes, &buf)
        return buf.map { String(format: "%02x", $0) }.joined()
    }

    static func randomPin6() -> String {
        var val: UInt32 = 0
        _ = SecRandomCopyBytes(kSecRandomDefault, MemoryLayout<UInt32>.size, &val)
        return String(format: "%06u", val % 1_000_000)
    }

    private static func save(_ cfg: HostConfig, to url: URL) throws {
        let enc = JSONEncoder()
        enc.outputFormatting = [.prettyPrinted, .sortedKeys]
        let data = try enc.encode(cfg)
        try data.write(to: url, options: .atomic)
    }

    func snapshot() -> (config: HostConfig, otk: String) {
        lock.lock()
        defer { lock.unlock() }
        return (config, oneTimeKey)
    }

    func isAuthorized(token: String) -> Bool {
        guard !token.isEmpty else { return false }
        lock.lock()
        defer { lock.unlock() }
        return config.paired_tokens.contains { constantTimeEquals($0, token) }
    }

    func isTailscaleEnabled() -> Bool {
        lock.lock()
        defer { lock.unlock() }
        return config.tailscale_enabled ?? false
    }

    func setTailscaleEnabled(_ enabled: Bool) {
        lock.lock()
        defer { lock.unlock() }
        if (config.tailscale_enabled ?? false) == enabled { return }
        config.tailscale_enabled = enabled
        try? Self.save(config, to: configUrl)
    }

    enum PairOutcome {
        case success(token: String, hostId: String, name: String)
        case invalidPin
        case lockedOut
    }

    func attemptPair(pin: String, otk: String) -> PairOutcome {
        lock.lock()
        defer { lock.unlock() }
        let now = Date()
        if now < pairLockoutUntil {
            return .lockedOut
        }
        let otkValid = !otk.isEmpty && constantTimeEquals(otk, oneTimeKey)
        let pinValid = !pin.isEmpty && constantTimeEquals(pin, config.pairing_pin)
        if !otkValid && !pinValid {
            pairFailCount += 1
            if pairFailCount >= 5 {
                pairLockoutUntil = now.addingTimeInterval(60)
                pairFailCount = 0
                oneTimeKey = Self.randomHex(bytes: 6)
            }
            return .invalidPin
        }
        pairFailCount = 0
        if otkValid {
            oneTimeKey = Self.randomHex(bytes: 6)
        }
        let tok = Self.randomHex(bytes: 24)
        config.paired_tokens.append(tok)
        try? Self.save(config, to: configUrl)
        return .success(token: tok, hostId: config.host_id, name: config.server_name)
    }

    func registerEphemeralTestTokenForE2E() -> String {
        lock.lock()
        defer { lock.unlock() }
        let tok = "e2e_" + Self.randomHex(bytes: 16)
        config.paired_tokens.append(tok)
        return tok
    }

    func removeEphemeralTestTokenForE2E(_ tok: String) {
        lock.lock()
        defer { lock.unlock() }
        config.paired_tokens.removeAll { $0 == tok }
    }
}

func constantTimeEquals(_ a: String, _ b: String) -> Bool {
    let ab = Array(a.utf8)
    let bb = Array(b.utf8)
    guard ab.count == bb.count else { return false }
    var diff: UInt8 = 0
    for i in 0..<ab.count { diff |= ab[i] ^ bb[i] }
    return diff == 0
}

func jsonEscape(_ s: String) -> String {
    var out = ""
    out.reserveCapacity(s.count + 8)
    for ch in s.unicodeScalars {
        switch ch {
        case "\"": out += "\\\""
        case "\\": out += "\\\\"
        case "\n": out += "\\n"
        case "\r": out += "\\r"
        case "\t": out += "\\t"
        default:
            if ch.value < 0x20 {
                out += String(format: "\\u%04x", ch.value)
            } else {
                out.unicodeScalars.append(ch)
            }
        }
    }
    return out
}

func ipv4Priority(_ ip: String) -> Int {
    if ip.hasPrefix("192.168.") { return 0 }
    if ip.hasPrefix("10.") { return 1 }
    if ip.hasPrefix("172.") {
        let parts = ip.split(separator: ".")
        if parts.count >= 2, let second = Int(parts[1]), second >= 16 && second <= 31 {
            return 2
        }
    }
    if ip.hasPrefix("100.") { return 3 }
    return 4
}

func getLocalIPv4Addresses() -> [String] {
    var result: [String] = []
    var ifaddr: UnsafeMutablePointer<ifaddrs>?
    guard getifaddrs(&ifaddr) == 0, let first = ifaddr else { return result }
    defer { freeifaddrs(ifaddr) }

    var ptr: UnsafeMutablePointer<ifaddrs>? = first
    while let cur = ptr {
        let flags = Int32(cur.pointee.ifa_flags)
        let isUp = (flags & IFF_UP) != 0
        let isLoopback = (flags & IFF_LOOPBACK) != 0
        if isUp && !isLoopback, let sa = cur.pointee.ifa_addr, sa.pointee.sa_family == UInt8(AF_INET) {
            var addr = sa.withMemoryRebound(to: sockaddr_in.self, capacity: 1) { $0.pointee.sin_addr }
            var buf = [CChar](repeating: 0, count: Int(INET_ADDRSTRLEN))
            if inet_ntop(AF_INET, &addr, &buf, socklen_t(INET_ADDRSTRLEN)) != nil {
                let ip = String(cString: buf)
                if !ip.hasPrefix("127.") && !ip.hasPrefix("169.254.") && !result.contains(ip) {
                    result.append(ip)
                }
            }
        }
        ptr = cur.pointee.ifa_next
    }
    result.sort { ipv4Priority($0) < ipv4Priority($1) }
    return result
}

func isTailscaleCgnatIp(_ ip: String) -> Bool {
    let parts = ip.split(separator: ".", omittingEmptySubsequences: false)
    guard parts.count == 4 else { return false }
    var octets: [Int] = []
    for p in parts {
        guard let v = Int(p), v >= 0 && v <= 255, String(v) == p else { return false }
        octets.append(v)
    }
    return octets[0] == 100 && octets[1] >= 64 && octets[1] <= 127
}

func getOsTailscaleIPv4Addresses() -> [String] {
    var result: [String] = []
    var ifaddr: UnsafeMutablePointer<ifaddrs>?
    guard getifaddrs(&ifaddr) == 0, let first = ifaddr else { return result }
    defer { freeifaddrs(ifaddr) }

    var ptr: UnsafeMutablePointer<ifaddrs>? = first
    while let cur = ptr {
        let flags = Int32(cur.pointee.ifa_flags)
        let isUp = (flags & IFF_UP) != 0
        let isLoopback = (flags & IFF_LOOPBACK) != 0
        if isUp && !isLoopback, let sa = cur.pointee.ifa_addr, sa.pointee.sa_family == UInt8(AF_INET) {
            let name = String(cString: cur.pointee.ifa_name).lowercased()
            let looksLikeVpn = name.hasPrefix("utun") || name.hasPrefix("tailscale") || name.hasPrefix("wg")
            if looksLikeVpn {
                var addr = sa.withMemoryRebound(to: sockaddr_in.self, capacity: 1) { $0.pointee.sin_addr }
                var buf = [CChar](repeating: 0, count: Int(INET_ADDRSTRLEN))
                if inet_ntop(AF_INET, &addr, &buf, socklen_t(INET_ADDRSTRLEN)) != nil {
                    let ip = String(cString: buf)
                    if isTailscaleCgnatIp(ip) && !result.contains(ip) {
                        result.append(ip)
                    }
                }
            }
        }
        ptr = cur.pointee.ifa_next
    }
    return result
}

func mergeEffectiveHostIps(_ localIps: [String], embeddedTsIp: String) -> [String] {
    var merged = localIps
    if !embeddedTsIp.isEmpty && isTailscaleCgnatIp(embeddedTsIp) && !merged.contains(embeddedTsIp) {
        merged.append(embeddedTsIp)
    }
    merged.sort { ipv4Priority($0) < ipv4Priority($1) }
    return merged
}

func pickPairingQrIps(_ ips: [String]) -> [String] {
    let lan = ips.filter { !isTailscaleCgnatIp($0) }
    let ts = ips.filter { isTailscaleCgnatIp($0) }
    if !lan.isEmpty {
        return Array(lan.prefix(2)) + Array(ts.prefix(1))
    }
    return Array(ts.prefix(2))
}

func ipv4ListToJson(_ ips: [String]) -> String {
    "[" + ips.map { "\"\(jsonEscape($0))\"" }.joined(separator: ",") + "]"
}
