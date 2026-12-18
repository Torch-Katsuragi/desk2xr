import Foundation
import AppKit
import CoreGraphics
import ApplicationServices

final class PermissionWizardController: NSObject, NSWindowDelegate {
    private var window: NSWindow?
    private var pollTimer: Timer?
    private var scBadge: NSTextField?
    private var axBadge: NSTextField?
    private var scBtn: NSButton?
    private var axBtn: NSButton?
    private var doneBtn: NSButton?
    private var autoTransitioned = false
    private let onComplete: () -> Void

    init(onComplete: @escaping () -> Void) {
        self.onComplete = onComplete
        super.init()
    }

    func show() {
        DispatchQueue.main.async {
            if let w = self.window {
                NSApp.activate(ignoringOtherApps: true)
                w.makeKeyAndOrderFront(nil)
                self.refreshStatus()
                return
            }
            self.buildWindow()
            self.refreshStatus()
            self.startPolling()
        }
    }

    func close() {
        pollTimer?.invalidate()
        pollTimer = nil
        window?.close()
        window = nil
    }

    func windowWillClose(_ notification: Notification) {
        pollTimer?.invalidate()
        pollTimer = nil
    }

    private func buildWindow() {
        let ja = HostI18n.isJapanese
        let win = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 520, height: 420),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: false
        )
        win.title = ja ? "Desk2XR Host — 初回セットアップ" : "Desk2XR Host — Initial Setup"
        win.center()
        win.isReleasedWhenClosed = false
        win.delegate = self
        win.backgroundColor = NSColor(white: 0.11, alpha: 1.0)

        let root = NSView(frame: win.contentView!.bounds)
        root.autoresizingMask = [.width, .height]

        let title = NSTextField(labelWithString: ja ? "macOS 権限セットアップ" : "macOS Permission Setup")
        title.font = NSFont.boldSystemFont(ofSize: 20)
        title.textColor = .white
        title.frame = NSRect(x: 28, y: 368, width: 464, height: 30)
        root.addSubview(title)

        let sub = NSTextField(wrappingLabelWithString: ja
            ? "Android XR へ画面を配信し、操作を受け付けるために以下の 2 つの権限を ON にしてください。ボタンで設定を開き、Desk2XRHost のスイッチを ON にするだけです。"
            : "Enable the two macOS permissions below so Desk2XR can stream your screen and receive input. Click Open Settings and toggle Desk2XRHost ON.")
        sub.font = NSFont.systemFont(ofSize: 12.5)
        sub.textColor = NSColor(white: 0.78, alpha: 1.0)
        sub.frame = NSRect(x: 28, y: 316, width: 464, height: 44)
        root.addSubview(sub)

        // Card 1: Screen Recording
        let (card1, b1, btn1) = makeCard(
            y: 204,
            stepTitle: ja ? "1. 画面収録（映像・システム音声）" : "1. Screen Recording (Video & System Audio)",
            desc: ja
                ? "画面および仮想モニターのキャプチャ・システム音声の転送に必要です。"
                : "Required to capture displays, windows, and system audio.",
            btnTitle: ja ? "設定を開く" : "Open Settings",
            action: #selector(openScreenRecording)
        )
        root.addSubview(card1)
        scBadge = b1
        scBtn = btn1

        // Card 2: Input Control (Accessibility / System & App Protection Override)
        let (card2, b2, btn2) = makeCard(
            y: 92,
            stepTitle: ja ? "2. 入力制御（アクセシビリティ / 保護の上書き）" : "2. Input Control (Accessibility / Protection Override)",
            desc: ja
                ? "XR 側からのマウス・キーボード操作を受け付けるために必要です。"
                : "Required to inject mouse and keyboard input from Android XR.",
            btnTitle: ja ? "設定を開く" : "Open Settings",
            action: #selector(openAccessibility)
        )
        root.addSubview(card2)
        axBadge = b2
        axBtn = btn2

        // Bottom buttons
        let relaunch = NSButton(title: ja ? "再起動して反映" : "Relaunch App", target: self, action: #selector(relaunchApp))
        relaunch.bezelStyle = .rounded
        relaunch.frame = NSRect(x: 28, y: 26, width: 150, height: 34)
        root.addSubview(relaunch)

        let done = NSButton(title: ja ? "ペアリング QR を表示" : "Show Pairing QR", target: self, action: #selector(finishAndShowQr))
        done.bezelStyle = .rounded
        done.keyEquivalent = "\r"
        done.frame = NSRect(x: 312, y: 26, width: 180, height: 34)
        root.addSubview(done)
        doneBtn = done

        win.contentView = root
        self.window = win
        NSApp.activate(ignoringOtherApps: true)
        win.makeKeyAndOrderFront(nil)
    }

    private func makeCard(y: CGFloat, stepTitle: String, desc: String, btnTitle: String, action: Selector) -> (NSView, NSTextField, NSButton) {
        let card = NSView(frame: NSRect(x: 28, y: y, width: 464, height: 96))
        card.wantsLayer = true
        card.layer?.backgroundColor = NSColor(white: 0.17, alpha: 1.0).cgColor
        card.layer?.cornerRadius = 10

        let lbl = NSTextField(labelWithString: stepTitle)
        lbl.font = NSFont.boldSystemFont(ofSize: 14)
        lbl.textColor = .white
        lbl.frame = NSRect(x: 16, y: 64, width: 340, height: 20)
        card.addSubview(lbl)

        let badge = NSTextField(labelWithString: "")
        badge.font = NSFont.boldSystemFont(ofSize: 12)
        badge.alignment = .right
        badge.frame = NSRect(x: 356, y: 64, width: 92, height: 20)
        card.addSubview(badge)

        let dLbl = NSTextField(wrappingLabelWithString: desc)
        dLbl.font = NSFont.systemFont(ofSize: 12)
        dLbl.textColor = NSColor(white: 0.72, alpha: 1.0)
        dLbl.frame = NSRect(x: 16, y: 16, width: 310, height: 40)
        card.addSubview(dLbl)

        let btn = NSButton(title: btnTitle, target: self, action: action)
        btn.bezelStyle = .rounded
        btn.frame = NSRect(x: 336, y: 20, width: 112, height: 30)
        card.addSubview(btn)

        return (card, badge, btn)
    }

    private func startPolling() {
        pollTimer?.invalidate()
        pollTimer = Timer.scheduledTimer(withTimeInterval: 1.0, repeats: true) { [weak self] _ in
            self?.refreshStatus()
        }
    }

    private func refreshStatus() {
        let ja = HostI18n.isJapanese
        let scOk = CGPreflightScreenCaptureAccess()
        let axOk = AXIsProcessTrusted()

        scBadge?.stringValue = scOk ? (ja ? "✓ 許可済み" : "✓ Granted") : (ja ? "● 未許可" : "● Required")
        scBadge?.textColor = scOk ? NSColor.systemGreen : NSColor.systemOrange
        scBtn?.isEnabled = !scOk

        axBadge?.stringValue = axOk ? (ja ? "✓ 許可済み" : "✓ Granted") : (ja ? "● 未許可" : "● Required")
        axBadge?.textColor = axOk ? NSColor.systemGreen : NSColor.systemOrange
        axBtn?.isEnabled = !axOk

        if scOk && axOk && !autoTransitioned {
            autoTransitioned = true
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.8) { [weak self] in
                self?.finishAndShowQr()
            }
        }
    }

    @objc private func openScreenRecording() {
        _ = CGRequestScreenCaptureAccess()
        if let url = URL(string: "x-apple.systempreferences:com.apple.settings.PrivacySecurity.extension?Privacy_ScreenCapture") {
            NSWorkspace.shared.open(url)
        }
    }

    @objc private func openAccessibility() {
        let opts = [kAXTrustedCheckOptionPrompt.takeUnretainedValue() as String: true] as CFDictionary
        _ = AXIsProcessTrustedWithOptions(opts)
        if let url = URL(string: "x-apple.systempreferences:com.apple.settings.PrivacySecurity.extension?Privacy_Accessibility") {
            NSWorkspace.shared.open(url)
        }
    }

    @objc private func relaunchApp() {
        let bundleUrl = Bundle.main.bundleURL
        let cfg = NSWorkspace.OpenConfiguration()
        cfg.createsNewApplicationInstance = true
        NSWorkspace.shared.openApplication(at: bundleUrl, configuration: cfg) { _, _ in
            DispatchQueue.main.async {
                NSApp.terminate(nil)
            }
        }
    }

    @objc private func finishAndShowQr() {
        close()
        onComplete()
    }
}
