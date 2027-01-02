import AppKit
import AVFoundation
import CoreMedia
import Foundation

// AppKit preview window + collapsible 3-channel VU mixer drawer for AURA View reverse stream.
// Safe to skip UI creation when running headless (--self-test / CI=true).
final class XrViewWindowController: NSObject, NSWindowDelegate {
    private var window: NSWindow?
    private let videoLayer = AVSampleBufferDisplayLayer()
    private var videoHostView: NSView?
    private var mixerDrawer: NSView?
    private var drawerHeightConstraint: NSLayoutConstraint?

    private var recordBtn: NSButton?
    private var openFolderBtn: NSButton?
    private var mixerBtn: NSButton?
    private var pinBtn: NSButton?
    private var hideCapBtn: NSButton?
    private var fullBtn: NSButton?
    private var hidePreviewBtn: NSButton?
    private var pcMonitorCheck: NSButton?
    private var syncLabel: NSTextField?
    private var syncSlider: NSSlider?

    private var chLabels: [NSTextField] = []
    private var chSliders: [NSSlider] = []
    private var chPctLabels: [NSTextField] = []
    private var chMuteBtns: [NSButton] = []
    private var chMeters: [VuMeterBarView] = []
    private var masterMeter: VuMeterBarView?
    private var masterLabel: NSTextField?

    private var mixerExpanded = false
    private var alwaysOnTop = false
    private var hideFromCapture = false
    private var isRecording = false
    private var uiLang = "en"
    private var meterTimer: Timer?

    var onToggleRecord: (() -> Void)?
    var onOpenFolder: (() -> Void)?
    var onMixerChanged: ((Int, Int, Bool) -> Void)?
    var onPcMonitorChanged: ((Bool) -> Void)?
    var onAvOffsetChanged: ((Int) -> Void)?
    var onQuerySnapshot: (() -> XrMixerUiSnapshot)?
    var onHidePreview: (() -> Void)?

    struct XrMixerUiSnapshot {
        var vol: [Int] = [100, 100, 100]
        var muted: [Bool] = [false, false, true]
        var meter: [Float] = [0, 0, 0]
        var peak: [Float] = [0, 0, 0]
        var active: [Bool] = [false, false, false]
        var masterMeter: Float = 0
        var masterPeak: Float = 0
        var avOffsetMs: Int = 40
        var pcMonitor: Bool = false
        var recording: Bool = false
        var uiLang: String = "en"
    }

    private static var isHeadless: Bool {
        let env = ProcessInfo.processInfo.environment
        if env["CI"] == "true" || env["DESK2XR_HEADLESS"] == "1" { return true }
        return CommandLine.arguments.contains("--self-test")
    }

    func show(width: Int, height: Int, lang: String) {
        guard !Self.isHeadless else { return }
        DispatchQueue.main.async { [weak self] in
            guard let self = self else { return }
            self.uiLang = lang
            if self.window == nil {
                self.buildWindow(width: max(640, min(1280, width)), height: max(400, min(800, height)))
            }
            self.applyLanguage()
            self.window?.makeKeyAndOrderFront(nil)
            self.startMeterTimer()
        }
    }

    func hide() {
        DispatchQueue.main.async { [weak self] in
            self?.stopMeterTimer()
            self?.window?.orderOut(nil)
        }
    }

    func updateLanguage(_ lang: String) {
        DispatchQueue.main.async { [weak self] in
            self?.uiLang = lang
            self?.applyLanguage()
        }
    }

    func setRecording(_ rec: Bool) {
        DispatchQueue.main.async { [weak self] in
            self?.isRecording = rec
            self?.updateRecordButtonTitle()
        }
    }

    /// Copy for the live preview that is shown on arrival. PTS comes from steady_clock, which keeps counting
    /// during system sleep, while AVSampleBufferDisplayLayer schedules on host time, which does not. After a
    /// sleep every PTS is in the future and the preview would freeze. The original (used for recording) is untouched.
    static func makeLivePreviewSample(_ sb: CMSampleBuffer) -> CMSampleBuffer? {
        var copy: CMSampleBuffer?
        guard CMSampleBufferCreateCopy(allocator: kCFAllocatorDefault, sampleBuffer: sb, sampleBufferOut: &copy) == noErr,
              let out = copy,
              let arr = CMSampleBufferGetSampleAttachmentsArray(out, createIfNecessary: true),
              CFArrayGetCount(arr) > 0 else { return nil }
        let dict = unsafeBitCast(CFArrayGetValueAtIndex(arr, 0), to: CFMutableDictionary.self)
        CFDictionarySetValue(
            dict,
            Unmanaged.passUnretained(kCMSampleAttachmentKey_DisplayImmediately).toOpaque(),
            Unmanaged.passUnretained(kCFBooleanTrue).toOpaque()
        )
        return out
    }

    func enqueueSampleBuffer(_ sample: CMSampleBuffer) {
        guard let sb = Self.makeLivePreviewSample(sample) else { return }
        DispatchQueue.main.async { [weak self] in
            guard let self = self, let win = self.window, win.isVisible else { return }
            if self.videoLayer.status == .failed {
                self.videoLayer.flush()
            }
            self.videoLayer.enqueue(sb)
        }
    }

    func displayFallbackImage(_ cgImage: CGImage) {
        DispatchQueue.main.async { [weak self] in
            guard let self = self, let win = self.window, win.isVisible else { return }
            CATransaction.begin()
            CATransaction.setDisableActions(true)
            self.videoLayer.contents = cgImage
            self.videoLayer.contentsGravity = .resizeAspect
            CATransaction.commit()
        }
    }

    private var isJa: Bool {
        return uiLang.lowercased().hasPrefix("ja")
    }

    private func buildWindow(width: Int, height: Int) {
        let win = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: width, height: height + 40),
            styleMask: [.titled, .closable, .miniaturizable, .resizable],
            backing: .buffered,
            defer: false
        )
        win.title = "Desk2XR — AURA View"
        win.center()
        win.isReleasedWhenClosed = false
        win.delegate = self
        win.backgroundColor = NSColor(red: 0.07, green: 0.07, blue: 0.09, alpha: 1.0)
        win.minSize = NSSize(width: 640, height: 380)

        let root = NSView()
        root.wantsLayer = true
        root.layer?.backgroundColor = NSColor(red: 0.07, green: 0.07, blue: 0.09, alpha: 1.0).cgColor
        win.contentView = root

        // Top toolbar
        let toolbar = NSView()
        toolbar.translatesAutoresizingMaskIntoConstraints = false
        toolbar.wantsLayer = true
        toolbar.layer?.backgroundColor = NSColor(red: 0.11, green: 0.11, blue: 0.14, alpha: 1.0).cgColor
        root.addSubview(toolbar)

        let rec = makeToolButton(title: "Record (F9)", action: #selector(handleRecordClick))
        let folder = makeToolButton(title: "Open Folder", action: #selector(handleOpenFolderClick))
        let mixer = makeToolButton(title: "Audio Mixer ▾", action: #selector(handleMixerToggle))
        let pin = makeToolButton(title: "Always on Top", action: #selector(handlePinToggle))
        let hideCap = makeToolButton(title: "Hide Capture", action: #selector(handleHideCaptureToggle))
        let full = makeToolButton(title: "Fullscreen (F11)", action: #selector(handleFullscreenToggle))
        recordBtn = rec
        openFolderBtn = folder
        mixerBtn = mixer
        pinBtn = pin
        hideCapBtn = hideCap
        fullBtn = full

        let stack = NSStackView(views: [rec, folder, mixer, pin, hideCap, full])
        stack.translatesAutoresizingMaskIntoConstraints = false
        stack.orientation = .horizontal
        stack.spacing = 6
        stack.edgeInsets = NSEdgeInsets(top: 4, left: 8, bottom: 4, right: 8)
        toolbar.addSubview(stack)

        // Video surface
        let vHost = NSView()
        vHost.translatesAutoresizingMaskIntoConstraints = false
        vHost.wantsLayer = true
        vHost.layer?.backgroundColor = NSColor.black.cgColor
        videoLayer.videoGravity = .resizeAspect
        videoLayer.backgroundColor = NSColor.black.cgColor
        vHost.layer?.addSublayer(videoLayer)
        root.addSubview(vHost)
        videoHostView = vHost

        // Collapsible mixer drawer
        let drawer = buildMixerDrawer()
        drawer.translatesAutoresizingMaskIntoConstraints = false
        root.addSubview(drawer)
        mixerDrawer = drawer

        let dh = drawer.heightAnchor.constraint(equalToConstant: 0)
        drawerHeightConstraint = dh

        NSLayoutConstraint.activate([
            toolbar.topAnchor.constraint(equalTo: root.topAnchor),
            toolbar.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            toolbar.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            toolbar.heightAnchor.constraint(equalToConstant: 36),

            stack.leadingAnchor.constraint(equalTo: toolbar.leadingAnchor),
            stack.centerYAnchor.constraint(equalTo: toolbar.centerYAnchor),

            vHost.topAnchor.constraint(equalTo: toolbar.bottomAnchor),
            vHost.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            vHost.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            vHost.bottomAnchor.constraint(equalTo: drawer.topAnchor),

            drawer.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            drawer.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            drawer.bottomAnchor.constraint(equalTo: root.bottomAnchor),
            dh,
        ])

        NotificationCenter.default.addObserver(
            forName: NSView.frameDidChangeNotification,
            object: vHost,
            queue: .main
        ) { [weak self] _ in
            guard let self = self, let vh = self.videoHostView else { return }
            CATransaction.begin()
            CATransaction.setDisableActions(true)
            self.videoLayer.frame = vh.bounds
            CATransaction.commit()
        }
        vHost.postsFrameChangedNotifications = true

        window = win
    }

    private func buildMixerDrawer() -> NSView {
        let drawer = NSView()
        drawer.wantsLayer = true
        drawer.layer?.backgroundColor = NSColor(red: 0.09, green: 0.09, blue: 0.12, alpha: 1.0).cgColor

        let col = NSStackView()
        col.translatesAutoresizingMaskIntoConstraints = false
        col.orientation = .vertical
        col.alignment = .leading
        col.spacing = 6
        col.edgeInsets = NSEdgeInsets(top: 8, left: 12, bottom: 8, right: 12)
        drawer.addSubview(col)

        let defaults = ["AURA App", "AURA Mic", "PC Sound"]
        for i in 0..<3 {
            let row = NSStackView()
            row.orientation = .horizontal
            row.spacing = 8
            row.alignment = .centerY

            let lbl = NSTextField(labelWithString: defaults[i])
            lbl.textColor = .white
            lbl.font = .systemFont(ofSize: 12, weight: .medium)
            lbl.widthAnchor.constraint(equalToConstant: 96).isActive = true

            let meter = VuMeterBarView()
            meter.translatesAutoresizingMaskIntoConstraints = false
            meter.widthAnchor.constraint(equalToConstant: 140).isActive = true
            meter.heightAnchor.constraint(equalToConstant: 10).isActive = true

            let slider = NSSlider(value: 100, minValue: 0, maxValue: 200, target: self, action: #selector(handleSliderChanged(_:)))
            slider.tag = i
            slider.widthAnchor.constraint(equalToConstant: 150).isActive = true

            let pct = NSTextField(labelWithString: "100%")
            pct.textColor = NSColor(white: 0.85, alpha: 1.0)
            pct.font = .monospacedDigitSystemFont(ofSize: 11, weight: .regular)
            pct.widthAnchor.constraint(equalToConstant: 42).isActive = true

            let mute = NSButton(checkboxWithTitle: "Mute", target: self, action: #selector(handleMuteToggle(_:)))
            mute.tag = i
            mute.state = (i == 2) ? .on : .off
            mute.contentTintColor = .white

            chLabels.append(lbl)
            chMeters.append(meter)
            chSliders.append(slider)
            chPctLabels.append(pct)
            chMuteBtns.append(mute)

            row.addArrangedSubview(lbl)
            row.addArrangedSubview(meter)
            row.addArrangedSubview(slider)
            row.addArrangedSubview(pct)
            row.addArrangedSubview(mute)
            col.addArrangedSubview(row)
        }

        // Bottom control row: Master VU + PC Monitor + Sync ±ms + Hide Preview
        let foot = NSStackView()
        foot.orientation = .horizontal
        foot.spacing = 12
        foot.alignment = .centerY

        let mLbl = NSTextField(labelWithString: "Master")
        mLbl.textColor = NSColor(white: 0.85, alpha: 1.0)
        mLbl.font = .systemFont(ofSize: 11, weight: .semibold)
        masterLabel = mLbl

        let mBar = VuMeterBarView()
        mBar.widthAnchor.constraint(equalToConstant: 120).isActive = true
        mBar.heightAnchor.constraint(equalToConstant: 10).isActive = true
        masterMeter = mBar

        let monCheck = NSButton(checkboxWithTitle: "PC Monitor", target: self, action: #selector(handlePcMonitorToggle))
        monCheck.contentTintColor = .white
        pcMonitorCheck = monCheck

        let sLbl = NSTextField(labelWithString: "Sync +40ms")
        sLbl.textColor = NSColor(white: 0.8, alpha: 1.0)
        sLbl.font = .monospacedDigitSystemFont(ofSize: 11, weight: .regular)
        syncLabel = sLbl

        let sSlider = NSSlider(value: 40, minValue: -100, maxValue: 200, target: self, action: #selector(handleSyncChanged(_:)))
        sSlider.widthAnchor.constraint(equalToConstant: 100).isActive = true
        syncSlider = sSlider

        let hideBtn = makeToolButton(title: "Hide Preview", action: #selector(handleHidePreview))
        hidePreviewBtn = hideBtn

        foot.addArrangedSubview(mLbl)
        foot.addArrangedSubview(mBar)
        foot.addArrangedSubview(monCheck)
        foot.addArrangedSubview(sLbl)
        foot.addArrangedSubview(sSlider)
        foot.addArrangedSubview(hideBtn)
        col.addArrangedSubview(foot)

        NSLayoutConstraint.activate([
            col.topAnchor.constraint(equalTo: drawer.topAnchor),
            col.leadingAnchor.constraint(equalTo: drawer.leadingAnchor),
            col.trailingAnchor.constraint(equalTo: drawer.trailingAnchor),
        ])
        return drawer
    }

    private func makeToolButton(title: String, action: Selector) -> NSButton {
        let btn = NSButton(title: title, target: self, action: action)
        btn.bezelStyle = .rounded
        btn.controlSize = .small
        btn.font = .systemFont(ofSize: 11, weight: .medium)
        return btn
    }

    private func applyLanguage() {
        updateRecordButtonTitle()
        openFolderBtn?.title = isJa ? "フォルダを開く" : "Open Folder"
        mixerBtn?.title = (isJa ? "音声ミキサー" : "Audio Mixer") + (mixerExpanded ? " ▴" : " ▾")
        pinBtn?.title = (isJa ? "常に手前" : "Always on Top") + (alwaysOnTop ? " ●" : "")
        hideCapBtn?.title = (isJa ? "画面共有から隠す" : "Hide Capture") + (hideFromCapture ? " ●" : "")
        fullBtn?.title = isJa ? "全画面 (F11)" : "Fullscreen (F11)"
        hidePreviewBtn?.title = isJa ? "プレビューを隠す" : "Hide Preview"
        pcMonitorCheck?.title = isJa ? "PCでモニター" : "PC Monitor"
        masterLabel?.stringValue = isJa ? "マスター" : "Master"
        let names = isJa ? ["AURA アプリ", "AURA マイク", "PC 音声"] : ["AURA App", "AURA Mic", "PC Sound"]
        for i in 0..<min(3, chLabels.count) {
            chLabels[i].stringValue = names[i]
            chMuteBtns[i].title = isJa ? "ミュート" : "Mute"
        }
    }

    private func updateRecordButtonTitle() {
        if isRecording {
            recordBtn?.title = isJa ? "● 録画停止 (F9)" : "● Stop Rec (F9)"
            recordBtn?.contentTintColor = .systemRed
        } else {
            recordBtn?.title = isJa ? "録画 (F9)" : "Record (F9)"
            recordBtn?.contentTintColor = nil
        }
    }

    private func startMeterTimer() {
        stopMeterTimer()
        meterTimer = Timer.scheduledTimer(withTimeInterval: 0.05, repeats: true) { [weak self] _ in
            guard let self = self, let snap = self.onQuerySnapshot?() else { return }
            if snap.uiLang != self.uiLang {
                self.uiLang = snap.uiLang
                self.applyLanguage()
            }
            if snap.recording != self.isRecording {
                self.isRecording = snap.recording
                self.updateRecordButtonTitle()
            }
            if self.mixerExpanded {
                for i in 0..<min(3, self.chMeters.count) {
                    self.chMeters[i].update(level: snap.meter[i], peak: snap.peak[i], muted: snap.muted[i])
                    self.chPctLabels[i].stringValue = "\(snap.vol[i])%"
                    self.chMuteBtns[i].state = snap.muted[i] ? .on : .off
                }
                self.masterMeter?.update(level: snap.masterMeter, peak: snap.masterPeak, muted: false)
                self.pcMonitorCheck?.state = snap.pcMonitor ? .on : .off
            }
        }
    }

    private func stopMeterTimer() {
        meterTimer?.invalidate()
        meterTimer = nil
    }

    func windowShouldClose(_ sender: NSWindow) -> Bool {
        hide()
        return false
    }

    @objc private func handleRecordClick() {
        onToggleRecord?()
    }

    @objc private func handleOpenFolderClick() {
        onOpenFolder?()
    }

    @objc private func handleMixerToggle() {
        mixerExpanded.toggle()
        drawerHeightConstraint?.constant = mixerExpanded ? 140 : 0
        applyLanguage()
        window?.layoutIfNeeded()
    }

    @objc private func handlePinToggle() {
        alwaysOnTop.toggle()
        window?.level = alwaysOnTop ? .floating : .normal
        applyLanguage()
    }

    @objc private func handleHideCaptureToggle() {
        hideFromCapture.toggle()
        window?.sharingType = hideFromCapture ? .none : .readOnly
        applyLanguage()
    }

    @objc private func handleFullscreenToggle() {
        window?.toggleFullScreen(nil)
    }

    @objc private func handleHidePreview() {
        hide()
        onHidePreview?()
    }

    @objc private func handleSliderChanged(_ sender: NSSlider) {
        let ch = sender.tag
        let val = Int(sender.doubleValue.rounded())
        if ch >= 0 && ch < chPctLabels.count {
            chPctLabels[ch].stringValue = "\(val)%"
            let muted = chMuteBtns[ch].state == .on
            onMixerChanged?(ch, val, muted)
        }
    }

    @objc private func handleMuteToggle(_ sender: NSButton) {
        let ch = sender.tag
        if ch >= 0 && ch < chSliders.count {
            let val = Int(chSliders[ch].doubleValue.rounded())
            onMixerChanged?(ch, val, sender.state == .on)
        }
    }

    @objc private func handlePcMonitorToggle() {
        onPcMonitorChanged?(pcMonitorCheck?.state == .on)
    }

    @objc private func handleSyncChanged(_ sender: NSSlider) {
        let ms = Int(sender.doubleValue.rounded())
        syncLabel?.stringValue = String(format: "Sync %+dms", ms)
        onAvOffsetChanged?(ms)
    }
}

final class VuMeterBarView: NSView {
    private var level: Float = 0
    private var peak: Float = 0
    private var muted = false

    func update(level: Float, peak: Float, muted: Bool) {
        self.level = max(0, min(1, level))
        self.peak = max(0, min(1, peak))
        self.muted = muted
        needsDisplay = true
    }

    override func draw(_ dirtyRect: NSRect) {
        super.draw(dirtyRect)
        let bg = NSColor(white: 0.16, alpha: 1.0)
        bg.setFill()
        let path = NSBezierPath(roundedRect: bounds, xRadius: 3, yRadius: 3)
        path.fill()

        let w = bounds.width * CGFloat(level)
        if w > 0.5 {
            let fillColor: NSColor
            if muted {
                fillColor = NSColor(white: 0.45, alpha: 1.0)
            } else if level > 0.85 {
                fillColor = .systemRed
            } else if level > 0.65 {
                fillColor = .systemYellow
            } else {
                fillColor = .systemGreen
            }
            fillColor.setFill()
            NSBezierPath(roundedRect: NSRect(x: 0, y: 0, width: w, height: bounds.height), xRadius: 3, yRadius: 3).fill()
        }

        if peak > 0.02 {
            let px = min(bounds.width - 2, bounds.width * CGFloat(peak))
            NSColor.white.withAlphaComponent(muted ? 0.4 : 0.9).setFill()
            NSRect(x: px, y: 0, width: 2, height: bounds.height).fill()
        }
    }
}
