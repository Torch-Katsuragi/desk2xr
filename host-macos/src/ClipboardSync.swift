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

    struct CanonicalDigestItem {
        let isDir: Bool
        let relPath: String
        let size: UInt64
    }

    struct StagedFilesResult {
        let urls: [URL]
        let hash: String
        let totalBytes: UInt64
        let count: Int
    }

    static func computeCanonicalFilesHash(_ items: [CanonicalDigestItem]) -> String {
        let sorted = items.sorted { a, b in
            a.relPath.utf8.lexicographicallyPrecedes(b.relPath.utf8)
        }
        var digestInput = Data()
        for di in sorted {
            digestInput.append(di.isDir ? UInt8(ascii: "D") : UInt8(ascii: "F"))
            digestInput.append(Data(di.relPath.utf8))
            digestInput.append(0)
            var szLE = di.size.littleEndian
            withUnsafeBytes(of: &szLE) { digestInput.append(contentsOf: $0) }
        }
        var hasher = SHA256()
        hasher.update(data: Data("F:".utf8))
        hasher.update(data: digestInput)
        let digest = hasher.finalize()
        return digest.prefix(8).map { String(format: "%02x", $0) }.joined()
    }

    static func pruneOldStageDirs(_ stageBase: URL, keepCount: Int = 5) {
        let fm = FileManager.default
        guard let urls = try? fm.contentsOfDirectory(
            at: stageBase,
            includingPropertiesForKeys: [.isDirectoryKey, .contentModificationDateKey],
            options: [.skipsHiddenFiles]
        ) else { return }
        var dirs: [(Date, URL)] = []
        for u in urls {
            guard let vals = try? u.resourceValues(forKeys: [.isDirectoryKey, .contentModificationDateKey]),
                  vals.isDirectory == true else { continue }
            dirs.append((vals.contentModificationDate ?? .distantPast, u))
        }
        guard dirs.count > keepCount else { return }
        dirs.sort { $0.0 > $1.0 }
        for (_, oldUrl) in dirs.dropFirst(keepCount) {
            try? fm.removeItem(at: oldUrl)
        }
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

        func walk(_ url: URL, rel: String, depth: Int) {
            if depth > 16 || entries.count >= maxEntries { return }
            guard let vals = try? url.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey, .fileSizeKey, .contentModificationDateKey]) else { return }
            if vals.isSymbolicLink == true { return }
            guard isSafeRelPath(rel) else { return }
            let isDir = vals.isDirectory == true
            let mtime = unixToFiletimeTicks(vals.contentModificationDate?.timeIntervalSince1970 ?? 0)
            if isDir {
                entries.append(Entry(relPath: rel, isDir: true, url: url, size: 0, mtimeTicks: mtime))
                if let children = try? fm.contentsOfDirectory(at: url, includingPropertiesForKeys: nil, options: [.skipsHiddenFiles]) {
                    for c in children.sorted(by: { $0.lastPathComponent.precomposedStringWithCanonicalMapping < $1.lastPathComponent.precomposedStringWithCanonicalMapping }) {
                        let childName = c.lastPathComponent.precomposedStringWithCanonicalMapping
                        walk(c, rel: "\(rel)/\(childName)", depth: depth + 1)
                    }
                }
            } else {
                let sz = UInt64(max(0, vals.fileSize ?? 0))
                if totalData + sz > maxTotalBytes { return }
                totalData += sz
                entries.append(Entry(relPath: rel, isDir: false, url: url, size: sz, mtimeTicks: mtime))
            }
        }

        for r in rootUrls {
            let cleanName = r.lastPathComponent.precomposedStringWithCanonicalMapping
            walk(r, rel: cleanName, depth: 0)
        }
        guard !entries.isEmpty else { return nil }

        var out = Data(capacity: Int(min(totalData + 4096, 32 * 1024 * 1024)))
        func appendLE<T: FixedWidthInteger>(_ v: T) {
            var le = v.littleEndian
            withUnsafeBytes(of: &le) { out.append(contentsOf: $0) }
        }
        var digestItems: [CanonicalDigestItem] = []
        var actualEntries: [(Entry, Data)] = []
        var actualTotalBytes: UInt64 = 0
        for e in entries {
            if e.isDir {
                actualEntries.append((e, Data()))
                digestItems.append(CanonicalDigestItem(isDir: true, relPath: e.relPath, size: 0))
            } else {
                guard let loaded = try? Data(contentsOf: e.url) else { continue }
                let sz = UInt64(loaded.count)
                actualEntries.append((e, loaded))
                actualTotalBytes += sz
                digestItems.append(CanonicalDigestItem(isDir: false, relPath: e.relPath, size: sz))
            }
        }
        guard !actualEntries.isEmpty else { return nil }

        appendLE(magic)
        appendLE(version)
        appendLE(UInt32(actualEntries.count))
        appendLE(UInt32(0))

        for (e, fileData) in actualEntries {
            let pathBytes = Data(e.relPath.utf8)
            out.append(e.isDir ? 1 : 0)
            out.append(0)
            appendLE(UInt16(pathBytes.count))
            appendLE(e.mtimeTicks)
            appendLE(UInt64(fileData.count))
            out.append(pathBytes)
            if !fileData.isEmpty { out.append(fileData) }
            appendLE(endMagic)
        }

        let h = computeCanonicalFilesHash(digestItems)
        return (out, actualTotalBytes, actualEntries.count, h)
    }

    static func decodeAndStage(_ data: Data) -> StagedFilesResult? {
        guard data.count >= 16 else { return nil }
        return data.withUnsafeBytes { raw -> StagedFilesResult? in
            let m = UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: 0, as: UInt32.self))
            let v = UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: 4, as: UInt32.self))
            let count = Int(UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: 8, as: UInt32.self)))
            guard m == magic, v == version, count > 0, count <= maxEntries else { return nil }

            let stageBase = FileManager.default.homeDirectoryForCurrentUser
                .appendingPathComponent("Library/Caches/Desk2XRHost/clip-stage", isDirectory: true)
            let stageRoot = stageBase.appendingPathComponent(UUID().uuidString, isDirectory: true)
            try? FileManager.default.createDirectory(at: stageRoot, withIntermediateDirectories: true)

            var offset = 16
            var topLevelNames: [String] = []
            var seenTop = Set<String>()
            var digestItems: [CanonicalDigestItem] = []
            var totalBytes: UInt64 = 0

            for _ in 0..<count {
                guard offset + 20 <= data.count else { return nil }
                let typ = raw[offset]
                let pathLen = Int(UInt16(littleEndian: raw.loadUnaligned(fromByteOffset: offset + 2, as: UInt16.self)))
                let dataLen = Int(UInt64(littleEndian: raw.loadUnaligned(fromByteOffset: offset + 12, as: UInt64.self)))
                offset += 20
                guard pathLen > 0, offset + pathLen + dataLen + 4 <= data.count else { return nil }

                let relData = data.subdata(in: offset..<(offset + pathLen))
                offset += pathLen
                guard let rawRel = String(data: relData, encoding: .utf8) else { return nil }
                let rel = rawRel.precomposedStringWithCanonicalMapping
                guard isSafeRelPath(rel) else { return nil }

                let payload = dataLen > 0 ? data.subdata(in: offset..<(offset + dataLen)) : Data()
                offset += dataLen

                let endM = UInt32(littleEndian: raw.loadUnaligned(fromByteOffset: offset, as: UInt32.self))
                offset += 4
                guard endM == endMagic else { return nil }

                let dest = stageRoot.appendingPathComponent(rel)
                if typ == 1 {
                    try? FileManager.default.createDirectory(at: dest, withIntermediateDirectories: true)
                    digestItems.append(CanonicalDigestItem(isDir: true, relPath: rel, size: 0))
                } else {
                    try? FileManager.default.createDirectory(at: dest.deletingLastPathComponent(), withIntermediateDirectories: true)
                    try? payload.write(to: dest, options: .atomic)
                    totalBytes += UInt64(dataLen)
                    digestItems.append(CanonicalDigestItem(isDir: false, relPath: rel, size: UInt64(dataLen)))
                }
                if let top = rel.split(separator: "/").first.map(String.init), !seenTop.contains(top) {
                    seenTop.insert(top)
                    topLevelNames.append(top)
                }
            }
            pruneOldStageDirs(stageBase, keepCount: 5)
            return StagedFilesResult(
                urls: topLevelNames.map { stageRoot.appendingPathComponent($0) },
                hash: computeCanonicalFilesHash(digestItems),
                totalBytes: totalBytes,
                count: count
            )
        }
    }
}

final class ClipboardSyncManager: @unchecked Sendable {
    static let shared = ClipboardSyncManager()
    private static let originType = NSPasteboard.PasteboardType("com.desk2xr.clip-origin")
    private let lock = NSLock()
    private let pollLock = NSLock()
    private var seq: UInt64 = 0
    private var kind: String = ""
    private var hash: String = ""
    private var filesBytes: UInt64 = 0
    private var filesCount: Int = 0
    private var lastChangeCount: Int = -1
    private var ignoreChangeCount: Int = -1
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
        let curCount = NSPasteboard.general.changeCount
        lock.lock()
        let needsPoll = (curCount != lastChangeCount)
        lock.unlock()
        if needsPoll {
            pollPasteboard()
        }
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
        pollLock.lock()
        defer { pollLock.unlock() }

        let curCount = NSPasteboard.general.changeCount
        lock.lock()
        if curCount == lastChangeCount {
            lock.unlock()
            return
        }
        lastChangeCount = curCount
        if curCount == ignoreChangeCount {
            ignoreChangeCount = -1
            lock.unlock()
            return
        }
        let curKind = kind
        let curHash = hash
        lock.unlock()

        if let origin = NSPasteboard.general.string(forType: Self.originType), !origin.isEmpty {
            let expected: String
            switch curKind {
            case "files": expected = "F:\(curHash)"
            case "text": expected = "T:\(curHash)"
            case "image": expected = "I:\(curHash)"
            default: expected = ""
            }
            if !expected.isEmpty && origin == expected {
                return
            }
        }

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
        guard let staged = D2xfWire.decodeAndStage(data), !staged.urls.isEmpty else { return false }
        lock.lock()
        let pb = NSPasteboard.general
        pb.clearContents()
        let ok = pb.writeObjects(staged.urls as [NSURL])
        if ok {
            pb.setString("F:\(staged.hash)", forType: Self.originType)
            let newCount = pb.changeCount
            ignoreChangeCount = newCount
            lastChangeCount = newCount
            kind = "files"
            hash = staged.hash
            filesBytes = staged.totalBytes
            filesCount = staged.count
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
        if !readFileUrls().isEmpty { return "" }
        return NSPasteboard.general.string(forType: .string) ?? ""
    }

    func writeUtf8Text(_ text: String, doPaste: Bool) -> Bool {
        lock.lock()
        let pb = NSPasteboard.general
        pb.clearContents()
        let ok = pb.setString(text, forType: .string)
        if ok {
            let h = shortSha256(prefix: "T:", data: Data(text.utf8))
            pb.setString("T:\(h)", forType: Self.originType)
            let newCount = pb.changeCount
            ignoreChangeCount = newCount
            lastChangeCount = newCount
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
        let h = shortSha256(prefix: "I:", data: pngData)
        pb.setString("I:\(h)", forType: Self.originType)
        let newCount = pb.changeCount
        ignoreChangeCount = newCount
        lastChangeCount = newCount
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
