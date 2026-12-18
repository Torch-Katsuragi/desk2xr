import Foundation
import AppKit
import CoreGraphics
import CryptoKit

struct ClipboardSnapshot {
    var seq: UInt64
    var kind: String // "", "text", "image", "files"
    var hash: String
    var filesBytes: UInt64
    var filesCount: Int
}

enum D2xfWire {
    static let magic: UInt32 = 0x46583244     // "D2XF"
    static let endMagic: UInt32 = 0x46444E45  // "ENDF"
    static let version: UInt32 = 1
    static let maxEntries = 256
    static let maxTotalBytes: UInt64 = 256 * 1024 * 1024

    static func isSafeRelPath(_ rel: String) -> Bool {
        guard !rel.isEmpty, rel.utf8.count <= 240 else { return false }
        if rel.hasPrefix("/") || rel.hasSuffix("/") || rel.contains("\\") || rel.contains("\0") { return false }
        for seg in rel.split(separator: "/") {
            if seg.isEmpty || seg == "." || seg == ".." || seg.contains(":") { return false }
        }
        return true
    }

    static func unixToFiletimeTicks(_ unixSec: TimeInterval) -> UInt64 {
        let clamped = max(0.0, unixSec + 11644473600.0)
        return UInt64(clamped * 10_000_000.0)
    }

    static func encodeBundle(from rootUrls: [URL]) -> (data: Data, totalBytes: UInt64, count: Int, hash: String)? {
        struct Entry {
            let relPath: String
            let isDir: Bool
            let url: URL
            let size: UInt64
            let mtimeTicks: UInt64
        }
        let fm = FileManager.default
        var entries: [Entry] = []
        var totalData: UInt64 = 0
        var manifestSig = ""

        func walk(_ url: URL, rel: String, depth: Int) {
            if depth > 16 || entries.count >= maxEntries { return }
            guard let vals = try? url.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey, .fileSizeKey, .contentModificationDateKey]) else { return }
            if vals.isSymbolicLink == true { return }
            guard isSafeRelPath(rel) else { return }
            let isDir = vals.isDirectory == true
            let mtime = unixToFiletimeTicks(vals.contentModificationDate?.timeIntervalSince1970 ?? 0)
            if isDir {
                entries.append(Entry(relPath: rel, isDir: true, url: url, size: 0, mtimeTicks: mtime))
                manifestSig += "D:\(rel)|"
                if let children = try? fm.contentsOfDirectory(at: url, includingPropertiesForKeys: nil, options: [.skipsHiddenFiles]) {
                    for c in children.sorted(by: { $0.lastPathComponent < $1.lastPathComponent }) {
                        walk(c, rel: "\(rel)/\(c.lastPathComponent)", depth: depth + 1)
                    }
                }
            } else {
                let sz = UInt64(max(0, vals.fileSize ?? 0))
                if totalData + sz > maxTotalBytes { return }
                totalData += sz
                entries.append(Entry(relPath: rel, isDir: false, url: url, size: sz, mtimeTicks: mtime))
                manifestSig += "F:\(rel):\(sz):\(mtime)|"
            }
        }

        for r in rootUrls {
            walk(r, rel: r.lastPathComponent, depth: 0)
        }
        guard !entries.isEmpty else { return nil }

        var out = Data(capacity: Int(min(totalData + 4096, 32 * 1024 * 1024)))
        func appendLE<T: FixedWidthInteger>(_ v: T) {
            var le = v.littleEndian
            withUnsafeBytes(of: &le) { out.append(contentsOf: $0) }
        }
        appendLE(magic)
        appendLE(version)
        appendLE(UInt32(entries.count))
        appendLE(UInt32(0))

        for e in entries {
            let pathBytes = Data(e.relPath.utf8)
            var fileData = Data()
            if !e.isDir {
                guard let loaded = try? Data(contentsOf: e.url) else { continue }
                fileData = loaded
            }
            out.append(e.isDir ? 1 : 0)
            out.append(0)
            appendLE(UInt16(pathBytes.count))
            appendLE(e.mtimeTicks)
            appendLE(UInt64(fileData.count))
            out.append(pathBytes)
            if !fileData.isEmpty { out.append(fileData) }
            appendLE(endMagic)
        }

        var h2 = SHA256(); h2.update(data: Data("F:".utf8)); h2.update(data: Data(manifestSig.utf8)); let digest = h2.finalize()
        let h = digest.prefix(8).map { String(format: "%02x", $0) }.joined()
        return (out, totalData, entries.count, h)
    }

    static func decodeAndStage(_ data: Data) -> [URL]? {
        guard data.count >= 16 else { return nil }
        return data.withUnsafeBytes { raw -> [URL]? in
            let m = UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: 0, as: UInt32.self))
            let v = UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: 4, as: UInt32.self))
            let count = Int(UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: 8, as: UInt32.self)))
            guard m == magic, v == version, count > 0, count <= maxEntries else { return nil }

            let stageRoot = FileManager.default.homeDirectoryForCurrentUser
                .appendingPathComponent("Library/Caches/Desk2XRHost/clip-stage/\(UUID().uuidString)", isDirectory: true)
            try? FileManager.default.createDirectory(at: stageRoot, withIntermediateDirectories: true)

            var offset = 16
            var topLevelNames: [String] = []
            var seenTop = Set<String>()

            for _ in 0..<count {
                guard offset + 20 <= data.count else { return nil }
                let typ = raw[offset]
                let pathLen = Int(UInt16(littleEndian: raw.loadUnaligned(fromByteOffset: offset + 2, as: UInt16.self)))
                let dataLen = Int(UInt64(littleEndian: raw.loadUnaligned(fromByteOffset: offset + 12, as: UInt64.self)))
                offset += 20
                guard pathLen > 0, offset + pathLen + dataLen + 4 <= data.count else { return nil }

                let relData = data.subdata(in: offset..<(offset + pathLen))
                offset += pathLen
                guard let rel = String(data: relData, encoding: .utf8), isSafeRelPath(rel) else { return nil }

                let payload = dataLen > 0 ? data.subdata(in: offset..<(offset + dataLen)) : Data()
                offset += dataLen

                let endM = UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: offset, as: UInt32.self))
                offset += 4
                guard endM == endMagic else { return nil }

                let dest = stageRoot.appendingPathComponent(rel)
                if typ == 1 {
                    try? FileManager.default.createDirectory(at: dest, withIntermediateDirectories: true)
                } else {
                    try? FileManager.default.createDirectory(at: dest.deletingLastPathComponent(), withIntermediateDirectories: true)
                    try? payload.write(to: dest, options: .atomic)
                }
                if let top = rel.split(separator: "/").first.map(String.init), !seenTop.contains(top) {
                    seenTop.insert(top)
                    topLevelNames.append(top)
                }
            }
            return topLevelNames.map { stageRoot.appendingPathComponent($0) }
        }
    }
}

final class ClipboardSyncManager: @unchecked Sendable {
    static let shared = ClipboardSyncManager()
    private let lock = NSLock()
    private var seq: UInt64 = 0
    private var kind: String = ""
    private var hash: String = ""
    private var filesBytes: UInt64 = 0
    private var filesCount: Int = 0
    private var lastChangeCount: Int = -1
    private var ignoreChangeCount: Int = -1
    private var suppressUntilNs: UInt64 = 0
    private var timer: DispatchSourceTimer?

    private init() {}

    func start() {
        lock.lock()
        if timer != nil {
            lock.unlock()
            return
        }
        lastChangeCount = NSPasteboard.general.changeCount
        let t = DispatchSource.makeTimerSource(queue: DispatchQueue.global(qos: .utility))
        t.schedule(deadline: .now() + 0.3, repeating: 0.3)
        t.setEventHandler { [weak self] in
            self?.pollPasteboard()
        }
        timer = t
        lock.unlock()
        t.resume()
    }

    func stop() {
        lock.lock()
        let t = timer
        timer = nil
        lock.unlock()
        t?.cancel()
    }

    func snapshot() -> ClipboardSnapshot {
        lock.lock()
        defer { lock.unlock() }
        return ClipboardSnapshot(seq: seq, kind: kind, hash: hash, filesBytes: filesBytes, filesCount: filesCount)
    }

    private func readFileUrls() -> [URL] {
        let pb = NSPasteboard.general
        let opts: [NSPasteboard.ReadingOptionKey: Any] = [.urlReadingFileURLsOnly: true]
        guard let objs = pb.readObjects(forClasses: [NSURL.self], options: opts) as? [URL] else { return [] }
        return objs.filter { $0.isFileURL }
    }

    private func pollPasteboard() {
        let nowNs = DispatchTime.now().uptimeNanoseconds
        let curCount = NSPasteboard.general.changeCount
        lock.lock()
        if curCount == lastChangeCount {
            lock.unlock()
            return
        }
        lastChangeCount = curCount
        if curCount == ignoreChangeCount || nowNs < suppressUntilNs {
            if curCount == ignoreChangeCount { ignoreChangeCount = -1 }
            lock.unlock()
            return
        }
        lock.unlock()

        let fileUrls = readFileUrls()
        if !fileUrls.isEmpty, let bundle = D2xfWire.encodeBundle(from: fileUrls) {
            lock.lock()
            if bundle.hash != hash {
                seq += 1
                kind = "files"
                hash = bundle.hash
                filesBytes = bundle.totalBytes
                filesCount = bundle.count
            }
            lock.unlock()
            return
        }

        if let (_, payload, payloadHash, payloadKind) = readCurrentPayload() {
            guard !payload.isEmpty else { return }
            lock.lock()
            if payloadHash != hash {
                seq += 1
                kind = payloadKind
                hash = payloadHash
                filesBytes = 0
                filesCount = 0
            }
            lock.unlock()
        }
    }

    func readCurrentFilesBundle() -> (data: Data, hash: String)? {
        let urls = readFileUrls()
        guard !urls.isEmpty, let b = D2xfWire.encodeBundle(from: urls) else { return nil }
        return (b.data, b.hash)
    }

    func writeFilesBundle(_ data: Data, doPaste: Bool) -> Bool {
        guard let urls = D2xfWire.decodeAndStage(data), !urls.isEmpty else { return false }
        lock.lock()
        let pb = NSPasteboard.general
        pb.clearContents()
        let ok = pb.writeObjects(urls as [NSURL])
        if ok {
            let newCount = pb.changeCount
            let h = shortSha256(prefix: "F:", data: data)
            ignoreChangeCount = newCount
            lastChangeCount = newCount
            suppressUntilNs = DispatchTime.now().uptimeNanoseconds + 1_500_000_000
            kind = "files"
            hash = h
            filesCount = urls.count
        }
        lock.unlock()
        if ok && doPaste { sendCmdV() }
        return ok
    }

    func readCurrentPayload() -> (mime: String, bytes: Data, hash: String, kind: String)? {
        let pb = NSPasteboard.general
        if !readFileUrls().isEmpty { return nil }
        if let str = pb.string(forType: .string), !str.isEmpty {
            let data = Data(str.utf8)
            return ("text/plain; charset=utf-8", data, shortSha256(prefix: "T:", data: data), "text")
        }
        if let pngData = pb.data(forType: .png), !pngData.isEmpty {
            return ("image/png", pngData, shortSha256(prefix: "I:", data: pngData), "image")
        }
        if let tiffData = pb.data(forType: .tiff),
           let rep = NSBitmapImageRep(data: tiffData),
           let pngData = rep.representation(using: .png, properties: [:]) {
            return ("image/png", pngData, shortSha256(prefix: "I:", data: pngData), "image")
        }
        return nil
    }

    func readUtf8Text() -> String {
        return NSPasteboard.general.string(forType: .string) ?? ""
    }

    func writeUtf8Text(_ text: String, doPaste: Bool) -> Bool {
        lock.lock()
        let pb = NSPasteboard.general
        pb.clearContents()
        let ok = pb.setString(text, forType: .string)
        if ok {
            let newCount = pb.changeCount
            let h = shortSha256(prefix: "T:", data: Data(text.utf8))
            ignoreChangeCount = newCount
            lastChangeCount = newCount
            suppressUntilNs = DispatchTime.now().uptimeNanoseconds + 1_500_000_000
            kind = "text"
            hash = h
            filesBytes = 0
            filesCount = 0
        }
        lock.unlock()
        if ok && doPaste { sendCmdV() }
        return ok
    }

    func writePng(_ pngData: Data, doPaste: Bool) -> Bool {
        guard let img = NSImage(data: pngData) else { return false }
        let tiff = img.tiffRepresentation
        lock.lock()
        let pb = NSPasteboard.general
        pb.clearContents()
        pb.setData(pngData, forType: .png)
        if let t = tiff { pb.setData(t, forType: .tiff) }
        let newCount = pb.changeCount
        let h = shortSha256(prefix: "I:", data: pngData)
        ignoreChangeCount = newCount
        lastChangeCount = newCount
        suppressUntilNs = DispatchTime.now().uptimeNanoseconds + 1_500_000_000
        kind = "image"
        hash = h
        filesBytes = 0
        filesCount = 0
        lock.unlock()
        if doPaste { sendCmdV() }
        return true
    }

    private func sendCmdV() {
        usleep(40_000)
        if let down = CGEvent(keyboardEventSource: nil, virtualKey: 0x09, keyDown: true) {
            down.flags = .maskCommand
            down.post(tap: .cghidEventTap)
        }
        if let up = CGEvent(keyboardEventSource: nil, virtualKey: 0x09, keyDown: false) {
            up.flags = .maskCommand
            up.post(tap: .cghidEventTap)
        }
    }

    private func shortSha256(prefix: String, data: Data) -> String {
        var hasher = SHA256()
        hasher.update(data: Data(prefix.utf8))
        hasher.update(data: data)
        let digest = hasher.finalize()
        return digest.prefix(8).map { String(format: "%02x", $0) }.joined()
    }
}
