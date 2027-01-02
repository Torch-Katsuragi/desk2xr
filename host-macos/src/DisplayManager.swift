import Foundation
import CoreGraphics
import AppKit
import ImageIO
import UniformTypeIdentifiers
import ScreenCaptureKit

struct MacWindowInfo {
    var id: String
    var windowID: CGWindowID
    var pid: Int32 = 0
    var title: String
    var processName: String
    var x: Int
    var y: Int
    var width: Int
    var height: Int
}

struct MacWindowSnapshot {
    let windowID: CGWindowID
    let pid: Int32
    let layer: Int
    let ownerName: String
    let title: String
    let alpha: Double
    let bounds: CGRect
}

struct MacDockApp {
    let appId: String
    let name: String
    let bundlePath: String
}

struct MacMonitorInfo {
    var id: String
    var displayID: CGDirectDisplayID
    var name: String
    var device: String
    var x: Int
    var y: Int
    var width: Int
    var height: Int
    var logicalWidth: Int
    var logicalHeight: Int
    var pixelWidth: Int
    var pixelHeight: Int
    var refreshHz: Int
    var dpiPercent: Int
    var isPrimary: Bool
    var isVirtual: Bool
}

final class DisplayManager: @unchecked Sendable {
    static let shared = DisplayManager()
    private let lock = NSLock()
    private var virtualDisplays: [D2XVirtualDisplay] = []
    private var displayChangeListeners: [UUID: (CGDirectDisplayID) -> Void] = [:]
    private var nextVirtualSerial: UInt32 = 100
    private var arOnlyMode: Bool = false
    private var blackoutEnabled: Bool = false
    private var blackoutWindows: [NSWindow] = []
    private var savedPhysicalMainId: CGDirectDisplayID = 0
    private var virtualCountBeforeAr: Int = 0
    private var dockAppsCache: [MacDockApp] = []
    private var dockAppsCacheNs: UInt64 = 0
    private var lastActivateWindowId: CGWindowID = 0
    private var lastActivateNs: UInt64 = 0

    private init() {}

    var isVddAvailable: Bool {
        D2XVirtualDisplay.isAvailable()
    }

    func addDisplayChangeListener(_ fn: @escaping (CGDirectDisplayID) -> Void) -> UUID {
        let id = UUID()
        lock.lock()
        displayChangeListeners[id] = fn
        lock.unlock()
        return id
    }

    func removeDisplayChangeListener(_ id: UUID) {
        lock.lock()
        displayChangeListeners.removeValue(forKey: id)
        lock.unlock()
    }

    private func notifyDisplayChanged(_ displayID: CGDirectDisplayID) {
        lock.lock()
        let listeners = Array(displayChangeListeners.values)
        lock.unlock()
        for fn in listeners {
            fn(displayID)
        }
    }

    func virtualTargetResolution(displayID: CGDirectDisplayID) -> (width: Int, height: Int)? {
        lock.lock()
        defer { lock.unlock() }
        guard let vd = virtualDisplays.first(where: { $0.displayID == displayID }) else {
            return nil
        }
        return (Int(vd.width), Int(vd.height))
    }

    func enumerateMonitors() -> [MacMonitorInfo] {
        lock.lock()
        var virtualById: [CGDirectDisplayID: (w: Int, h: Int, dpi: Int)] = [:]
        for vd in virtualDisplays {
            virtualById[vd.displayID] = (Int(vd.width), Int(vd.height), Int(vd.dpiPercent))
        }
        lock.unlock()

        var count: UInt32 = 0
        CGGetActiveDisplayList(0, nil, &count)
        guard count > 0 else { return [] }
        var ids = [CGDirectDisplayID](repeating: 0, count: Int(count))
        CGGetActiveDisplayList(count, &ids, &count)

        let screensById: [CGDirectDisplayID: NSScreen] = {
            var map: [CGDirectDisplayID: NSScreen] = [:]
            for scr in NSScreen.screens {
                if let num = scr.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber {
                    map[CGDirectDisplayID(num.uint32Value)] = scr
                }
            }
            return map
        }()

        var monitors: [MacMonitorInfo] = []
        for (idx, did) in ids.enumerated() {
            let bounds = CGDisplayBounds(did)
            let mode = CGDisplayCopyDisplayMode(did)
            let pxW = mode?.pixelWidth ?? Int(bounds.width)
            let pxH = mode?.pixelHeight ?? Int(bounds.height)
            let ptW = max(1, Int(bounds.width.rounded()))
            let ptH = max(1, Int(bounds.height.rounded()))
            let rawHz = mode?.refreshRate ?? 60.0
            let hz = rawHz > 1.0 ? Int(rawHz.rounded()) : 60
            let scale = ptW > 0 ? Double(pxW) / Double(ptW) : 1.0
            let isMain = CGDisplayIsMain(did) != 0
            let vInfo = virtualById[did]
            let isVirt = (vInfo != nil)
            let repW = vInfo?.w ?? pxW
            let repH = vInfo?.h ?? pxH
            let dpiPct = vInfo?.dpi ?? max(100, Int((scale * 100.0).rounded()))
            let scrName = screensById[did]?.localizedName ?? (isVirt ? "Desk2XR Virtual \(idx + 1)" : "Display \(idx + 1)")
            monitors.append(MacMonitorInfo(
                id: "display_\(did)",
                displayID: did,
                name: scrName,
                device: "CGDisplay-\(did)",
                x: Int(bounds.origin.x.rounded()),
                y: Int(bounds.origin.y.rounded()),
                width: repW,
                height: repH,
                logicalWidth: ptW,
                logicalHeight: ptH,
                pixelWidth: pxW,
                pixelHeight: pxH,
                refreshHz: hz,
                dpiPercent: dpiPct,
                isPrimary: isMain,
                isVirtual: isVirt
            ))
        }
        return monitors
    }

    private static let neverTerminateBundleIds: Set<String> = [
        "com.apple.finder",
        "com.apple.dock",
        "com.apple.loginwindow",
        "com.apple.systemuiserver",
        "com.apple.controlcenter",
    ]

    static func filterOutChildModalWindows(
        _ candidates: [(info: MacWindowInfo, hasTitle: Bool)],
        standardAxBoundsByPid: [Int32: [CGRect]]
    ) -> [MacWindowInfo] {
        func matchAxStandardIndex(rect: CGRect, axList: [CGRect]) -> Int? {
            var bestIdx: Int? = nil
            var bestScore = 40.0
            for (idx, ar) in axList.enumerated() {
                let score = abs(ar.origin.x - rect.origin.x) +
                            abs(ar.origin.y - rect.origin.y) +
                            abs(ar.size.width - rect.size.width) +
                            abs(ar.size.height - rect.size.height)
                if score <= bestScore {
                    bestScore = score
                    bestIdx = idx
                }
            }
            return bestIdx
        }

        var result: [MacWindowInfo] = []
        result.reserveCapacity(candidates.count)
        for i in candidates.indices {
            let c = candidates[i]
            let cRect = CGRect(x: c.info.x, y: c.info.y, width: c.info.width, height: c.info.height)
            let cArea = cRect.width * cRect.height
            var nestedBehindParent: MacWindowInfo? = nil
            if cArea > 0 {
                for j in (i + 1)..<candidates.count {
                    let p = candidates[j].info
                    if p.pid != c.info.pid { continue }
                    let pRect = CGRect(x: p.x, y: p.y, width: p.width, height: p.height)
                    let pArea = pRect.width * pRect.height
                    if pArea <= cArea { continue }
                    let inter = cRect.intersection(pRect)
                    if !inter.isNull && (inter.width * inter.height) >= (0.75 * cArea) {
                        nestedBehindParent = p
                        break
                    }
                }
            }
            if let parent = nestedBehindParent {
                let axList = standardAxBoundsByPid[c.info.pid] ?? []
                let pRect = CGRect(x: parent.x, y: parent.y, width: parent.width, height: parent.height)
                if axList.count >= 2,
                   let ci = matchAxStandardIndex(rect: cRect, axList: axList),
                   let pi = matchAxStandardIndex(rect: pRect, axList: axList),
                   ci != pi {
                    result.append(c.info)
                }
                // Otherwise drop modal sheet / child dialog already composited onto parent
                continue
            }
            result.append(c.info)
        }
        return result
    }

    private func collectStandardAxWindowBounds(for pid: Int32) -> [CGRect] {
        guard AXIsProcessTrusted() else { return [] }
        let axApp = AXUIElementCreateApplication(pid)
        var winListRef: CFTypeRef?
        guard AXUIElementCopyAttributeValue(axApp, kAXWindowsAttribute as CFString, &winListRef) == .success,
              let axWins = winListRef as? [AXUIElement] else {
            return []
        }
        var out: [CGRect] = []
        for w in axWins {
            var modalRef: CFTypeRef?
            if AXUIElementCopyAttributeValue(w, kAXModalAttribute as CFString, &modalRef) == .success,
               let isModal = modalRef as? Bool, isModal {
                continue
            }
            var subRef: CFTypeRef?
            if AXUIElementCopyAttributeValue(w, kAXSubroleAttribute as CFString, &subRef) == .success,
               let sub = subRef as? String, sub != kAXStandardWindowSubrole {
                continue
            }
            var posRef: CFTypeRef?
            var sizeRef: CFTypeRef?
            guard AXUIElementCopyAttributeValue(w, kAXPositionAttribute as CFString, &posRef) == .success,
                  AXUIElementCopyAttributeValue(w, kAXSizeAttribute as CFString, &sizeRef) == .success,
                  let pVal = posRef, let sVal = sizeRef,
                  CFGetTypeID(pVal) == AXValueGetTypeID(),
                  CFGetTypeID(sVal) == AXValueGetTypeID() else { continue }
            var pos = CGPoint.zero
            var sz = CGSize.zero
            AXValueGetValue(pVal as! AXValue, .cgPoint, &pos)
            AXValueGetValue(sVal as! AXValue, .cgSize, &sz)
            if sz.width >= 100 && sz.height >= 80 {
                out.append(CGRect(origin: pos, size: sz))
            }
        }
        return out
    }

    func enumerateWindows() -> [MacWindowInfo] {
        guard let list = CGWindowListCopyWindowInfo([.optionOnScreenOnly, .excludeDesktopElements], kCGNullWindowID) as? [[String: Any]] else {
            return []
        }
        let myPid = ProcessInfo.processInfo.processIdentifier
        var rawCandidates: [(info: MacWindowInfo, hasTitle: Bool)] = []
        var pidCounts: [Int32: Int] = [:]
        for info in list {
            let layer = (info[kCGWindowLayer as String] as? Int) ?? 0
            if layer != 0 { continue }
            let alpha = (info[kCGWindowAlpha as String] as? Double) ?? 1.0
            if alpha <= 0.01 { continue }
            let pid = (info[kCGWindowOwnerPID as String] as? Int32) ?? 0
            guard let wid = info[kCGWindowNumber as String] as? UInt32 else { continue }
            let owner = (info[kCGWindowOwnerName as String] as? String) ?? ""
            let name = (info[kCGWindowName as String] as? String) ?? ""
            if pid == myPid && !name.contains("AURA") { continue }
            if owner == "Window Server" || owner == "Dock" || owner == "Control Center" { continue }
            guard let bDict = info[kCGWindowBounds as String] as? [String: Any],
                  let rect = CGRect(dictionaryRepresentation: bDict as CFDictionary) else { continue }
            if rect.width < 120 || rect.height < 80 { continue }
            let title = name.isEmpty ? owner : name
            if title.isEmpty { continue }
            let winInfo = MacWindowInfo(
                id: "win_\(wid)",
                windowID: CGWindowID(wid),
                pid: pid,
                title: title,
                processName: owner,
                x: Int(rect.origin.x.rounded()),
                y: Int(rect.origin.y.rounded()),
                width: Int(rect.size.width.rounded()),
                height: Int(rect.size.height.rounded())
            )
            rawCandidates.append((info: winInfo, hasTitle: !name.isEmpty))
            pidCounts[pid, default: 0] += 1
        }
        var standardAxBoundsByPid: [Int32: [CGRect]] = [:]
        for (pid, cnt) in pidCounts where cnt >= 2 {
            standardAxBoundsByPid[pid] = collectStandardAxWindowBounds(for: pid)
        }
        return Array(Self.filterOutChildModalWindows(rawCandidates, standardAxBoundsByPid: standardAxBoundsByPid).prefix(40))
    }

    func resolveWindow(id: String) -> MacWindowInfo? {
        let clean = id.hasPrefix("win_") ? String(id.dropFirst(4)) : id
        guard let wid = UInt32(clean) else { return nil }
        return enumerateWindows().first(where: { $0.windowID == wid })
    }

    func windowBounds(windowID: CGWindowID) -> CGRect? {
        guard let list = CGWindowListCopyWindowInfo([.optionIncludingWindow], windowID) as? [[String: Any]],
              let first = list.first else {
            return nil
        }
        let isOnScreen = (first[kCGWindowIsOnscreen as String] as? Bool) ?? true
        guard isOnScreen,
              let bDict = first[kCGWindowBounds as String] as? [String: Any],
              let rect = CGRect(dictionaryRepresentation: bDict as CFDictionary) else {
            return nil
        }
        return rect
    }

    func foregroundWindowId(windows: [MacWindowInfo]) -> String {
        if let frontPid = NSWorkspace.shared.frontmostApplication?.processIdentifier,
           let match = windows.first(where: { $0.pid == frontPid }) {
            return match.id
        }
        return windows.first?.id ?? ""
    }

    static func selectPopupWindowIDs(
        targetWindowID: CGWindowID,
        targetPid: Int32,
        targetBounds: CGRect,
        allWindows: [MacWindowSnapshot],
        excludePid: Int32 = ProcessInfo.processInfo.processIdentifier
    ) -> [CGWindowID] {
        guard targetBounds.width >= 16, targetBounds.height >= 16 else { return [] }
        let targetArea = targetBounds.width * targetBounds.height
        let expanded = targetBounds.insetBy(dx: -8, dy: -8)
        let imeExpanded = targetBounds.insetBy(dx: -160, dy: -160)
        let imeOwnerTokens = [
            "InputMethod", "JapaneseIM", "TextInput", "Candidate",
            "Kotoeri", "GoogleJapaneseInput", "ATOK"
        ]
        var seenTarget = false
        var out: [CGWindowID] = []
        for w in allWindows {
            if w.windowID == targetWindowID {
                seenTarget = true
                continue
            }
            if w.pid == excludePid { continue }
            if w.bounds.width < 16 || w.bounds.height < 16 || w.alpha <= 0.01 { continue }

            let isSamePidOverlay = (w.pid == targetPid && w.layer > 0)
            let isSamePidChildDialog = (
                w.pid == targetPid &&
                w.layer == 0 &&
                !seenTarget &&
                w.bounds.intersects(expanded) &&
                (w.bounds.width * w.bounds.height) < targetArea
            )
            let isImePopup = (
                w.layer > 0 &&
                w.bounds.intersects(imeExpanded) &&
                imeOwnerTokens.contains(where: { w.ownerName.contains($0) })
            )
            if isSamePidOverlay || isSamePidChildDialog || isImePopup {
                out.append(w.windowID)
                if out.count >= 16 { break }
            }
        }
        return out
    }

    func collectPopupWindowIDs(targetWindowID: CGWindowID, targetPid: Int32, targetBounds: CGRect) -> [CGWindowID] {
        guard let list = CGWindowListCopyWindowInfo([.optionOnScreenOnly, .excludeDesktopElements], kCGNullWindowID) as? [[String: Any]] else {
            return []
        }
        var snaps: [MacWindowSnapshot] = []
        snaps.reserveCapacity(list.count)
        for info in list {
            guard let wid = info[kCGWindowNumber as String] as? UInt32 else { continue }
            let pid = (info[kCGWindowOwnerPID as String] as? Int32) ?? 0
            let layer = (info[kCGWindowLayer as String] as? Int) ?? 0
            let owner = (info[kCGWindowOwnerName as String] as? String) ?? ""
            let title = (info[kCGWindowName as String] as? String) ?? ""
            let alpha = (info[kCGWindowAlpha as String] as? Double) ?? 1.0
            guard let bDict = info[kCGWindowBounds as String] as? [String: Any],
                  let rect = CGRect(dictionaryRepresentation: bDict as CFDictionary) else { continue }
            snaps.append(MacWindowSnapshot(
                windowID: CGWindowID(wid),
                pid: pid,
                layer: layer,
                ownerName: owner,
                title: title,
                alpha: alpha,
                bounds: rect
            ))
        }
        return Self.selectPopupWindowIDs(
            targetWindowID: targetWindowID,
            targetPid: targetPid,
            targetBounds: targetBounds,
            allWindows: snaps
        )
    }

    static func parseDockPersistentApps(_ persistentApps: [[String: Any]]) -> [MacDockApp] {
        var result: [MacDockApp] = []
        var seenIds = Set<String>()
        for entry in persistentApps {
            guard let tileData = entry["tile-data"] as? [String: Any] else { continue }
            let fileData = tileData["file-data"] as? [String: Any]
            guard let rawUrlStr = fileData?["_CFURLString"] as? String, !rawUrlStr.isEmpty else { continue }
            let resolvedPath: String
            if let url = URL(string: rawUrlStr), url.isFileURL {
                resolvedPath = url.path
            } else if let decoded = rawUrlStr.removingPercentEncoding {
                resolvedPath = decoded.hasPrefix("file://") ? String(decoded.dropFirst(7)) : decoded
            } else {
                continue
            }
            let trimmedPath = resolvedPath.hasSuffix("/") ? String(resolvedPath.dropLast()) : resolvedPath
            guard !trimmedPath.isEmpty else { continue }
            let baseName = URL(fileURLWithPath: trimmedPath).deletingPathExtension().lastPathComponent
            let label = ((tileData["file-label"] as? String) ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
            let displayName = label.isEmpty ? baseName : label
            let bundleId = Bundle(path: trimmedPath)?.bundleIdentifier?.trimmingCharacters(in: .whitespacesAndNewlines)
            let appId = (bundleId != nil && !bundleId!.isEmpty) ? bundleId! : baseName.lowercased()
            guard !appId.isEmpty, !displayName.isEmpty, !seenIds.contains(appId.lowercased()) else { continue }
            seenIds.insert(appId.lowercased())
            result.append(MacDockApp(appId: appId, name: displayName, bundlePath: trimmedPath))
        }
        return result
    }

    func enumerateDockPinnedApps() -> [MacDockApp] {
        let nowNs = DispatchTime.now().uptimeNanoseconds
        lock.lock()
        if !dockAppsCache.isEmpty && (nowNs &- dockAppsCacheNs) < 10_000_000_000 {
            let cached = dockAppsCache
            lock.unlock()
            return cached
        }
        lock.unlock()

        var apps: [MacDockApp] = []
        let plistPath = (NSHomeDirectory() as NSString).appendingPathComponent("Library/Preferences/com.apple.dock.plist")
        if let dict = NSDictionary(contentsOfFile: plistPath) as? [String: Any],
           let persistent = dict["persistent-apps"] as? [[String: Any]] {
            apps = Self.parseDockPersistentApps(persistent)
        }
        if !apps.contains(where: { $0.appId.lowercased() == "com.apple.finder" }) {
            let finderPath = "/System/Library/CoreServices/Finder.app"
            if FileManager.default.fileExists(atPath: finderPath) {
                apps.insert(MacDockApp(appId: "com.apple.finder", name: "Finder", bundlePath: finderPath), at: 0)
            }
        }
        lock.lock()
        dockAppsCache = apps
        dockAppsCacheNs = nowNs
        lock.unlock()
        return apps
    }

    private func resolveDockAppUrl(appId: String, name: String) -> URL? {
        if !appId.isEmpty, let url = NSWorkspace.shared.urlForApplication(withBundleIdentifier: appId) {
            return url
        }
        let dockApps = enumerateDockPinnedApps()
        if !appId.isEmpty,
           let matched = dockApps.first(where: { $0.appId.caseInsensitiveCompare(appId) == .orderedSame }),
           FileManager.default.fileExists(atPath: matched.bundlePath) {
            return URL(fileURLWithPath: matched.bundlePath)
        }
        if !name.isEmpty,
           let matched = dockApps.first(where: { $0.name.caseInsensitiveCompare(name) == .orderedSame }),
           FileManager.default.fileExists(atPath: matched.bundlePath) {
            return URL(fileURLWithPath: matched.bundlePath)
        }
        return nil
    }

    func launchPinnedApp(appId: String, name: String) -> Bool {
        guard let url = resolveDockAppUrl(appId: appId, name: name) else { return false }
        let cfg = NSWorkspace.OpenConfiguration()
        cfg.activates = true
        NSWorkspace.shared.openApplication(at: url, configuration: cfg) { _, err in
            if let err = err {
                HostLogger.shared.warn("[apps] Failed to launch \(appId): \(err.localizedDescription)")
            }
        }
        return true
    }

    func captureWindowThumbnailJpeg(windowID: CGWindowID, maxW: Int) async -> Data? {
        guard CGPreflightScreenCaptureAccess() else { return nil }
        do {
            let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
            guard let scWin = content.windows.first(where: { $0.windowID == windowID }) else { return nil }
            let filter = SCContentFilter(desktopIndependentWindow: scWin)
            let cfg = SCStreamConfiguration()
            let aspect = Double(scWin.frame.height) / max(1.0, Double(scWin.frame.width))
            let targetW = max(160, min(640, maxW > 0 ? maxW : 320))
            let targetH = max(90, Int((Double(targetW) * aspect).rounded()))
            cfg.width = targetW
            cfg.height = targetH
            cfg.showsCursor = false
            let cgImg = try await SCScreenshotManager.captureImage(contentFilter: filter, configuration: cfg)
            let data = NSMutableData()
            guard let dest = CGImageDestinationCreateWithData(data as CFMutableData, UTType.jpeg.identifier as CFString, 1, nil) else {
                return nil
            }
            let opts: [CFString: Any] = [kCGImageDestinationLossyCompressionQuality: 0.72]
            CGImageDestinationAddImage(dest, cgImg, opts as CFDictionary)
            guard CGImageDestinationFinalize(dest) else { return nil }
            return data as Data
        } catch {
            return nil
        }
    }

    func resolveDisplay(id: String) -> MacMonitorInfo? {
        let mons = enumerateMonitors()
        if let exact = mons.first(where: { $0.id == id || $0.device == id || String($0.displayID) == id }) {
            return exact
        }
        if let idx = Int(id), idx >= 0, idx < mons.count {
            return mons[idx]
        }
        return mons.first(where: { $0.isPrimary }) ?? mons.first
    }

    var isArOnlyMode: Bool {
        lock.lock()
        defer { lock.unlock() }
        return arOnlyMode
    }

    var isBlackoutEnabled: Bool {
        lock.lock()
        defer { lock.unlock() }
        return blackoutEnabled
    }

    func sourcesJson() -> String {
        let allMons = enumerateMonitors()
        let ar = isArOnlyMode
        let mons = ar ? allMons.filter { $0.isVirtual } : allMons
        let items = mons.map { m in
            "{" +
            "\"id\":\"\(jsonEscape(m.id))\"," +
            "\"name\":\"\(jsonEscape(m.name))\"," +
            "\"device\":\"\(jsonEscape(m.device))\"," +
            "\"x\":\(m.x)," +
            "\"y\":\(m.y)," +
            "\"width\":\(m.width)," +
            "\"height\":\(m.height)," +
            "\"refresh_hz\":\(m.refreshHz)," +
            "\"dpi_percent\":\(m.dpiPercent)," +
            "\"is_primary\":\(m.isPrimary ? "true" : "false")," +
            "\"is_virtual\":\(m.isVirtual ? "true" : "false")" +
            "}"
        }.joined(separator: ",")
        let wins = enumerateWindows()
        let fgId = foregroundWindowId(windows: wins)
        let winItems = wins.map { w -> String in
            let wRect = CGRect(x: w.x, y: w.y, width: w.width, height: w.height)
            let pxDims = VideoStreamPipeline.computeWindowCaptureDimensions(
                frame: wRect,
                backingScale: windowCaptureScale(for: wRect),
                maxEdge: 0
            )
            return "{" +
                "\"id\":\"\(jsonEscape(w.id))\"," +
                "\"title\":\"\(jsonEscape(w.title))\"," +
                "\"process\":\"\(jsonEscape(w.processName))\"," +
                "\"x\":\(w.x),\"y\":\(w.y),\"width\":\(pxDims.width),\"height\":\(pxDims.height)," +
                "\"minimized\":false,\"resizable\":true" +
                "}"
        }.joined(separator: ",")

        var winIdsByBundleId: [String: [String]] = [:]
        var winIdsByProcess: [String: [String]] = [:]
        for w in wins {
            let pKey = w.processName.lowercased()
            if !pKey.isEmpty {
                winIdsByProcess[pKey, default: []].append(w.id)
            }
            if let bid = NSRunningApplication(processIdentifier: w.pid)?.bundleIdentifier?.lowercased(), !bid.isEmpty {
                winIdsByBundleId[bid, default: []].append(w.id)
            }
        }

        let dockApps = enumerateDockPinnedApps()
        let tbItems = dockApps.map { app -> String in
            let appKey = app.appId.lowercased()
            let nameKey = app.name.lowercased()
            let matchedIds = winIdsByBundleId[appKey] ?? winIdsByProcess[nameKey] ?? []
            let wIdsJson = matchedIds.map { "\"\(jsonEscape($0))\"" }.joined(separator: ",")
            let running = !matchedIds.isEmpty
            return "{" +
                   "\"kind\":\"app\"," +
                   "\"app_id\":\"\(jsonEscape(app.appId))\"," +
                   "\"name\":\"\(jsonEscape(app.name))\"," +
                   "\"cx\":0,\"cy\":0," +
                   "\"running\":\(running ? "true" : "false")," +
                   "\"pinned\":true," +
                   "\"window_ids\":[\(wIdsJson)]" +
                   "}"
        }.joined(separator: ",")

        let shellTaskbarJson = "{" +
            "\"available\":true," +
            "\"dock_stream_available\":false," +
            "\"monitor_id\":\"\"," +
            "\"width\":0,\"height\":0," +
            "\"tray_left\":0,\"tray_top\":0,\"tray_right\":0,\"tray_bottom\":0," +
            "\"flyout_open\":false," +
            "\"items\":[\(tbItems)]" +
            "}"
        let secureActive = isScreenLocked()
        return "{\"monitors\":[\(items)],\"windows\":[\(winItems)],\"foreground_window_id\":\"\(jsonEscape(fgId))\",\"shell_taskbar\":\(shellTaskbarJson),\"secure_desktop_active\":\(secureActive ? "true" : "false")}" 
    }

    func stateJson() -> String {
        let mons = enumerateMonitors()
        let virt = mons.filter { $0.isVirtual }.count
        let physReal = mons.count - virt
        let ar = isArOnlyMode && virt > 0
        let physReported = ar ? 0 : physReal
        let bo = isBlackoutEnabled && !ar && physReal > 0
        return "{\"ok\":true,\"vdd_available\":\(isVddAvailable ? "true" : "false")," +
               "\"ar_only_mode\":\(ar ? "true" : "false"),\"physical_blackout\":\(bo ? "true" : "false")," +
               "\"virtual_count\":\(virt),\"physical_active_count\":\(physReported)}"
    }

    func addVirtualMonitor(width: Int, height: Int, hz: Int, dpi: Int = 0) -> (id: String?, error: String?) {
        guard isVddAvailable else { return (nil, "vdd_unavailable") }
        lock.lock()
        defer { lock.unlock() }
        if virtualDisplays.count >= 4 {
            return (nil, "max_virtual_monitors_reached")
        }
        let w = UInt32(max(640, min(4096, ((width > 0 ? width : 2560) + 1) & ~1)))
        let h = UInt32(max(480, min(2560, ((height > 0 ? height : 1600) + 1) & ~1)))
        let rate = Double(hz > 0 ? hz : 72)
        let effDpi = UInt32(dpi > 0 ? max(100, min(250, dpi)) : 150)
        let name = "Desk2XR Virtual \(virtualDisplays.count + 1)"

        var created: D2XVirtualDisplay? = nil
        for _ in 0..<8 {
            let serial = nextVirtualSerial
            nextVirtualSerial += 1
            if let candidate = D2XVirtualDisplay(name: name, width: w, height: h, refreshRate: rate, dpiPercent: effDpi, serialNo: serial) {
                created = candidate
                break
            }
        }
        guard let vd = created else {
            return (nil, "virtual_display_create_failed")
        }
        virtualDisplays.append(vd)
        HostLogger.shared.info("[display] Added virtual display id=display_\(vd.displayID) \(w)x\(h)@\(Int(rate))Hz dpi=\(vd.dpiPercent)% (pt=\(vd.logicalWidth)x\(vd.logicalHeight))")
        return ("display_\(vd.displayID)", nil)
    }

    func removeVirtualMonitor(id: String?) -> Bool {
        lock.lock()
        defer { lock.unlock() }
        if let id = id, !id.isEmpty {
            if let idx = virtualDisplays.firstIndex(where: { "display_\($0.displayID)" == id || String($0.displayID) == id }) {
                let vd = virtualDisplays.remove(at: idx)
                vd.invalidate()
                HostLogger.shared.info("[display] Removed virtual display \(id)")
                return true
            }
            return false
        }
        if let last = virtualDisplays.popLast() {
            last.invalidate()
            HostLogger.shared.info("[display] Removed last virtual display")
            return true
        }
        return false
    }

    func setVirtualCount(_ count: Int, width: Int, height: Int, hz: Int, dpi: Int = 0) {
        let target = max(0, min(4, count))
        while true {
            lock.lock()
            let cur = virtualDisplays.count
            lock.unlock()
            if cur < target {
                let res = addVirtualMonitor(width: width, height: height, hz: hz, dpi: dpi)
                if res.id == nil { break }
            } else if cur > target {
                if !removeVirtualMonitor(id: nil) { break }
            } else {
                break
            }
        }
    }

    private func retileArOnlyOriginsIfActive() {
        guard isArOnlyMode else { return }
        let monsNow = enumerateMonitors()
        let virts = monsNow.filter { $0.isVirtual }
        let phys = monsNow.filter { !$0.isVirtual }
        guard !virts.isEmpty else { return }
        var cfg: CGDisplayConfigRef?
        if CGBeginDisplayConfiguration(&cfg) == .success, let cfgRef = cfg {
            var xOff: Int32 = 0
            for v in virts {
                CGConfigureDisplayOrigin(cfgRef, v.displayID, xOff, 0)
                xOff += Int32(v.logicalWidth)
            }
            var pxOff: Int32 = xOff
            for p in phys {
                CGConfigureDisplayOrigin(cfgRef, p.displayID, pxOff, 0)
                pxOff += Int32(p.logicalWidth)
            }
            _ = CGCompleteDisplayConfiguration(cfgRef, .forSession)
        }
    }

    func updateVirtualResolution(id: String, width: Int, height: Int, hz: Int, dpi: Int = 0) -> Bool {
        var changedDid: CGDirectDisplayID = 0
        var ok = false
        lock.lock()
        if let vd = virtualDisplays.first(where: { "display_\($0.displayID)" == id || String($0.displayID) == id }) {
            let w = UInt32(max(640, min(4096, (width + 1) & ~1)))
            let h = UInt32(max(480, min(2560, (height + 1) & ~1)))
            let rate = Double(hz > 0 ? hz : Int(vd.refreshRate))
            let effDpi = dpi > 0 ? UInt32(max(100, min(250, dpi))) : vd.dpiPercent
            ok = vd.updateModeWidth(w, height: h, refreshRate: rate, dpiPercent: effDpi)
            if ok {
                changedDid = vd.displayID
                HostLogger.shared.info("[display] Updated virtual display id=display_\(vd.displayID) \(w)x\(h)@\(Int(rate))Hz dpi=\(vd.dpiPercent)% (pt=\(vd.logicalWidth)x\(vd.logicalHeight))")
            }
        }
        lock.unlock()
        if ok && changedDid != 0 {
            retileArOnlyOriginsIfActive()
            notifyDisplayChanged(changedDid)
        }
        return ok
    }

    func setDpi(id: String, dpi: Int) -> Bool {
        var changedDid: CGDirectDisplayID = 0
        var ok = false
        lock.lock()
        if let vd = virtualDisplays.first(where: { "display_\($0.displayID)" == id || String($0.displayID) == id }) {
            let effDpi = UInt32(max(100, min(250, dpi)))
            ok = vd.updateModeWidth(vd.width, height: vd.height, refreshRate: vd.refreshRate, dpiPercent: effDpi)
            if ok {
                changedDid = vd.displayID
                HostLogger.shared.info("[display] Set virtual display DPI id=display_\(vd.displayID) \(vd.width)x\(vd.height) dpi=\(vd.dpiPercent)% (pt=\(vd.logicalWidth)x\(vd.logicalHeight))")
            }
        }
        lock.unlock()
        if ok && changedDid != 0 {
            retileArOnlyOriginsIfActive()
            notifyDisplayChanged(changedDid)
        }
        return ok
    }

    func adaptAspect(id: String, ratioMilli: Int, areaKpix: Int) -> (ok: Bool, w: Int, h: Int, hz: Int, changed: Bool) {
        var changedDid: CGDirectDisplayID = 0
        lock.lock()
        guard let vd = virtualDisplays.first(where: { "display_\($0.displayID)" == id || String($0.displayID) == id }) else {
            lock.unlock()
            return (false, 0, 0, 60, false)
        }
        let ratio = max(0.35, min(3.65, Double(ratioMilli) / 1000.0))
        let area = max(480_000.0, min(8_847_360.0, Double(areaKpix) * 1000.0))
        var targetW = Int((sqrt(area * ratio)).rounded())
        var targetH = Int((sqrt(area / ratio)).rounded())
        if targetW > 4096 {
            let s = 4096.0 / Double(targetW)
            targetW = 4096
            targetH = Int((Double(targetH) * s).rounded())
        }
        if targetH > 2560 {
            let s = 2560.0 / Double(targetH)
            targetH = 2560
            targetW = Int((Double(targetW) * s).rounded())
        }
        targetW = max(640, (targetW + 1) & ~1)
        targetH = max(480, (targetH + 1) & ~1)
        let curW = Int(vd.width)
        let curH = Int(vd.height)
        let hz = Int(vd.refreshRate.rounded())
        if abs(targetW - curW) <= 16 && abs(targetH - curH) <= 16 {
            lock.unlock()
            return (true, curW, curH, hz, false)
        }
        let ok = vd.updateModeWidth(UInt32(targetW), height: UInt32(targetH), refreshRate: vd.refreshRate, dpiPercent: vd.dpiPercent)
        if ok {
            changedDid = vd.displayID
            HostLogger.shared.info("[display] adaptAspect \(id) -> \(targetW)x\(targetH)@\(hz)Hz dpi=\(vd.dpiPercent)%")
        }
        lock.unlock()
        if ok && changedDid != 0 {
            retileArOnlyOriginsIfActive()
            notifyDisplayChanged(changedDid)
        }
        return (ok, targetW, targetH, hz, ok)
    }

    func setLayout(entries: [(id: String, x: Int, y: Int)]) -> Bool {
        let mons = enumerateMonitors()
        var cfg: CGDisplayConfigRef?
        guard CGBeginDisplayConfiguration(&cfg) == .success, let cfgRef = cfg else {
            return false
        }
        var appliedAny = false
        for e in entries {
            if let m = mons.first(where: { $0.id == e.id || $0.device == e.id || String($0.displayID) == e.id }) {
                if CGConfigureDisplayOrigin(cfgRef, m.displayID, Int32(e.x), Int32(e.y)) == .success {
                    appliedAny = true
                }
            }
        }
        if !appliedAny {
            CGCancelDisplayConfiguration(cfgRef)
            return false
        }
        let rc = CGCompleteDisplayConfiguration(cfgRef, .forSession)
        if rc == .success {
            HostLogger.shared.info("[display] Applied layout for \(entries.count) displays")
            return true
        }
        return false
    }

    func setBlackout(_ enabled: Bool) -> (ok: Bool, error: String?) {
        let physScreens = physicalScreens()
        if enabled && physScreens.isEmpty {
            return (false, "no_physical_monitors")
        }
        lock.lock()
        blackoutEnabled = enabled
        let shouldShow = enabled || arOnlyMode
        lock.unlock()
        updateBlackoutOverlays(show: shouldShow)
        HostLogger.shared.info("[display] blackout enabled=\(enabled)")
        return (true, nil)
    }

    /// Local Ctrl+Alt+Shift+B toggle (main thread). Follows what is actually on screen, so a covered
    /// physical screen is always uncovered, even in AR-Only mode or without any client.
    func toggleBlackoutFromHotKey() {
        let enable = blackoutWindows.isEmpty
        HostLogger.shared.warn("[blackout] Hotkey Ctrl+Alt+Shift+B -> \(enable ? "ON" : "OFF")")
        if enable {
            _ = setBlackout(true)
        } else {
            lock.lock()
            blackoutEnabled = false
            lock.unlock()
            updateBlackoutOverlays(show: false)
        }
    }

    func setArOnlyMode(_ arOnly: Bool, virtualCount: Int, width: Int, height: Int, hz: Int, dpi: Int) -> (ok: Bool, error: String?) {
        if arOnly {
            guard isVddAvailable else { return (false, "vdd_unavailable") }
            let monsBefore = enumerateMonitors()
            lock.lock()
            if !arOnlyMode {
                virtualCountBeforeAr = virtualDisplays.count
                savedPhysicalMainId = monsBefore.first(where: { !$0.isVirtual && $0.isPrimary })?.displayID
                    ?? monsBefore.first(where: { !$0.isVirtual })?.displayID ?? 0
            }
            lock.unlock()

            let wantCount = max(1, min(4, virtualCount > 0 ? virtualCount : 1))
            let reqW = width > 0 ? width : 2560
            let reqH = height > 0 ? height : 1600
            let reqHz = hz > 0 ? hz : 72
            let reqDpi = dpi > 0 ? dpi : 150
            setVirtualCount(wantCount, width: reqW, height: reqH, hz: reqHz, dpi: reqDpi)
            if width > 0 && height > 0 {
                lock.lock()
                let vids = virtualDisplays.map { "display_\($0.displayID)" }
                lock.unlock()
                for vid in vids {
                    _ = updateVirtualResolution(id: vid, width: reqW, height: reqH, hz: reqHz, dpi: reqDpi)
                }
            } else if dpi > 0 {
                lock.lock()
                let vids = virtualDisplays.map { "display_\($0.displayID)" }
                lock.unlock()
                for vid in vids { _ = setDpi(id: vid, dpi: dpi) }
            }
            usleep(200_000)

            // Make first virtual display primary at (0,0) and shift physical monitors aside
            let monsNow = enumerateMonitors()
            let virts = monsNow.filter { $0.isVirtual }
            let phys = monsNow.filter { !$0.isVirtual }
            if !virts.isEmpty {
                var cfg: CGDisplayConfigRef?
                if CGBeginDisplayConfiguration(&cfg) == .success, let cfgRef = cfg {
                    var xOff: Int32 = 0
                    for v in virts {
                        CGConfigureDisplayOrigin(cfgRef, v.displayID, xOff, 0)
                        xOff += Int32(v.logicalWidth)
                    }
                    // Place physical monitors to the RIGHT (never below) so macOS keeps the bottom Dock on the primary virtual display
                    var pxOff: Int32 = xOff
                    for p in phys {
                        CGConfigureDisplayOrigin(cfgRef, p.displayID, pxOff, 0)
                        pxOff += Int32(p.logicalWidth)
                    }
                    _ = CGCompleteDisplayConfiguration(cfgRef, .forSession)
                }
            }

            lock.lock()
            arOnlyMode = true
            lock.unlock()
            updateBlackoutOverlays(show: true)
            DispatchQueue.global(qos: .utility).async {
                usleep(250_000)
                let p = Process()
                p.executableURL = URL(fileURLWithPath: "/usr/bin/killall")
                p.arguments = ["Dock"]
                try? p.run()
            }
            HostLogger.shared.info("[display] Entered AR-Only mode (virtual_count=\(virts.count))")
            return (true, nil)
        } else {
            lock.lock()
            let restoreMain = savedPhysicalMainId
            let prevVirtCount = virtualCountBeforeAr
            let keepBlackout = blackoutEnabled
            arOnlyMode = false
            lock.unlock()

            updateBlackoutOverlays(show: keepBlackout)

            // Restore physical monitor to origin (0,0)
            let monsNow = enumerateMonitors()
            let phys = monsNow.filter { !$0.isVirtual }
            if let mainPhys = phys.first(where: { $0.displayID == restoreMain }) ?? phys.first {
                var cfg: CGDisplayConfigRef?
                if CGBeginDisplayConfiguration(&cfg) == .success, let cfgRef = cfg {
                    CGConfigureDisplayOrigin(cfgRef, mainPhys.displayID, 0, 0)
                    var xOff: Int32 = Int32(mainPhys.logicalWidth)
                    for m in monsNow where m.displayID != mainPhys.displayID {
                        CGConfigureDisplayOrigin(cfgRef, m.displayID, xOff, 0)
                        xOff += Int32(m.logicalWidth)
                    }
                    _ = CGCompleteDisplayConfiguration(cfgRef, .forSession)
                }
            }
            if prevVirtCount == 0 {
                setVirtualCount(0, width: 1920, height: 1080, hz: 60)
                usleep(300_000)
            }
            DispatchQueue.global(qos: .utility).async {
                usleep(250_000)
                let p = Process()
                p.executableURL = URL(fileURLWithPath: "/usr/bin/killall")
                p.arguments = ["Dock"]
                try? p.run()
            }
            HostLogger.shared.info("[display] Exited AR-Only mode")
            return (true, nil)
        }
    }

    func restoreOnExit() {
        if isArOnlyMode {
            _ = setArOnlyMode(false, virtualCount: 0, width: 0, height: 0, hz: 0, dpi: 0)
        }
        updateBlackoutOverlays(show: false)
    }

    func isScreenLocked() -> Bool {
        guard let dict = CGSessionCopyCurrentDictionary() as? [String: Any] else { return false }
        if let num = dict["CGSSessionScreenIsLocked"] as? NSNumber {
            return num.boolValue
        }
        return (dict["CGSSessionScreenIsLocked"] as? Bool) == true
    }

    func lockWorkstation() -> Bool {
        typealias LockFn = @convention(c) () -> Void
        let loginPath = "/System/Library/PrivateFrameworks/login.framework/Versions/Current/login"
        if let handle = dlopen(loginPath, RTLD_LAZY),
           let sym = dlsym(handle, "SACLockScreenImmediate") {
            let fn = unsafeBitCast(sym, to: LockFn.self)
            fn()
            HostLogger.shared.info("[security] Locked macOS session via SACLockScreenImmediate")
            return true
        }
        let src = CGEventSource(stateID: .combinedSessionState)
        if let down = CGEvent(keyboardEventSource: src, virtualKey: 0x0C, keyDown: true),
           let up = CGEvent(keyboardEventSource: src, virtualKey: 0x0C, keyDown: false) {
            down.flags = [.maskCommand, .maskControl]
            up.flags = [.maskCommand, .maskControl]
            down.post(tap: .cghidEventTap)
            up.post(tap: .cghidEventTap)
            HostLogger.shared.info("[security] Sent Ctrl+Cmd+Q lock chord on macOS")
            return true
        }
        return false
    }

    private func physicalScreens() -> [NSScreen] {
        lock.lock()
        let virtualIDs = Set(virtualDisplays.map { $0.displayID })
        lock.unlock()
        return NSScreen.screens.filter { scr in
            if let num = scr.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber {
                return !virtualIDs.contains(CGDirectDisplayID(num.uint32Value))
            }
            return true
        }
    }

    private func updateBlackoutOverlays(show: Bool) {
        DispatchQueue.main.async {
            for w in self.blackoutWindows {
                w.orderOut(nil)
            }
            self.blackoutWindows.removeAll()
            guard show else { return }
            let screens = self.physicalScreens()
            for scr in screens {
                let win = NSWindow(
                    contentRect: scr.frame,
                    styleMask: [.borderless],
                    backing: .buffered,
                    defer: false
                )
                win.setFrame(scr.frame, display: true)
                win.backgroundColor = .black
                win.isOpaque = true
                win.hasShadow = false
                win.ignoresMouseEvents = true
                win.level = NSWindow.Level(rawValue: Int(CGWindowLevelForKey(.screenSaverWindow)))
                win.collectionBehavior = [.canJoinAllSpaces, .stationary, .ignoresCycle]
                win.sharingType = .none // Excluded from ScreenCaptureKit!
                win.orderFrontRegardless()
                self.blackoutWindows.append(win)
            }
        }
    }

    func captureThumbnailJpeg(displayID: CGDirectDisplayID, maxW: Int) async -> Data? {
        guard CGPreflightScreenCaptureAccess() else { return nil }
        do {
            let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
            guard let scDisplay = content.displays.first(where: { $0.displayID == displayID }) else {
                return nil
            }
            let filter = SCContentFilter(display: scDisplay, excludingWindows: [])
            let cfg = SCStreamConfiguration()
            let aspect = Double(scDisplay.height) / max(1.0, Double(scDisplay.width))
            let targetW = max(160, min(640, maxW > 0 ? maxW : 320))
            let targetH = max(90, Int((Double(targetW) * aspect).rounded()))
            cfg.width = targetW
            cfg.height = targetH
            cfg.showsCursor = false
            let cgImg = try await SCScreenshotManager.captureImage(contentFilter: filter, configuration: cfg)
            let data = NSMutableData()
            guard let dest = CGImageDestinationCreateWithData(data as CFMutableData, UTType.jpeg.identifier as CFString, 1, nil) else {
                return nil
            }
            let opts: [CFString: Any] = [kCGImageDestinationLossyCompressionQuality: 0.72]
            CGImageDestinationAddImage(dest, cgImg, opts as CFDictionary)
            guard CGImageDestinationFinalize(dest) else { return nil }
            return data as Data
        } catch {
            return nil
        }
    }

    private func renderIconPng(_ icon: NSImage, sizePx: Int) -> Data? {
        let targetPx = max(32, min(128, sizePx))
        guard let rep = NSBitmapImageRep(
            bitmapDataPlanes: nil,
            pixelsWide: targetPx,
            pixelsHigh: targetPx,
            bitsPerSample: 8,
            samplesPerPixel: 4,
            hasAlpha: true,
            isPlanar: false,
            colorSpaceName: .deviceRGB,
            bytesPerRow: 0,
            bitsPerPixel: 0
        ) else {
            return nil
        }
        NSGraphicsContext.saveGraphicsState()
        NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: rep)
        icon.draw(in: NSRect(x: 0, y: 0, width: targetPx, height: targetPx), from: .zero, operation: .sourceOver, fraction: 1.0)
        NSGraphicsContext.restoreGraphicsState()
        return rep.representation(using: .png, properties: [:])
    }

    func captureWindowIconPng(id: String, sizePx: Int) -> Data? {
        guard let win = resolveWindow(id: id),
              let app = NSRunningApplication(processIdentifier: win.pid),
              let icon = app.icon else {
            return nil
        }
        return renderIconPng(icon, sizePx: sizePx)
    }

    func captureAppIconPng(appId: String, name: String, sizePx: Int) -> Data? {
        guard let url = resolveDockAppUrl(appId: appId, name: name) else { return nil }
        let icon = NSWorkspace.shared.icon(forFile: url.path)
        return renderIconPng(icon, sizePx: sizePx)
    }

    private func findAxWindow(for win: MacWindowInfo) -> AXUIElement? {
        guard AXIsProcessTrusted() else { return nil }
        let axApp = AXUIElementCreateApplication(win.pid)
        var winListRef: CFTypeRef?
        guard AXUIElementCopyAttributeValue(axApp, kAXWindowsAttribute as CFString, &winListRef) == .success,
              let axWins = winListRef as? [AXUIElement] else {
            return nil
        }
        var bestWin: AXUIElement?
        var bestScore = Double.greatestFiniteMagnitude
        for w in axWins {
            var posRef: CFTypeRef?
            var sizeRef: CFTypeRef?
            guard AXUIElementCopyAttributeValue(w, kAXPositionAttribute as CFString, &posRef) == .success,
                  AXUIElementCopyAttributeValue(w, kAXSizeAttribute as CFString, &sizeRef) == .success,
                  let pVal = posRef, let sVal = sizeRef,
                  CFGetTypeID(pVal) == AXValueGetTypeID(),
                  CFGetTypeID(sVal) == AXValueGetTypeID() else { continue }
            var pos = CGPoint.zero
            var sz = CGSize.zero
            AXValueGetValue(pVal as! AXValue, .cgPoint, &pos)
            AXValueGetValue(sVal as! AXValue, .cgSize, &sz)
            let score = abs(pos.x - Double(win.x)) + abs(pos.y - Double(win.y)) +
                        abs(sz.width - Double(win.width)) + abs(sz.height - Double(win.height))
            if score < bestScore {
                bestScore = score
                bestWin = w
            }
        }
        return bestWin
    }

    static func shouldEscalateForceClose(
        axPressed: Bool,
        samePidCount: Int,
        bundleId: String,
        isEdited: Bool
    ) -> Bool {
        guard !axPressed, samePidCount <= 1, !isEdited else { return false }
        return !neverTerminateBundleIds.contains(bundleId.lowercased())
    }

    func closeWindow(id: String) -> Bool {
        guard let win = resolveWindow(id: id) else {
            return false
        }
        let pid = win.pid
        let samePidCount = enumerateWindows().filter { $0.pid == pid }.count
        let app = NSRunningApplication(processIdentifier: pid)
        let bundleId = app?.bundleIdentifier?.lowercased() ?? ""

        let axWin = AXIsProcessTrusted() ? findAxWindow(for: win) : nil
        var isEdited = false
        if let aw = axWin {
            var editedRef: CFTypeRef?
            if AXUIElementCopyAttributeValue(aw, "AXEdited" as CFString, &editedRef) == .success,
               let edited = editedRef as? Bool {
                isEdited = edited
            }
        }

        var axPressed = false
        if let aw = axWin {
            var btnRef: CFTypeRef?
            if AXUIElementCopyAttributeValue(aw, kAXCloseButtonAttribute as CFString, &btnRef) == .success,
               let btn = btnRef,
               CFGetTypeID(btn) == AXUIElementGetTypeID() {
                var enabledRef: CFTypeRef?
                let isEnabled: Bool
                if AXUIElementCopyAttributeValue(btn as! AXUIElement, kAXEnabledAttribute as CFString, &enabledRef) == .success,
                   let en = enabledRef as? Bool {
                    isEnabled = en
                } else {
                    isEnabled = true
                }
                if isEnabled {
                    axPressed = (AXUIElementPerformAction(btn as! AXUIElement, kAXPressAction as CFString) == .success)
                }
            }
        }

        var isClosed = false
        if axPressed {
            for _ in 0..<12 {
                if windowBounds(windowID: win.windowID) == nil || app?.isTerminated == true {
                    isClosed = true
                    break
                }
                usleep(30_000)
            }
        }

        var didTerminate = false
        var sheetDismissed = false
        var didSigTerm = false
        var didForceTerminate = false
        if !isClosed {
            if samePidCount <= 1 && !Self.neverTerminateBundleIds.contains(bundleId) {
                didTerminate = app?.terminate() ?? false
                for _ in 0..<12 {
                    if windowBounds(windowID: win.windowID) == nil || app?.isTerminated == true {
                        isClosed = true
                        break
                    }
                    usleep(30_000)
                }

                if !isClosed && !axPressed && !isEdited, let aw = axWin {
                    var sheetsRef: CFTypeRef?
                    if AXUIElementCopyAttributeValue(aw, "AXSheets" as CFString, &sheetsRef) == .success,
                       let sheets = sheetsRef as? [AXUIElement] {
                        for sh in sheets {
                            var cancelRef: CFTypeRef?
                            if AXUIElementCopyAttributeValue(sh, kAXCancelButtonAttribute as CFString, &cancelRef) == .success,
                               let cancelBtn = cancelRef,
                               CFGetTypeID(cancelBtn) == AXUIElementGetTypeID() {
                                if AXUIElementPerformAction(cancelBtn as! AXUIElement, kAXPressAction as CFString) == .success {
                                    sheetDismissed = true
                                }
                            }
                        }
                    }
                    if sheetDismissed {
                        usleep(120_000)
                        _ = app?.terminate()
                        for _ in 0..<10 {
                            if windowBounds(windowID: win.windowID) == nil || app?.isTerminated == true {
                                isClosed = true
                                break
                            }
                            usleep(30_000)
                        }
                    }
                }

                if !isClosed && Self.shouldEscalateForceClose(
                    axPressed: axPressed,
                    samePidCount: samePidCount,
                    bundleId: bundleId,
                    isEdited: isEdited
                ) {
                    didSigTerm = (Darwin.kill(pid, SIGTERM) == 0)
                    for _ in 0..<10 {
                        if windowBounds(windowID: win.windowID) == nil || app?.isTerminated == true {
                            isClosed = true
                            break
                        }
                        usleep(30_000)
                    }
                    if !isClosed {
                        didForceTerminate = app?.forceTerminate() ?? false
                        for _ in 0..<10 {
                            if windowBounds(windowID: win.windowID) == nil || app?.isTerminated == true {
                                isClosed = true
                                break
                            }
                            usleep(30_000)
                        }
                    }
                }
            } else if samePidCount > 1 {
                _ = activateAndRaiseWindow(windowID: win.windowID)
                usleep(40_000)
                if let down = CGEvent(keyboardEventSource: nil, virtualKey: 0x0D, keyDown: true) {
                    down.flags = .maskCommand
                    down.post(tap: .cghidEventTap)
                }
                usleep(10_000)
                if let up = CGEvent(keyboardEventSource: nil, virtualKey: 0x0D, keyDown: false) {
                    up.flags = .maskCommand
                    up.post(tap: .cghidEventTap)
                }
                for _ in 0..<10 {
                    if windowBounds(windowID: win.windowID) == nil {
                        isClosed = true
                        break
                    }
                    usleep(30_000)
                }
            }
        }

        HostLogger.shared.info("[window] close id=\(id) pid=\(pid) bid=\(bundleId) axPressed=\(axPressed) edited=\(isEdited) sheetDismissed=\(sheetDismissed) terminated=\(didTerminate) sigterm=\(didSigTerm) forced=\(didForceTerminate) closed=\(isClosed)")
        return isClosed
    }

    func activateAndRaiseWindow(windowID: CGWindowID) -> Bool {
        guard let list = CGWindowListCopyWindowInfo([.optionIncludingWindow], windowID) as? [[String: Any]],
              let first = list.first,
              let pid = first[kCGWindowOwnerPID as String] as? Int32,
              pid > 0 else {
            return false
        }
        let appOk = NSRunningApplication(processIdentifier: pid)?.activate() ?? false
        if AXIsProcessTrusted(),
           let win = resolveWindow(id: "win_\(windowID)"),
           let axWin = findAxWindow(for: win) {
            _ = AXUIElementSetAttributeValue(axWin, kAXMainAttribute as CFString, kCFBooleanTrue)
            _ = AXUIElementPerformAction(axWin, kAXRaiseAction as CFString)
            return true
        }
        return appOk
    }

    func activateAndRaiseWindowThrottled(windowID: CGWindowID) {
        let nowNs = DispatchTime.now().uptimeNanoseconds
        lock.lock()
        if windowID == lastActivateWindowId && (nowNs &- lastActivateNs) < 150_000_000 {
            lock.unlock()
            return
        }
        lastActivateWindowId = windowID
        lastActivateNs = nowNs
        lock.unlock()
        _ = activateAndRaiseWindow(windowID: windowID)
    }

    func windowCaptureScale(for frame: CGRect) -> CGFloat {
        let center = CGPoint(x: frame.midX, y: frame.midY)
        for scr in NSScreen.screens {
            if let num = scr.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber {
                let did = CGDirectDisplayID(num.uint32Value)
                if CGDisplayBounds(did).contains(center) {
                    return max(1.0, scr.backingScaleFactor)
                }
            }
        }
        return max(1.0, NSScreen.main?.backingScaleFactor ?? 1.0)
    }

    static func computeProportionalWindowTarget(
        reqW: Int,
        reqH: Int,
        minW: Int,
        minH: Int,
        maxW: Int,
        maxH: Int
    ) -> (width: Int, height: Int) {
        let safeMinW = max(120, min(minW, maxW))
        let safeMinH = max(90, min(minH, maxH))
        let safeMaxW = max(safeMinW, maxW)
        let safeMaxH = max(safeMinH, maxH)
        var w = Double(max(120, reqW))
        var h = Double(max(90, reqH))
        if w > Double(safeMaxW) || h > Double(safeMaxH) {
            let down = min(Double(safeMaxW) / w, Double(safeMaxH) / h)
            w *= down
            h *= down
        }
        if w < Double(safeMinW) || h < Double(safeMinH) {
            let up = max(Double(safeMinW) / w, Double(safeMinH) / h)
            w = min(Double(safeMaxW), w * up)
            h = min(Double(safeMaxH), h * up)
        }
        let outW = max(safeMinW, min(safeMaxW, Int(w.rounded())))
        let outH = max(safeMinH, min(safeMaxH, Int(h.rounded())))
        return (outW, outH)
    }

    func resizeWindow(id: String, width: Int, height: Int) -> (ok: Bool, appliedW: Int, appliedH: Int, changed: Bool, resizable: Bool, error: String) {
        guard let win = resolveWindow(id: id) else {
            return (false, 0, 0, false, false, "window_not_found")
        }
        let curBounds = windowBounds(windowID: win.windowID) ?? CGRect(x: win.x, y: win.y, width: win.width, height: win.height)
        let curScale = windowCaptureScale(for: curBounds)
        let curPxDims = VideoStreamPipeline.computeWindowCaptureDimensions(frame: curBounds, backingScale: curScale, maxEdge: 0)
        guard AXIsProcessTrusted(), let axWin = findAxWindow(for: win) else {
            return (true, curPxDims.width, curPxDims.height, false, false, "")
        }
        var settable: DarwinBoolean = false
        let isResizable = AXUIElementIsAttributeSettable(axWin, kAXSizeAttribute as CFString, &settable) == .success && settable.boolValue
        if !isResizable {
            return (true, curPxDims.width, curPxDims.height, false, false, "")
        }

        let center = CGPoint(x: curBounds.midX, y: curBounds.midY)
        let mons = enumerateMonitors()
        let targetMon = mons.first(where: { CGDisplayBounds($0.displayID).contains(center) }) ?? mons.first(where: { $0.isPrimary }) ?? mons.first
        func visibleWorkArea(for displayID: CGDirectDisplayID, fallbackBounds db: CGRect, isPrimary: Bool) -> CGRect {
            let resolve: () -> CGRect? = {
                let mainH = CGDisplayBounds(CGMainDisplayID()).height
                for scr in NSScreen.screens {
                    if let num = scr.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber,
                       CGDirectDisplayID(num.uint32Value) == displayID {
                        let vf = scr.visibleFrame
                        let cgRect = CGRect(
                            x: vf.origin.x,
                            y: mainH - (vf.origin.y + vf.size.height),
                            width: vf.size.width,
                            height: vf.size.height
                        )
                        if cgRect.width >= 320 && cgRect.height >= 240 {
                            return cgRect
                        }
                    }
                }
                return nil
            }
            let found: CGRect? = Thread.isMainThread ? resolve() : DispatchQueue.main.sync(execute: resolve)
            if let rect = found {
                return rect
            }
            let topPad = isPrimary ? 28.0 : 0.0
            return CGRect(x: db.origin.x, y: db.origin.y + topPad, width: db.width, height: max(240.0, db.height - topPad))
        }

        let workX: Double
        let workY: Double
        let workW: Int
        let workH: Int
        if let m = targetMon {
            let wa = visibleWorkArea(for: m.displayID, fallbackBounds: CGDisplayBounds(m.displayID), isPrimary: m.isPrimary)
            workX = wa.origin.x
            workY = wa.origin.y
            workW = max(320, Int(wa.width.rounded()))
            workH = max(240, Int(wa.height.rounded()))
        } else {
            workX = 0
            workY = 28
            workW = 1920
            workH = 1052
        }

        let reqPtW = max(160, Int((Double(width) / Double(curScale)).rounded()))
        let reqPtH = max(120, Int((Double(height) / Double(curScale)).rounded()))
        let (targetPtW, targetPtH) = Self.computeProportionalWindowTarget(
            reqW: reqPtW,
            reqH: reqPtH,
            minW: min(320, workW),
            minH: min(240, workH),
            maxW: workW,
            maxH: workH
        )

        func applyAndSettle(_ tw: Int, _ th: Int, from prevBounds: CGRect) -> CGRect {
            var pos = CGPoint(x: prevBounds.origin.x, y: prevBounds.origin.y)
            var posRef: CFTypeRef?
            if AXUIElementCopyAttributeValue(axWin, kAXPositionAttribute as CFString, &posRef) == .success,
               let pVal = posRef, CFGetTypeID(pVal) == AXValueGetTypeID() {
                AXValueGetValue(pVal as! AXValue, .cgPoint, &pos)
            }
            var newX = Double(pos.x)
            var newY = Double(pos.y)
            if newX + Double(tw) > workX + Double(workW) {
                newX = max(workX, workX + Double(workW) - Double(tw))
            }
            if newY + Double(th) > workY + Double(workH) {
                newY = max(workY, workY + Double(workH) - Double(th))
            }
            if newX < workX { newX = workX }
            if newY < workY { newY = workY }
            if abs(newX - Double(pos.x)) >= 1.0 || abs(newY - Double(pos.y)) >= 1.0 {
                var newPos = CGPoint(x: newX.rounded(), y: newY.rounded())
                if let pv = AXValueCreate(.cgPoint, &newPos) {
                    _ = AXUIElementSetAttributeValue(axWin, kAXPositionAttribute as CFString, pv)
                }
            }

            var newSize = CGSize(width: tw, height: th)
            if let sv = AXValueCreate(.cgSize, &newSize) {
                _ = AXUIElementSetAttributeValue(axWin, kAXSizeAttribute as CFString, sv)
            }

            let beforeW = Int(prevBounds.width.rounded())
            let beforeH = Int(prevBounds.height.rounded())
            var settled = prevBounds
            var prevAw = beforeW
            var prevAh = beforeH
            var stableCount = 0
            for _ in 0..<8 {
                usleep(20_000)
                if let cur = windowBounds(windowID: win.windowID) {
                    settled = cur
                    let aw = Int(cur.width.rounded())
                    let ah = Int(cur.height.rounded())
                    if abs(aw - tw) <= 4 && abs(ah - th) <= 4 {
                        break
                    }
                    if aw != beforeW || ah != beforeH {
                        if aw == prevAw && ah == prevAh {
                            stableCount += 1
                            if stableCount >= 1 { break }
                        } else {
                            stableCount = 0
                        }
                    }
                    prevAw = aw
                    prevAh = ah
                }
            }
            return settled
        }

        var after = applyAndSettle(targetPtW, targetPtH, from: curBounds)
        let afterW = Int(after.width.rounded())
        let afterH = Int(after.height.rounded())
        let clampedMinW = (afterW > targetPtW + 4) ? afterW : 0
        let clampedMinH = (afterH > targetPtH + 4) ? afterH : 0
        var finalTargetPtW = targetPtW
        var finalTargetPtH = targetPtH
        if clampedMinW > 0 || clampedMinH > 0 {
            let effMinW = max(min(320, workW), clampedMinW)
            let effMinH = max(min(240, workH), clampedMinH)
            let (reTargetW, reTargetH) = Self.computeProportionalWindowTarget(
                reqW: reqPtW,
                reqH: reqPtH,
                minW: effMinW,
                minH: effMinH,
                maxW: workW,
                maxH: workH
            )
            if abs(reTargetW - afterW) > 4 || abs(reTargetH - afterH) > 4 {
                finalTargetPtW = reTargetW
                finalTargetPtH = reTargetH
                after = applyAndSettle(reTargetW, reTargetH, from: after)
            }
        }
        let outDims = VideoStreamPipeline.computeWindowCaptureDimensions(
            frame: after,
            backingScale: windowCaptureScale(for: after),
            maxEdge: 0
        )
        let changed = (outDims.width != curPxDims.width || outDims.height != curPxDims.height)
        HostLogger.shared.info("[window] resize id=\(id) req=\(width)x\(height) targetPt=\(finalTargetPtW)x\(finalTargetPtH) clampedMin=\(clampedMinW)x\(clampedMinH) appliedPx=\(outDims.width)x\(outDims.height) changed=\(changed) resizable=\(isResizable)")
        return (true, outDims.width, outDims.height, changed, true, "")
    }

    func fitOverflowingWindows(monitorId: String) -> (ok: Bool, moved: Int, resized: Int, error: String) {
        guard let mon = resolveDisplay(id: monitorId) else {
            return (false, 0, 0, "monitor_not_found")
        }
        let bounds = CGDisplayBounds(mon.displayID)
        let workX = bounds.origin.x
        let workY = bounds.origin.y + (mon.isPrimary ? 28.0 : 0.0)
        let workW = bounds.size.width
        let workH = max(200.0, bounds.size.height - (mon.isPrimary ? 28.0 : 0.0))

        guard AXIsProcessTrusted() else {
            return (true, 0, 0, "")
        }

        var moved = 0
        var resized = 0
        for app in NSWorkspace.shared.runningApplications {
            guard app.activationPolicy == .regular else { continue }
            let axApp = AXUIElementCreateApplication(app.processIdentifier)
            var winListRef: CFTypeRef?
            guard AXUIElementCopyAttributeValue(axApp, kAXWindowsAttribute as CFString, &winListRef) == .success,
                  let axWins = winListRef as? [AXUIElement] else { continue }
            for w in axWins {
                var posRef: CFTypeRef?
                var sizeRef: CFTypeRef?
                guard AXUIElementCopyAttributeValue(w, kAXPositionAttribute as CFString, &posRef) == .success,
                      AXUIElementCopyAttributeValue(w, kAXSizeAttribute as CFString, &sizeRef) == .success,
                      let pVal = posRef, let sVal = sizeRef,
                      CFGetTypeID(pVal) == AXValueGetTypeID(),
                      CFGetTypeID(sVal) == AXValueGetTypeID() else { continue }
                var pos = CGPoint.zero
                var size = CGSize.zero
                AXValueGetValue(pVal as! AXValue, .cgPoint, &pos)
                AXValueGetValue(sVal as! AXValue, .cgSize, &size)
                guard size.width >= 100, size.height >= 100 else { continue }

                let cx = pos.x + size.width * 0.5
                let cy = pos.y + size.height * 0.5
                guard bounds.contains(CGPoint(x: cx, y: cy)) else { continue }

                var newSize = size
                var newPos = pos
                var didResize = false
                var didMove = false

                if newSize.width > workW {
                    newSize.width = workW
                    didResize = true
                }
                if newSize.height > workH {
                    newSize.height = workH
                    didResize = true
                }
                if newPos.x < workX {
                    newPos.x = workX
                    didMove = true
                } else if newPos.x + newSize.width > workX + workW {
                    newPos.x = max(workX, workX + workW - newSize.width)
                    didMove = true
                }
                if newPos.y < workY {
                    newPos.y = workY
                    didMove = true
                } else if newPos.y + newSize.height > workY + workH {
                    newPos.y = max(workY, workY + workH - newSize.height)
                    didMove = true
                }

                if didResize, let sv = AXValueCreate(.cgSize, &newSize) {
                    if AXUIElementSetAttributeValue(w, kAXSizeAttribute as CFString, sv) == .success {
                        resized += 1
                    }
                }
                if didMove, let pv = AXValueCreate(.cgPoint, &newPos) {
                    if AXUIElementSetAttributeValue(w, kAXPositionAttribute as CFString, pv) == .success {
                        moved += 1
                    }
                }
            }
        }
        return (true, moved, resized, "")
    }
}
