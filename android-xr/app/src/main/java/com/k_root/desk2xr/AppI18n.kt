package com.k_root.desk2xr

import android.content.Context
import android.content.res.Resources
import java.util.Locale

data class LangOption(val code: String, val autonym: String)

data class SetupWizardStrings(
    val setupBackBtn: String = "Back",
    val setupNextBtn: String = "Next",
    val setupLaterBtn: String = "Set Up Later",
    val setupWelcomeTitle: String = "Welcome to Desk2XR",
    val setupWelcomeDesc: String = "Display multiple Windows PC screens side-by-side in Android XR Home Space and work seamlessly across PCs.",
    val setupCameraReasonDesc: String = "Camera permission is only used on-device to scan the pairing QR code shown on your PC.",
    val setupCameraGrantedBadge: String = "Camera access granted",
    val setupCameraAllowBtn: String = "Allow Camera & Continue",
    val setupCameraSkipBtn: String = "Later (Connect via IP / Scan)",
    val setupMediaTitle: String = "Auto-Sync AURA Screenshots",
    val setupMediaDesc: String = "Screenshots taken on AURA can automatically sync to your PC clipboard so you can paste them with Ctrl+V.",
    val setupMediaHint: String = "Select \"Allow all\" on the permission dialog so newly captured screenshots are detected automatically.",
    val setupMediaGrantedBadge: String = "Screenshot auto-sync ready",
    val setupMediaAllowBtn: String = "Allow Photo Access",
    val setupDevTitle: String = "Unlock PC KB & Mouse Spatial Cursor + USB Mode (Optional)",
    val setupDevDesc: String = "Enabling Android Developer Options unlocks PC-driven spatial control and wired USB streaming.",
    val setupDevSafeNote: String = "Even without Developer Options (Wi-Fi only), multi-PC screen streaming, hand-tracking control, AURA-paired Bluetooth mouse/keyboard, PC audio, and clipboard/file sharing all work out of the box.",
    val setupDevPerk1: String = "• Use one PC keyboard & mouse to sweep the purple XR spatial cursor across other PCs and external XR apps",
    val setupDevPerk2: String = "• Ultra-low-latency wired USB-C streaming up to 200 Mbps while charging",
    val setupDevPerk3: String = "• Automatic OS/IME keyboard switching while typing from your PC keyboard",
    val setupDevReadyBadge: String = "Developer Options & Debugging active — KB & Mouse + USB unlocked",
    val setupDevUnlockedNeedDebugBadge: String = "Developer Options unlocked — turn on USB Debugging or Wireless Debugging next",
    val setupDevUnlockedSubtitle: String = "Developer Options is now unlocked. Turn on the option matching how you connect (or both):",
    val setupDevSwitchUsbDesc: String = "• USB debugging → For USB-C cable connection (wired streaming + PC KB & Mouse sharing). Stays ON across reboots.",
    val setupDevSwitchWifiDesc: String = "• Wireless debugging → For Wi-Fi connection (wireless PC KB & Mouse sharing).",
    val setupDevWifiAutoOffNote: String = "Note: Android may automatically turn \"Wireless debugging\" back OFF after a reboot or Wi-Fi disconnect. Re-enable it whenever wireless KB & Mouse cannot connect.",
    val setupDevReadyDetailFmt: String = "Active (USB debugging: %1\$s / Wireless debugging: %2\$s)",
    val setupDevOpenDevOptionsBtn: String = "Open Developer Options",
    val setupDevOpenDeviceInfoBtn: String = "Open About Device (Tap Build Number 7×)",
    val setupDevSkipBtn: String = "Continue Without Enabling (Available Anytime in Settings)",
    val setupReadyTitle: String = "Ready to Connect Your PC",
    val setupReadyDescFmt: String = "1. Download and launch Desk2XR Host on your Windows PC\n   %1\$s\n2. Scan the pairing QR code shown on the PC screen.",
    val setupFinishQrBtn: String = "Scan QR Code & Pair",
    val setupFinishHomeBtn: String = "Open Home Screen",
    val openInitialSetupBtn: String = "Open Initial Setup Guide",
    val openInitialSetupSummary: String = "Re-open the 4-step permissions, screenshot sync, and Developer Mode guide",
    val devModeStatusTitle: String = "PC KB & Mouse / USB Mode Status",
    val devModeStatusEnabled: String = "Active — USB wired mode and PC KB & Mouse spatial cursor are enabled",
    val devModeStatusUnlockedNeedDebug: String = "Developer Options unlocked — enable USB Debugging or Wireless Debugging",
    val devModeStatusDisabled: String = "Disabled — tap below to unlock PC KB & Mouse spatial cursor & USB mode (AURA Bluetooth mouse works without this)",
    val devModeNeedUsbTitle: String = "Enable USB Debugging on AURA",
    val devModeNeedUsbMsg: String = "To drive AURA's spatial cursor and keyboard over USB without Bluetooth setup, enable \"USB debugging\" inside Developer Options.",
    val devModeNeedWifiTitle: String = "Enable Wireless Debugging on AURA",
    val devModeNeedWifiMsg: String = "To drive AURA's spatial cursor over Wi-Fi, enable \"Wireless debugging\" inside Developer Options.\nNote: Android may automatically turn Wireless debugging back OFF after a reboot or Wi-Fi disconnect.",
    val wirelessAdbPairTitle: String = "Pair Wireless Debugging (One-Time)",
    val wirelessAdbPairSteps: String = "1. Tap \"Open Developer Options\" -> Wireless debugging -> \"Pair device with pairing code\".\n2. Check that the port is auto-detected below, enter the 6-digit code, and tap Pair & Start.",
    val wirelessAdbOpenDevBtn: String = "Open Developer Options",
    val wirelessAdbPortWait: String = "Waiting to auto-detect pairing port on AURA...",
    val wirelessAdbPortFoundFmt: String = "Auto-detected pairing port: %1\$d",
    val wirelessAdbPortHint: String = "Port",
    val wirelessAdbCodeHint: String = "6-digit pairing code",
    val wirelessAdbPairBtn: String = "Pair & Start",
    val wirelessAdbPairingBusy: String = "Pairing with PC Host...",
    val wirelessAdbPairSuccessToast: String = "Wireless Debugging paired — starting spatial KB & Mouse",
    val wirelessAdbPairInvalidInput: String = "Please enter the port and 6-digit pairing code shown on AURA",
    val wirelessAdbPairFailedFmt: String = "Pairing failed (%1\$s). Please check the code and port and try again.",
    val aspect32x9: String = "32:9 (Super Ultrawide)",
    val appUpdatePlayBannerFmt: String = "AURA app update available on Google Play (Current: v%1\$s)",
    val appUpdateOpenGithubBtn: String = "GitHub Releases",
    val autoNormalizeAudioTitle: String = "Auto-Normalize PC Loudness",
    val autoNormalizeAudioSummary: String = "Automatically boosts quiet PC apps to a comfortable 100% baseline without amplifying silence or clipping",
)

data class AppSettingsStrings(
    val modeQuickNormalBtn: String = "Mode: Normal",
    val modeQuickArOnlyBtn: String = "Mode: AR Only",
    val micQuickOn: String = "Mic: ON",
    val micQuickOff: String = "Mic: OFF",

    val appSettingsTitle: String = "Settings",
    val appSettingsCatDisplay: String = "Display & Streaming",
    val defaultVirtResTitle: String = "Virtual Monitor Default Resolution",
    val streamBitrateTitle: String = "Stream Bitrate",
    val streamCodecTitle: String = "Video Codec",
    val codecAv1: String = "Codec: AV1 8bit",
    val ostEnhanceTitle: String = "OST Optics Shadow Enhancement",
    val ostEnhanceSummary: String = "Lifts dark UI grays for see-through AR optics while keeping pure black transparent",
    val textSharpenTitle: String = "Text Crispness & De-fringe",
    val textSharpenSummary: String = "Applies Lanczos-2 scaling, 4:2:0 ClearType de-fringing, and adaptive text sharpen",
    val grayscaleAaTitle: String = "Grayscale Text AA (Host Session)",
    val grayscaleAaSummary: String = "Temporarily switches Windows font smoothing to grayscale during AR streaming for zero subpixel color fringes (experimental)",
    val gamepadVigemMissingToast: String = "Install ViGEmBus driver on Windows PC to use Bluetooth gamepad passthrough",
    val vigemInstallDialogTitle: String = "Gamepad Driver (ViGEmBus) Not Installed",
    val vigemInstallDialogBody: String = "A Bluetooth gamepad was detected, but the Windows host does not have ViGEmBus (v1.22.0) installed yet. Install the verified official driver on the PC now?",
    val vigemInstallNowBtn: String = "Install on PC",
    val vigemInstallLaunching: String = "Launching ViGEmBus installer on PC (confirm UAC if prompted)...",
    val vigemInstallLaunched: String = "ViGEmBus installer started on PC. Press gamepad buttons again once setup completes.",
    val vigemInstallFailed: String = "Could not launch ViGEmBus installer on PC",
    val activeStreamStatusTitle: String = "Active Stream Telemetry",
    val activeStreamNoneMsg: String = "No monitor window currently open",
    val streamSwitchedToastFmt: String = "Active stream: %1\$s (%2\$d×%3\$d)",
    val appSettingsCatAudioInput: String = "Audio & Input",
    val pcAudioBoostTitle: String = "PC Audio Volume Boost",
    val mutePcWhenPlayingTitle: String = "Mute PC Speakers During Streaming",
    val mutePcWhenPlayingSummary: String = "Silences physical PC speakers while streaming audio to XR",
    val pcKbSettingsTitle: String = "PC Keyboard & Mouse Relay Setup",
    val pcKbSettingsSummary: String = "Configure Desk2XR PC Keyboard IME for forwarding PC keys",
    val appSettingsCatGeneral: String = "Connection & General",
    val languageTitle: String = "Language",
    val connectedPcTitle: String = "PC Host Connection",
    val connectedPcNotConnected: String = "Not connected (tap to scan or add IP)",
    val versionTitle: String = "Version",

    val monitorMasterSwitchTitle: String = "Show Display",
    val monitorCatDisplay: String = "Display",
    val monitorResRowTitle: String = "Resolution & Refresh Rate",
    val monitorDpiRowTitle: String = "Display Scale (DPI)",
    val monitorAspectLockSummary: String = "Keep desktop aspect ratio when resizing the spatial window",
    val monitorCatInput: String = "Input & Control",
    val monitorTouchEnableTitle: String = "Allow Screen Input",
    val monitorTouchEnableSummary: String = "When off, this display is view-only and blocks input to PC",
    val monitorInputModeTitle: String = "Pointer Input Mode",
    val monitorInputModeTouchLabel: String = "Touch",
    val monitorInputModeMouseLabel: String = "Mouse",
    val monitorRightClickTitle: String = "Arm Next Tap as Right-Click",
    val monitorRightClickSummary: String = "Converts the next single tap in Mouse mode to a right-click",
    val monitorSoftKbSummary: String = "Show Android soft keyboard for typing into this monitor",
    val monitorQuickDeckTitle: String = "Show Quick Deck Toolbar",
    val monitorQuickDeckSummary: String = "Docks modifier keys, scroll, and shortcuts below the screen for pinch control",
    val quickDeckRightClickBtn: String = "R-Click",
    val quickDeckCopyBtn: String = "Copy",
    val quickDeckPasteBtn: String = "Paste",
    val quickDeckUndoBtn: String = "Undo",
    val quickDeckSnipBtn: String = "Snip",
    val quickDeckHiddenToast: String = "Quick Deck hidden (re-enable anytime in monitor settings)",
    val monitorCatTools: String = "Windows & Tools",
    val monitorFitWindowsSummary: String = "Move oversized windows inside this monitor's bounds",
    val monitorNativeSizeSummary: String = "Resize this spatial window to pixel-exact 1:1 scale",
    val monitorClipboardSummary: String = "Send or fetch clipboard text between AURA and PC",
    val monitorResyncSummary: String = "Request a fresh keyframe from the PC encoder",
    val monitorCatManage: String = "Virtual Monitor",
    val deleteVirtualSummary: String = "Detach and remove this virtual monitor from Windows",

    val appSettingsCatConnection: String = "PC Connection",
    val appSettingsCatAbout: String = "Language & About",
    val appSettingsSecStreaming: String = "Streaming Quality",
    val appSettingsSecVirtual: String = "Virtual Monitors",
    val appSettingsSecAudio: String = "PC Audio",
    val appSettingsSecKeyboard: String = "Keyboard & Mouse Relay",
    val appSettingsSecPcs: String = "Available & Saved PCs",
    val appSettingsSecConnActions: String = "Connection Actions",
    val appSettingsSecAbout: String = "About Desk2XR",
    val qrPairMenuBtn: String = "Pair via QR Code",
    val qrPairMenuSummary: String = "Scan the pairing QR code shown on Desk2XR Host",
    val rescanPcsSummary: String = "Search local network and USB connections for PCs",
    val manualIpSummary: String = "Connect directly by IPv4 or Tailscale IP address",
    val imeStatusEnabled: String = "Status: Desk2XR PC Keyboard is enabled",
    val imeStatusDisabled: String = "Status: Not enabled yet — open Android Keyboard Settings first",
    val imeOpenAndroidSettingsSummary: String = "Enable \"Desk2XR PC Keyboard\" in system input settings",
    val imePickMethodBtn: String = "Select Active Input Method (IME)",
    val imePickMethodSummary: String = "Open the system keyboard switcher",
    val monitorSecDisplayConfig: String = "Resolution & Sizing",
    val monitorSecPointer: String = "Touch & Pointer",
    val monitorSecKeyboard: String = "Keyboard",
    val monitorSecUtilities: String = "Window & Stream Utilities",

    val defaultVirtSettingsTitle: String = "Virtual Monitor Default Settings",
    val defaultVirtPresetSubtitle: String = "Initial settings for newly added virtual monitors",
    val defaultVirtPresetDesc: String = "Applied whenever you add a virtual monitor or switch to AR-Only mode.",
    val monitorResTierRowTitle: String = "Resolution",
    val monitorAspectRatioRowTitle: String = "Aspect Ratio",
    val monitorPortraitTitle: String = "Portrait Orientation",
    val monitorPortraitSummaryFmt: String = "Swap width and height for vertical layout (Current: %1\$d × %2\$d)",
    val monitorRefreshRateRowTitle: String = "Refresh Rate",
    val hz72Recommended: String = "72 Hz (Recommended for AURA)",
    val resTier720p: String = "720p (Light)",
    val resTier900p: String = "900p (Balanced)",
    val resTier1080p: String = "1080p (Standard FHD)",
    val resTier1440p: String = "1440p (High-Res WQHD)",
    val resTier2160p: String = "2160p (Ultra-Crisp 4K)",
    val aspect16x9: String = "16:9 (Standard Wide)",
    val aspect16x10: String = "16:10 (Tall Wide)",
    val aspect4x3: String = "4:3",
    val aspect21x9: String = "21:9 (Ultrawide)",
    val portraitShortBadge: String = "Portrait",
    val aspectLockShortOn: String = "Aspect Lock",
    val aspectLockShortOff: String = "Auto Aspect",

    val appSettingsCatFeedback: String = "Feedback",
    val appSettingsCatFeedbackSummary: String = "Feature requests & bug reports",
    val feedbackIntroDesc: String = "Help us improve Desk2XR by sharing feature ideas, bug reports, or impressions. Opening the form automatically pre-fills your app version and device info in a language matching your settings.",
    val feedbackSecSend: String = "Send Feedback",
    val feedbackOpenFormBtn: String = "Open Feedback Form",
    val feedbackOpenFormSummary: String = "Opens Google Form in browser with version & device info pre-filled",
    val feedbackGithubIssuesBtn: String = "Report on GitHub Issues",
    val feedbackGithubIssuesSummary: String = "Track or submit public bug reports and feature discussions on GitHub",
    val feedbackSecTypes: String = "Feedback Categories",
    val feedbackTypeFeature: String = "Feature Requests",
    val feedbackTypeFeatureDesc: String = "Ideas for new features, workflow improvements, or display options",
    val feedbackTypeBug: String = "Bug Reports",
    val feedbackTypeBugDesc: String = "Connection issues, visual glitches, input problems, and steps to reproduce",
    val feedbackTypeOther: String = "Impressions & Other",
    val feedbackTypeOtherDesc: String = "Usability thoughts, questions, or general impressions",
    val feedbackSecDiag: String = "Auto-Filled Diagnostic Info",
    val feedbackDeviceInfoTitle: String = "Device & Environment",
    val feedbackCopyDiagBtn: String = "Copy Diagnostic Info",
    val feedbackCopyDiagSummary: String = "Copy version and device summary for pasting into GitHub Issues, etc.",
    val feedbackDiagCopiedToast: String = "Diagnostic info copied to clipboard",
    val headsetLowVolumeToastFmt: String = "Headset media volume is very low (%1\$d/%2\$d) — turn up AURA volume to hear PC audio",
    val hostUpdateBannerFmt: String = "PC Host update available: v%1\$s (Current: v%2\$s)",
    val hostUpdateNowBtn: String = "Update PC",
    val hostUpdateDownloadingFmt: String = "Updating PC Host: downloading v%1\$s (%2\$d%%)...",
    val hostUpdateInstallingMsg: String = "Installing update on PC (click Yes on UAC if prompted)...",
    val hostUpdateDoneToastFmt: String = "PC Host updated to v%1\$s",
    val hostUpdateCheckRowTitle: String = "Check PC Host Updates",
    val hostUpdateCheckRowSummaryFmt: String = "Connected PC Host: %1\$s (tap to check for updates)",
    val hostUpdateUpToDateToastFmt: String = "PC Host is up to date (%1\$s)",
    val hostUpdateFailedFmt: String = "PC Host update failed: %1\$s",
    val hostManualUpdateBannerFmt: String = "Full installer update required on PC: v%1\$s (Current: v%2\$s)",
    val hostOpenOnPcBtn: String = "Open on PC",
    val hostSetupArm64Banner: String = "x64 Host is running in emulation on ARM64 Windows. Install the ARM64 Host build.",
    val hostSetupInstallArm64Btn: String = "Install ARM64",
    val hostSetupVddMissingBanner: String = "Virtual Display Driver (MttVDD) is missing on this PC (Virtual / AR Only unavailable).",
    val hostSetupVddOutdatedBannerFmt: String = "Virtual Display Driver update recommended: v%1\$s (Current: v%2\$s)",
    val hostSetupInstallVddBtn: String = "Install on PC",
    val hostSetupSysServiceBanner: String = "Desk2XR system service does not match the running host (UAC / lock screen control may fail).",
    val hostSetupRepairServiceBtn: String = "Repair on PC",
    val hostSetupAdbMissingBanner: String = "Bundled ADB was not found on PC (USB wired / KB & Mouse bridge unavailable).",
    val hostSetupActionStartedToast: String = "Setup window opened on PC. Complete any UAC or installer prompts there.",
    val hostSetupActionFailedFmt: String = "PC setup action failed: %1\$s",
    val appUpdateBannerFmt: String = "AURA app update available: v%1\$s (Current: v%2\$s)",
    val appUpdateOpenPlayBtn: String = "Google Play",
    val appSettingsSecHostProfile: String = "Per-PC Monitor Setup Memory",
    val autoRestoreProfileTitle: String = "Auto-Restore Monitor Setup on Connect",
    val autoRestoreProfileSavedFmt: String = "Saved: %1\$s • %2\$d virtual monitor(s)%3\$s",
    val autoRestoreProfileNone: String = "No saved setup yet — automatically saved when you change mode, virtual monitors, or layout",
    val saveCurrentProfileNowBtn: String = "Save Current Monitor Setup",
    val saveCurrentProfileNowSummary: String = "Remember current display mode, virtual monitor resolutions, and layout for this PC",
    val profileSavedToastFmt: String = "Saved monitor setup for %1\$s",
    val restoreSavedProfileNowBtn: String = "Apply Saved Setup Now",
    val restoringSavedProfileFmt: String = "Restoring saved monitor setup for %1\$s...",
    val clearSavedProfileBtn: String = "Reset Saved Setup for This PC",
    val profileClearedToastFmt: String = "Cleared saved monitor setup for %1\$s",
    val pcAudioOtherHostFmt: String = "PC Audio: %1\$s",
    val pcMicOtherHostFmt: String = "Mic -> %1\$s",
    val pcKbOtherHostFmt: String = "PC Input->XR: %1\$s",
    val switchRelayHostTitleFmt: String = "PC Input -> XR Active on %1\$s",
    val switchRelayToThisPcFmt: String = "Switch Input Source to %1\$s",
    val stopRelayBtn: String = "Stop PC Input -> XR",
    val switchAudioHostTitleFmt: String = "PC Audio Active on %1\$s",
    val switchAudioToThisPcFmt: String = "Switch Audio to %1\$s",
    val stopAudioBtn: String = "Turn Off PC Audio",
    val pcPickerScanningStatus: String = "Scanning local network...",
    val pcPickerScanDoneFmt: String = "Online: %1\$d  •  Saved: %2\$d",
    val pcSecActive: String = "CURRENTLY CONNECTED / OPEN",
    val pcSecPaired: String = "PAIRED PCS",
    val pcSecNearbyUnpaired: String = "NEARBY NEW PCS (UNPAIRED)",
    val pcStatusCurrentTargetFmt: String = "Active Target  •  %1\$s",
    val pcStatusWindowsOpenFmt: String = "%1\$d screen(s) open",
    val pcStatusOnlineReadyFmt: String = "Online (%1\$s)  •  Tap to switch",
    val pcStatusOfflineSavedFmt: String = "Offline  •  Last IP: %1\$s (Tap to retry)",
    val pcStatusUnpairedTapFmt: String = "Unpaired (%1\$s)  •  Tap to pair with PIN",
    val pcForgetConfirmTitleFmt: String = "Remove saved PC \"%1\$s\"?",
    val pcForgetConfirmMsg: String = "Pairing info and saved IP history for this PC will be removed from this headset.",
    val pcForgetBtn: String = "Remove",
    val pcRemovedToastFmt: String = "Removed %1\$s",
    val invalidIpFormatToast: String = "Please enter a valid IPv4 address or hostname",
    val noOnlinePcTab: String = "No Online PC",
    val tabUnpairedSuffix: String = "Unpaired",
    val pcPickerOnlineOnlyFmt: String = "Online PCs: %1\$d",
    val vddRequiredForModeToast: String = "Virtual Display Driver (VDD) is not active on this PC — AR-Only mode and virtual monitors are unavailable (physical monitors only)",
    val vddArm64UnsupportedToast: String = "Virtual monitors are currently unavailable on Windows 11 ARM64 due to OS WHQL driver signing rules (App Windows & Dim PC Screen work).",
    val arOnlyFallbackDimDialogTitle: String = "Virtual Display Unavailable on This PC",
    val arOnlyFallbackDimArm64Body: String = "Windows 11 ARM64 currently rejects the virtual display driver due to strict WHQL driver signing enforcement.\n\nTo turn off the PC's built-in screen while working in XR, use \"Dim PC Screen\" instead (no virtual display driver required).",
    val arOnlyFallbackDimX64Body: String = "AR-Only mode requires the Virtual Display Driver (MttVDD) on your PC.\n\nYou can install MttVDD on the PC, or use \"Dim PC Screen\" right now to black out the PC's physical screen without a virtual display.",
    val arOnlyFallbackEnableDimBtn: String = "Turn On Dim PC Screen",
    val streamFallbackH264Msg: String = "Retrying with H.264 compatibility mode...",
    val streamHostErrorFmt: String = "PC capture/encoder error (%1\$s) — retrying...",
    val streamCaptureBlockedMsg: String = "Cannot capture PC screen — PC may be on Lock Screen, in display sleep, or monitor powered off",
    val pcKbShareShortBtn: String = "KB & Mouse",
    val pcKbOtherShortFmt: String = "Input: %1\$s",
    val sidebarAddVirtBtn: String = "+ Virtual",
    val sidebarOpenAllBtn: String = "Open All",
    val sidebarCloseAllBtn: String = "Close All",
    val copiedToAuraImageLabel: String = "Image copied to AURA",
    val sharedToPcClipboardToast: String = "Copied to clipboard & synced to PC",
    val appSettingsSecClipboard: String = "Clipboard & Screenshot Sync",
    val xrScreenshotSyncTitle: String = "Auto-Sync AURA Screenshots",
    val xrScreenshotSyncSummaryOn: String = "Automatically copies new AURA screenshots to AURA & connected PCs",
    val xrScreenshotSyncSummaryNeedPerm: String = "Tap to grant \"Allow all\" photo access for zero-touch screenshot sync",
    val xrScreenshotPermDialogTitle: String = "Auto-Sync AURA Screenshots to PC",
    val xrScreenshotPermDialogMsg: String = "To automatically copy screenshots taken on AURA directly to your PC's clipboard with zero extra taps, allow photo access and choose \"Allow all\" on the next screen.",
    val xrScreenshotPermAllowBtn: String = "Allow Access",
    val xrScreenshotPermLaterBtn: String = "Later",
    val xrScreenshotPermNeedAllowAllToast: String = "Please select \"Allow all\" so new screenshots can be detected automatically",
    val autoSyncedScreenshotToast: String = "Screenshot synced to clipboard",
    val multiPcColorBorderTitle: String = "Color-Code Monitors Across Multiple PCs",
    val multiPcColorBorderSummary: String = "Assigns each paired PC a unique border color, shown only while monitors from 2 or more PCs are open at once",
    val sidebarBlackoutOffBtn: String = "Dim PC Screen",
    val sidebarBlackoutOnBtn: String = "PC Screen: OFF",
    val sidebarPresetsBtn: String = "Presets",
    val blackoutActiveStatusFmt: String = "Physical monitor dimmed (%1\$s) — visible inside XR only (Ctrl+Alt+Shift+B to restore)",
    val blackoutUnsupportedFmt: String = "Physical screen dimming unavailable: %1\$s",
    val presetsDialogTitle: String = "AR Layout Presets (Shared Across PCs)",
    val presetsDialogHint: String = "Tap a card to launch in AR-Only mode  •  Long-press a card to delete",
    val presetsSaveCurrentArBtn: String = "+ Save Current AR Layout",
    val presetsSaveNeedArBtn: String = "Switch to AR-Only Mode to Save Layout",
    val presetsSaveNeedArToast: String = "Switch to AR-Only mode and arrange virtual monitors first to save a preset",
    val presetsEmptyArMsg: String = "No saved AR layout cards yet.\nSwitch to AR-Only mode, arrange your virtual monitors, and tap \"+ Save Current AR Layout\" — usable across all your PCs in one tap.",
    val presetsSavedCardToast: String = "Saved current AR layout card",
    val presetsAppliedCardToast: String = "Applied AR layout preset",
    val presetsDeletedCardToast: String = "Deleted layout preset",
    val presetsDeleteCenterBtn: String = "Delete",
    val qrScanPopupBtn: String = "Scan QR Code",
    val setupExtra: SetupWizardStrings = SetupWizardStrings(),
)

data class AppStrings(
    val tapToDisplay: String = "Tap to display",
    val loadingDisplays: String = "Loading display layout...",
    val legendPhysical: String = "Physical",
    val legendVirtual: String = "Virtual",
    val legendHint: String = "Drag to rearrange • Thick = Active (Long-press / Gear: settings)",

    val appSubtitle: String = "  Android XR Multi-Window PC Streaming",
    val langBtnLabel: String = "Lang",
    val selectLanguageTitle: String = "Language",
    val langAutoSystem: String = "Auto (System default)",

    val pcSearchingBtn: String = "PC: Searching...",
    val pcSelectPromptBtn: String = "PC: Tap to select PC  ▾",
    val pcConnectedFmt: String = "PC: %1\$s  •  Connected (%2\$s)  ▾",
    val pcDisconnectedFmt: String = "PC: %1\$s  •  Disconnected (%2\$s)  ▾",
    val qrPairBtn: String = "QR Pair",
    val switchPcBtn: String = "Switch PC",
    val reloadBtn: String = "Reload",

    val onboardingTitle: String = "First-Time PC Setup",
    val onboardingStepsFmt: String = "1. Download and launch Desk2XR Host on your Windows PC\n   Download page: %1\$s\n2. A pairing QR code will appear on the PC screen\n3. Tap the button below to scan the QR code with AURA's camera",
    val copyUrlBtn: String = "Copy URL",
    val urlCopiedToast: String = "PC Host download URL copied",
    val openPageBtn: String = "Open Download Page",
    val browserOpenFailedToast: String = "Could not open browser. Copy the URL and open it on your PC",
    val scanQrCtaBtn: String = "Scan QR Code with Camera to Pair",
    val autoDiscoverIpBtn: String = "Auto Scan / IP",

    val modeNormalBtn: String = "Display: Physical + Virtual (Normal)",
    val modeArOnlyBtn: String = "Display: AR Only (Physical Off)",
    val addVirtualMonitorBtn: String = "Add Virtual Monitor",
    val addingVirtualMonitor: String = "Adding virtual monitor...",
    val addVirtualMonitorErrorFmt: String = "Add virtual monitor error: %1\$s",
    val maxVirtualMonitorsToast: String = "Up to 4 virtual monitors can be added",
    val virtScreensLabel: String = "  Virtual:",
    val monitorCountUnitFmt: String = "%1\$d",
    val virtCountZero: String = "0 (No virtual displays)",
    val virtCountDialogTitle: String = "Virtual Display Count",
    val expandAllMonitorsBtn: String = "Open All Monitors",
    val closeAllMonitorsBtn: String = "Close All Monitors",
    val connectHostFirstToast: String = "Connect to a host first to fetch monitor list",

    val pcAudioOn: String = "PC Audio: AURA ON",
    val pcAudioOff: String = "PC Audio: OFF",
    val boostStandard: String = "Vol: Standard",
    val boostPlusFmt: String = "Vol: +%1\$ddB",
    val mutePcOn: String = "Mute PC: ON",
    val mutePcOff: String = "Mute PC: OFF",
    val auraMicOn: String = "AURA Mic: PC ON",
    val auraMicOff: String = "AURA Mic: OFF",
    val bitrateFmt: String = "Quality: %1\$d Mbps",
    val bitrateUsbFmt: String = "Quality: %1\$d Mbps (USB)",
    val codecHevc10: String = "Codec: HEVC 10bit",
    val codecHevc8: String = "Codec: HEVC 8bit",
    val codecH264: String = "Codec: H264",

    val viaUsbAdb: String = "USB Wired (ADB)",
    val viaUsbLan: String = "USB Wired (LAN)",
    val viaLanScan: String = "LAN Scan",

    val searchingHosts: String = "Searching for PC hosts...",
    val notConnectedHint: String = "Not connected — Launch Desk2XR Host on PC and tap \"Scan QR Code with Camera to Pair\"",
    val unpairedSingleFmt: String = "Unpaired PC (%1\$s) found — Scan its QR code with the camera to pair",
    val unpairedMultiFmt: String = "%1\$d PCs found — Scan the QR code on the PC you want to pair",
    val connectingToFmt: String = "Connecting to %1\$s...",
    val modeShortArOnly: String = "AR Only",
    val modeShortNormal: String = "Normal",
    val connectedSummaryFmt: String = "Connected (%1\$s | %2\$s | %3\$s) | %4\$d monitors / %5\$d windows",
    val connectErrorFmt: String = "Connection error (%1\$s): %2\$s",
    val rescanningPcs: String = "Rescanning for PCs...",
    val switchedToUsbFmt: String = "Auto-switched to USB wired (%1\$s | %2\$s)",
    val switchedRouteFmt: String = "Switched connection route (%1\$s | %2\$s)",
    val switchingToArOnly: String = "Switching to AR-only mode (turning off physical monitors, preparing virtual displays)...",
    val restoringNormalMode: String = "Restoring normal mode (re-enabling physical monitors)...",
    val arOnlyRunningFmt: String = "AR-only mode active (%1\$s) | %2\$d virtual (auto-restores after 15s idle or Ctrl+Alt+Shift+R)",
    val normalModeRunningFmt: String = "Normal mode active (%1\$s) | %2\$d physical + %3\$d virtual",
    val modeSwitchErrorFmt: String = "Mode switch error: %1\$s",
    val changingVirtCountFmt: String = "Changing virtual monitor count to %1\$d...",
    val virtCountErrorFmt: String = "Virtual monitor count error: %1\$s",
    val updatingLayout: String = "Updating PC monitor layout...",
    val layoutUpdatedToast: String = "PC monitor layout updated",
    val layoutUpdateErrorFmt: String = "Monitor layout error: %1\$s",

    val badgeConnectedFmt: String = "Connected • %1\$s",
    val badgePairedFmt: String = "Paired • %1\$s",
    val badgeUnpairedFmt: String = "Unpaired • %1\$s",
    val badgeSavedProbe: String = "Saved • Probe",
    val tryingConnectFmt: String = "Trying to connect to %1\$s...",
    val connectFailedFmt: String = "Could not connect to %1\$s",
    val selectPcTitle: String = "Select PC Host",
    val rescanBtn: String = "Rescan",
    val manualIpBtn: String = "Add IP...",
    val closeBtn: String = "Close",
    val noHostFoundMsg: String = "No Desk2XR Host found on the local network.\nLaunch the host on your PC or use \"Add IP...\".",
    val manualIpHint: String = "e.g. 192.168.x.x or Tailscale IP",
    val manualIpTitle: String = "Add PC by IP Address",
    val manualIpMsg: String = "Enter the IP address of a PC on another subnet or Tailscale.",
    val connectBtn: String = "Connect",
    val cancelBtn: String = "Cancel",
    val checkingIpFmt: String = "Checking %1\$s...",
    val noResponseFromIpFmt: String = "No response from %1\$s",
    val pinHint: String = "6-digit host PIN code",
    val pairWithPcTitleFmt: String = "Pair with PC (%1\$s)",
    val pairPinMsg: String = "Enter the 6-digit PIN shown on Desk2XR Host.\n(Once paired, future connections are automatic)",
    val pairBtn: String = "Pair",
    val pairedToastFmt: String = "Paired and connected to %1\$s",
    val pairFailedFmt: String = "Pairing failed: %1\$s",
    val micPermDeniedToast: String = "Microphone permission was denied",
    val camPermRequiredToast: String = "Camera permission is required to scan QR codes",
    val connectingFromQrFmt: String = "Connecting to %1\$s from QR code...",
    val qrIpUnreachableMsg: String = "Could not reach IP in QR code (check same Wi-Fi or USB connection)",
    val pairedInstallVddToast: String = "Paired (Install VDD on PC if you want virtual displays)",
    val qrPairFailedFmt: String = "QR pairing failed: %1\$s",

    val qrDialogTitle: String = "Scan QR Code to Pair",
    val qrAlignHint: String = "Align the QR code on your PC screen inside the frame",
    val qrWrongCodeHint: String = "Non-Desk2XR QR detected. Point at the QR on your PC screen",
    val camServiceUnavailable: String = "Camera service unavailable",
    val noCameraAvailable: String = "No usable camera found",
    val camPreviewErrorFmt: String = "Camera preview start error: %1\$s",
    val camSessionFailed: String = "Failed to configure camera session",
    val camStartErrorFmt: String = "Camera start error: %1\$s",
    val camErrorFmt: String = "Camera error (%1\$d)",
    val camLaunchErrorFmt: String = "Camera launch error: %1\$s",

    val gearStarting: String = "Starting",
    val displayOnClose: String = "Display: ON (Close)",
    val displayOffOpen: String = "Display: OFF (Open)",
    val resolutionBtnFmt: String = "Resolution: %1\$dx%2\$d@%3\$dHz ▾",
    val scaleDpiBtnFmt: String = "Scale (DPI): %1\$d%% ▾",
    val fitOverflowWindowsBtn: String = "Fit Overflowing Windows",
    val aspectLockOn: String = "Aspect Lock: ON",
    val aspectLockOff: String = "Aspect Lock: OFF",
    val inputModeTouch: String = "Input Mode: Touch",
    val inputModeMouse: String = "Input Mode: Mouse",
    val screenCtrlOn: String = "Input Control: ON",
    val screenCtrlOff: String = "Input Control: OFF (View Only)",
    val rightClickArmed: String = "Right-Click: Armed",
    val rightClickArm: String = "Arm Right-Click",
    val native1To1Size: String = "Native 1:1 Size",
    val softKbBtn: String = "Soft KB",
    val clipboardBtn: String = "Clipboard",
    val resyncBtn: String = "Resync",
    val deleteVirtualMonitorBtn: String = "Remove Virtual Monitor",
    val deletingVirtualMonitorFmt: String = "Removing %1\$s...",
    val deleteVirtualMonitorErrorFmt: String = "Remove virtual monitor error: %1\$s",
    val cannotDeleteLastArOnlyToast: String = "Cannot remove the last virtual monitor in AR-only mode",
    val turnDisplayOnFirstToast: String = "Please turn this monitor ON first",

    val resChangeTitleFmt: String = "Virtual Display Resolution (%1\$s)",
    val resPresetOpt16x10: String = "1600 x 1000 @ 72Hz / 100% (AURA Optimal 16:10 Crisp)",
    val resPresetOpt16x9: String = "1600 x 900 @ 72Hz / 100% (AURA Optimal 16:9 Crisp)",
    val resPresetMultiLight: String = "1280 x 800 @ 72Hz / 100% (AURA Multi-Window Light)",
    val resPresetHiDpi: String = "2560 x 1600 @ 72Hz / 200% (AURA HiDPI 4:4:4)",
    val resPresetNative16x10: String = "1920 x 1200 @ 72Hz / 100% (AURA Native 16:10)",
    val resPresetWQHDGame: String = "2560 x 1440 @ 72Hz / 100% (WQHD 72fps 1:1 / Gaming)",
    val changingResFmt: String = "Changing %1\$s to %2\$dx%3\$d@%4\$dHz...",
    val resChangeErrorFmt: String = "Resolution error: %1\$s",
    val dpiDialogTitleFmt: String = "Display Scale / DPI (%1\$s)",
    val dpi100Game: String = "100% (1:1 / Gaming)",
    val dpi200Crisp: String = "200% (HiDPI Crisp)",
    val changingDpiFmt: String = "Changing %1\$s scale to %2\$d%%...",
    val dpiChangeErrorFmt: String = "DPI change error: %1\$s",
    val fittedWindowsWithNamesFmt: String = "%1\$s: Fitted %2\$d windows (%3\$s)",
    val fittedWindowsFmt: String = "%1\$s: Fitted %2\$d windows",
    val noOverflowWindowsFmt: String = "%1\$s: No overflowing windows",
    val fitWindowErrorFmt: String = "Window fit error: %1\$s",

    val connectPcFirstToast: String = "Connect to a PC first",
    val clipboardTitle: String = "Two-Way Clipboard Sync",
    val clipAuraToPc: String = "Paste AURA -> PC (Ctrl+V)",
    val clipPcToAura: String = "Copy PC -> AURA",
    val auraClipEmptyToast: String = "AURA clipboard is empty",
    val pastedToPcToast: String = "Pasted to PC",
    val sendToPcFailedToast: String = "Failed to send to PC",
    val fetchFromPcFailedToast: String = "Failed to fetch from PC",
    val copiedToAuraFmt: String = "Copied to AURA (%1\$d chars)",

    val appWindowsToggleFmt: String = "App Windows (%1\$d) %2\$s",
    val settingsBtn: String = "Settings",
    val showingOnBtn: String = "Active ON",
    val showingOffBtn: String = "Closed OFF",
    val winSettingsTitleFmt: String = "%1\$s Settings",
    val inputModeSwitchFmt: String = "Switch Input Mode (Current: %1\$s)",
    val videoResyncItem: String = "Resync Video",

    val streamConnecting: String = "Connecting...",
    val streamSwitchingRoute: String = "Switching route...",
    val streamConnFailedRetry: String = "Connection failed (retrying...)",
    val streamDisconnectedRetry: String = "Disconnected — reconnecting...",
    val streamReconnecting: String = "Reconnecting...",
    val streamHostUnresponsiveFmt: String = "Host unresponsive — waiting for USB/Wi-Fi... (%1\$d)",

    val pcKbOffBtn: String = "PC Input -> XR: OFF",
    val pcKbOnBtn: String = "PC Key -> XR: ON",
    val pcKbMouseOnBtn: String = "PC Mouse+Key -> XR: ON",
    val pcKbSetupTitle: String = "Use PC Mouse & Keyboard in XR",
    val pcKbSetupMsg: String = "To control XR apps with your PC mouse and physical keyboard (with Windows IME conversion), enable \"Desk2XR PC Keyboard\" once in Android Keyboard Settings and select it.\nYou can return to your usual keyboard and hand tracking in one tap when done.",
    val pcKbOpenSettingsBtn: String = "Open Keyboard Settings",
    val pcKbClipOnlyBtn: String = "Mouse + Clipboard Relay",
    val pcKbSelectPickerToast: String = "Select \"Desk2XR PC Keyboard\" from the list",
    val pcKbStartedToast: String = "PC Mouse & Keyboard -> XR enabled (Ctrl+Alt+K on PC to stop)",
    val pcKbStoppedToast: String = "PC Input -> XR stopped",
    val imeBarActiveLabel: String = "PC Keyboard -> XR Active",
    val imeBarInactiveLabel: String = "PC Keyboard Relay: OFF",
    val imeBarTurnOnBtn: String = "Turn ON",
    val imeBarPasteBtn: String = "Paste",
    val imeBarEnterBtn: String = "Enter",
    val imeBarSwitchBackBtn: String = "Stop & Usual KB",
    val settingsExtra: AppSettingsStrings = AppSettingsStrings(),
) {
    val modeQuickNormalBtn: String get() = settingsExtra.modeQuickNormalBtn
    val modeQuickArOnlyBtn: String get() = settingsExtra.modeQuickArOnlyBtn
    val micQuickOn: String get() = settingsExtra.micQuickOn
    val micQuickOff: String get() = settingsExtra.micQuickOff
    val appSettingsTitle: String get() = settingsExtra.appSettingsTitle
    val appSettingsCatDisplay: String get() = settingsExtra.appSettingsCatDisplay
    val defaultVirtResTitle: String get() = settingsExtra.defaultVirtResTitle
    val streamBitrateTitle: String get() = settingsExtra.streamBitrateTitle
    val streamCodecTitle: String get() = settingsExtra.streamCodecTitle
    val codecAv1: String get() = settingsExtra.codecAv1
    val ostEnhanceTitle: String get() = settingsExtra.ostEnhanceTitle
    val ostEnhanceSummary: String get() = settingsExtra.ostEnhanceSummary
    val textSharpenTitle: String get() = settingsExtra.textSharpenTitle
    val textSharpenSummary: String get() = settingsExtra.textSharpenSummary
    val grayscaleAaTitle: String get() = settingsExtra.grayscaleAaTitle
    val grayscaleAaSummary: String get() = settingsExtra.grayscaleAaSummary
    val gamepadVigemMissingToast: String get() = settingsExtra.gamepadVigemMissingToast
    val vigemInstallDialogTitle: String get() = settingsExtra.vigemInstallDialogTitle
    val vigemInstallDialogBody: String get() = settingsExtra.vigemInstallDialogBody
    val vigemInstallNowBtn: String get() = settingsExtra.vigemInstallNowBtn
    val vigemInstallLaunching: String get() = settingsExtra.vigemInstallLaunching
    val vigemInstallLaunched: String get() = settingsExtra.vigemInstallLaunched
    val vigemInstallFailed: String get() = settingsExtra.vigemInstallFailed
    val activeStreamStatusTitle: String get() = settingsExtra.activeStreamStatusTitle
    val activeStreamNoneMsg: String get() = settingsExtra.activeStreamNoneMsg
    val streamSwitchedToastFmt: String get() = settingsExtra.streamSwitchedToastFmt
    val appSettingsCatAudioInput: String get() = settingsExtra.appSettingsCatAudioInput
    val pcAudioBoostTitle: String get() = settingsExtra.pcAudioBoostTitle
    val mutePcWhenPlayingTitle: String get() = settingsExtra.mutePcWhenPlayingTitle
    val mutePcWhenPlayingSummary: String get() = settingsExtra.mutePcWhenPlayingSummary
    val pcKbSettingsTitle: String get() = settingsExtra.pcKbSettingsTitle
    val pcKbSettingsSummary: String get() = settingsExtra.pcKbSettingsSummary
    val appSettingsCatGeneral: String get() = settingsExtra.appSettingsCatGeneral
    val languageTitle: String get() = settingsExtra.languageTitle
    val connectedPcTitle: String get() = settingsExtra.connectedPcTitle
    val connectedPcNotConnected: String get() = settingsExtra.connectedPcNotConnected
    val versionTitle: String get() = settingsExtra.versionTitle
    val monitorMasterSwitchTitle: String get() = settingsExtra.monitorMasterSwitchTitle
    val monitorCatDisplay: String get() = settingsExtra.monitorCatDisplay
    val monitorResRowTitle: String get() = settingsExtra.monitorResRowTitle
    val monitorDpiRowTitle: String get() = settingsExtra.monitorDpiRowTitle
    val monitorAspectLockSummary: String get() = settingsExtra.monitorAspectLockSummary
    val monitorCatInput: String get() = settingsExtra.monitorCatInput
    val monitorTouchEnableTitle: String get() = settingsExtra.monitorTouchEnableTitle
    val monitorTouchEnableSummary: String get() = settingsExtra.monitorTouchEnableSummary
    val monitorInputModeTitle: String get() = settingsExtra.monitorInputModeTitle
    val monitorInputModeTouchLabel: String get() = settingsExtra.monitorInputModeTouchLabel
    val monitorInputModeMouseLabel: String get() = settingsExtra.monitorInputModeMouseLabel
    val monitorRightClickTitle: String get() = settingsExtra.monitorRightClickTitle
    val monitorRightClickSummary: String get() = settingsExtra.monitorRightClickSummary
    val monitorSoftKbSummary: String get() = settingsExtra.monitorSoftKbSummary
    val monitorQuickDeckTitle: String get() = settingsExtra.monitorQuickDeckTitle
    val monitorQuickDeckSummary: String get() = settingsExtra.monitorQuickDeckSummary
    val quickDeckRightClickBtn: String get() = settingsExtra.quickDeckRightClickBtn
    val quickDeckCopyBtn: String get() = settingsExtra.quickDeckCopyBtn
    val quickDeckPasteBtn: String get() = settingsExtra.quickDeckPasteBtn
    val quickDeckUndoBtn: String get() = settingsExtra.quickDeckUndoBtn
    val quickDeckSnipBtn: String get() = settingsExtra.quickDeckSnipBtn
    val quickDeckHiddenToast: String get() = settingsExtra.quickDeckHiddenToast
    val monitorCatTools: String get() = settingsExtra.monitorCatTools
    val monitorFitWindowsSummary: String get() = settingsExtra.monitorFitWindowsSummary
    val monitorNativeSizeSummary: String get() = settingsExtra.monitorNativeSizeSummary
    val monitorClipboardSummary: String get() = settingsExtra.monitorClipboardSummary
    val monitorResyncSummary: String get() = settingsExtra.monitorResyncSummary
    val monitorCatManage: String get() = settingsExtra.monitorCatManage
    val deleteVirtualSummary: String get() = settingsExtra.deleteVirtualSummary
    val appSettingsCatConnection: String get() = settingsExtra.appSettingsCatConnection
    val appSettingsCatAbout: String get() = settingsExtra.appSettingsCatAbout
    val appSettingsSecStreaming: String get() = settingsExtra.appSettingsSecStreaming
    val appSettingsSecVirtual: String get() = settingsExtra.appSettingsSecVirtual
    val appSettingsSecAudio: String get() = settingsExtra.appSettingsSecAudio
    val appSettingsSecKeyboard: String get() = settingsExtra.appSettingsSecKeyboard
    val appSettingsSecPcs: String get() = settingsExtra.appSettingsSecPcs
    val appSettingsSecConnActions: String get() = settingsExtra.appSettingsSecConnActions
    val appSettingsSecAbout: String get() = settingsExtra.appSettingsSecAbout
    val qrPairMenuBtn: String get() = settingsExtra.qrPairMenuBtn
    val qrPairMenuSummary: String get() = settingsExtra.qrPairMenuSummary
    val rescanPcsSummary: String get() = settingsExtra.rescanPcsSummary
    val manualIpSummary: String get() = settingsExtra.manualIpSummary
    val imeStatusEnabled: String get() = settingsExtra.imeStatusEnabled
    val imeStatusDisabled: String get() = settingsExtra.imeStatusDisabled
    val imeOpenAndroidSettingsSummary: String get() = settingsExtra.imeOpenAndroidSettingsSummary
    val imePickMethodBtn: String get() = settingsExtra.imePickMethodBtn
    val imePickMethodSummary: String get() = settingsExtra.imePickMethodSummary
    val monitorSecDisplayConfig: String get() = settingsExtra.monitorSecDisplayConfig
    val monitorSecPointer: String get() = settingsExtra.monitorSecPointer
    val monitorSecKeyboard: String get() = settingsExtra.monitorSecKeyboard
    val monitorSecUtilities: String get() = settingsExtra.monitorSecUtilities
    val defaultVirtSettingsTitle: String get() = settingsExtra.defaultVirtSettingsTitle
    val defaultVirtPresetSubtitle: String get() = settingsExtra.defaultVirtPresetSubtitle
    val defaultVirtPresetDesc: String get() = settingsExtra.defaultVirtPresetDesc
    val monitorResTierRowTitle: String get() = settingsExtra.monitorResTierRowTitle
    val monitorAspectRatioRowTitle: String get() = settingsExtra.monitorAspectRatioRowTitle
    val monitorPortraitTitle: String get() = settingsExtra.monitorPortraitTitle
    val monitorPortraitSummaryFmt: String get() = settingsExtra.monitorPortraitSummaryFmt
    val monitorRefreshRateRowTitle: String get() = settingsExtra.monitorRefreshRateRowTitle
    val hz72Recommended: String get() = settingsExtra.hz72Recommended
    val resTier720p: String get() = settingsExtra.resTier720p
    val resTier900p: String get() = settingsExtra.resTier900p
    val resTier1080p: String get() = settingsExtra.resTier1080p
    val resTier1440p: String get() = settingsExtra.resTier1440p
    val resTier2160p: String get() = settingsExtra.resTier2160p
    val aspect16x9: String get() = settingsExtra.aspect16x9
    val aspect16x10: String get() = settingsExtra.aspect16x10
    val aspect4x3: String get() = settingsExtra.aspect4x3
    val aspect21x9: String get() = settingsExtra.aspect21x9
    val aspect32x9: String get() = settingsExtra.setupExtra.aspect32x9
    val portraitShortBadge: String get() = settingsExtra.portraitShortBadge
    val aspectLockShortOn: String get() = settingsExtra.aspectLockShortOn
    val aspectLockShortOff: String get() = settingsExtra.aspectLockShortOff
    val appSettingsCatFeedback: String get() = settingsExtra.appSettingsCatFeedback
    val appSettingsCatFeedbackSummary: String get() = settingsExtra.appSettingsCatFeedbackSummary
    val feedbackIntroDesc: String get() = settingsExtra.feedbackIntroDesc
    val feedbackSecSend: String get() = settingsExtra.feedbackSecSend
    val feedbackOpenFormBtn: String get() = settingsExtra.feedbackOpenFormBtn
    val feedbackOpenFormSummary: String get() = settingsExtra.feedbackOpenFormSummary
    val feedbackGithubIssuesBtn: String get() = settingsExtra.feedbackGithubIssuesBtn
    val feedbackGithubIssuesSummary: String get() = settingsExtra.feedbackGithubIssuesSummary
    val feedbackSecTypes: String get() = settingsExtra.feedbackSecTypes
    val feedbackTypeFeature: String get() = settingsExtra.feedbackTypeFeature
    val feedbackTypeFeatureDesc: String get() = settingsExtra.feedbackTypeFeatureDesc
    val feedbackTypeBug: String get() = settingsExtra.feedbackTypeBug
    val feedbackTypeBugDesc: String get() = settingsExtra.feedbackTypeBugDesc
    val feedbackTypeOther: String get() = settingsExtra.feedbackTypeOther
    val feedbackTypeOtherDesc: String get() = settingsExtra.feedbackTypeOtherDesc
    val feedbackSecDiag: String get() = settingsExtra.feedbackSecDiag
    val feedbackDeviceInfoTitle: String get() = settingsExtra.feedbackDeviceInfoTitle
    val feedbackCopyDiagBtn: String get() = settingsExtra.feedbackCopyDiagBtn
    val feedbackCopyDiagSummary: String get() = settingsExtra.feedbackCopyDiagSummary
    val feedbackDiagCopiedToast: String get() = settingsExtra.feedbackDiagCopiedToast
    val headsetLowVolumeToastFmt: String get() = settingsExtra.headsetLowVolumeToastFmt
    val hostUpdateBannerFmt: String get() = settingsExtra.hostUpdateBannerFmt
    val hostUpdateNowBtn: String get() = settingsExtra.hostUpdateNowBtn
    val hostUpdateDownloadingFmt: String get() = settingsExtra.hostUpdateDownloadingFmt
    val hostUpdateInstallingMsg: String get() = settingsExtra.hostUpdateInstallingMsg
    val hostUpdateDoneToastFmt: String get() = settingsExtra.hostUpdateDoneToastFmt
    val hostUpdateCheckRowTitle: String get() = settingsExtra.hostUpdateCheckRowTitle
    val hostUpdateCheckRowSummaryFmt: String get() = settingsExtra.hostUpdateCheckRowSummaryFmt
    val hostUpdateUpToDateToastFmt: String get() = settingsExtra.hostUpdateUpToDateToastFmt
    val hostUpdateFailedFmt: String get() = settingsExtra.hostUpdateFailedFmt
    val hostManualUpdateBannerFmt: String get() = settingsExtra.hostManualUpdateBannerFmt
    val hostOpenOnPcBtn: String get() = settingsExtra.hostOpenOnPcBtn
    val hostSetupArm64Banner: String get() = settingsExtra.hostSetupArm64Banner
    val hostSetupInstallArm64Btn: String get() = settingsExtra.hostSetupInstallArm64Btn
    val hostSetupVddMissingBanner: String get() = settingsExtra.hostSetupVddMissingBanner
    val hostSetupVddOutdatedBannerFmt: String get() = settingsExtra.hostSetupVddOutdatedBannerFmt
    val hostSetupInstallVddBtn: String get() = settingsExtra.hostSetupInstallVddBtn
    val hostSetupSysServiceBanner: String get() = settingsExtra.hostSetupSysServiceBanner
    val hostSetupRepairServiceBtn: String get() = settingsExtra.hostSetupRepairServiceBtn
    val hostSetupAdbMissingBanner: String get() = settingsExtra.hostSetupAdbMissingBanner
    val hostSetupActionStartedToast: String get() = settingsExtra.hostSetupActionStartedToast
    val hostSetupActionFailedFmt: String get() = settingsExtra.hostSetupActionFailedFmt
    val appUpdateBannerFmt: String get() = settingsExtra.appUpdateBannerFmt
    val appUpdateOpenPlayBtn: String get() = settingsExtra.appUpdateOpenPlayBtn
    val appSettingsSecHostProfile: String get() = settingsExtra.appSettingsSecHostProfile
    val autoRestoreProfileTitle: String get() = settingsExtra.autoRestoreProfileTitle
    val autoRestoreProfileSavedFmt: String get() = settingsExtra.autoRestoreProfileSavedFmt
    val autoRestoreProfileNone: String get() = settingsExtra.autoRestoreProfileNone
    val saveCurrentProfileNowBtn: String get() = settingsExtra.saveCurrentProfileNowBtn
    val saveCurrentProfileNowSummary: String get() = settingsExtra.saveCurrentProfileNowSummary
    val profileSavedToastFmt: String get() = settingsExtra.profileSavedToastFmt
    val restoreSavedProfileNowBtn: String get() = settingsExtra.restoreSavedProfileNowBtn
    val restoringSavedProfileFmt: String get() = settingsExtra.restoringSavedProfileFmt
    val clearSavedProfileBtn: String get() = settingsExtra.clearSavedProfileBtn
    val profileClearedToastFmt: String get() = settingsExtra.profileClearedToastFmt
    val pcAudioOtherHostFmt: String get() = settingsExtra.pcAudioOtherHostFmt
    val pcMicOtherHostFmt: String get() = settingsExtra.pcMicOtherHostFmt
    val pcKbOtherHostFmt: String get() = settingsExtra.pcKbOtherHostFmt
    val switchRelayHostTitleFmt: String get() = settingsExtra.switchRelayHostTitleFmt
    val switchRelayToThisPcFmt: String get() = settingsExtra.switchRelayToThisPcFmt
    val stopRelayBtn: String get() = settingsExtra.stopRelayBtn
    val switchAudioHostTitleFmt: String get() = settingsExtra.switchAudioHostTitleFmt
    val switchAudioToThisPcFmt: String get() = settingsExtra.switchAudioToThisPcFmt
    val stopAudioBtn: String get() = settingsExtra.stopAudioBtn
    val pcPickerScanningStatus: String get() = settingsExtra.pcPickerScanningStatus
    val pcPickerScanDoneFmt: String get() = settingsExtra.pcPickerScanDoneFmt
    val pcSecActive: String get() = settingsExtra.pcSecActive
    val pcSecPaired: String get() = settingsExtra.pcSecPaired
    val pcSecNearbyUnpaired: String get() = settingsExtra.pcSecNearbyUnpaired
    val pcStatusCurrentTargetFmt: String get() = settingsExtra.pcStatusCurrentTargetFmt
    val pcStatusWindowsOpenFmt: String get() = settingsExtra.pcStatusWindowsOpenFmt
    val pcStatusOnlineReadyFmt: String get() = settingsExtra.pcStatusOnlineReadyFmt
    val pcStatusOfflineSavedFmt: String get() = settingsExtra.pcStatusOfflineSavedFmt
    val pcStatusUnpairedTapFmt: String get() = settingsExtra.pcStatusUnpairedTapFmt
    val pcForgetConfirmTitleFmt: String get() = settingsExtra.pcForgetConfirmTitleFmt
    val pcForgetConfirmMsg: String get() = settingsExtra.pcForgetConfirmMsg
    val pcForgetBtn: String get() = settingsExtra.pcForgetBtn
    val pcRemovedToastFmt: String get() = settingsExtra.pcRemovedToastFmt
    val invalidIpFormatToast: String get() = settingsExtra.invalidIpFormatToast
    val noOnlinePcTab: String get() = settingsExtra.noOnlinePcTab
    val tabUnpairedSuffix: String get() = settingsExtra.tabUnpairedSuffix
    val pcPickerOnlineOnlyFmt: String get() = settingsExtra.pcPickerOnlineOnlyFmt
    val vddRequiredForModeToast: String get() = settingsExtra.vddRequiredForModeToast
    val vddArm64UnsupportedToast: String get() = settingsExtra.vddArm64UnsupportedToast
    val arOnlyFallbackDimDialogTitle: String get() = settingsExtra.arOnlyFallbackDimDialogTitle
    val arOnlyFallbackDimArm64Body: String get() = settingsExtra.arOnlyFallbackDimArm64Body
    val arOnlyFallbackDimX64Body: String get() = settingsExtra.arOnlyFallbackDimX64Body
    val arOnlyFallbackEnableDimBtn: String get() = settingsExtra.arOnlyFallbackEnableDimBtn
    val streamFallbackH264Msg: String get() = settingsExtra.streamFallbackH264Msg
    val streamHostErrorFmt: String get() = settingsExtra.streamHostErrorFmt
    val streamCaptureBlockedMsg: String get() = settingsExtra.streamCaptureBlockedMsg
    val pcKbShareShortBtn: String get() = settingsExtra.pcKbShareShortBtn
    val pcKbOtherShortFmt: String get() = settingsExtra.pcKbOtherShortFmt
    val sidebarAddVirtBtn: String get() = settingsExtra.sidebarAddVirtBtn
    val sidebarOpenAllBtn: String get() = settingsExtra.sidebarOpenAllBtn
    val sidebarCloseAllBtn: String get() = settingsExtra.sidebarCloseAllBtn
    val copiedToAuraImageLabel: String get() = settingsExtra.copiedToAuraImageLabel
    val sharedToPcClipboardToast: String get() = settingsExtra.sharedToPcClipboardToast
    val appSettingsSecClipboard: String get() = settingsExtra.appSettingsSecClipboard
    val xrScreenshotSyncTitle: String get() = settingsExtra.xrScreenshotSyncTitle
    val xrScreenshotSyncSummaryOn: String get() = settingsExtra.xrScreenshotSyncSummaryOn
    val xrScreenshotSyncSummaryNeedPerm: String get() = settingsExtra.xrScreenshotSyncSummaryNeedPerm
    val xrScreenshotPermDialogTitle: String get() = settingsExtra.xrScreenshotPermDialogTitle
    val xrScreenshotPermDialogMsg: String get() = settingsExtra.xrScreenshotPermDialogMsg
    val xrScreenshotPermAllowBtn: String get() = settingsExtra.xrScreenshotPermAllowBtn
    val xrScreenshotPermLaterBtn: String get() = settingsExtra.xrScreenshotPermLaterBtn
    val xrScreenshotPermNeedAllowAllToast: String get() = settingsExtra.xrScreenshotPermNeedAllowAllToast
    val autoSyncedScreenshotToast: String get() = settingsExtra.autoSyncedScreenshotToast
    val multiPcColorBorderTitle: String get() = settingsExtra.multiPcColorBorderTitle
    val multiPcColorBorderSummary: String get() = settingsExtra.multiPcColorBorderSummary
    val sidebarBlackoutOffBtn: String get() = settingsExtra.sidebarBlackoutOffBtn
    val sidebarBlackoutOnBtn: String get() = settingsExtra.sidebarBlackoutOnBtn
    val sidebarPresetsBtn: String get() = settingsExtra.sidebarPresetsBtn
    val blackoutActiveStatusFmt: String get() = settingsExtra.blackoutActiveStatusFmt
    val blackoutUnsupportedFmt: String get() = settingsExtra.blackoutUnsupportedFmt
    val presetsDialogTitle: String get() = settingsExtra.presetsDialogTitle
    val presetsDialogHint: String get() = settingsExtra.presetsDialogHint
    val presetsSaveCurrentArBtn: String get() = settingsExtra.presetsSaveCurrentArBtn
    val presetsSaveNeedArBtn: String get() = settingsExtra.presetsSaveNeedArBtn
    val presetsSaveNeedArToast: String get() = settingsExtra.presetsSaveNeedArToast
    val presetsEmptyArMsg: String get() = settingsExtra.presetsEmptyArMsg
    val presetsSavedCardToast: String get() = settingsExtra.presetsSavedCardToast
    val presetsAppliedCardToast: String get() = settingsExtra.presetsAppliedCardToast
    val presetsDeletedCardToast: String get() = settingsExtra.presetsDeletedCardToast
    val presetsDeleteCenterBtn: String get() = settingsExtra.presetsDeleteCenterBtn
    val qrScanPopupBtn: String get() = settingsExtra.qrScanPopupBtn
    val setupBackBtn: String get() = settingsExtra.setupExtra.setupBackBtn
    val setupNextBtn: String get() = settingsExtra.setupExtra.setupNextBtn
    val setupLaterBtn: String get() = settingsExtra.setupExtra.setupLaterBtn
    val setupWelcomeTitle: String get() = settingsExtra.setupExtra.setupWelcomeTitle
    val setupWelcomeDesc: String get() = settingsExtra.setupExtra.setupWelcomeDesc
    val setupCameraReasonDesc: String get() = settingsExtra.setupExtra.setupCameraReasonDesc
    val setupCameraGrantedBadge: String get() = settingsExtra.setupExtra.setupCameraGrantedBadge
    val setupCameraAllowBtn: String get() = settingsExtra.setupExtra.setupCameraAllowBtn
    val setupCameraSkipBtn: String get() = settingsExtra.setupExtra.setupCameraSkipBtn
    val setupMediaTitle: String get() = settingsExtra.setupExtra.setupMediaTitle
    val setupMediaDesc: String get() = settingsExtra.setupExtra.setupMediaDesc
    val setupMediaHint: String get() = settingsExtra.setupExtra.setupMediaHint
    val setupMediaGrantedBadge: String get() = settingsExtra.setupExtra.setupMediaGrantedBadge
    val setupMediaAllowBtn: String get() = settingsExtra.setupExtra.setupMediaAllowBtn
    val setupDevTitle: String get() = settingsExtra.setupExtra.setupDevTitle
    val setupDevDesc: String get() = settingsExtra.setupExtra.setupDevDesc
    val setupDevSafeNote: String get() = settingsExtra.setupExtra.setupDevSafeNote
    val setupDevPerk1: String get() = settingsExtra.setupExtra.setupDevPerk1
    val setupDevPerk2: String get() = settingsExtra.setupExtra.setupDevPerk2
    val setupDevPerk3: String get() = settingsExtra.setupExtra.setupDevPerk3
    val setupDevReadyBadge: String get() = settingsExtra.setupExtra.setupDevReadyBadge
    val setupDevUnlockedNeedDebugBadge: String get() = settingsExtra.setupExtra.setupDevUnlockedNeedDebugBadge
    val setupDevUnlockedSubtitle: String get() = settingsExtra.setupExtra.setupDevUnlockedSubtitle
    val setupDevSwitchUsbDesc: String get() = settingsExtra.setupExtra.setupDevSwitchUsbDesc
    val setupDevSwitchWifiDesc: String get() = settingsExtra.setupExtra.setupDevSwitchWifiDesc
    val setupDevWifiAutoOffNote: String get() = settingsExtra.setupExtra.setupDevWifiAutoOffNote
    val setupDevReadyDetailFmt: String get() = settingsExtra.setupExtra.setupDevReadyDetailFmt
    val setupDevOpenDevOptionsBtn: String get() = settingsExtra.setupExtra.setupDevOpenDevOptionsBtn
    val setupDevOpenDeviceInfoBtn: String get() = settingsExtra.setupExtra.setupDevOpenDeviceInfoBtn
    val setupDevSkipBtn: String get() = settingsExtra.setupExtra.setupDevSkipBtn
    val setupReadyTitle: String get() = settingsExtra.setupExtra.setupReadyTitle
    val setupReadyDescFmt: String get() = settingsExtra.setupExtra.setupReadyDescFmt
    val setupFinishQrBtn: String get() = settingsExtra.setupExtra.setupFinishQrBtn
    val setupFinishHomeBtn: String get() = settingsExtra.setupExtra.setupFinishHomeBtn
    val openInitialSetupBtn: String get() = settingsExtra.setupExtra.openInitialSetupBtn
    val openInitialSetupSummary: String get() = settingsExtra.setupExtra.openInitialSetupSummary
    val devModeStatusTitle: String get() = settingsExtra.setupExtra.devModeStatusTitle
    val devModeStatusEnabled: String get() = settingsExtra.setupExtra.devModeStatusEnabled
    val devModeStatusUnlockedNeedDebug: String get() = settingsExtra.setupExtra.devModeStatusUnlockedNeedDebug
    val devModeStatusDisabled: String get() = settingsExtra.setupExtra.devModeStatusDisabled
    val devModeNeedUsbTitle: String get() = settingsExtra.setupExtra.devModeNeedUsbTitle
    val devModeNeedUsbMsg: String get() = settingsExtra.setupExtra.devModeNeedUsbMsg
    val devModeNeedWifiTitle: String get() = settingsExtra.setupExtra.devModeNeedWifiTitle
    val devModeNeedWifiMsg: String get() = settingsExtra.setupExtra.devModeNeedWifiMsg
    val wirelessAdbPairTitle: String get() = settingsExtra.setupExtra.wirelessAdbPairTitle
    val wirelessAdbPairSteps: String get() = settingsExtra.setupExtra.wirelessAdbPairSteps
    val wirelessAdbOpenDevBtn: String get() = settingsExtra.setupExtra.wirelessAdbOpenDevBtn
    val wirelessAdbPortWait: String get() = settingsExtra.setupExtra.wirelessAdbPortWait
    val wirelessAdbPortFoundFmt: String get() = settingsExtra.setupExtra.wirelessAdbPortFoundFmt
    val wirelessAdbPortHint: String get() = settingsExtra.setupExtra.wirelessAdbPortHint
    val wirelessAdbCodeHint: String get() = settingsExtra.setupExtra.wirelessAdbCodeHint
    val wirelessAdbPairBtn: String get() = settingsExtra.setupExtra.wirelessAdbPairBtn
    val wirelessAdbPairingBusy: String get() = settingsExtra.setupExtra.wirelessAdbPairingBusy
    val wirelessAdbPairSuccessToast: String get() = settingsExtra.setupExtra.wirelessAdbPairSuccessToast
    val wirelessAdbPairInvalidInput: String get() = settingsExtra.setupExtra.wirelessAdbPairInvalidInput
    val wirelessAdbPairFailedFmt: String get() = settingsExtra.setupExtra.wirelessAdbPairFailedFmt
    val appUpdatePlayBannerFmt: String get() = settingsExtra.setupExtra.appUpdatePlayBannerFmt
    val appUpdateOpenGithubBtn: String get() = settingsExtra.setupExtra.appUpdateOpenGithubBtn
    val autoNormalizeAudioTitle: String get() = settingsExtra.setupExtra.autoNormalizeAudioTitle
    val autoNormalizeAudioSummary: String get() = settingsExtra.setupExtra.autoNormalizeAudioSummary
}

object AppI18n {
    private const val PREFS_NAME = "desk2xr_prefs"
    private const val KEY_UI_LANG = "ui_lang"

    @Volatile
    private var cachedPref: String? = null

    val supportedLanguages: List<LangOption> = listOf(
        LangOption("ja", "日本語"),
        LangOption("en", "English"),
        LangOption("zh-CN", "简体中文"),
        LangOption("zh-TW", "繁體中文"),
        LangOption("ko", "한국어"),
        LangOption("de", "Deutsch"),
        LangOption("fr", "Français"),
        LangOption("es", "Español"),
        LangOption("it", "Italiano"),
        LangOption("pt", "Português"),
        LangOption("nl", "Nederlands"),
        LangOption("ru", "Русский"),
        LangOption("uk", "Українська"),
        LangOption("pl", "Polski"),
        LangOption("cs", "Čeština"),
        LangOption("sk", "Slovenčina"),
        LangOption("hu", "Magyar"),
        LangOption("ro", "Română"),
        LangOption("bg", "Български"),
        LangOption("hr", "Hrvatski"),
        LangOption("sl", "Slovenščina"),
        LangOption("el", "Ελληνικά"),
        LangOption("sv", "Svenska"),
        LangOption("da", "Dansk"),
        LangOption("fi", "Suomi"),
        LangOption("nb", "Norsk bokmål"),
        LangOption("et", "Eesti"),
        LangOption("lt", "Lietuvių"),
        LangOption("lv", "Latviešu"),
        LangOption("tr", "Türkçe"),
        LangOption("ar", "العربية"),
        LangOption("hi", "हिन्दी"),
        LangOption("th", "ไทย"),
        LangOption("vi", "Tiếng Việt"),
        LangOption("id", "Bahasa Indonesia"),
    )

    private val supportedCodeSet = supportedLanguages.map { it.code }.toSet()

    fun init(context: Context) {
        getSavedLangPref(context)
    }

    fun getSavedLangPref(context: Context): String {
        val v = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .getString(KEY_UI_LANG, "auto") ?: "auto"
        cachedPref = v
        return v
    }

    fun setSavedLangPref(context: Context, code: String) {
        val norm = if (code == "auto" || code in supportedCodeSet) code else "auto"
        cachedPref = norm
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .edit().putString(KEY_UI_LANG, norm).apply()
    }

    fun detectSystemLangCode(context: Context? = null): String {
        val locale: Locale = try {
            val cfgLoc = context?.resources?.configuration?.locales?.let { if (!it.isEmpty) it.get(0) else null }
            val sysLoc = Resources.getSystem().configuration.locales.let { if (!it.isEmpty) it.get(0) else null }
            cfgLoc ?: sysLoc ?: Locale.getDefault()
        } catch (_: Exception) {
            Locale.getDefault()
        }
        val lang = locale.language.lowercase(Locale.ROOT)
        val country = locale.country.uppercase(Locale.ROOT)
        val script = locale.script
        if (lang == "zh") {
            return if (script.equals("Hant", true) || country in listOf("TW", "HK", "MO")) "zh-TW" else "zh-CN"
        }
        if (lang == "in" || lang == "id") return "id"
        if (lang == "nb" || lang == "nn" || lang == "no") return "nb"
        return if (lang in supportedCodeSet) lang else "en"
    }

    fun resolvedCode(context: Context? = null): String {
        val pref = cachedPref ?: context?.let { getSavedLangPref(it) } ?: "auto"
        return if (pref == "auto" || pref !in supportedCodeSet) detectSystemLangCode(context) else pref
    }

    fun autonymFor(code: String): String =
        supportedLanguages.firstOrNull { it.code == code }?.autonym ?: "English"

    fun currentAutonym(context: Context? = null): String = autonymFor(resolvedCode(context))

    fun fmt(pattern: String, vararg args: Any?): String =
        try {
            String.format(Locale.getDefault(), pattern, *args)
        } catch (_: Exception) {
            pattern
        }

    fun localizeVia(s: AppStrings, rawVia: String): String = when (rawVia) {
        "USB有線 (ADB)" -> s.viaUsbAdb
        "USB有線 (LAN)", "USB有線 (NCM/LAN)" -> s.viaUsbLan
        "LANスキャン" -> s.viaLanScan
        else -> rawVia
    }

    private data class SidebarShortPack(
        val kbShare: String,
        val kbOtherFmt: String,
        val addVirt: String,
        val openAll: String,
        val closeAll: String,
        val clipImageCopied: String,
    )

    private val sidebarShortTables: Map<String, SidebarShortPack> = mapOf(
        "ja" to SidebarShortPack("キーマウ共有", "キーマウ: %1\$s", "+ 仮想モニタ", "全画面展開", "全画面閉じる", "画像をAURAへコピーしました"),
        "en" to SidebarShortPack("KB & Mouse", "Input: %1\$s", "+ Virtual", "Open All", "Close All", "Image copied to AURA"),
        "zh-CN" to SidebarShortPack("键鼠共享", "键鼠: %1\$s", "+ 虚拟屏", "全部展开", "全部关闭", "已复制图片到 AURA"),
        "zh-TW" to SidebarShortPack("鍵鼠共享", "鍵鼠: %1\$s", "+ 虛擬螢幕", "全部展開", "全部關閉", "已複製圖片至 AURA"),
        "ko" to SidebarShortPack("키마 공유", "키마: %1\$s", "+ 가상 화면", "전체 열기", "전체 닫기", "이미지를 AURA에 복사했습니다"),
        "de" to SidebarShortPack("Maus & Tast.", "Eingabe: %1\$s", "+ Virtuell", "Alle öffnen", "Alle schließen", "Bild in AURA kopiert"),
        "fr" to SidebarShortPack("Clavier/Souris", "Saisie: %1\$s", "+ Virtuel", "Tout ouvrir", "Tout fermer", "Image copiée vers AURA"),
        "es" to SidebarShortPack("Teclado/Ratón", "Entrada: %1\$s", "+ Virtual", "Abrir todo", "Cerrar todo", "Imagen copiada a AURA"),
        "it" to SidebarShortPack("Tast./Mouse", "Input: %1\$s", "+ Virtuale", "Apri tutto", "Chiudi tutto", "Immagine copiata su AURA"),
        "pt" to SidebarShortPack("Teclado/Mouse", "Entrada: %1\$s", "+ Virtual", "Abrir tudo", "Fechar tudo", "Imagem copiada para AURA"),
        "nl" to SidebarShortPack("Muis & Toets.", "Invoer: %1\$s", "+ Virtueel", "Alles open", "Alles dicht", "Afbeelding naar AURA gekopieerd"),
        "ru" to SidebarShortPack("Клав. и мышь", "Ввод: %1\$s", "+ Вирт. экран", "Открыть все", "Закрыть все", "Изображение скопировано в AURA"),
        "uk" to SidebarShortPack("Клав. і миша", "Ввід: %1\$s", "+ Вірт. екран", "Відкрити всі", "Закрити всі", "Зображення скопійовано в AURA"),
        "pl" to SidebarShortPack("Klaw. i mysz", "Wejście: %1\$s", "+ Wirtualny", "Otwórz wsz.", "Zamknij wsz.", "Obraz skopiowany do AURA"),
        "cs" to SidebarShortPack("Kláv. a myš", "Vstup: %1\$s", "+ Virtuální", "Otevřít vše", "Zavřít vše", "Obrázek zkopírován do AURA"),
        "sk" to SidebarShortPack("Kláv. a myš", "Vstup: %1\$s", "+ Virtuálny", "Otvoriť všetko", "Zavrieť všetko", "Obrázok skopírovaný do AURA"),
        "hu" to SidebarShortPack("Bill. és egér", "Bevitel: %1\$s", "+ Virtuális", "Összes megny.", "Összes bezár.", "Kép másolva AURA-ra"),
        "ro" to SidebarShortPack("Tast. și mouse", "Intrare: %1\$s", "+ Virtual", "Deschide tot", "Închide tot", "Imagine copiată în AURA"),
        "bg" to SidebarShortPack("Клав. и мишка", "Вход: %1\$s", "+ Виртуален", "Отвори вс.", "Затвори вс.", "Изображението е копирано в AURA"),
        "hr" to SidebarShortPack("Tipk. i miš", "Unos: %1\$s", "+ Virtualni", "Otvori sve", "Zatvori sve", "Slika kopirana na AURA"),
        "sl" to SidebarShortPack("Tipk. in miška", "Vnos: %1\$s", "+ Navidezni", "Odpri vse", "Zapri vse", "Slika kopirana v AURA"),
        "el" to SidebarShortPack("Πληκτρ./Ποντ.", "Είσοδος: %1\$s", "+ Εικονική", "Άνοιγμα όλων", "Κλείσιμο όλων", "Η εικόνα αντιγράφηκε στο AURA"),
        "sv" to SidebarShortPack("Mus & tang.", "Inmatn.: %1\$s", "+ Virtuell", "Öppna alla", "Stäng alla", "Bild kopierad till AURA"),
        "da" to SidebarShortPack("Mus & tast.", "Input: %1\$s", "+ Virtuel", "Åbn alle", "Luk alle", "Billede kopieret til AURA"),
        "fi" to SidebarShortPack("Hiiri & näpp.", "Syöte: %1\$s", "+ Virtuaali", "Avaa kaikki", "Sulje kaikki", "Kuva kopioitu AURAan"),
        "nb" to SidebarShortPack("Mus & tast.", "Inndata: %1\$s", "+ Virtuell", "Åpne alle", "Lukk alle", "Bilde kopiert til AURA"),
        "et" to SidebarShortPack("Klav. ja hiir", "Sisend: %1\$s", "+ Virtuaalne", "Ava kõik", "Sulge kõik", "Pilt kopeeriti AURA-sse"),
        "lt" to SidebarShortPack("Klav. ir pelė", "Įvestis: %1\$s", "+ Virtualus", "Atverti visus", "Užverti visus", "Vaizdas nukopijuotas į AURA"),
        "lv" to SidebarShortPack("Tast. un pele", "Ievade: %1\$s", "+ Virtuālais", "Atvērt visus", "Aizvērt visus", "Attēls nokopēts uz AURA"),
        "tr" to SidebarShortPack("Klavye & Fare", "Giriş: %1\$s", "+ Sanal", "Tümünü Aç", "Tümünü Kapat", "Görsel AURA'ya kopyalandı"),
        "ar" to SidebarShortPack("لوحة وفأرة", "إدخال: %1\$s", "+ شاشة افتراضية", "فتح الكل", "إغلاق الكل", "تم نسخ الصورة إلى AURA"),
        "hi" to SidebarShortPack("कीबोर्ड-माउस", "इनपुट: %1\$s", "+ वर्चुअल", "सभी खोलें", "सभी बंद", "छवि AURA में कॉपी हुई"),
        "th" to SidebarShortPack("เมาส์และคีย์", "อินพุต: %1\$s", "+ จอเสมือน", "เปิดทั้งหมด", "ปิดทั้งหมด", "คัดลอกรูปไปยัง AURA แล้ว"),
        "vi" to SidebarShortPack("Phím & Chuột", "Nhập: %1\$s", "+ Màn ảo", "Mở tất cả", "Đóng tất cả", "Đã chép ảnh sang AURA"),
        "id" to SidebarShortPack("Key & Mouse", "Input: %1\$s", "+ Virtual", "Buka Semua", "Tutup Semua", "Gambar disalin ke AURA"),
    )

    fun s(context: Context? = null): AppStrings {
        val code = resolvedCode(context)
        val base = tables[code] ?: enStrings
        val pack = sidebarShortTables[code] ?: return base
        return base.copy(
            settingsExtra = base.settingsExtra.copy(
                pcKbShareShortBtn = pack.kbShare,
                pcKbOtherShortFmt = pack.kbOtherFmt,
                sidebarAddVirtBtn = pack.addVirt,
                sidebarOpenAllBtn = pack.openAll,
                sidebarCloseAllBtn = pack.closeAll,
                copiedToAuraImageLabel = pack.clipImageCopied,
            )
        )
    }

    private val enStrings = AppStrings()

    private val jaStrings = AppStrings(
        tapToDisplay = "タップして表示",
        loadingDisplays = "ディスプレイ情報を取得中...",
        legendPhysical = "物理",
        legendVirtual = "仮想",
        legendHint = "ドラッグで配置変更・濃枠=表示中 (長押し/歯車で設定)",
        appSubtitle = "  Android XR マルチウィンドウPC配信",
        langBtnLabel = "言語",
        selectLanguageTitle = "表示言語 / Language",
        langAutoSystem = "自動 (システム設定)",
        pcSearchingBtn = "PC: 自動検索中...",
        pcSelectPromptBtn = "PC: タップして接続先PCを選択  ▾",
        pcConnectedFmt = "PC: %1\$s  •  接続中 (%2\$s)  ▾",
        pcDisconnectedFmt = "PC: %1\$s  •  未接続 (%2\$s)  ▾",
        qrPairBtn = "QRペアリング",
        switchPcBtn = "PC切替",
        reloadBtn = "再読込",
        onboardingTitle = "はじめてのPC接続セットアップ",
        onboardingStepsFmt = "1. Windows PC に Desk2XR Host をダウンロードして起動してください\n   配布ページ: %1\$s\n2. PC側を起動するとペアリング用の QR コードが表示されます\n3. 下のボタンを押して AURA のカメラで PC 画面の QR を読み取ります",
        copyUrlBtn = "配布URLをコピー",
        urlCopiedToast = "PC向け配布URLをコピーしました",
        openPageBtn = "配布ページを開く",
        browserOpenFailedToast = "ブラウザを開けませんでした。URLをコピーしてPCで開いてください",
        scanQrCtaBtn = "カメラでQRコードを読み取ってペアリング",
        autoDiscoverIpBtn = "自動検索 / IP接続",
        modeNormalBtn = "表示モード: 物理＋仮想 (通常)",
        modeArOnlyBtn = "表示モード: AR専用 (物理消灯中)",
        addVirtualMonitorBtn = "仮想モニタ追加",
        addingVirtualMonitor = "仮想モニタを追加中...",
        addVirtualMonitorErrorFmt = "仮想モニタ追加エラー: %1\$s",
        maxVirtualMonitorsToast = "仮想モニタは最大4枚まで追加できます",
        virtScreensLabel = "  仮想画面:",
        monitorCountUnitFmt = "%1\$d枚",
        virtCountZero = "0枚 (仮想なし)",
        virtCountDialogTitle = "仮想モニター枚数",
        expandAllMonitorsBtn = "全モニターを一括展開",
        closeAllMonitorsBtn = "全モニターを閉じる",
        connectHostFirstToast = "先にホストへ接続してモニター一覧を取得してください",
        pcAudioOn = "PC音声: AURA再生 ON",
        pcAudioOff = "PC音声: OFF",
        boostStandard = "音量: 標準",
        boostPlusFmt = "音量: +%1\$ddB",
        mutePcOn = "PC本体消音: ON",
        mutePcOff = "PC本体消音: OFF",
        auraMicOn = "AURAマイク: PC入力 ON",
        auraMicOff = "AURAマイク: OFF",
        bitrateFmt = "画質: %1\$d Mbps",
        bitrateUsbFmt = "画質: %1\$d Mbps (USB推奨)",
        codecHevc10 = "コーデック: HEVC 10bit",
        codecHevc8 = "コーデック: HEVC 8bit",
        codecH264 = "コーデック: H264",
        viaUsbAdb = "USB有線 (ADB)",
        viaUsbLan = "USB有線 (LAN)",
        viaLanScan = "LANスキャン",
        searchingHosts = "PCを自動検索中...",
        notConnectedHint = "未接続 — PCで Desk2XR Host を起動して「カメラでQRコードを読み取ってペアリング」を押してください",
        unpairedSingleFmt = "未ペアリングのPC (%1\$s) を検出しました — カメラでQRコードを読み取ってペアリングしてください",
        unpairedMultiFmt = "%1\$d台のPCを検出しました — ペアリングしたいPC画面のQRコードを読み取ってください",
        connectingToFmt = "%1\$s に接続中...",
        modeShortArOnly = "AR専用",
        modeShortNormal = "通常",
        connectedSummaryFmt = "接続中 (%1\$s | %2\$s | %3\$s) | モニター %4\$d台 / ウィンドウ %5\$d個",
        connectErrorFmt = "接続エラー (%1\$s): %2\$s",
        rescanningPcs = "PCを再スキャン中...",
        switchedToUsbFmt = "USB有線に自動切替しました (%1\$s | %2\$s)",
        switchedRouteFmt = "接続経路を切替しました (%1\$s | %2\$s)",
        switchingToArOnly = "AR専用モードへ切替中 (物理モニター消灯・仮想画面準備)...",
        restoringNormalMode = "通常モードへ復元中 (物理モニター再点灯)...",
        arOnlyRunningFmt = "AR専用モード稼働中 (%1\$s) | 仮想 %2\$d枚 (15秒無通信/Ctrl+Alt+Shift+Rで自動復元)",
        normalModeRunningFmt = "通常モード稼働中 (%1\$s) | 物理 %2\$d台 + 仮想 %3\$d台",
        modeSwitchErrorFmt = "モード切替エラー: %1\$s",
        changingVirtCountFmt = "仮想モニター数を %1\$d枚 に変更中...",
        virtCountErrorFmt = "仮想画面数変更エラー: %1\$s",
        updatingLayout = "PC側のモニター配置を変更中...",
        layoutUpdatedToast = "PC側のモニター配置を更新しました",
        layoutUpdateErrorFmt = "モニター配置変更エラー: %1\$s",
        badgeConnectedFmt = "接続中 • %1\$s",
        badgePairedFmt = "ペアリング済 • %1\$s",
        badgeUnpairedFmt = "未ペアリング • %1\$s",
        badgeSavedProbe = "保存済 • 応答確認",
        tryingConnectFmt = "%1\$s に接続を試行中...",
        connectFailedFmt = "%1\$s に接続できませんでした",
        selectPcTitle = "接続先PCを選択",
        rescanBtn = "再スキャン",
        manualIpBtn = "IP手動追加...",
        closeBtn = "閉じる",
        noHostFoundMsg = "同一ネットワーク上に Desk2XR Host が見つかりませんでした。\nPC側でホストを起動するか、「IP手動追加...」で接続してください。",
        manualIpHint = "例: 192.168.x.x または Tailscale IP",
        manualIpTitle = "IPアドレスでPCを追加",
        manualIpMsg = "自動検出できない別サブネットやTailscale上のPC IPを入力してください。",
        connectBtn = "接続",
        cancelBtn = "キャンセル",
        checkingIpFmt = "%1\$s を確認中...",
        noResponseFromIpFmt = "%1\$s から応答がありませんでした",
        pinHint = "ホストの6桁PINコード",
        pairWithPcTitleFmt = "PCとペアリング (%1\$s)",
        pairPinMsg = "PC側の Desk2XR Host に表示されている6桁のPINを入力してください。\n(一度ペアリングすると次回から自動接続します)",
        pairBtn = "ペアリング",
        pairedToastFmt = "ペアリング完了: %1\$s と接続しました",
        pairFailedFmt = "ペアリング失敗: %1\$s",
        micPermDeniedToast = "マイク権限が許可されませんでした",
        camPermRequiredToast = "QR読み取りにはカメラ権限が必要です",
        connectingFromQrFmt = "QRコードから %1\$s へ接続試行中...",
        qrIpUnreachableMsg = "QR内のIPへ到達できませんでした (同じWi-FiまたはUSB接続を確認してください)",
        pairedInstallVddToast = "ペアリング完了 (仮想画面を使う場合はPC側でVDDを導入してください)",
        qrPairFailedFmt = "QRペアリング失敗: %1\$s",
        qrDialogTitle = "QRコードでPCとペアリング",
        qrAlignHint = "PC画面の QR コードを中央の枠内に合わせてください",
        qrWrongCodeHint = "Desk2XR 以外のQRを検出しました。PC画面のQRに向けてください",
        camServiceUnavailable = "カメラサービスを取得できませんでした",
        noCameraAvailable = "利用可能なカメラが見つかりませんでした",
        camPreviewErrorFmt = "カメラプレビュー開始エラー: %1\$s",
        camSessionFailed = "カメラセッションの構成に失敗しました",
        camStartErrorFmt = "カメラ開始エラー: %1\$s",
        camErrorFmt = "カメラエラー (%1\$d)",
        camLaunchErrorFmt = "カメラ起動エラー: %1\$s",
        gearStarting = "起動中",
        displayOnClose = "表示: ON (閉じる)",
        displayOffOpen = "表示: OFF (開く)",
        resolutionBtnFmt = "解像度: %1\$dx%2\$d@%3\$dHz ▾",
        scaleDpiBtnFmt = "スケール(DPI): %1\$d%% ▾",
        fitOverflowWindowsBtn = "はみ出しウィンドウを枠に収める",
        aspectLockOn = "アスペクト比固定: ON",
        aspectLockOff = "アスペクト比固定: OFF",
        inputModeTouch = "入力モード: タッチ",
        inputModeMouse = "入力モード: マウス",
        screenCtrlOn = "画面操作: ON (操作可)",
        screenCtrlOff = "画面操作: OFF (閲覧のみ)",
        rightClickArmed = "右クリック: 予約中",
        rightClickArm = "右クリック予約",
        native1To1Size = "等倍 1:1 サイズ",
        softKbBtn = "ソフトKB",
        clipboardBtn = "クリップボード",
        resyncBtn = "再同期",
        deleteVirtualMonitorBtn = "この仮想モニタを削除",
        deletingVirtualMonitorFmt = "%1\$s を削除中...",
        deleteVirtualMonitorErrorFmt = "仮想モニタ削除エラー: %1\$s",
        cannotDeleteLastArOnlyToast = "AR専用モード中は最後の仮想モニタを削除できません",
        turnDisplayOnFirstToast = "先にこのモニターを表示 ON にしてください",
        resChangeTitleFmt = "仮想画面 解像度変更 (%1\$s)",
        resPresetOpt16x10 = "1600 x 1000 @ 72Hz / 100% (AURA最適 16:10 等倍くっきり)",
        resPresetOpt16x9 = "1600 x 900 @ 72Hz / 100% (AURA最適 16:9 等倍くっきり)",
        resPresetMultiLight = "1280 x 800 @ 72Hz / 100% (AURAマルチ画面・軽量等倍)",
        resPresetHiDpi = "2560 x 1600 @ 72Hz / 200% (AURA超解像HiDPI・実質4:4:4)",
        resPresetNative16x10 = "1920 x 1200 @ 72Hz / 100% (AURAネイティブ 16:10)",
        resPresetWQHDGame = "2560 x 1440 @ 72Hz / 100% (WQHD 72fps 等倍・ゲーム最適)",
        changingResFmt = "%1\$s を %2\$dx%3\$d@%4\$dHz へ変更中...",
        resChangeErrorFmt = "解像度変更エラー: %1\$s",
        dpiDialogTitleFmt = "表示スケール / DPI (%1\$s)",
        dpi100Game = "100% (等倍・ゲーム最適)",
        dpi200Crisp = "200% (HiDPI くっきり)",
        changingDpiFmt = "%1\$s の表示スケールを %2\$d%% へ変更中...",
        dpiChangeErrorFmt = "DPI変更エラー: %1\$s",
        fittedWindowsWithNamesFmt = "%1\$s: %2\$d個のウィンドウを画面枠に収めました (%3\$s)",
        fittedWindowsFmt = "%1\$s: %2\$d個のウィンドウを画面枠に収めました",
        noOverflowWindowsFmt = "%1\$s: はみ出しているウィンドウはありません",
        fitWindowErrorFmt = "ウィンドウ枠合わせエラー: %1\$s",
        connectPcFirstToast = "先にPCへ接続してください",
        clipboardTitle = "双方向クリップボード同期",
        clipAuraToPc = "AURA → PC へ貼り付け (Ctrl+V)",
        clipPcToAura = "PC → AURA へコピー取得",
        auraClipEmptyToast = "AURA側のクリップボードが空です",
        pastedToPcToast = "PCへ貼り付けました",
        sendToPcFailedToast = "PCへの送信に失敗しました",
        fetchFromPcFailedToast = "PCからの取得に失敗しました",
        copiedToAuraFmt = "AURAへコピーしました (%1\$d文字)",
        appWindowsToggleFmt = "個別アプリウィンドウ (%1\$d) %2\$s",
        settingsBtn = "設定",
        showingOnBtn = "表示中 ON",
        showingOffBtn = "表示 OFF",
        winSettingsTitleFmt = "%1\$s 設定",
        inputModeSwitchFmt = "入力モード切替 (現在: %1\$s)",
        videoResyncItem = "映像再同期",
        streamConnecting = "接続中...",
        streamSwitchingRoute = "接続経路を切替中...",
        streamConnFailedRetry = "接続失敗 (再試行中...)",
        streamDisconnectedRetry = "切断 — 再接続中...",
        streamReconnecting = "再接続中...",
        streamHostUnresponsiveFmt = "ホスト未応答 — USB/Wi-Fi待機中... (%1\$d)",

        pcKbOffBtn = "PC操作→XR: OFF",
        pcKbOnBtn = "PCキー→XR: ON",
        pcKbMouseOnBtn = "PCマウス+キー→XR: ON",
        pcKbSetupTitle = "PCマウス・キーボードをXR側へ取り込む",
        pcKbSetupMsg = "PCのマウスや物理キーボード（Windows IME変換・Ctrl+C/V対応）をそのままXR空間で使うには、一度だけAndroidのキーボード設定で「Desk2XR PC Keyboard」をONにして選択してください。\n使い終わったらワンタップで元の環境に戻せます。",
        pcKbOpenSettingsBtn = "キーボード設定を開く",
        pcKbClipOnlyBtn = "マウス＋クリップボード中継のみ",
        pcKbSelectPickerToast = "一覧から「Desk2XR PC Keyboard」を選択してください",
        pcKbStartedToast = "PCのマウス・キーボードをXRへ取り込み中（PC側 Ctrl+Alt+K でも解除可）",
        pcKbStoppedToast = "PC操作→XR を終了しました",
        imeBarActiveLabel = "PCキーボード入力中 (IME対応)",
        imeBarInactiveLabel = "PCキーボード転送: OFF",
        imeBarTurnOnBtn = "ONにする",
        imeBarPasteBtn = "貼り付け",
        imeBarEnterBtn = "Enter",
        imeBarSwitchBackBtn = "終了・通常KBへ",
        settingsExtra = AppSettingsStrings(
            modeQuickNormalBtn = "モード: 通常",
            modeQuickArOnlyBtn = "モード: AR専用",
            micQuickOn = "マイク: ON",
            micQuickOff = "マイク: OFF",

            appSettingsTitle = "設定",
            appSettingsCatDisplay = "映像と仮想モニタ",
            defaultVirtResTitle = "仮想モニタのデフォルト解像度",
            streamBitrateTitle = "映像ビットレート",
            streamCodecTitle = "映像コーデック",
            codecAv1 = "コーデック: AV1 8bit",
            ostEnhanceTitle = "シースルー暗部視認性ブースト",
            ostEnhanceSummary = "透過ARグラス向けに純黒(0)を保ったまま暗いUIや文字の階調を見やすく補正します",
            textSharpenTitle = "文字輪郭シャープネス & 色滲み低減",
            textSharpenSummary = "Lanczos-2補間・ClearType色滲み除去・適応型シャープネスを適用します",
            grayscaleAaTitle = "ホスト文字グレースケールAA（実験的）",
            grayscaleAaSummary = "配信中のみWindowsの文字補間をグレースケールへ一時切替し、色滲みを抑えます",
            gamepadVigemMissingToast = "Bluetoothゲームパッドを使うには Windows PC 側に ViGEmBus ドライバを導入してください",
            vigemInstallDialogTitle = "ゲームパッドドライバ (ViGEmBus) 未導入",
            vigemInstallDialogBody = "Bluetoothゲームパッドが検出されましたが、Windowsホストに ViGEmBus (v1.22.0) がまだインストールされていません。公式・検証済みドライバをPC側で自動セットアップしますか？",
            vigemInstallNowBtn = "PCにインストール",
            vigemInstallLaunching = "PC側で ViGEmBus セットアップを起動中です（UACが表示されたら許可してください）…",
            vigemInstallLaunched = "PC側で ViGEmBus セットアップを開始しました。完了後にコントローラーを再度操作してください。",
            vigemInstallFailed = "PC側での ViGEmBus インストール起動に失敗しました",
            activeStreamStatusTitle = "稼働中の配信ステータス",
            activeStreamNoneMsg = "現在開いているモニター画面はありません",
            streamSwitchedToastFmt = "配信切替完了: %1\$s (%2\$d×%3\$d)",
            appSettingsCatAudioInput = "音声と入力",
            pcAudioBoostTitle = "PC音声の音量ブースト",
            mutePcWhenPlayingTitle = "PC音声再生時にPC本体を消音",
            mutePcWhenPlayingSummary = "XRへ音声を流している間、PC本体のスピーカー出力を消音します",
            pcKbSettingsTitle = "PCマウス・キーボード→XR 入力設定",
            pcKbSettingsSummary = "PC側のIME変換やキー入力をXRへ送るためのキーボード設定を開きます",
            appSettingsCatGeneral = "接続と一般",
            languageTitle = "表示言語 / Language",
            connectedPcTitle = "接続先PCの切替・手動IP追加",
            connectedPcNotConnected = "未接続 (タップして検索またはIP入力)",
            versionTitle = "バージョン",

            monitorMasterSwitchTitle = "画面を表示",
            monitorCatDisplay = "ディスプレイ",
            monitorResRowTitle = "解像度とリフレッシュレート",
            monitorDpiRowTitle = "表示スケール (DPI)",
            monitorAspectLockSummary = "ウィンドウのサイズ変更時にアスペクト比を維持します",
            monitorCatInput = "入力と操作",
            monitorTouchEnableTitle = "画面操作を許可",
            monitorTouchEnableSummary = "OFFにすると閲覧専用になり、PCへのタッチ・マウス送信を止めます",
            monitorInputModeTitle = "入力モード",
            monitorInputModeTouchLabel = "タッチ操作",
            monitorInputModeMouseLabel = "マウス操作",
            monitorRightClickTitle = "次回のタップを右クリックにする",
            monitorRightClickSummary = "ONにすると次の1回だけ右クリックとして送信します",
            monitorSoftKbSummary = "このモニターに入力するためのソフトキーボードを開きます",
            monitorQuickDeckTitle = "下部クイックデッキ（修飾キー・操作バー）を表示",
            monitorQuickDeckSummary = "映像下の独立バーにCtrl/Shift/Alt保持・スクロール・コピー等を常設します",
            quickDeckRightClickBtn = "右クリ",
            quickDeckCopyBtn = "コピー",
            quickDeckPasteBtn = "貼付",
            quickDeckUndoBtn = "戻す",
            quickDeckSnipBtn = "範囲撮影",
            quickDeckHiddenToast = "クイックデッキを閉じました（モニタ設定からいつでも再表示できます）",
            monitorCatTools = "ウィンドウ調整・ツール",
            monitorFitWindowsSummary = "画面からはみ出したPCウィンドウをこの枠内に収めます",
            monitorNativeSizeSummary = "ウィンドウの大きさを等倍 (1:1) ピクセルサイズに合わせます",
            monitorClipboardSummary = "AURA と Windows PC 間でクリップボードを送受信します",
            monitorResyncSummary = "映像が乱れた場合にキーフレームを再要求します",
            monitorCatManage = "仮想モニタ管理",
            deleteVirtualSummary = "この仮想モニタをWindowsから切り離して削除します",

            appSettingsCatConnection = "PC接続",
            appSettingsCatAbout = "言語と情報",
            appSettingsSecStreaming = "ストリーミング品質",
            appSettingsSecVirtual = "仮想モニタ",
            appSettingsSecAudio = "PC音声",
            appSettingsSecKeyboard = "キーボード・マウス連携",
            appSettingsSecPcs = "検出済み・保存済みのPC",
            appSettingsSecConnActions = "接続とペアリング",
            appSettingsSecAbout = "アプリ情報",
            qrPairMenuBtn = "QRコードでペアリング",
            qrPairMenuSummary = "PC側の Desk2XR Host に表示されたQRコードを読み取ります",
            rescanPcsSummary = "同一Wi-FiやUSB接続上のPCを再検索します",
            manualIpSummary = "IPアドレスやTailscale IPを直接指定して接続します",
            imeStatusEnabled = "状態: Desk2XR PC Keyboard は有効化済みです",
            imeStatusDisabled = "状態: 未有効 — 先にAndroidのキーボード設定で有効にしてください",
            imeOpenAndroidSettingsSummary = "システムのキーボード設定を開いて「Desk2XR PC Keyboard」を有効化します",
            imePickMethodBtn = "入力方法（IME）を選択",
            imePickMethodSummary = "システムのキーボード切替メニューを開きます",
            monitorSecDisplayConfig = "解像度と表示サイズ",
            monitorSecPointer = "タッチ・ポインタ制御",
            monitorSecKeyboard = "キーボード入力",
            monitorSecUtilities = "ウィンドウ操作・同期",
            defaultVirtSettingsTitle = "仮想モニタのデフォルト設定",
            defaultVirtPresetSubtitle = "新規追加・AR専用モード時の初期値",
            defaultVirtPresetDesc = "仮想モニタを追加したときや、AR専用モードへ切り替えたときに新規作成される仮想モニタへ適用されます。",
            monitorResTierRowTitle = "解像度",
            monitorAspectRatioRowTitle = "アスペクト比",
            monitorPortraitTitle = "縦長画面（縦置き）",
            monitorPortraitSummaryFmt = "幅と高さを入れ替えて縦長の画面にします（現在: %1\$d × %2\$d）",
            monitorRefreshRateRowTitle = "リフレッシュレート",
            hz72Recommended = "72 Hz (AURA最適)",
            resTier720p = "720p (軽量)",
            resTier900p = "900p (バランス)",
            resTier1080p = "1080p (標準 FHD)",
            resTier1440p = "1440p (高精細 WQHD)",
            resTier2160p = "2160p (超高精細 4K)",
            aspect16x9 = "16:9 (標準ワイド)",
            aspect16x10 = "16:10 (縦広ワイド)",
            aspect4x3 = "4:3",
            aspect21x9 = "21:9 (ウルトラワイド)",
            portraitShortBadge = "縦長",
            aspectLockShortOn = "比率固定",
            aspectLockShortOff = "比率自動",
            appSettingsCatFeedback = "フィードバック",
            appSettingsCatFeedbackSummary = "ご要望・バグ報告をお送りください",
            feedbackIntroDesc = "Desk2XR をより使いやすくするため、機能の要望や不具合の報告、ご感想をお気軽にお送りください。フォームを開くと、現在の言語設定に合わせてアプリのバージョンやデバイス情報が自動入力されます。",
            feedbackSecSend = "フィードバックを送る",
            feedbackOpenFormBtn = "フィードバックフォームを開く",
            feedbackOpenFormSummary = "バージョンとデバイス情報を自動入力してブラウザでフォームを開きます",
            feedbackGithubIssuesBtn = "GitHub Issues で報告・確認する",
            feedbackGithubIssuesSummary = "公開リポジトリの Issue 一覧や技術的な不具合報告を開きます",
            feedbackSecTypes = "フィードバックの種類",
            feedbackTypeFeature = "機能の要望・アイデア",
            feedbackTypeFeatureDesc = "「こんな機能や設定があったら便利」というアイデア",
            feedbackTypeBug = "バグ・不具合の報告",
            feedbackTypeBugDesc = "接続できない、表示や入力がおかしい等の問題と再現手順",
            feedbackTypeOther = "ご感想・その他",
            feedbackTypeOtherDesc = "使い心地や分かりにくかった点など何でも",
            feedbackSecDiag = "自動入力される環境情報",
            feedbackDeviceInfoTitle = "デバイス・接続環境",
            feedbackCopyDiagBtn = "環境情報をクリップボードにコピー",
            feedbackCopyDiagSummary = "GitHub Issues 等へ貼り付けるためにバージョンと環境情報をコピーします",
            feedbackDiagCopiedToast = "環境情報をクリップボードにコピーしました",
            headsetLowVolumeToastFmt = "AURA本体のメディア音量が小さくなっています (%1\$d/%2\$d) — 音量を上げてください",
            hostUpdateBannerFmt = "PCホストの更新があります: v%1\$s（現在 v%2\$s）",
            hostUpdateNowBtn = "PCを更新",
            hostUpdateDownloadingFmt = "PCホストを更新中: v%1\$s をダウンロードしています (%2\$d%%)...",
            hostUpdateInstallingMsg = "PC側でインストール中（UACが出たら「はい」を押してください）...",
            hostUpdateDoneToastFmt = "PCホストが v%1\$s に更新されました",
            hostUpdateCheckRowTitle = "PCホストのアップデートを確認",
            hostUpdateCheckRowSummaryFmt = "接続中のPCホスト: %1\$s（タップして更新を確認）",
            hostUpdateUpToDateToastFmt = "PCホストは最新です (%1\$s)",
            hostUpdateFailedFmt = "PCホストの更新に失敗しました: %1\$s",
            hostManualUpdateBannerFmt = "PC側での手動インストーラー更新が必要です: v%1\$s（現在 v%2\$s）",
            hostOpenOnPcBtn = "PCで開く",
            hostSetupArm64Banner = "ARM64環境でx64版ホストが動作中です（ARM64版の再インストール推奨）",
            hostSetupInstallArm64Btn = "ARM64版を入れる",
            hostSetupVddMissingBanner = "PCに仮想ディスプレイ（MttVDD）が未導入のため、+仮想・AR専用が使えません",
            hostSetupVddOutdatedBannerFmt = "PCの仮想ディスプレイ（MttVDD）更新を推奨します: v%1\$s（現在 v%2\$s）",
            hostSetupInstallVddBtn = "PC側で導入",
            hostSetupSysServiceBanner = "PCのシステムサービス状態が不整合のため、UACやロック画面操作が効かない場合があります",
            hostSetupRepairServiceBtn = "PC側で修復",
            hostSetupAdbMissingBanner = "PC側でADBが見つかりません（USB有線・キーマウ共有が使えません）",
            hostSetupActionStartedToast = "PC側でセットアップ画面を開きました。PC画面のUAC・手順に従って完了してください",
            hostSetupActionFailedFmt = "PCセットアップ操作に失敗しました: %1\$s",
            appUpdateBannerFmt = "AURAアプリの更新があります: v%1\$s（現在 v%2\$s）",
            appUpdateOpenPlayBtn = "Playストアを開く",
            appSettingsSecHostProfile = "PCごとのモニタ構成保存",
            autoRestoreProfileTitle = "再接続時にこのPCのモニタ構成を自動復元",
            autoRestoreProfileSavedFmt = "保存済: %1\$s • 仮想%2\$d枚%3\$s",
            autoRestoreProfileNone = "未保存（モード切替・仮想モニタ調整・配置変更時に自動保存されます）",
            saveCurrentProfileNowBtn = "現在のモニタ構成をこのPC用に保存",
            saveCurrentProfileNowSummary = "現在の表示モード・仮想モニタの解像度/アスペクト比/DPI・配置を記憶します",
            profileSavedToastFmt = "%1\$s のモニタ構成を保存しました",
            restoreSavedProfileNowBtn = "保存済みのモニタ構成を今すぐ適用",
            restoringSavedProfileFmt = "%1\$s の保存済みモニタ構成を復元中...",
            clearSavedProfileBtn = "このPCの保存済み構成をリセット",
            profileClearedToastFmt = "%1\$s の保存済みモニタ構成をリセットしました",
            pcAudioOtherHostFmt = "PC音声: %1\$s",
            pcMicOtherHostFmt = "マイク -> %1\$s",
            pcKbOtherHostFmt = "PC操作→XR: %1\$s",
            switchRelayHostTitleFmt = "現在 %1\$s のキー・マウスを転送中",
            switchRelayToThisPcFmt = "転送元をこのPC (%1\$s) に切り替える",
            stopRelayBtn = "PC操作→XR を停止する",
            switchAudioHostTitleFmt = "現在 %1\$s のPC音声を再生中",
            switchAudioToThisPcFmt = "再生元をこのPC (%1\$s) に切り替える",
            stopAudioBtn = "PC音声をOFFにする",
            pcPickerScanningStatus = "ネットワーク上のPCをスキャン中...",
            pcPickerScanDoneFmt = "オンライン %1\$d台  •  保存済み %2\$d台",
            pcSecActive = "現在接続中・画面展開中",
            pcSecPaired = "ペアリング済みのPC",
            pcSecNearbyUnpaired = "近くの新規PC (未ペアリング)",
            pcStatusCurrentTargetFmt = "操作対象  •  %1\$s",
            pcStatusWindowsOpenFmt = "%1\$d画面を展開中",
            pcStatusOnlineReadyFmt = "オンライン (%1\$s)  •  タップで切替",
            pcStatusOfflineSavedFmt = "未検出  •  最終IP: %1\$s (タップで応答確認)",
            pcStatusUnpairedTapFmt = "未ペアリング (%1\$s)  •  タップでPINペアリング",
            pcForgetConfirmTitleFmt = "保存済みPC「%1\$s」を削除しますか？",
            pcForgetConfirmMsg = "このPCのペアリング情報と接続履歴を一覧から削除します。",
            pcForgetBtn = "削除",
            pcRemovedToastFmt = "%1\$s を一覧から削除しました",
            invalidIpFormatToast = "有効なIPアドレスまたはホスト名を入力してください",
            noOnlinePcTab = "オンラインのPCなし",
            tabUnpairedSuffix = "未ペアリング",
            pcPickerOnlineOnlyFmt = "オンラインのPC: %1\$d台",
            vddRequiredForModeToast = "このPCでは仮想ディスプレイドライバ (VDD) が未有効のため、AR専用モードと仮想モニタ追加は利用できません（ARM版Windows等では物理モニタ表示をご利用ください）",
            vddArm64UnsupportedToast = "Windows 11 ARM64のドライバ署名制限（WHQL必須）により、現在仮想モニタは利用できません（個別ウィンドウ配信・物理画面消灯は利用可能です）",
            arOnlyFallbackDimDialogTitle = "このPCでは仮想モニタを利用できません",
            arOnlyFallbackDimArm64Body = "Windows 11 ARM64の厳格なドライバ署名制限（WHQL必須）により、現在仮想ディスプレイドライバを導入できません。\n\nPC本体の画面を消してXR空間で作業したい場合は、仮想モニタ不要で使える「PC物理画面を消灯」をご利用ください。",
            arOnlyFallbackDimX64Body = "AR専用モードにはPC側の仮想ディスプレイドライバ（MttVDD）が必要です。\n\nPC側にMttVDDを導入するか、仮想モニタ不要ですぐ使える「PC物理画面を消灯」でPC本体の画面を暗転できます。",
            arOnlyFallbackEnableDimBtn = "物理画面を消灯する",
            streamFallbackH264Msg = "H.264 互換モードへ切り替えて再接続中...",
            streamHostErrorFmt = "PC側の画面取得/エンコードエラー (%1\$s) — 再試行中...",
            streamCaptureBlockedMsg = "PC画面を取得できません（PCがロック画面・画面スリープ中、またはモニタ消灯中の可能性があります）",
            pcKbShareShortBtn = "キーマウ共有",
            pcKbOtherShortFmt = "キーマウ: %1\$s",
            sidebarAddVirtBtn = "+ 仮想モニタ",
            sidebarOpenAllBtn = "全画面展開",
            sidebarCloseAllBtn = "全画面閉じる",
            copiedToAuraImageLabel = "画像をAURAへコピーしました",
            sharedToPcClipboardToast = "クリップボードへコピーし、接続中のPCへ送信しました",
            appSettingsSecClipboard = "クリップボード・スクショ自動同期",
            xrScreenshotSyncTitle = "AURAスクショの自動クリップボード同期",
            xrScreenshotSyncSummaryOn = "AURAで撮影したスクショをノー操作でAURAと接続PCのクリップボードへ自動転送します",
            xrScreenshotSyncSummaryNeedPerm = "タップして写真アクセス（「すべて許可」）を付与するとスクショ撮影時に自動転送します",
            xrScreenshotPermDialogTitle = "AURAスクショの自動クリップボード同期",
            xrScreenshotPermDialogMsg = "AURAでスクリーンショットを撮った瞬間にノー操作でPCのクリップボードへ自動転送するため、次の画面で写真へのアクセスを「すべて許可」にしてください。",
            xrScreenshotPermAllowBtn = "許可画面を開く",
            xrScreenshotPermLaterBtn = "あとで",
            xrScreenshotPermNeedAllowAllToast = "スクショの自動検知には「すべて許可」を選択してください",
            autoSyncedScreenshotToast = "スクショをクリップボードへ同期しました",
            multiPcColorBorderTitle = "複数PC同時表示時のモニター固有色枠",
            multiPcColorBorderSummary = "ペアリング済みPCごとに重複しない固有色を割り当て、2台以上のPCのモニターを同時表示しているときだけ枠を表示します",
            sidebarBlackoutOffBtn = "物理画面消灯",
            sidebarBlackoutOnBtn = "物理消灯: ON",
            sidebarPresetsBtn = "配置プリセット",
            blackoutActiveStatusFmt = "物理モニタを黒画消灯中 (%1\$s) — XR内でのみ表示・操作できます (解除: Ctrl+Alt+Shift+B)",
            blackoutUnsupportedFmt = "物理画面消灯エラー: %1\$s",
            presetsDialogTitle = "AR配置プリセット（全PC共通）",
            presetsDialogHint = "カードをタップでAR専用モード適用  •  長押しで削除ボタン表示",
            presetsSaveCurrentArBtn = "+ 現在のAR配置をカード保存",
            presetsSaveNeedArBtn = "保存はAR専用モード中に行えます",
            presetsSaveNeedArToast = "新しい配置の保存は、AR専用モードに切り替えて仮想画面を並べてから行ってください",
            presetsEmptyArMsg = "保存されたAR配置カードはまだありません。\nAR専用モードで仮想モニタを並べて「+ 現在のAR配置をカード保存」を押すと、全PC共通でワンタップ呼び出しできるようになります。",
            presetsSavedCardToast = "現在のAR配置をプリセットに追加しました",
            presetsAppliedCardToast = "AR配置プリセットを適用しました",
            presetsDeletedCardToast = "配置プリセットを削除しました",
            presetsDeleteCenterBtn = "削除",
            qrScanPopupBtn = "QRコード読取",
            setupExtra = SetupWizardStrings(
                setupBackBtn = "戻る",
                setupNextBtn = "次へ",
                setupLaterBtn = "あとで設定する",
                setupWelcomeTitle = "Desk2XR へようこそ",
                setupWelcomeDesc = "複数台の Windows PC モニタを Android XR の Home Space に並列展開し、空間上でシームレスに操作できます。",
                setupCameraReasonDesc = "カメラ権限は、PC 画面に表示されるペアリング用 QR コードを端末内で読み取るためだけに使用します。",
                setupCameraGrantedBadge = "カメラ権限 許可済み",
                setupCameraAllowBtn = "カメラを許可して次へ",
                setupCameraSkipBtn = "あとで（手動 IP 等で接続）",
                setupMediaTitle = "AURA スクショの PC 自動同期",
                setupMediaDesc = "AURA で撮ったスクリーンショットを自動で PC のクリップボードへ転送し、PC 側でそのまま Ctrl+V で貼り付けられます。",
                setupMediaHint = "次の画面で「すべて許可」を選ぶと、新しく撮ったスクショをノー操作で自動転送できます。",
                setupMediaGrantedBadge = "スクショ自動同期 有効",
                setupMediaAllowBtn = "写真アクセスを許可する",
                setupDevTitle = "PC キーマウ空間共有 ＆ USB 有線の解放（任意）",
                setupDevDesc = "Android の開発者向けオプションを ON にすると、PC に繋いだキーマウでの XR 空間操作と USB 有線配信が解放されます。",
                setupDevSafeNote = "そのまま（設定不要・Wi-Fi のみ）でも、複数 PC 画面表示・ハンド操作・AURA 直結 Bluetooth キーマウ操作・音声・ファイル共有はすべてご利用いただけます。",
                setupDevPerk1 = "・PC に繋がった 1 組のキーマウで、紫の XR 空間カーソルを使って他社アプリから別 PC まで横断操作",
                setupDevPerk2 = "・USB-C ケーブル 1 本での充電 ＆ 超低遅延・高画質（最大 200 Mbps）有線配信",
                setupDevPerk3 = "・PC キーボード入力時の文字入力方式（IME）自動切替",
                setupDevReadyBadge = "解放済み（USB 有線・PC キーマウ空間共有が利用可能です）",
                setupDevUnlockedNeedDebugBadge = "開発者向けオプション解放済み — あとはデバッグ設定を ON にしてください",
                setupDevUnlockedSubtitle = "「開発者向けオプション」が解放されました。接続方法に合わせて使う方を ON にしてください（両方 ON も可）。",
                setupDevSwitchUsbDesc = "・USB デバッグ → USB ケーブル接続に対応（USB 有線配信 ＋ キーマウ共有）。一度 ON にすれば維持されます。",
                setupDevSwitchWifiDesc = "・ワイヤレスデバッグ → Wi-Fi 接続に対応（無線での PC キーマウ共有）。",
                setupDevWifiAutoOffNote = "※「ワイヤレスデバッグ」は Android の仕様上、再起動や Wi-Fi 切断時に自動で OFF に戻ることがあります。Wi-Fi でキーマウ共有できないときは再度 ON にしてください。",
                setupDevReadyDetailFmt = "解放済み（USB デバッグ: %1\$s / ワイヤレスデバッグ: %2\$s）",
                setupDevOpenDevOptionsBtn = "「開発者向けオプション」を開く",
                setupDevOpenDeviceInfoBtn = "「デバイス情報」を開く（ビルド番号を 7 回タップ）",
                setupDevSkipBtn = "使わずに次へ（あとから設定画面でいつでも解放可能）",
                setupReadyTitle = "PC を接続する準備ができました",
                setupReadyDescFmt = "1. Windows PC で Desk2XR Host をダウンロードして起動\n   %1\$s\n2. PC 画面に出た QR コードを読み取ってペアリングします。",
                setupFinishQrBtn = "QR コードを読み取ってペアリング開始",
                setupFinishHomeBtn = "ホーム画面を開く",
                openInitialSetupBtn = "初期設定ガイドを開く",
                openInitialSetupSummary = "カメラ・スクショ同期・開発者モード解放の 4 ステップ案内をもう一度表示します",
                devModeStatusTitle = "開発者モード（PC キーマウ・USB 有線）",
                devModeStatusEnabled = "解放済み — サイドバーの「キーマウ共有」と USB 有線が使えます",
                devModeStatusUnlockedNeedDebug = "開発者向けオプション解放済み — USB デバッグまたはワイヤレスデバッグを ON にすると使えます",
                devModeStatusDisabled = "未解放 — タップして開発者モードを ON にすると PC キーマウ共有と USB 有線が解放されます（AURA 直結 Bluetooth マウスはこのまま使えます）",
                devModeNeedUsbTitle = "AURA 側で USB デバッグを ON にしてください",
                devModeNeedUsbMsg = "USB 接続で PC のキーマウを XR 空間カーソルとして使うには、隣の「開発者向けオプション」で「USB デバッグ」を ON にしてください。",
                devModeNeedWifiTitle = "AURA 側でワイヤレスデバッグを ON にしてください",
                devModeNeedWifiMsg = "Wi-Fi 経由で PC のキーマウを XR 空間カーソルとして使うには、隣の「開発者向けオプション」で「ワイヤレスデバッグ」を ON にしてください。\n※ワイヤレスデバッグは再起動や Wi-Fi 切断時に自動で OFF に戻ることがあります。",
                wirelessAdbPairTitle = "Wi-Fi キーマウ共有の初回ペアリング",
                wirelessAdbPairSteps = "1.「開発者向けオプション」→「ワイヤレスデバッグ」→「ペアリングコードによるデバイスのペア設定」を開きます。\n2. 下のポート番号が自動取得されたのを確認し、画面の 6 桁コードを入力して「ペアリングして開始」を押してください。",
                wirelessAdbOpenDevBtn = "「開発者向けオプション」を開く",
                wirelessAdbPortWait = "ペアリング用ポートを自動検出中（「コードによるペア設定」を開くと即取得します）...",
                wirelessAdbPortFoundFmt = "ペアリングポートを自動検出しました: %1\$d",
                wirelessAdbPortHint = "ポート番号",
                wirelessAdbCodeHint = "6桁のペアリングコード",
                wirelessAdbPairBtn = "ペアリングして開始",
                wirelessAdbPairingBusy = "PC ホストとペアリング中...",
                wirelessAdbPairSuccessToast = "ワイヤレスデバッグのペアリング完了 — キーマウ共有を開始します",
                wirelessAdbPairInvalidInput = "画面に表示されたポート番号と 6 桁のペアリングコードを入力してください",
                wirelessAdbPairFailedFmt = "ペアリングに失敗しました (%1\$s)。番号とポートをご確認の上もう一度お試しください。",
                aspect32x9 = "32:9 (スーパーウルトラワイド)",
                appUpdatePlayBannerFmt = "AURAアプリの更新が配信されています（現在 v%1\$s）",
                appUpdateOpenGithubBtn = "GitHubを開く",
                autoNormalizeAudioTitle = "PC音量の自動ラウドネス補正",
                autoNormalizeAudioSummary = "無音ノイズは増幅せず、音が小さいPCアプリを自動で聴きやすい100%基準へ揃えます（急な大音量は自動抑制）",
            ),
        ),
    )

    private fun compact(
        tapToDisplay: String,
        loadingDisplays: String,
        legendPhysical: String,
        legendVirtual: String,
        legendHint: String,
        appSubtitle: String,
        langBtnLabel: String,
        langAutoSystem: String,
        pcSearchingBtn: String,
        pcSelectPromptBtn: String,
        pcConnectedFmt: String,
        pcDisconnectedFmt: String,
        qrPairBtn: String,
        switchPcBtn: String,
        reloadBtn: String,
        onboardingTitle: String,
        onboardingStepsFmt: String,
        copyUrlBtn: String,
        urlCopiedToast: String,
        openPageBtn: String,
        browserOpenFailedToast: String,
        scanQrCtaBtn: String,
        autoDiscoverIpBtn: String,
        modeNormalBtn: String,
        modeArOnlyBtn: String,
        virtScreensLabel: String,
        monitorCountUnitFmt: String,
        virtCountZero: String,
        virtCountDialogTitle: String,
        expandAllMonitorsBtn: String,
        closeAllMonitorsBtn: String,
        connectHostFirstToast: String,
        pcAudioOn: String,
        pcAudioOff: String,
        boostStandard: String,
        boostPlusFmt: String,
        mutePcOn: String,
        mutePcOff: String,
        auraMicOn: String,
        auraMicOff: String,
        bitrateFmt: String,
        bitrateUsbFmt: String,
        viaUsbAdb: String,
        viaUsbLan: String,
        viaLanScan: String,
        searchingHosts: String,
        notConnectedHint: String,
        connectingToFmt: String,
        modeShortArOnly: String,
        modeShortNormal: String,
        connectedSummaryFmt: String,
        connectErrorFmt: String,
        selectPcTitle: String,
        rescanBtn: String,
        manualIpBtn: String,
        closeBtn: String,
        connectBtn: String,
        cancelBtn: String,
        pairBtn: String,
        qrDialogTitle: String,
        qrAlignHint: String,
        displayOnClose: String,
        displayOffOpen: String,
        fitOverflowWindowsBtn: String,
        aspectLockOn: String,
        aspectLockOff: String,
        inputModeTouch: String,
        inputModeMouse: String,
        screenCtrlOn: String,
        screenCtrlOff: String,
        rightClickArmed: String,
        rightClickArm: String,
        native1To1Size: String,
        softKbBtn: String,
        clipboardBtn: String,
        resyncBtn: String,
        appWindowsToggleFmt: String,
        settingsBtn: String,
        showingOnBtn: String,
        showingOffBtn: String,
        streamConnecting: String,
        streamReconnecting: String,
        addVirtualMonitorBtn: String,
        deleteVirtualMonitorBtn: String,
    ) = AppStrings(
        tapToDisplay = tapToDisplay,
        loadingDisplays = loadingDisplays,
        legendPhysical = legendPhysical,
        legendVirtual = legendVirtual,
        legendHint = legendHint,
        appSubtitle = appSubtitle,
        langBtnLabel = langBtnLabel,
        langAutoSystem = langAutoSystem,
        pcSearchingBtn = pcSearchingBtn,
        pcSelectPromptBtn = pcSelectPromptBtn,
        pcConnectedFmt = pcConnectedFmt,
        pcDisconnectedFmt = pcDisconnectedFmt,
        qrPairBtn = qrPairBtn,
        switchPcBtn = switchPcBtn,
        reloadBtn = reloadBtn,
        onboardingTitle = onboardingTitle,
        onboardingStepsFmt = onboardingStepsFmt,
        copyUrlBtn = copyUrlBtn,
        urlCopiedToast = urlCopiedToast,
        openPageBtn = openPageBtn,
        browserOpenFailedToast = browserOpenFailedToast,
        scanQrCtaBtn = scanQrCtaBtn,
        autoDiscoverIpBtn = autoDiscoverIpBtn,
        modeNormalBtn = modeNormalBtn,
        modeArOnlyBtn = modeArOnlyBtn,
        virtScreensLabel = virtScreensLabel,
        monitorCountUnitFmt = monitorCountUnitFmt,
        virtCountZero = virtCountZero,
        virtCountDialogTitle = virtCountDialogTitle,
        expandAllMonitorsBtn = expandAllMonitorsBtn,
        closeAllMonitorsBtn = closeAllMonitorsBtn,
        connectHostFirstToast = connectHostFirstToast,
        pcAudioOn = pcAudioOn,
        pcAudioOff = pcAudioOff,
        boostStandard = boostStandard,
        boostPlusFmt = boostPlusFmt,
        mutePcOn = mutePcOn,
        mutePcOff = mutePcOff,
        auraMicOn = auraMicOn,
        auraMicOff = auraMicOff,
        bitrateFmt = bitrateFmt,
        bitrateUsbFmt = bitrateUsbFmt,
        viaUsbAdb = viaUsbAdb,
        viaUsbLan = viaUsbLan,
        viaLanScan = viaLanScan,
        searchingHosts = searchingHosts,
        notConnectedHint = notConnectedHint,
        connectingToFmt = connectingToFmt,
        modeShortArOnly = modeShortArOnly,
        modeShortNormal = modeShortNormal,
        connectedSummaryFmt = connectedSummaryFmt,
        connectErrorFmt = connectErrorFmt,
        selectPcTitle = selectPcTitle,
        rescanBtn = rescanBtn,
        manualIpBtn = manualIpBtn,
        closeBtn = closeBtn,
        connectBtn = connectBtn,
        cancelBtn = cancelBtn,
        pairBtn = pairBtn,
        qrDialogTitle = qrDialogTitle,
        qrAlignHint = qrAlignHint,
        displayOnClose = displayOnClose,
        displayOffOpen = displayOffOpen,
        fitOverflowWindowsBtn = fitOverflowWindowsBtn,
        aspectLockOn = aspectLockOn,
        aspectLockOff = aspectLockOff,
        inputModeTouch = inputModeTouch,
        inputModeMouse = inputModeMouse,
        screenCtrlOn = screenCtrlOn,
        screenCtrlOff = screenCtrlOff,
        rightClickArmed = rightClickArmed,
        rightClickArm = rightClickArm,
        native1To1Size = native1To1Size,
        softKbBtn = softKbBtn,
        clipboardBtn = clipboardBtn,
        resyncBtn = resyncBtn,
        appWindowsToggleFmt = appWindowsToggleFmt,
        settingsBtn = settingsBtn,
        showingOnBtn = showingOnBtn,
        showingOffBtn = showingOffBtn,
        streamConnecting = streamConnecting,
        streamReconnecting = streamReconnecting,
        addVirtualMonitorBtn = addVirtualMonitorBtn,
        deleteVirtualMonitorBtn = deleteVirtualMonitorBtn,
        settingsExtra = AppSettingsStrings(
            appSettingsTitle = settingsBtn,
            languageTitle = langBtnLabel,
            appSettingsCatConnection = selectPcTitle,
            qrPairMenuBtn = qrPairBtn,
        ),
    )

    private val tables: Map<String, AppStrings> = mapOf(
        "ja" to jaStrings,
        "en" to enStrings,
        "zh-CN" to compact(
            "点击显示", "正在获取显示器信息...", "物理", "虚拟", "粗框=显示中 (右上齿轮可单独设置)",
            "  Android XR 多窗口电脑串流", "语言", "自动 (系统语言)",
            "PC: 自动搜索中...", "PC: 点击选择电脑  ▾", "PC: %1\$s  •  已连接 (%2\$s)  ▾", "PC: %1\$s  •  未连接 (%2\$s)  ▾",
            "扫码配对", "切换PC", "刷新",
            "首次连接电脑设置", "1. 在 Windows 电脑下载并启动 Desk2XR Host\n   发布页面: %1\$s\n2. 电脑端启动后将显示配对二维码\n3. 点击下方按钮用 AURA 相机扫描电脑屏幕上的二维码",
            "复制链接", "已复制电脑端下载链接", "打开下载页", "无法打开浏览器，请复制链接在电脑上打开", "用相机扫描二维码配对", "自动搜索 / IP连接",
            "显示模式: 物理+虚拟 (正常)", "显示模式: 仅AR (关闭物理屏)", "  虚拟屏:", "%1\$d块", "0块 (无虚拟屏)", "虚拟显示器数量",
            "全部展开显示", "全部关闭", "请先连接电脑主机以获取显示器列表",
            "PC音频: AURA开启", "PC音频: 关闭", "音量: 标准", "音量: +%1\$ddB", "PC静音: 开启", "PC静音: 关闭", "AURA麦克风: 开启", "AURA麦克风: 关闭",
            "画质: %1\$d Mbps", "画质: %1\$d Mbps (USB推荐)", "USB有线 (ADB)", "USB有线 (LAN)", "局域网扫描",
            "正在搜索电脑主机...", "未连接 — 请在电脑启动 Desk2XR Host 并点击「用相机扫描二维码配对」", "正在连接 %1\$s...", "仅AR", "正常",
            "已连接 (%1\$s | %2\$s | %3\$s) | 显示器 %4\$d / 窗口 %5\$d", "连接错误 (%1\$s): %2\$s",
            "选择电脑主机", "重新扫描", "手动添加IP...", "关闭", "连接", "取消", "配对",
            "扫描二维码配对", "请将电脑屏幕上的二维码对准中央框内",
            "显示: 开启 (关闭)", "显示: 关闭 (打开)", "将超出窗口收进屏幕", "锁定纵横比: 开", "锁定纵横比: 关",
            "输入模式: 触控", "输入模式: 鼠标", "屏幕操作: 开", "屏幕操作: 关 (仅观看)",
            "右键: 已预备", "预备右键", "1:1 原生大小", "软键盘", "剪贴板", "重新同步",
            "单个应用窗口 (%1\$d) %2\$s", "设置", "显示中 ON", "已关闭 OFF", "连接中...", "重连中...",
            "添加虚拟显示器", "删除此虚拟显示器"
        ),
        "zh-TW" to compact(
            "點擊顯示", "正在取得顯示器資訊...", "實體", "虛擬", "粗框=顯示中 (右上齒輪可個別設定)",
            "  Android XR 多視窗電腦串流", "語言", "自動 (系統語言)",
            "PC: 自動搜尋中...", "PC: 點擊選擇電腦  ▾", "PC: %1\$s  •  已連線 (%2\$s)  ▾", "PC: %1\$s  •  未連線 (%2\$s)  ▾",
            "QR配對", "切換PC", "重新整理",
            "首次連線電腦設定", "1. 在 Windows 電腦下載並啟動 Desk2XR Host\n   下載頁面: %1\$s\n2. 電腦端啟動後將顯示配對 QR Code\n3. 點擊下方按鈕用 AURA 相機掃描電腦螢幕上的 QR Code",
            "複製網址", "已複製電腦端下載網址", "開啟下載頁", "無法開啟瀏覽器，請複製網址並在電腦上開啟", "用相機掃描 QR Code 配對", "自動搜尋 / IP連線",
            "顯示模式: 實體+虛擬 (一般)", "顯示模式: 僅AR (關閉實體螢幕)", "  虛擬螢幕:", "%1\$d個", "0個 (無虛擬螢幕)", "虛擬顯示器數量",
            "全部展開顯示", "全部關閉", "請先連線電腦主機以取得顯示器清單",
            "PC音訊: AURA開啟", "PC音訊: 關閉", "音量: 標準", "音量: +%1\$ddB", "PC靜音: 開啟", "PC靜音: 關閉", "AURA麥克風: 開啟", "AURA麥克風: 關閉",
            "畫質: %1\$d Mbps", "畫質: %1\$d Mbps (USB建議)", "USB有線 (ADB)", "USB有線 (LAN)", "區域網路掃描",
            "正在搜尋電腦主機...", "未連線 — 請在電腦啟動 Desk2XR Host 並點擊「用相機掃描 QR Code 配對」", "正在連線 %1\$s...", "僅AR", "一般",
            "已連線 (%1\$s | %2\$s | %3\$s) | 顯示器 %4\$d / 視窗 %5\$d", "連線錯誤 (%1\$s): %2\$s",
            "選擇電腦主機", "重新掃描", "手動新增IP...", "關閉", "連線", "取消", "配對",
            "掃描 QR Code 配對", "請將電腦螢幕上的 QR Code 對準中央框內",
            "顯示: 開啟 (關閉)", "顯示: 關閉 (開啟)", "將超出視窗收進螢幕", "鎖定長寬比: 開", "鎖定長寬比: 關",
            "輸入模式: 觸控", "輸入模式: 滑鼠", "螢幕操作: 開", "螢幕操作: 關 (僅觀看)",
            "右鍵: 已預約", "預約右鍵", "1:1 原生尺寸", "軟鍵盤", "剪貼簿", "重新同步",
            "個別應用視窗 (%1\$d) %2\$s", "設定", "顯示中 ON", "已關閉 OFF", "連線中...", "重連中...",
            "新增虛擬顯示器", "刪除此虛擬顯示器"
        ),
        "ko" to compact(
            "탭하여 표시", "디스플레이 정보를 불러오는 중...", "물리", "가상", "굵은 테두리=표시 중 (우측 상단 톱니바퀴로 설정)",
            "  Android XR 멀티 윈도우 PC 스트리밍", "언어", "자동 (시스템 설정)",
            "PC: 자동 검색 중...", "PC: 탭하여 PC 선택  ▾", "PC: %1\$s  •  연결됨 (%2\$s)  ▾", "PC: %1\$s  •  연결 안 됨 (%2\$s)  ▾",
            "QR 페어링", "PC 전환", "새로고침",
            "첫 PC 연결 설정", "1. Windows PC에 Desk2XR Host를 다운로드하여 실행하세요\n   배포 페이지: %1\$s\n2. PC에서 실행하면 페어링용 QR 코드가 표시됩니다\n3. 아래 버튼을 눌러 AURA 카메라로 PC 화면의 QR 코드를 스캔하세요",
            "URL 복사", "PC 호스트 다운로드 URL 복사됨", "배포 페이지 열기", "브라우저를 열 수 없습니다. URL을 복사해 PC에서 여세요", "카메라로 QR 코드 스캔하여 페어링", "자동 검색 / IP 연결",
            "표시 모드: 물리+가상 (일반)", "표시 모드: AR 전용 (물리 끄기)", "  가상 화면:", "%1\$d개", "0개 (가상 없음)", "가상 모니터 수",
            "모든 모니터 열기", "모든 모니터 닫기", "먼저 호스트에 연결하여 모니터 목록을 가져오세요",
            "PC 오디오: AURA 켜짐", "PC 오디오: 끔", "음량: 표준", "음량: +%1\$ddB", "PC 음소거: 켜짐", "PC 음소거: 끔", "AURA 마이크: PC 켜짐", "AURA 마이크: 끔",
            "화질: %1\$d Mbps", "화질: %1\$d Mbps (USB 권장)", "USB 유선 (ADB)", "USB 유선 (LAN)", "LAN 스캔",
            "PC 호스트 검색 중...", "연결 안 됨 — PC에서 Desk2XR Host를 실행하고 \"카메라로 QR 코드 스캔하여 페어링\"을 누르세요", "%1\$s에 연결 중...", "AR 전용", "일반",
            "연결됨 (%1\$s | %2\$s | %3\$s) | 모니터 %4\$d / 창 %5\$d", "연결 오류 (%1\$s): %2\$s",
            "연결할 PC 선택", "다시 스캔", "IP 수동 추가...", "닫기", "연결", "취소", "페어링",
            "QR 코드로 PC 페어링", "PC 화면의 QR 코드를 중앙 사각형 안에 맞추세요",
            "표시: 켜짐 (닫기)", "표시: 꺼짐 (열기)", "벗어난 창을 화면 안에 맞추기", "화면 비율 고정: 켜짐", "화면 비율 고정: 꺼짐",
            "입력 모드: 터치", "입력 모드: 마우스", "화면 조작: 켜짐", "화면 조작: 꺼짐 (보기 전용)",
            "우클릭: 예약됨", "우클릭 예약", "1:1 원본 크기", "소프트 키보드", "클립보드", "재동기화",
            "개별 앱 창 (%1\$d) %2\$s", "설정", "표시 중 ON", "꺼짐 OFF", "연결 중...", "재연결 중...",
            "가상 모니터 추가", "이 가상 모니터 삭제"
        ),
        "de" to compact(
            "Zum Anzeigen tippen", "Anzeigen werden geladen...", "Physisch", "Virtuell", "Dicker Rahmen = Aktiv (Zahnrad oben rechts)",
            "  Android XR Multi-Fenster-PC-Streaming", "Sprache", "Auto (Systemsprache)",
            "PC: Suche läuft...", "PC: Tippen zur Auswahl  ▾", "PC: %1\$s  •  Verbunden (%2\$s)  ▾", "PC: %1\$s  •  Getrennt (%2\$s)  ▾",
            "QR-Kopplung", "PC wechseln", "Neu laden",
            "Ersteinrichtung der PC-Verbindung", "1. Laden Sie Desk2XR Host auf Ihrem Windows-PC herunter und starten Sie ihn\n   Download: %1\$s\n2. Auf dem PC wird ein QR-Code angezeigt\n3. Tippen Sie unten, um den QR-Code mit der AURA-Kamera zu scannen",
            "URL kopieren", "PC-Download-URL kopiert", "Seite öffnen", "Browser konnte nicht geöffnet werden. URL auf dem PC öffnen", "QR-Code mit Kamera scannen", "Auto-Suche / IP",
            "Modus: Physisch + Virtuell", "Modus: Nur AR (Physisch aus)", "  Virtuell:", "%1\$d", "0 (Keine virtuellen)", "Virtuelle Monitore",
            "Alle öffnen", "Alle schließen", "Bitte zuerst mit einem Host verbinden",
            "PC-Audio: AURA AN", "PC-Audio: AUS", "Lautst.: Standard", "Lautst.: +%1\$ddB", "PC stumm: AN", "PC stumm: AUS", "AURA-Mikro: AN", "AURA-Mikro: AUS",
            "Qualität: %1\$d Mbps", "Qualität: %1\$d Mbps (USB)", "USB-Kabel (ADB)", "USB-Kabel (LAN)", "LAN-Scan",
            "Suche nach PC-Hosts...", "Nicht verbunden — Desk2XR Host auf dem PC starten und QR scannen", "Verbinde mit %1\$s...", "Nur AR", "Normal",
            "Verbunden (%1\$s | %2\$s | %3\$s) | %4\$d Monitore / %5\$d Fenster", "Verbindungsfehler (%1\$s): %2\$s",
            "PC-Host wählen", "Neu scannen", "IP hinzufügen...", "Schließen", "Verbinden", "Abbrechen", "Koppeln",
            "QR-Code scannen", "QR-Code auf dem PC-Bildschirm im Rahmen ausrichten",
            "Anzeige: AN (Schließen)", "Anzeige: AUS (Öffnen)", "Überstehende Fenster einpassen", "Seitenverhältnis: AN", "Seitenverhältnis: AUS",
            "Eingabe: Touch", "Eingabe: Maus", "Steuerung: AN", "Steuerung: AUS (Nur Ansicht)",
            "Rechtsklick: Aktiv", "Rechtsklick", "Nativ 1:1", "Tastatur", "Zwischenablage", "Resync",
            "App-Fenster (%1\$d) %2\$s", "Einst.", "Aktiv AN", "Aus OFF", "Verbinde...", "Neu verbinden...",
            "Virtuellen Monitor hinzufügen", "Virtuellen Monitor entfernen"
        ),
        "fr" to compact(
            "Toucher pour afficher", "Chargement des écrans...", "Physique", "Virtuel", "Bord épais = Actif (Engrenage en haut à droite)",
            "  Streaming PC multi-fenêtres Android XR", "Langue", "Auto (Système)",
            "PC: Recherche...", "PC: Toucher pour choisir  ▾", "PC: %1\$s  •  Connecté (%2\$s)  ▾", "PC: %1\$s  •  Déconnecté (%2\$s)  ▾",
            "Jumelage QR", "Changer PC", "Actualiser",
            "Configuration initiale PC", "1. Téléchargez et lancez Desk2XR Host sur votre PC Windows\n   Page: %1\$s\n2. Un QR code apparaît sur l'écran du PC\n3. Appuyez ci-dessous pour scanner le QR code avec la caméra AURA",
            "Copier l'URL", "URL de téléchargement copiée", "Ouvrir la page", "Impossible d'ouvrir le navigateur", "Scanner le QR code avec la caméra", "Auto / IP",
            "Mode: Physique + Virtuel", "Mode: AR seul (Physique off)", "  Virtuels:", "%1\$d", "0 (Aucun virtuel)", "Écrans virtuels",
            "Tout ouvrir", "Tout fermer", "Connectez-vous d'abord à un hôte",
            "Audio PC: AURA ON", "Audio PC: OFF", "Vol: Standard", "Vol: +%1\$ddB", "Muet PC: ON", "Muet PC: OFF", "Micro AURA: ON", "Micro AURA: OFF",
            "Qualité: %1\$d Mbps", "Qualité: %1\$d Mbps (USB)", "USB filaire (ADB)", "USB filaire (LAN)", "Scan LAN",
            "Recherche d'hôtes PC...", "Non connecté — Lancez Desk2XR Host sur PC et scannez le QR code", "Connexion à %1\$s...", "AR seul", "Normal",
            "Connecté (%1\$s | %2\$s | %3\$s) | %4\$d écrans / %5\$d fenêtres", "Erreur (%1\$s): %2\$s",
            "Choisir un PC", "Scanner", "Ajouter IP...", "Fermer", "Connecter", "Annuler", "Jumeler",
            "Scanner le QR code", "Alignez le QR code du PC dans le cadre",
            "Affichage: ON (Fermer)", "Affichage: OFF (Ouvrir)", "Ajuster les fenêtres", "Ratio verrouillé: ON", "Ratio verrouillé: OFF",
            "Entrée: Tactile", "Entrée: Souris", "Contrôle: ON", "Contrôle: OFF (Lecture seule)",
            "Clic droit: Prêt", "Clic droit", "Taille 1:1", "Clavier", "Presse-papiers", "Resync",
            "Fenêtres d'apps (%1\$d) %2\$s", "Réglages", "Actif ON", "Fermé OFF", "Connexion...", "Reconnexion...",
            "Ajouter écran virtuel", "Supprimer écran virtuel"
        ),
        "es" to compact(
            "Toca para mostrar", "Cargando pantallas...", "Físico", "Virtual", "Borde grueso = Activo (Engranaje arriba derecha)",
            "  Streaming PC multiventana Android XR", "Idioma", "Auto (Sistema)",
            "PC: Buscando...", "PC: Toca para elegir PC  ▾", "PC: %1\$s  •  Conectado (%2\$s)  ▾", "PC: %1\$s  •  Desconectado (%2\$s)  ▾",
            "Vincular QR", "Cambiar PC", "Recargar",
            "Configuración inicial de PC", "1. Descarga e inicia Desk2XR Host en tu PC Windows\n   Página: %1\$s\n2. Aparecerá un código QR en la pantalla del PC\n3. Pulsa abajo para escanear el QR con la cámara de AURA",
            "Copiar URL", "URL copiada", "Abrir página", "No se pudo abrir el navegador", "Escanear código QR con cámara", "Auto / IP",
            "Modo: Físico + Virtual", "Modo: Solo AR (Físico off)", "  Virtuales:", "%1\$d", "0 (Sin virtuales)", "Monitores virtuales",
            "Abrir todos", "Cerrar todos", "Conéctate primero a un PC",
            "Audio PC: AURA ON", "Audio PC: OFF", "Vol: Estándar", "Vol: +%1\$ddB", "Silenciar PC: ON", "Silenciar PC: OFF", "Mic AURA: ON", "Mic AURA: OFF",
            "Calidad: %1\$d Mbps", "Calidad: %1\$d Mbps (USB)", "USB cable (ADB)", "USB cable (LAN)", "Escaneo LAN",
            "Buscando hosts PC...", "Sin conexión — Inicia Desk2XR Host en el PC y escanea el QR", "Conectando a %1\$s...", "Solo AR", "Normal",
            "Conectado (%1\$s | %2\$s | %3\$s) | %4\$d monitores / %5\$d ventanas", "Error (%1\$s): %2\$s",
            "Seleccionar PC", "Reescanear", "Añadir IP...", "Cerrar", "Conectar", "Cancelar", "Vincular",
            "Escanear código QR", "Alinea el código QR del PC dentro del marco",
            "Pantalla: ON (Cerrar)", "Pantalla: OFF (Abrir)", "Ajustar ventanas", "Fijar aspecto: ON", "Fijar aspecto: OFF",
            "Entrada: Táctil", "Entrada: Ratón", "Control: ON", "Control: OFF (Solo ver)",
            "Clic der.: Listo", "Clic derecho", "Tamaño 1:1", "Teclado", "Portapapeles", "Resincronizar",
            "Ventanas de apps (%1\$d) %2\$s", "Ajustes", "Activo ON", "Cerrado OFF", "Conectando...", "Reconectando...",
            "Añadir monitor virtual", "Eliminar monitor virtual"
        ),
        "it" to compact(
            "Tocca per mostrare", "Caricamento schermi...", "Fisico", "Virtuale", "Bordo spesso = Attivo (Ingranaggio in alto a destra)",
            "  Streaming PC multi-finestra Android XR", "Lingua", "Auto (Sistema)",
            "PC: Ricerca...", "PC: Tocca per scegliere  ▾", "PC: %1\$s  •  Connesso (%2\$s)  ▾", "PC: %1\$s  •  Disconnesso (%2\$s)  ▾",
            "Abbina QR", "Cambia PC", "Ricarica",
            "Configurazione iniziale PC", "1. Scarica e avvia Desk2XR Host su Windows\n   Pagina: %1\$s\n2. Apparirà un codice QR sullo schermo del PC\n3. Tocca sotto per scansionare il QR con la fotocamera AURA",
            "Copia URL", "URL copiato", "Apri pagina", "Impossibile aprire il browser", "Scansiona QR con fotocamera", "Auto / IP",
            "Modalità: Fisico + Virtuale", "Modalità: Solo AR (Fisico off)", "  Virtuali:", "%1\$d", "0 (Nessuno)", "Monitor virtuali",
            "Apri tutti", "Chiudi tutti", "Connettiti prima a un PC",
            "Audio PC: AURA ON", "Audio PC: OFF", "Vol: Standard", "Vol: +%1\$ddB", "Muto PC: ON", "Muto PC: OFF", "Mic AURA: ON", "Mic AURA: OFF",
            "Qualità: %1\$d Mbps", "Qualità: %1\$d Mbps (USB)", "Cavo USB (ADB)", "Cavo USB (LAN)", "Scansione LAN",
            "Ricerca host PC...", "Non connesso — Avvia Desk2XR Host su PC e scansiona il QR", "Connessione a %1\$s...", "Solo AR", "Normale",
            "Connesso (%1\$s | %2\$s | %3\$s) | %4\$d monitor / %5\$d finestre", "Errore (%1\$s): %2\$s",
            "Seleziona PC", "Ripeti scansione", "Aggiungi IP...", "Chiudi", "Connetti", "Annulla", "Abbina",
            "Scansiona codice QR", "Allinea il QR del PC nel riquadro",
            "Schermo: ON (Chiudi)", "Schermo: OFF (Apri)", "Adatta finestre", "Blocca proporzioni: ON", "Blocca proporzioni: OFF",
            "Input: Touch", "Input: Mouse", "Controllo: ON", "Controllo: OFF (Solo vista)",
            "Tasto destro: Pronto", "Tasto destro", "Dimensione 1:1", "Tastiera", "Appunti", "Risincronizza",
            "Finestre app (%1\$d) %2\$s", "Impost.", "Attivo ON", "Chiuso OFF", "Connessione...", "Riconnessione...",
            "Aggiungi monitor virtuale", "Rimuovi monitor virtuale"
        ),
        "pt" to compact(
            "Toque para exibir", "Carregando telas...", "Físico", "Virtual", "Borda espessa = Ativo (Engrenagem no topo)",
            "  Streaming PC multi-janela Android XR", "Idioma", "Auto (Sistema)",
            "PC: Buscando...", "PC: Toque para escolher  ▾", "PC: %1\$s  •  Conectado (%2\$s)  ▾", "PC: %1\$s  •  Desconectado (%2\$s)  ▾",
            "Parear QR", "Trocar PC", "Recarregar",
            "Configuração inicial do PC", "1. Baixe e abra o Desk2XR Host no Windows\n   Página: %1\$s\n2. Um QR code aparecerá na tela do PC\n3. Toque abaixo para ler o QR com a câmera AURA",
            "Copiar URL", "URL copiado", "Abrir página", "Não foi possível abrir o navegador", "Ler QR Code com câmera", "Auto / IP",
            "Modo: Físico + Virtual", "Modo: Só AR (Físico off)", "  Virtuais:", "%1\$d", "0 (Sem virtuais)", "Monitores virtuais",
            "Abrir todos", "Fechar todos", "Conecte-se a um PC primeiro",
            "Áudio PC: AURA ON", "Áudio PC: OFF", "Vol: Padrão", "Vol: +%1\$ddB", "Mudo PC: ON", "Mudo PC: OFF", "Mic AURA: ON", "Mic AURA: OFF",
            "Qualidade: %1\$d Mbps", "Qualidade: %1\$d Mbps (USB)", "Cabo USB (ADB)", "Cabo USB (LAN)", "Busca LAN",
            "Buscando PCs...", "Desconectado — Abra o Desk2XR Host no PC e leia o QR", "Conectando a %1\$s...", "Só AR", "Normal",
            "Conectado (%1\$s | %2\$s | %3\$s) | %4\$d monitores / %5\$d janelas", "Erro (%1\$s): %2\$s",
            "Selecionar PC", "Rebuscar", "Adicionar IP...", "Fechar", "Conectar", "Cancelar", "Parear",
            "Ler QR Code", "Alinhe o QR code do PC dentro do quadro",
            "Tela: ON (Fechar)", "Tela: OFF (Abrir)", "Ajustar janelas", "Travar proporção: ON", "Travar proporção: OFF",
            "Entrada: Toque", "Entrada: Mouse", "Controle: ON", "Controle: OFF (Só ver)",
            "Botão dir.: Pronto", "Botão direito", "Tamanho 1:1", "Teclado", "Área transf.", "Ressinc.",
            "Janelas de apps (%1\$d) %2\$s", "Config.", "Ativo ON", "Fechado OFF", "Conectando...", "Reconectando...",
            "Adicionar monitor virtual", "Remover monitor virtual"
        ),
        "nl" to compact(
            "Tik om te tonen", "Schermen laden...", "Fysiek", "Virtueel", "Dikke rand = Actief (Tandwiel rechtsboven)",
            "  Android XR multi-venster PC-streaming", "Taal", "Auto (Systeem)",
            "PC: Zoeken...", "PC: Tik om PC te kiezen  ▾", "PC: %1\$s  •  Verbonden (%2\$s)  ▾", "PC: %1\$s  •  Niet verbonden (%2\$s)  ▾",
            "QR-koppeling", "Wissel PC", "Herladen",
            "Eerste PC-configuratie", "1. Download en start Desk2XR Host op Windows\n   Pagina: %1\$s\n2. Er verschijnt een QR-code op het PC-scherm\n3. Tik hieronder om de QR-code te scannen",
            "Kopieer URL", "URL gekopieerd", "Open pagina", "Kan browser niet openen", "QR-code scannen met camera", "Auto / IP",
            "Modus: Fysiek + Virtueel", "Modus: Alleen AR (Fysiek uit)", "  Virtueel:", "%1\$d", "0 (Geen virtueel)", "Virtuele schermen",
            "Alles openen", "Alles sluiten", "Verbind eerst met een PC",
            "PC-audio: AURA AAN", "PC-audio: UIT", "Vol: Standaard", "Vol: +%1\$ddB", "PC dempen: AAN", "PC dempen: UIT", "AURA mic: AAN", "AURA mic: UIT",
            "Kwaliteit: %1\$d Mbps", "Kwaliteit: %1\$d Mbps (USB)", "USB-kabel (ADB)", "USB-kabel (LAN)", "LAN-scan",
            "Zoeken naar PC-hosts...", "Niet verbonden — Start Desk2XR Host op PC en scan QR", "Verbinden met %1\$s...", "Alleen AR", "Normaal",
            "Verbonden (%1\$s | %2\$s | %3\$s) | %4\$d schermen / %5\$d vensters", "Fout (%1\$s): %2\$s",
            "Kies PC", "Opnieuw scannen", "IP toevoegen...", "Sluiten", "Verbinden", "Annuleren", "Koppelen",
            "QR-code scannen", "Lijn de QR-code op uw PC uit in het kader",
            "Scherm: AAN (Sluiten)", "Scherm: UIT (Openen)", "Vensters inpassen", "Beeldverhouding: AAN", "Beeldverhouding: UIT",
            "Invoer: Touch", "Invoer: Muis", "Bediening: AAN", "Bediening: UIT (Alleen zien)",
            "Rechterklik: Klaar", "Rechterklik", "Ware grootte 1:1", "Toetsenbord", "Klembord", "Hersync",
            "App-vensters (%1\$d) %2\$s", "Inst.", "Actief AAN", "Uit UIT", "Verbinden...", "Opnieuw verbinden...",
            "Virtueel scherm toevoegen", "Virtueel scherm verwijderen"
        ),
        "ru" to compact(
            "Нажмите для показа", "Загрузка экранов...", "Физич.", "Вирт.", "Толстая рамка = Активен (Шестерёнка справа)",
            "  Многооконный стриминг ПК для Android XR", "Язык", "Авто (Система)",
            "ПК: Поиск...", "ПК: Нажмите для выбора  ▾", "ПК: %1\$s  •  Подключен (%2\$s)  ▾", "ПК: %1\$s  •  Отключен (%2\$s)  ▾",
            "QR-пара", "Сменить ПК", "Обновить",
            "Первая настройка ПК", "1. Скачайте и запустите Desk2XR Host на Windows\n   Страница: %1\$s\n2. На экране ПК появится QR-код\n3. Нажмите ниже, чтобы отсканировать QR камерой AURA",
            "Копировать URL", "URL скопирован", "Открыть страницу", "Не удалось открыть браузер", "Сканировать QR камерой", "Авто / IP",
            "Режим: Физич. + Вирт.", "Режим: Только AR (Физич. выкл)", "  Виртуальные:", "%1\$d", "0 (Без вирт.)", "Виртуальные экраны",
            "Открыть все", "Закрыть все", "Сначала подключитесь к ПК",
            "Звук ПК: AURA ВКЛ", "Звук ПК: ВЫКЛ", "Громк.: Станд.", "Громк.: +%1\$ddB", "Без звука ПК: ВКЛ", "Без звука ПК: ВЫКЛ", "Микрофон AURA: ВКЛ", "Микрофон AURA: ВЫКЛ",
            "Качество: %1\$d Mbps", "Качество: %1\$d Mbps (USB)", "USB-кабель (ADB)", "USB-кабель (LAN)", "Скан LAN",
            "Поиск хостов ПК...", "Не подключено — Запустите Desk2XR Host на ПК и отсканируйте QR", "Подключение к %1\$s...", "Только AR", "Обычный",
            "Подключено (%1\$s | %2\$s | %3\$s) | %4\$d экранов / %5\$d окон", "Ошибка (%1\$s): %2\$s",
            "Выбор ПК", "Повторить", "Добавить IP...", "Закрыть", "Подключить", "Отмена", "Связать",
            "Сканирование QR-кода", "Поместите QR-код на экране ПК в рамку",
            "Экран: ВКЛ (Закрыть)", "Экран: ВЫКЛ (Открыть)", "Вместить окна", "Пропорции: ВКЛ", "Пропорции: ВЫКЛ",
            "Ввод: Касание", "Ввод: Мышь", "Управление: ВКЛ", "Управление: ВЫКЛ (Просмотр)",
            "ПКМ: Готово", "ПКМ", "Размер 1:1", "Клавиатура", "Буфер", "Синхр.",
            "Окна программ (%1\$d) %2\$s", "Настр.", "Активен ON", "Закрыт OFF", "Подключение...", "Переподключение...",
            "Добавить вирт. монитор", "Удалить вирт. монитор"
        ),
        "uk" to compact(
            "Натисніть для показу", "Завантаження екранів...", "Фізич.", "Вірт.", "Товста рамка = Активний (Шестерня праворуч)",
            "  Багатовіконний стрімінг ПК для Android XR", "Мова", "Авто (Система)",
            "ПК: Пошук...", "ПК: Натисніть для вибору  ▾", "ПК: %1\$s  •  Підключено (%2\$s)  ▾", "ПК: %1\$s  •  Відключено (%2\$s)  ▾",
            "QR-пара", "Змінити ПК", "Оновити",
            "Перше налаштування ПК", "1. Завантажте та запустіть Desk2XR Host на Windows\n   Сторінка: %1\$s\n2. На екрані ПК з'явиться QR-код\n3. Натисніть нижче, щоб відсканувати QR камерою AURA",
            "Копіювати URL", "URL скопійовано", "Відкрити сторінку", "Не вдалося відкрити браузер", "Сканувати QR камерою", "Авто / IP",
            "Режим: Фізич. + Вірт.", "Режим: Лише AR (Фізич. вимк)", "  Віртуальні:", "%1\$d", "0 (Без вірт.)", "Віртуальні екрани",
            "Відкрити всі", "Закрити всі", "Спочатку підключіться до ПК",
            "Звук ПК: AURA УВІМК", "Звук ПК: ВИМК", "Гучн.: Станд.", "Гучн.: +%1\$ddB", "Тиша ПК: УВІМК", "Тиша ПК: ВИМК", "Мікрофон AURA: УВІМК", "Мікрофон AURA: ВИМК",
            "Якість: %1\$d Mbps", "Якість: %1\$d Mbps (USB)", "USB-кабель (ADB)", "USB-кабель (LAN)", "Скан LAN",
            "Пошук хостів ПК...", "Не підключено — Запустіть Desk2XR Host на ПК і відскануйте QR", "Підключення до %1\$s...", "Лише AR", "Звичайний",
            "Підключено (%1\$s | %2\$s | %3\$s) | %4\$d екранів / %5\$d вікон", "Помилка (%1\$s): %2\$s",
            "Вибір ПК", "Повторити", "Додати IP...", "Закрити", "Підключити", "Скасувати", "Поєднати",
            "Сканування QR-коду", "Розмістіть QR-код з екрана ПК у рамці",
            "Екран: УВІМК (Закрити)", "Екран: ВИМК (Відкрити)", "Вмістити вікна", "Пропорції: УВІМК", "Пропорції: ВИМК",
            "Ввід: Дотик", "Ввід: Миша", "Керування: УВІМК", "Керування: ВИМК (Перегляд)",
            "ПКМ: Готово", "ПКМ", "Розмір 1:1", "Клавіатура", "Буфер", "Синхр.",
            "Вікна програм (%1\$d) %2\$s", "Налашт.", "Активний ON", "Закритий OFF", "Підключення...", "Перепідключення...",
            "Додати вірт. монітор", "Видалити вірт. монітор"
        ),
        "pl" to compact(
            "Dotknij, aby wyświetlić", "Ładowanie ekranów...", "Fizyczny", "Wirtualny", "Gruba ramka = Aktywny (Koło zębate w rogu)",
            "  Wielooknowy streaming PC dla Android XR", "Język", "Auto (Systemowy)",
            "PC: Szukanie...", "PC: Dotknij, aby wybrać  ▾", "PC: %1\$s  •  Połączono (%2\$s)  ▾", "PC: %1\$s  •  Rozłączono (%2\$s)  ▾",
            "Paruj QR", "Zmień PC", "Odśwież",
            "Pierwsza konfiguracja PC", "1. Pobierz i uruchom Desk2XR Host na Windows\n   Strona: %1\$s\n2. Na ekranie PC pojawi się kod QR\n3. Naciśnij poniżej, aby zeskanować QR kamerą AURA",
            "Kopiuj URL", "Skopiowano URL", "Otwórz stronę", "Nie można otworzyć przeglądarki", "Skanuj kod QR kamerą", "Auto / IP",
            "Tryb: Fizyczny + Wirtualny", "Tryb: Tylko AR (Fizyczny wył.)", "  Wirtualne:", "%1\$d", "0 (Brak wirt.)", "Monitory wirtualne",
            "Otwórz wszystkie", "Zamknij wszystkie", "Najpierw połącz się z PC",
            "Audio PC: AURA WŁ.", "Audio PC: WYŁ.", "Głośn.: Std", "Głośn.: +%1\$ddB", "Wycisz PC: WŁ.", "Wycisz PC: WYŁ.", "Mikr. AURA: WŁ.", "Mikr. AURA: WYŁ.",
            "Jakość: %1\$d Mbps", "Jakość: %1\$d Mbps (USB)", "Kabel USB (ADB)", "Kabel USB (LAN)", "Skan LAN",
            "Szukanie hostów PC...", "Brak połączenia — Uruchom Desk2XR Host na PC i zeskanuj QR", "Łączenie z %1\$s...", "Tylko AR", "Normalny",
            "Połączono (%1\$s | %2\$s | %3\$s) | %4\$d monitory / %5\$d okna", "Błąd (%1\$s): %2\$s",
            "Wybierz PC", "Skanuj ponownie", "Dodaj IP...", "Zamknij", "Połącz", "Anuluj", "Paruj",
            "Skanuj kod QR", "Wyrównaj kod QR z PC wewnątrz ramki",
            "Ekran: WŁ. (Zamknij)", "Ekran: WYŁ. (Otwórz)", "Dopasuj okna", "Proporcje: WŁ.", "Proporcje: WYŁ.",
            "Wejście: Dotyk", "Wejście: Mysz", "Sterowanie: WŁ.", "Sterowanie: WYŁ. (Podgląd)",
            "Prawy klik: Gotowy", "Prawy klik", "Rozmiar 1:1", "Klawiatura", "Schowek", "Resync",
            "Okna aplikacji (%1\$d) %2\$s", "Ustaw.", "Aktywny ON", "Zamkn. OFF", "Łączenie...", "Ponowne łączenie...",
            "Dodaj wirtualny monitor", "Usuń wirtualny monitor"
        ),
        "cs" to compact(
            "Klepnutím zobrazíte", "Načítání obrazovek...", "Fyzický", "Virtuální", "Silný rámeček = Aktivní (Ozubené kolo vpravo)",
            "  Multi-okenní streamování PC pro Android XR", "Jazyk", "Auto (Systém)",
            "PC: Hledání...", "PC: Klepnutím vyberte  ▾", "PC: %1\$s  •  Připojeno (%2\$s)  ▾", "PC: %1\$s  •  Odpojeno (%2\$s)  ▾",
            "Párovat QR", "Přepnout PC", "Obnovit",
            "První nastavení PC", "1. Stáhněte a spusťte Desk2XR Host na Windows\n   Stránka: %1\$s\n2. Na obrazovce PC se zobrazí QR kód\n3. Klepněte níže a naskenujte QR kamerou AURA",
            "Kopírovat URL", "URL zkopírována", "Otevřít stránku", "Nelze otevřít prohlížeč", "Skenovat QR kód kamerou", "Auto / IP",
            "Režim: Fyzický + Virtuální", "Režim: Pouze AR (Fyz. vyp.)", "  Virtuální:", "%1\$d", "0 (Bez virt.)", "Virtuální monitory",
            "Otevřít vše", "Zavřít vše", "Nejprve se připojte k PC",
            "Audio PC: AURA ZAP", "Audio PC: VYP", "Hlasit.: Std", "Hlasit.: +%1\$ddB", "Ztlumit PC: ZAP", "Ztlumit PC: VYP", "Mikr. AURA: ZAP", "Mikr. AURA: VYP",
            "Kvalita: %1\$d Mbps", "Kvalita: %1\$d Mbps (USB)", "USB kabel (ADB)", "USB kabel (LAN)", "Sken LAN",
            "Hledání PC hostitelů...", "Nepřipojeno — Spusťte Desk2XR Host na PC a naskenujte QR", "Připojování k %1\$s...", "Pouze AR", "Normální",
            "Připojeno (%1\$s | %2\$s | %3\$s) | %4\$d monitory / %5\$d okna", "Chyba (%1\$s): %2\$s",
            "Vybrat PC", "Znovu hledat", "Přidat IP...", "Zavřít", "Připojit", "Zrušit", "Spárovat",
            "Skenovat QR kód", "Zarovnejte QR kód z PC do rámečku",
            "Obrazovka: ZAP (Zavřít)", "Obrazovka: VYP (Otevřít)", "Přizpůsobit okna", "Poměr stran: ZAP", "Poměr stran: VYP",
            "Vstup: Dotyk", "Vstup: Myš", "Ovládání: ZAP", "Ovládání: VYP (Jen náhled)",
            "Pravý klik: Připr.", "Pravý klik", "Velikost 1:1", "Klávesnice", "Schránka", "Resync",
            "Okna aplikací (%1\$d) %2\$s", "Nastav.", "Aktivní ON", "Zavřeno OFF", "Připojování...", "Opětovné připojení...",
            "Přidat virtuální monitor", "Odebrat virtuální monitor"
        ),
        "sk" to compact(
            "Ťuknutím zobrazíte", "Načítavanie obrazoviek...", "Fyzický", "Virtuálny", "Hrubý rám = Aktívny (Ozubené koleso vpravo)",
            "  Viacoknový streaming PC pre Android XR", "Jazyk", "Auto (Systém)",
            "PC: Hľadanie...", "PC: Ťuknutím vyberte  ▾", "PC: %1\$s  •  Pripojené (%2\$s)  ▾", "PC: %1\$s  •  Odpojené (%2\$s)  ▾",
            "Párovať QR", "Prepnúť PC", "Obnoviť",
            "Prvé nastavenie PC", "1. Stiahnite a spustite Desk2XR Host na Windows\n   Stránka: %1\$s\n2. Na obrazovke PC sa zobrazí QR kód\n3. Ťuknite nižšie a naskenujte QR kamerou AURA",
            "Kopírovať URL", "URL skopírovaná", "Otvoriť stránku", "Nedá sa otvoriť prehliadač", "Skenovať QR kód kamerou", "Auto / IP",
            "Režim: Fyzický + Virtuálny", "Režim: Len AR (Fyz. vyp.)", "  Virtuálne:", "%1\$d", "0 (Bez virt.)", "Virtuálne monitory",
            "Otvoriť všetko", "Zavrieť všetko", "Najprv sa pripojte k PC",
            "Audio PC: AURA ZAP", "Audio PC: VYP", "Hlasit.: Std", "Hlasit.: +%1\$ddB", "Stlmiť PC: ZAP", "Stlmiť PC: VYP", "Mikr. AURA: ZAP", "Mikr. AURA: VYP",
            "Kvalita: %1\$d Mbps", "Kvalita: %1\$d Mbps (USB)", "USB kábel (ADB)", "USB kábel (LAN)", "Sken LAN",
            "Hľadanie PC hostiteľov...", "Nepripojené — Spustite Desk2XR Host na PC a naskenujte QR", "Pripájanie k %1\$s...", "Len AR", "Normálny",
            "Pripojené (%1\$s | %2\$s | %3\$s) | %4\$d monitory / %5\$d okná", "Chyba (%1\$s): %2\$s",
            "Vybrať PC", "Znova hľadať", "Pridať IP...", "Zavrieť", "Pripojiť", "Zrušiť", "Spárovať",
            "Skenovať QR kód", "Zarovnajte QR kód z PC do rámčeka",
            "Obrazovka: ZAP (Zavrieť)", "Obrazovka: VYP (Otvoriť)", "Prispôsobiť okná", "Pomer strán: ZAP", "Pomer strán: VYP",
            "Vstup: Dotyk", "Vstup: Myš", "Ovládanie: ZAP", "Ovládanie: VYP (Len náhľad)",
            "Pravý klik: Pripr.", "Pravý klik", "Veľkosť 1:1", "Klávesnica", "Schránka", "Resync",
            "Okná aplikácií (%1\$d) %2\$s", "Nastav.", "Aktívny ON", "Zavreté OFF", "Pripájanie...", "Opätovné pripájanie...",
            "Pridať virtuálny monitor", "Odstrániť virtuálny monitor"
        ),
        "hu" to compact(
            "Koppintson a megjelenítéshez", "Képernyők betöltése...", "Fizikai", "Virtuális", "Vastag keret = Aktív (Fogaskerék jobb felül)",
            "  Android XR többablakos PC-streamelés", "Nyelv", "Auto (Rendszer)",
            "PC: Keresés...", "PC: Koppintson a választáshoz  ▾", "PC: %1\$s  •  Csatlakozva (%2\$s)  ▾", "PC: %1\$s  •  Nincs csatlakozva (%2\$s)  ▾",
            "QR párosítás", "PC váltás", "Frissítés",
            "Első PC-beállítás", "1. Töltse le és indítsa el a Desk2XR Hostot Windowson\n   Oldal: %1\$s\n2. A PC képernyőjén megjelenik egy QR-kód\n3. Koppintson alább a QR-kód beolvasásához",
            "URL másolása", "URL másolva", "Oldal megnyitása", "A böngésző nem nyitható meg", "QR-kód beolvasása kamerával", "Auto / IP",
            "Mód: Fizikai + Virtuális", "Mód: Csak AR (Fizikai ki)", "  Virtuális:", "%1\$d", "0 (Nincs virt.)", "Virtuális monitorok",
            "Összes megnyitása", "Összes bezárása", "Előbb csatlakozzon egy PC-hez",
            "PC hang: AURA BE", "PC hang: KI", "Hangerő: Normál", "Hangerő: +%1\$ddB", "PC némítás: BE", "PC némítás: KI", "AURA mikr.: BE", "AURA mikr.: KI",
            "Minőség: %1\$d Mbps", "Minőség: %1\$d Mbps (USB)", "USB kábel (ADB)", "USB kábel (LAN)", "LAN keresés",
            "PC-k keresése...", "Nincs csatlakozva — Indítsa el a Desk2XR Hostot a PC-n és olvassa be a QR-t", "Csatlakozás: %1\$s...", "Csak AR", "Normál",
            "Csatlakozva (%1\$s | %2\$s | %3\$s) | %4\$d monitor / %5\$d ablak", "Hiba (%1\$s): %2\$s",
            "PC kiválasztása", "Újraolvasás", "IP hozzáadása...", "Bezárás", "Csatlakozás", "Mégse", "Párosítás",
            "QR-kód beolvasása", "Igazítsa a PC QR-kódját a keretbe",
            "Képernyő: BE (Bezárás)", "Képernyő: KI (Megnyitás)", "Ablakok igazítása", "Képarány rögzítés: BE", "Képarány rögzítés: KI",
            "Bevitel: Érintés", "Bevitel: Egér", "Vezérlés: BE", "Vezérlés: KI (Csak nézet)",
            "Jobb klikk: Kész", "Jobb klikk", "1:1 méret", "Billentyűzet", "Vágólap", "Szinkron",
            "Alkalmazásablakok (%1\$d) %2\$s", "Beáll.", "Aktív ON", "Zárva OFF", "Csatlakozás...", "Újracsatlakozás...",
            "Virtuális monitor hozzáadása", "Virtuális monitor eltávolítása"
        ),
        "ro" to compact(
            "Atingeți pentru afișare", "Se încarcă ecranele...", "Fizic", "Virtual", "Chenar gros = Activ (Roată dreapta sus)",
            "  Streaming PC multi-fereastră Android XR", "Limbă", "Auto (Sistem)",
            "PC: Căutare...", "PC: Atingeți pentru alegere  ▾", "PC: %1\$s  •  Conectat (%2\$s)  ▾", "PC: %1\$s  •  Deconectat (%2\$s)  ▾",
            "Asociere QR", "Schimbă PC", "Reîncarcă",
            "Configurare inițială PC", "1. Descărcați și porniți Desk2XR Host pe Windows\n   Pagină: %1\$s\n2. Pe ecranul PC va apărea un cod QR\n3. Atingeți mai jos pentru a scana codul QR cu camera AURA",
            "Copiază URL", "URL copiat", "Deschide pagina", "Browserul nu a putut fi deschis", "Scanează codul QR cu camera", "Auto / IP",
            "Mod: Fizic + Virtual", "Mod: Doar AR (Fizic oprit)", "  Virtuale:", "%1\$d", "0 (Fără virt.)", "Monitoare virtuale",
            "Deschide toate", "Închide toate", "Conectați-vă mai întâi la un PC",
            "Audio PC: AURA ON", "Audio PC: OFF", "Vol: Standard", "Vol: +%1\$ddB", "Mut PC: ON", "Mut PC: OFF", "Mic AURA: ON", "Mic AURA: OFF",
            "Calitate: %1\$d Mbps", "Calitate: %1\$d Mbps (USB)", "Cablu USB (ADB)", "Cablu USB (LAN)", "Scanare LAN",
            "Căutare gazde PC...", "Neconectat — Porniți Desk2XR Host pe PC și scanați QR", "Conectare la %1\$s...", "Doar AR", "Normal",
            "Conectat (%1\$s | %2\$s | %3\$s) | %4\$d monitoare / %5\$d ferestre", "Eroare (%1\$s): %2\$s",
            "Selectați PC", "Rescanează", "Adaugă IP...", "Închide", "Conectare", "Anulare", "Asociază",
            "Scanați codul QR", "Aliniați codul QR de pe PC în cadru",
            "Ecran: ON (Închide)", "Ecran: OFF (Deschide)", "Încadrează ferestrele", "Blocare aspect: ON", "Blocare aspect: OFF",
            "Intrare: Tactic", "Intrare: Mouse", "Control: ON", "Control: OFF (Doar citire)",
            "Clic dreapta: Preg.", "Clic dreapta", "Mărime 1:1", "Tastatură", "Clipboard", "Resync",
            "Ferestre aplicații (%1\$d) %2\$s", "Setări", "Activ ON", "Închis OFF", "Conectare...", "Reconectare...",
            "Adaugă monitor virtual", "Elimină monitor virtual"
        ),
        "bg" to compact(
            "Докоснете за показване", "Зареждане на екраните...", "Физич.", "Вирт.", "Дебела рамка = Активен (Зъбно колело горе)",
            "  Многопрозоречен PC стрийминг за Android XR", "Език", "Авто (Системен)",
            "PC: Търсене...", "PC: Изберете компютър  ▾", "PC: %1\$s  •  Свързан (%2\$s)  ▾", "PC: %1\$s  •  Прекъснат (%2\$s)  ▾",
            "QR сдвояване", "Смени PC", "Обнови",
            "Първоначална настройка на PC", "1. Изтеглете и стартирайте Desk2XR Host на Windows\n   Страница: %1\$s\n2. На екрана на PC ще се появи QR код\n3. Натиснете долу, за да сканирате QR кода с камерата AURA",
            "Копирай URL", "URL копиран", "Отвори страница", "Браузърът не може да се отвори", "Сканирай QR код с камера", "Авто / IP",
            "Режим: Физич. + Вирт.", "Режим: Само AR (Физич. изкл.)", "  Виртуални:", "%1\$d", "0 (Без вирт.)", "Виртуални монитори",
            "Отвори всички", "Затвори всички", "Първо се свържете с PC",
            "PC звук: AURA ВКЛ", "PC звук: ИЗКЛ", "Звук: Станд.", "Звук: +%1\$ddB", "Заглуши PC: ВКЛ", "Заглуши PC: ИЗКЛ", "AURA микр.: ВКЛ", "AURA микр.: ИЗКЛ",
            "Качество: %1\$d Mbps", "Качество: %1\$d Mbps (USB)", "USB кабел (ADB)", "USB кабел (LAN)", "LAN скан",
            "Търсене на PC хостове...", "Няма връзка — Стартирайте Desk2XR Host на PC и сканирайте QR", "Свързване с %1\$s...", "Само AR", "Нормален",
            "Свързан (%1\$s | %2\$s | %3\$s) | %4\$d монитора / %5\$d прозореца", "Грешка (%1\$s): %2\$s",
            "Изберете PC", "Сканирай пак", "Добави IP...", "Затвори", "Свържи", "Отказ", "Сдвои",
            "Сканиране на QR код", "Подравнете QR кода от PC в рамката",
            "Екран: ВКЛ (Затвори)", "Екран: ИЗКЛ (Отвори)", "Побери прозорците", "Пропорции: ВКЛ", "Пропорции: ИЗКЛ",
            "Вход: Докосване", "Вход: Мишка", "Контрол: ВКЛ", "Контрол: ИЗКЛ (Само преглед)",
            "Десен клик: Готов", "Десен клик", "Размер 1:1", "Клавиатура", "Клипборд", "Синхр.",
            "Прозорци на прилож. (%1\$d) %2\$s", "Настр.", "Активен ON", "Затворен OFF", "Свързване...", "Повторно свързване...",
            "Добави вирт. монитор", "Премахни вирт. монитор"
        ),
        "hr" to compact(
            "Dodirnite za prikaz", "Učitavanje zaslona...", "Fizički", "Virtualni", "Debeli rub = Aktivan (Zupčanik gore desno)",
            "  Android XR višenamjenski PC prijenos", "Jezik", "Auto (Sustav)",
            "PC: Traženje...", "PC: Dodirnite za odabir  ▾", "PC: %1\$s  •  Povezano (%2\$s)  ▾", "PC: %1\$s  •  Odspojeno (%2\$s)  ▾",
            "QR uparivanje", "Promijeni PC", "Osvježi",
            "Početno postavljanje PC-a", "1. Preuzmite i pokrenite Desk2XR Host na Windowsu\n   Stranica: %1\$s\n2. Na PC zaslonu pojavit će se QR kod\n3. Dodirnite dolje za skeniranje QR koda AURA kamerom",
            "Kopiraj URL", "URL kopiran", "Otvori stranicu", "Nije moguće otvoriti preglednik", "Skeniraj QR kod kamerom", "Auto / IP",
            "Način: Fizički + Virtualni", "Način: Samo AR (Fizički isklj.)", "  Virtualni:", "%1\$d", "0 (Bez virt.)", "Virtualni monitori",
            "Otvori sve", "Zatvori sve", "Prvo se povežite s računalom",
            "PC zvuk: AURA UKLJ", "PC zvuk: ISKLJ", "Glasnoća: Std", "Glasnoća: +%1\$ddB", "Utišaj PC: UKLJ", "Utišaj PC: ISKLJ", "AURA mik.: UKLJ", "AURA mik.: ISKLJ",
            "Kvaliteta: %1\$d Mbps", "Kvaliteta: %1\$d Mbps (USB)", "USB kabel (ADB)", "USB kabel (LAN)", "LAN skeniranje",
            "Traženje PC računala...", "Nije povezano — Pokrenite Desk2XR Host na PC-u i skenirajte QR", "Povezivanje s %1\$s...", "Samo AR", "Normalno",
            "Povezano (%1\$s | %2\$s | %3\$s) | %4\$d monitora / %5\$d prozora", "Greška (%1\$s): %2\$s",
            "Odaberi PC", "Ponovo skeniraj", "Dodaj IP...", "Zatvori", "Poveži", "Odustani", "Upari",
            "Skeniraj QR kod", "Poravnajte QR kod na PC-u unutar okvira",
            "Zaslon: UKLJ (Zatvori)", "Zaslon: ISKLJ (Otvori)", "Prilagodi prozore", "Omjer slike: UKLJ", "Omjer slike: ISKLJ",
            "Unos: Dodir", "Unos: Miš", "Upravljanje: UKLJ", "Upravljanje: ISKLJ (Pregled)",
            "Desni klik: Sprem.", "Desni klik", "Veličina 1:1", "Tipkovnica", "Međuspremnik", "Resync",
            "Prozori aplikacija (%1\$d) %2\$s", "Postavke", "Aktivno ON", "Zatvoreno OFF", "Povezivanje...", "Ponovno povezivanje...",
            "Dodaj virtualni monitor", "Ukloni virtualni monitor"
        ),
        "sl" to compact(
            "Tapnite za prikaz", "Nalaganje zaslonov...", "Fizični", "Navidezni", "Debel rob = Aktiven (Zobnik zgoraj desno)",
            "  Večokenski prenos PC za Android XR", "Jezik", "Samodejno (Sistem)",
            "PC: Iskanje...", "PC: Tapnite za izbiro  ▾", "PC: %1\$s  •  Povezano (%2\$s)  ▾", "PC: %1\$s  •  Prekinjeno (%2\$s)  ▾",
            "QR povezava", "Zamenjaj PC", "Osveži",
            "Prva nastavitev PC", "1. Prenesite in zaženite Desk2XR Host v sistemu Windows\n   Stran: %1\$s\n2. Na zaslonu PC se bo prikazala QR koda\n3. Tapnite spodaj za skeniranje QR kode s kamero AURA",
            "Kopiraj URL", "URL kopiran", "Odpri stran", "Brskalnika ni mogoče odpreti", "Skeniraj QR kodo s kamero", "Samodejno / IP",
            "Način: Fizični + Navidezni", "Način: Samo AR (Fizični izkl.)", "  Navidezni:", "%1\$d", "0 (Brez navid.)", "Navidezni zasloni",
            "Odpri vse", "Zapri vse", "Najprej se povežite z računalnikom",
            "Zvok PC: AURA VKL", "Zvok PC: IZKL", "Glasnost: Std", "Glasnost: +%1\$ddB", "Utišaj PC: VKL", "Utišaj PC: IZKL", "Mikrofon AURA: VKL", "Mikrofon AURA: IZKL",
            "Kakovost: %1\$d Mbps", "Kakovost: %1\$d Mbps (USB)", "USB kabel (ADB)", "USB kabel (LAN)", "LAN iskanje",
            "Iskanje gostiteljev PC...", "Ni povezano — Zaženite Desk2XR Host na PC in skenirajte QR", "Povezovanje z %1\$s...", "Samo AR", "Običajno",
            "Povezano (%1\$s | %2\$s | %3\$s) | %4\$d zasloni / %5\$d okna", "Napaka (%1\$s): %2\$s",
            "Izberi PC", "Ponovno išči", "Dodaj IP...", "Zapri", "Poveži", "Prekliči", "Poveži",
            "Skeniraj QR kodo", "Poravnajte QR kodo na PC v okvir",
            "Zaslon: VKL (Zapri)", "Zaslon: IZKL (Odpri)", "Prilagodi okna", "Razmerje: VKL", "Razmerje: IZKL",
            "Vnos: Dotik", "Vnos: Miška", "Nadzor: VKL", "Nadzor: IZKL (Samo ogled)",
            "Desni klik: Pripr.", "Desni klik", "Velikost 1:1", "Tipkovnica", "Odložišče", "Sinhron.",
            "Okna aplikacij (%1\$d) %2\$s", "Nastav.", "Aktivno ON", "Zaprto OFF", "Povezovanje...", "Ponovno povezovanje...",
            "Dodaj navidezni zaslon", "Odstrani navidezni zaslon"
        ),
        "el" to compact(
            "Πατήστε για προβολή", "Φόρτωση οθονών...", "Φυσική", "Εικονική", "Παχύ πλαίσιο = Ενεργή (Γρανάζι πάνω δεξιά)",
            "  Ροή PC πολλαπλών παραθύρων Android XR", "Γλώσσα", "Αυτόματο (Σύστημα)",
            "PC: Αναζήτηση...", "PC: Πατήστε για επιλογή  ▾", "PC: %1\$s  •  Συνδεδεμένο (%2\$s)  ▾", "PC: %1\$s  •  Αποσυνδεδεμένο (%2\$s)  ▾",
            "Ζεύξη QR", "Αλλαγή PC", "Ανανέωση",
            "Αρχική ρύθμιση PC", "1. Κατεβάστε και εκκινήστε το Desk2XR Host στα Windows\n   Σελίδα: %1\$s\n2. Θα εμφανιστεί κωδικός QR στην οθόνη του PC\n3. Πατήστε παρακάτω για σάρωση του QR με την κάμερα AURA",
            "Αντιγραφή URL", "Το URL αντιγράφηκε", "Άνοιγμα σελίδας", "Αδυναμία ανοίγματος περιηγητή", "Σάρωση QR με κάμερα", "Αυτόματο / IP",
            "Λειτουργία: Φυσική + Εικονική", "Λειτουργία: Μόνο AR (Φυσική off)", "  Εικονικές:", "%1\$d", "0 (Χωρίς εικονικές)", "Εικονικές οθόνες",
            "Άνοιγμα όλων", "Κλείσιμο όλων", "Συνδεθείτε πρώτα σε ένα PC",
            "Ήχος PC: AURA ON", "Ήχος PC: OFF", "Ένταση: Κανονική", "Ένταση: +%1\$ddB", "Σίγαση PC: ON", "Σίγαση PC: OFF", "Μικρ. AURA: ON", "Μικρ. AURA: OFF",
            "Ποιότητα: %1\$d Mbps", "Ποιότητα: %1\$d Mbps (USB)", "Καλώδιο USB (ADB)", "Καλώδιο USB (LAN)", "Σάρωση LAN",
            "Αναζήτηση PC...", "Μη συνδεδεμένο — Εκκινήστε το Desk2XR Host στο PC και σαρώστε το QR", "Σύνδεση με %1\$s...", "Μόνο AR", "Κανονική",
            "Συνδεδεμένο (%1\$s | %2\$s | %3\$s) | %4\$d οθόνες / %5\$d παράθυρα", "Σφάλμα (%1\$s): %2\$s",
            "Επιλογή PC", "Επανάληψη", "Προσθήκη IP...", "Κλείσιμο", "Σύνδεση", "Ακύρωση", "Ζεύξη",
            "Σάρωση κωδικού QR", "Ευθυγραμμίστε το QR του PC στο πλαίσιο",
            "Οθόνη: ON (Κλείσιμο)", "Οθόνη: OFF (Άνοιγμα)", "Προσαρμογή παραθύρων", "Κλείδωμα αναλογίας: ON", "Κλείδωμα αναλογίας: OFF",
            "Είσοδος: Αφή", "Είσοδος: Ποντίκι", "Έλεγχος: ON", "Έλεγχος: OFF (Μόνο προβολή)",
            "Δεξί κλικ: Έτοιμο", "Δεξί κλικ", "Μέγεθος 1:1", "Πληκτρολόγιο", "Πρόχειρο", "Συγχρ.",
            "Παράθυρα εφαρμογών (%1\$d) %2\$s", "Ρυθμ.", "Ενεργό ON", "Κλειστό OFF", "Σύνδεση...", "Επανασύνδεση...",
            "Προσθήκη εικονικής οθόνης", "Αφαίρεση εικονικής οθόνης"
        ),
        "sv" to compact(
            "Tryck för att visa", "Läser in skärmar...", "Fysisk", "Virtuell", "Tjock ram = Aktiv (Kugghjul uppe till höger)",
            "  Android XR flerfönster-PC-strömning", "Språk", "Auto (System)",
            "PC: Söker...", "PC: Tryck för att välja  ▾", "PC: %1\$s  •  Ansluten (%2\$s)  ▾", "PC: %1\$s  •  Frånkopplad (%2\$s)  ▾",
            "QR-parkoppling", "Byt PC", "Ladda om",
            "Första PC-konfiguration", "1. Ladda ner och starta Desk2XR Host på Windows\n   Sida: %1\$s\n2. En QR-kod visas på PC-skärmen\n3. Tryck nedan för att skanna QR-koden med AURA-kameran",
            "Kopiera URL", "URL kopierad", "Öppna sida", "Kunde inte öppna webbläsaren", "Skanna QR-kod med kamera", "Auto / IP",
            "Läge: Fysisk + Virtuell", "Läge: Endast AR (Fysisk av)", "  Virtuella:", "%1\$d", "0 (Inga virt.)", "Virtuella skärmar",
            "Öppna alla", "Stäng alla", "Anslut till en PC först",
            "PC-ljud: AURA PÅ", "PC-ljud: AV", "Volym: Std", "Volym: +%1\$ddB", "Tysta PC: PÅ", "Tysta PC: AV", "AURA-mik: PÅ", "AURA-mik: AV",
            "Kvalitet: %1\$d Mbps", "Kvalitet: %1\$d Mbps (USB)", "USB-kabel (ADB)", "USB-kabel (LAN)", "LAN-sökning",
            "Söker efter PC...", "Ej ansluten — Starta Desk2XR Host på PC och skanna QR", "Ansluter till %1\$s...", "Endast AR", "Normal",
            "Ansluten (%1\$s | %2\$s | %3\$s) | %4\$d skärmar / %5\$d fönster", "Fel (%1\$s): %2\$s",
            "Välj PC", "Sök igen", "Lägg till IP...", "Stäng", "Anslut", "Avbryt", "Parkoppla",
            "Skanna QR-kod", "Rikta in PC:ns QR-kod i ramen",
            "Skärm: PÅ (Stäng)", "Skärm: AV (Öppna)", "Anpassa fönster", "Lås proportioner: PÅ", "Lås proportioner: AV",
            "Inmatning: Peka", "Inmatning: Mus", "Styrning: PÅ", "Styrning: AV (Endast visa)",
            "Högerklick: Redo", "Högerklick", "Storlek 1:1", "Tangentbord", "Urklipp", "Synka om",
            "Appfönster (%1\$d) %2\$s", "Inst.", "Aktiv ON", "Stängd OFF", "Ansluter...", "Återansluter...",
            "Lägg till virtuell skärm", "Ta bort virtuell skärm"
        ),
        "da" to compact(
            "Tryk for at vise", "Indlæser skærme...", "Fysisk", "Virtuel", "Tyk kant = Aktiv (Tandhjul øverst til højre)",
            "  Android XR multi-vindue PC-streaming", "Sprog", "Auto (System)",
            "PC: Søger...", "PC: Tryk for at vælge  ▾", "PC: %1\$s  •  Forbundet (%2\$s)  ▾", "PC: %1\$s  •  Afbrudt (%2\$s)  ▾",
            "QR-parring", "Skift PC", "Genindlæs",
            "Første PC-opsætning", "1. Hent og start Desk2XR Host på Windows\n   Side: %1\$s\n2. En QR-kode vises på PC-skærmen\n3. Tryk nedenfor for at scanne QR-koden med AURA-kameraet",
            "Kopiér URL", "URL kopieret", "Åbn side", "Kunne ikke åbne browser", "Scan QR-kode med kamera", "Auto / IP",
            "Tilstand: Fysisk + Virtuel", "Tilstand: Kun AR (Fysisk fra)", "  Virtuelle:", "%1\$d", "0 (Ingen virt.)", "Virtuelle skærme",
            "Åbn alle", "Luk alle", "Forbind til en PC først",
            "PC-lyd: AURA TIL", "PC-lyd: FRA", "Lyd: Std", "Lyd: +%1\$ddB", "Lydløs PC: TIL", "Lydløs PC: FRA", "AURA-mik: TIL", "AURA-mik: FRA",
            "Kvalitet: %1\$d Mbps", "Kvalitet: %1\$d Mbps (USB)", "USB-kabel (ADB)", "USB-kabel (LAN)", "LAN-scanning",
            "Søger efter PC...", "Ikke forbundet — Start Desk2XR Host på PC og scan QR", "Forbinder til %1\$s...", "Kun AR", "Normal",
            "Forbundet (%1\$s | %2\$s | %3\$s) | %4\$d skærme / %5\$d vinduer", "Fejl (%1\$s): %2\$s",
            "Vælg PC", "Scan igen", "Tilføj IP...", "Luk", "Forbind", "Annuller", "Par",
            "Scan QR-kode", "Juster PC'ens QR-kode i rammen",
            "Skærm: TIL (Luk)", "Skærm: FRA (Åbn)", "Tilpas vinduer", "Lås format: TIL", "Lås format: FRA",
            "Input: Tryk", "Input: Mus", "Styring: TIL", "Styring: FRA (Kun visning)",
            "Højreklik: Klar", "Højreklik", "Størrelse 1:1", "Tastatur", "Udklip", "Gensynk",
            "App-vinduer (%1\$d) %2\$s", "Indst.", "Aktiv ON", "Lukket OFF", "Forbinder...", "Genopretter...",
            "Tilføj virtuel skærm", "Fjern virtuel skærm"
        ),
        "fi" to compact(
            "Napauta näyttääksesi", "Ladataan näyttöjä...", "Fyysinen", "Virtuaalinen", "Paksu kehys = Aktiivinen (Ratas oikealla ylhäällä)",
            "  Android XR moni-ikkunainen PC-suoratoisto", "Kieli", "Auto (Järjestelmä)",
            "PC: Etsitään...", "PC: Valitse tietokone  ▾", "PC: %1\$s  •  Yhdistetty (%2\$s)  ▾", "PC: %1\$s  •  Ei yhteyttä (%2\$s)  ▾",
            "QR-paritus", "Vaihda PC", "Päivitä",
            "PC-yhteyden käyttöönotto", "1. Lataa ja käynnistä Desk2XR Host Windowsissa\n   Sivu: %1\$s\n2. PC:n näytölle ilmestyy QR-koodi\n3. Napauta alta lukeaksesi QR-koodin AURA-kameralla",
            "Kopioi URL", "URL kopioitu", "Avaa sivu", "Selainta ei voitu avata", "Lue QR-koodi kameralla", "Auto / IP",
            "Tila: Fyysinen + Virtuaali", "Tila: Vain AR (Fyysinen pois)", "  Virtuaali:", "%1\$d", "0 (Ei virt.)", "Virtuaalinäyttöjen määrä",
            "Avaa kaikki", "Sulje kaikki", "Yhdistä ensin tietokoneeseen",
            "PC-ääni: AURA PÄÄLLÄ", "PC-ääni: POIS", "Ääni: Vakio", "Ääni: +%1\$ddB", "Mykistä PC: PÄÄLLÄ", "Mykistä PC: POIS", "AURA-mik: PÄÄLLÄ", "AURA-mik: POIS",
            "Laatu: %1\$d Mbps", "Laatu: %1\$d Mbps (USB)", "USB-johto (ADB)", "USB-johto (LAN)", "LAN-haku",
            "Etsitään tietokoneita...", "Ei yhteyttä — Käynnistä Desk2XR Host PC:llä ja lue QR", "Yhdistetään kohteeseen %1\$s...", "Vain AR", "Normaali",
            "Yhdistetty (%1\$s | %2\$s | %3\$s) | %4\$d näyttöä / %5\$d ikkunaa", "Virhe (%1\$s): %2\$s",
            "Valitse PC", "Etsi uudelleen", "Lisää IP...", "Sulje", "Yhdistä", "Peruuta", "Parita",
            "Lue QR-koodi", "Kohdista PC:n QR-koodi kehykseen",
            "Näyttö: PÄÄLLÄ (Sulje)", "Näyttö: POIS (Avaa)", "Sovita ikkunat", "Lukitse kuvasuhde: PÄÄLLÄ", "Lukitse kuvasuhde: POIS",
            "Syöte: Kosketus", "Syöte: Hiiri", "Ohjaus: PÄÄLLÄ", "Ohjaus: POIS (Vain katselu)",
            "Oikea klikkaus: Valmis", "Oikea klikkaus", "Koko 1:1", "Näppäimistö", "Leikepöytä", "Synkronoi",
            "Sovellusikkunat (%1\$d) %2\$s", "Aset.", "Käytössä ON", "Suljettu OFF", "Yhdistetään...", "Yhdistetään uudelleen...",
            "Lisää virtuaalinäyttö", "Poista virtuaalinäyttö"
        ),
        "nb" to compact(
            "Trykk for å vise", "Laster skjermer...", "Fysisk", "Virtuell", "Tykk ramme = Aktiv (Tannhjul oppe til høyre)",
            "  Android XR flervindus PC-strømming", "Språk", "Auto (System)",
            "PC: Søker...", "PC: Trykk for å velge  ▾", "PC: %1\$s  •  Tilkoblet (%2\$s)  ▾", "PC: %1\$s  •  Frakoblet (%2\$s)  ▾",
            "QR-paring", "Bytt PC", "Last inn",
            "Første oppsett av PC", "1. Last ned og start Desk2XR Host på Windows\n   Side: %1\$s\n2. En QR-kode vises på PC-skjermen\n3. Trykk under for å skanne QR-koden med AURA-kameraet",
            "Kopier URL", "URL kopiert", "Åpne side", "Kunne ikke åpne nettleser", "Skann QR-kode med kamera", "Auto / IP",
            "Modus: Fysisk + Virtuell", "Modus: Kun AR (Fysisk av)", "  Virtuelle:", "%1\$d", "0 (Ingen virt.)", "Virtuelle skjermer",
            "Åpne alle", "Lukk alle", "Koble til en PC først",
            "PC-lyd: AURA PÅ", "PC-lyd: AV", "Volum: Std", "Volum: +%1\$ddB", "Demp PC: PÅ", "Demp PC: AV", "AURA-mik: PÅ", "AURA-mik: AV",
            "Kvalitet: %1\$d Mbps", "Kvalitet: %1\$d Mbps (USB)", "USB-kabel (ADB)", "USB-kabel (LAN)", "LAN-søk",
            "Søker etter PC-er...", "Ikke tilkoblet — Start Desk2XR Host på PC og skann QR", "Kobler til %1\$s...", "Kun AR", "Normal",
            "Tilkoblet (%1\$s | %2\$s | %3\$s) | %4\$d skjermer / %5\$d vinduer", "Feil (%1\$s): %2\$s",
            "Velg PC", "Søk igjen", "Legg til IP...", "Lukk", "Koble til", "Avbryt", "Par",
            "Skann QR-kode", "Juster PC-ens QR-kode i rammen",
            "Skjerm: PÅ (Lukk)", "Skjerm: AV (Åpne)", "Tilpass vinduer", "Lås format: PÅ", "Lås format: AV",
            "Inndata: Berøring", "Inndata: Mus", "Styring: PÅ", "Styring: AV (Kun visning)",
            "Høyreklikk: Klar", "Høyreklikk", "Størrelse 1:1", "Tastatur", "Utklipp", "Synk",
            "Appvinduer (%1\$d) %2\$s", "Innst.", "Aktiv ON", "Lukket OFF", "Kobler til...", "Kobler til på nytt...",
            "Legg til virtuell skjerm", "Fjern virtuell skjerm"
        ),
        "et" to compact(
            "Puudutage kuvamiseks", "Ekraanide laadimine...", "Füüsiline", "Virtuaalne", "Paks raam = Aktiivne (Hammasratas üleval)",
            "  Android XR mitme aknaga PC voogedastus", "Keel", "Auto (Süsteem)",
            "PC: Otsin...", "PC: Puuduta valimiseks  ▾", "PC: %1\$s  •  Ühendatud (%2\$s)  ▾", "PC: %1\$s  •  Ühenduseta (%2\$s)  ▾",
            "QR sidumine", "Vaheta PC", "Laadi uuesti",
            "PC esmane seadistamine", "1. Laadige alla ja käivitage Windowsis Desk2XR Host\n   Leht: %1\$s\n2. Arvuti ekraanile ilmub QR-kood\n3. Vajutage allpool QR-koodi skannimiseks AURA kaameraga",
            "Kopeeri URL", "URL kopeeritud", "Ava leht", "Brauserit ei saanud avada", "Skanni QR-kood kaameraga", "Auto / IP",
            "Režiim: Füüsiline + Virtuaal", "Režiim: Ainult AR (Füüsiline väljas)", "  Virtuaal:", "%1\$d", "0 (Virt. puudub)", "Virtuaalsete monitoride arv",
            "Ava kõik", "Sulge kõik", "Ühendage esmalt arvutiga",
            "PC heli: AURA SEES", "PC heli: VÄLJAS", "Heli: Tav.", "Heli: +%1\$ddB", "Vaigista PC: SEES", "Vaigista PC: VÄLJAS", "AURA mik: SEES", "AURA mik: VÄLJAS",
            "Kvaliteet: %1\$d Mbps", "Kvaliteet: %1\$d Mbps (USB)", "USB-kaabel (ADB)", "USB-kaabel (LAN)", "LAN otsing",
            "Arvutite otsimine...", "Ühenduseta — Käivitage Desk2XR Host arvutis ja skannige QR", "Ühendumine: %1\$s...", "Ainult AR", "Tavaline",
            "Ühendatud (%1\$s | %2\$s | %3\$s) | %4\$d kuvarit / %5\$d akent", "Viga (%1\$s): %2\$s",
            "Vali arvuti", "Otsi uuesti", "Lisa IP...", "Sulge", "Ühenda", "Loobu", "Seo",
            "Skanni QR-kood", "Joondage arvuti QR-kood raami",
            "Ekraan: SEES (Sulge)", "Ekraan: VÄLJAS (Ava)", "Mahuta aknad", "Kuvasuhe lukus: SEES", "Kuvasuhe lukus: VÄLJAS",
            "Sisend: Puude", "Sisend: Hiir", "Juhtimine: SEES", "Juhtimine: VÄLJAS (Ainult vaade)",
            "Paremklõps: Valmis", "Paremklõps", "Suurus 1:1", "Klaviatuur", "Lõikelaud", "Sünkrooni",
            "Rakenduse aknad (%1\$d) %2\$s", "Seaded", "Aktiivne ON", "Suletud OFF", "Ühendamine...", "Taasühendamine...",
            "Lisa virtuaalne kuvar", "Eemalda virtuaalne kuvar"
        ),
        "lt" to compact(
            "Bakstelėkite, kad rodytų", "Įkeliami ekranai...", "Fizinis", "Virtualus", "Storas rėmas = Aktyvus (Krumpliaratis viršuje)",
            "  Android XR kelių langų PC transliacija", "Kalba", "Auto (Sistema)",
            "PC: Ieškoma...", "PC: Bakstelėkite pasirinkti  ▾", "PC: %1\$s  •  Prisijungta (%2\$s)  ▾", "PC: %1\$s  •  Atjungta (%2\$s)  ▾",
            "QR susiejimas", "Keisti PC", "Įkelti iš naujo",
            "Pirmoji PC sąranka", "1. Atsisiųskite ir paleiskite Desk2XR Host sistemoje Windows\n   Puslapis: %1\$s\n2. PC ekrane pasirodys QR kodas\n3. Paspauskite žemiau ir nuskaitykite QR AURA kamera",
            "Kopijuoti URL", "URL nukopijuotas", "Atidaryti puslapį", "Nepavyko atidaryti naršyklės", "Nuskaityti QR kodą kamera", "Auto / IP",
            "Režimas: Fizinis + Virtualus", "Režimas: Tik AR (Fizinis išj.)", "  Virtualūs:", "%1\$d", "0 (Be virt.)", "Virtualių ekranų skaičius",
            "Atidaryti visus", "Uždaryti visus", "Pirmiausia prisijunkite prie PC",
            "PC garsas: AURA ĮJ.", "PC garsas: IŠJ.", "Garsas: Std", "Garsas: +%1\$ddB", "Nutildyti PC: ĮJ.", "Nutildyti PC: IŠJ.", "AURA mik.: ĮJ.", "AURA mik.: IŠJ.",
            "Kokybė: %1\$d Mbps", "Kokybė: %1\$d Mbps (USB)", "USB laidas (ADB)", "USB laidas (LAN)", "LAN paieška",
            "Ieškoma PC...", "Neprisijungta — Paleiskite Desk2XR Host kompiuteryje ir nuskaitykite QR", "Jungiamasi prie %1\$s...", "Tik AR", "Įprastas",
            "Prisijungta (%1\$s | %2\$s | %3\$s) | %4\$d ekranai / %5\$d langai", "Klaida (%1\$s): %2\$s",
            "Pasirinkti PC", "Ieškoti iš naujo", "Pridėti IP...", "Uždaryti", "Prisijungti", "Atšaukti", "Susieti",
            "Nuskaityti QR kodą", "Sulygiuokite PC QR kodą rėmelyje",
            "Ekranas: ĮJ. (Uždaryti)", "Ekranas: IŠJ. (Atidaryti)", "Talpinti langus", "Proporcijos: ĮJ.", "Proporcijos: IŠJ.",
            "Įvestis: Lietimas", "Įvestis: Pelė", "Valdymas: ĮJ.", "Valdymas: IŠJ. (Tik peržiūra)",
            "Dešinys kl.: Paruošta", "Dešinys kl.", "Dydis 1:1", "Klaviatūra", "Iškarpinė", "Sinchron.",
            "Programų langai (%1\$d) %2\$s", "Nustat.", "Aktyvus ON", "Uždarytas OFF", "Jungiamasi...", "Jungiamasi iš naujo...",
            "Pridėti virtualų ekraną", "Pašalinti virtualų ekraną"
        ),
        "lv" to compact(
            "Pieskarieties, lai rādītu", "Ielādē ekrānus...", "Fizisks", "Virtuāls", "Biezs rāmis = Aktīvs (Zobrats augšā pa labi)",
            "  Android XR vairāku logu PC straumēšana", "Valoda", "Auto (Sistēma)",
            "PC: Meklē...", "PC: Pieskarieties izvēlei  ▾", "PC: %1\$s  •  Savienots (%2\$s)  ▾", "PC: %1\$s  •  Atvienots (%2\$s)  ▾",
            "QR pārošana", "Mainīt PC", "Pārlādēt",
            "Pirmā PC iestatīšana", "1. Lejupielādējiet un palaidiet Desk2XR Host operētājsistēmā Windows\n   Lapa: %1\$s\n2. PC ekrānā parādīsies QR kods\n3. Pieskarieties zemāk, lai skenētu QR ar AURA kameru",
            "Kopēt URL", "URL nokopēts", "Atvērt lapu", "Nevarēja atvērt pārlūku", "Skenēt QR kodu ar kameru", "Auto / IP",
            "Režīms: Fizisks + Virtuāls", "Režīms: Tikai AR (Fizisks izsl.)", "  Virtuālie:", "%1\$d", "0 (Nav virt.)", "Virtuālo monitoru skaits",
            "Atvērt visus", "Aizvērt visus", "Vispirms savienojieties ar PC",
            "PC audio: AURA IESL.", "PC audio: IZSL.", "Skaļums: Std", "Skaļums: +%1\$ddB", "Apklusināt PC: IESL.", "Apklusināt PC: IZSL.", "AURA mik.: IESL.", "AURA mik.: IZSL.",
            "Kvalitāte: %1\$d Mbps", "Kvalitāte: %1\$d Mbps (USB)", "USB vads (ADB)", "USB vads (LAN)", "LAN meklēšana",
            "Meklē PC...", "Nav savienots — Palaidiet Desk2XR Host uz PC un skenējiet QR", "Savienojas ar %1\$s...", "Tikai AR", "Parasts",
            "Savienots (%1\$s | %2\$s | %3\$s) | %4\$d monitori / %5\$d logi", "Kļūda (%1\$s): %2\$s",
            "Izvēlēties PC", "Meklēt vēlreiz", "Pievienot IP...", "Aizvērt", "Savienot", "Atcelt", "Pārot",
            "Skenēt QR kodu", "Izlīdziniet PC QR kodu rāmī",
            "Ekrāns: IESL. (Aizvērt)", "Ekrāns: IZSL. (Atvērt)", "Ietilpināt logus", "Malu attiecība: IESL.", "Malu attiecība: IZSL.",
            "Ievade: Pieskāriens", "Ievade: Pele", "Vadība: IESL.", "Vadība: IZSL. (Tikai skats)",
            "Labais klikšķis: Gatavs", "Labais klikšķis", "Izmērs 1:1", "Tastatūra", "Starpliktuve", "Sinhron.",
            "Lietotņu logi (%1\$d) %2\$s", "Iestat.", "Aktīvs ON", "Aizvērts OFF", "Savienojas...", "Atkārtoti savienojas...",
            "Pievienot virtuālo monitoru", "Noņemt virtuālo monitoru"
        ),
        "tr" to compact(
            "Göstermek için dokun", "Ekranlar yükleniyor...", "Fiziksel", "Sanal", "Kalın kenar = Etkin (Sağ üst dişli ile ayarlar)",
            "  Android XR Çoklu Pencere PC Akışı", "Dil", "Otomatik (Sistem)",
            "PC: Aranıyor...", "PC: Seçmek için dokun  ▾", "PC: %1\$s  •  Bağlı (%2\$s)  ▾", "PC: %1\$s  •  Bağlı değil (%2\$s)  ▾",
            "QR Eşleştir", "PC Değiştir", "Yenile",
            "İlk PC Bağlantı Kurulumu", "1. Windows PC'de Desk2XR Host'u indirip başlatın\n   Sayfa: %1\$s\n2. PC ekranında bir QR kodu görünecektir\n3. AURA kamerasıyla QR kodunu taramak için aşağıya dokunun",
            "URL Kopyala", "URL kopyalandı", "Sayfayı Aç", "Tarayıcı açılamadı", "Kamera ile QR Kodu Tara", "Oto / IP",
            "Mod: Fiziksel + Sanal", "Mod: Yalnızca AR (Fiziksel Kapalı)", "  Sanal:", "%1\$d", "0 (Sanal yok)", "Sanal Ekran Sayısı",
            "Tümünü Aç", "Tümünü Kapat", "Önce bir PC'ye bağlanın",
            "PC Ses: AURA AÇIK", "PC Ses: KAPALI", "Ses: Std", "Ses: +%1\$ddB", "PC Sessiz: AÇIK", "PC Sessiz: KAPALI", "AURA Mik: AÇIK", "AURA Mik: KAPALI",
            "Kalite: %1\$d Mbps", "Kalite: %1\$d Mbps (USB)", "USB Kablolu (ADB)", "USB Kablolu (LAN)", "LAN Tarama",
            "PC ana bilgisayarları aranıyor...", "Bağlı değil — PC'de Desk2XR Host'u başlatın ve QR tarayın", "%1\$s bağlanıyor...", "Yalnızca AR", "Normal",
            "Bağlı (%1\$s | %2\$s | %3\$s) | %4\$d ekran / %5\$d pencere", "Hata (%1\$s): %2\$s",
            "PC Seç", "Yeniden Tara", "IP Ekle...", "Kapat", "Bağlan", "İptal", "Eşleştir",
            "QR Kodu Tara", "PC ekranındaki QR kodunu çerçeveye hizalayın",
            "Ekran: AÇIK (Kapat)", "Ekran: KAPALI (Aç)", "Taşan Pencereleri Sığdır", "En-Boy Kilidi: AÇIK", "En-Boy Kilidi: KAPALI",
            "Giriş: Dokunmatik", "Giriş: Fare", "Kontrol: AÇIK", "Kontrol: KAPALI (Sadece İzle)",
            "Sağ Tık: Hazır", "Sağ Tıkla", "1:1 Gerçek Boyut", "Klavye", "Pano", "Eşitle",
            "Uygulama Pencereleri (%1\$d) %2\$s", "Ayarlar", "Etkin ON", "Kapalı OFF", "Bağlanıyor...", "Yeniden bağlanıyor...",
            "Sanal Monitör Ekle", "Sanal Monitörü Kaldır"
        ),
        "ar" to compact(
            "انقر للعرض", "جارٍ تحميل الشاشات...", "فعلي", "افتراضي", "إطار سميك = نشط (الترس أعلى اليمين)",
            "  بث الكمبيوتر متعدد النوافذ لـ Android XR", "اللغة", "تلقائي (النظام)",
            "PC: جارٍ البحث...", "PC: انقر للاختيار  ▾", "PC: %1\$s  •  متصل (%2\$s)  ▾", "PC: %1\$s  •  غير متصل (%2\$s)  ▾",
            "اقتران QR", "تبديل PC", "تحديث",
            "إعداد الكمبيوتر لأول مرة", "1. نزّل وشغّل Desk2XR Host على Windows\n   الصفحة: %1\$s\n2. سيظهر رمز QR على شاشة الكمبيوتر\n3. اضغط أدناه لمسح رمز QR بكاميرا AURA",
            "نسخ الرابط", "تم نسخ الرابط", "فتح الصفحة", "تعذر فتح المتصفح", "مسح رمز QR بالكاميرا", "تلقائي / IP",
            "الوضع: فعلي + افتراضي", "الوضع: AR فقط (إيقاف الفعلي)", "  افتراضي:", "%1\$d", "0 (بدون افتراضي)", "عدد الشاشات الافتراضية",
            "فتح الكل", "إغلاق الكل", "يرجى الاتصال بالكمبيوتر أولاً",
            "صوت PC: AURA تشغيل", "صوت PC: إيقاف", "الصوت: قياسي", "الصوت: +%1\$ddB", "كتم PC: تشغيل", "كتم PC: إيقاف", "مايك AURA: تشغيل", "مايك AURA: إيقاف",
            "الجودة: %1\$d Mbps", "الجودة: %1\$d Mbps (USB)", "كابل USB (ADB)", "كابل USB (LAN)", "مسح LAN",
            "جارٍ البحث عن أجهزة PC...", "غير متصل — شغّل Desk2XR Host على PC وامسح QR", "جارٍ الاتصال بـ %1\$s...", "AR فقط", "عادي",
            "متصل (%1\$s | %2\$s | %3\$s) | %4\$d شاشات / %5\$d نوافذ", "خطأ (%1\$s): %2\$s",
            "اختر كمبيوتر", "إعادة المسح", "إضافة IP...", "إغلاق", "اتصال", "إلغاء", "اقتران",
            "مسح رمز QR", "وجّه رمز QR على شاشة الكمبيوتر داخل الإطار",
            "العرض: تشغيل (إغلاق)", "العرض: إيقاف (فتح)", "ملاءمة النوافذ", "قفل النسبة: تشغيل", "قفل النسبة: إيقاف",
            "الإدخال: لمس", "الإدخال: فأرة", "التحكم: تشغيل", "التحكم: إيقاف (عرض فقط)",
            "زر أيمن: جاهز", "زر أيمن", "حجم 1:1", "لوحة المفاتيح", "الحافظة", "مزامنة",
            "نوافذ التطبيقات (%1\$d) %2\$s", "إعدادات", "نشط ON", "مغلق OFF", "جارٍ الاتصال...", "إعادة الاتصال...",
            "إضافة شاشة افتراضية", "إزالة الشاشة الافتراضية"
        ),
        "hi" to compact(
            "दिखाने के लिए टैप करें", "डिस्प्ले लोड हो रहे हैं...", "भौतिक", "वर्चुअल", "मोटी सीमा = सक्रिय (ऊपर दाएँ गियर)",
            "  Android XR मल्टी-विंडो PC स्ट्रीमिंग", "भाषा", "ऑटो (सिस्टम)",
            "PC: खोज जारी...", "PC: चुनने के लिए टैप करें  ▾", "PC: %1\$s  •  कनेक्टेड (%2\$s)  ▾", "PC: %1\$s  •  डिस्कनेक्टेड (%2\$s)  ▾",
            "QR पेयरिंग", "PC बदलें", "रीलोड",
            "पहली बार PC सेटअप", "1. Windows PC पर Desk2XR Host डाउनलोड करके चलाएँ\n   पेज: %1\$s\n2. PC स्क्रीन पर QR कोड दिखाई देगा\n3. AURA कैमरे से QR स्कैन करने के लिए नीचे टैप करें",
            "URL कॉपी करें", "URL कॉपी हो गया", "पेज खोलें", "ब्राउज़र नहीं खुल सका", "कैमरे से QR कोड स्कैन करें", "ऑटो / IP",
            "मोड: भौतिक + वर्चुअल", "मोड: केवल AR (भौतिक बंद)", "  वर्चुअल:", "%1\$d", "0 (कोई वर्चुअल नहीं)", "वर्चुअल मॉनिटर संख्या",
            "सभी खोलें", "सभी बंद करें", "पहले किसी PC से कनेक्ट करें",
            "PC ऑडियो: AURA चालू", "PC ऑडियो: बंद", "वॉल्यूम: मानक", "वॉल्यूम: +%1\$ddB", "PC म्यूट: चालू", "PC म्यूट: बंद", "AURA माइक: चालू", "AURA माइक: बंद",
            "गुणवत्ता: %1\$d Mbps", "गुणवत्ता: %1\$d Mbps (USB)", "USB केबल (ADB)", "USB केबल (LAN)", "LAN स्कैन",
            "PC होस्ट खोजे जा रहे हैं...", "कनेक्ट नहीं — PC पर Desk2XR Host चलाएँ और QR स्कैन करें", "%1\$s से कनेक्ट हो रहा है...", "केवल AR", "सामान्य",
            "कनेक्टेड (%1\$s | %2\$s | %3\$s) | %4\$d मॉनिटर / %5\$d विंडो", "त्रुटि (%1\$s): %2\$s",
            "PC चुनें", "फिर स्कैन करें", "IP जोड़ें...", "बंद करें", "कनेक्ट", "रद्द करें", "पेयर करें",
            "QR कोड स्कैन करें", "PC स्क्रीन के QR कोड को फ्रेम में रखें",
            "डिस्प्ले: चालू (बंद करें)", "डिस्प्ले: बंद (खोलें)", "विंडो स्क्रीन में फिट करें", "आस्पेक्ट लॉक: चालू", "आस्पेक्ट लॉक: बंद",
            "इनपुट: टच", "इनपुट: माउस", "नियंत्रण: चालू", "नियंत्रण: बंद (केवल देखें)",
            "राइट-क्लिक: तैयार", "राइट-क्लिक", "1:1 मूल आकार", "कीबोर्ड", "क्लिपबोर्ड", "रीसिंक",
            "ऐप विंडो (%1\$d) %2\$s", "सेटिंग्स", "सक्रिय ON", "बंद OFF", "कनेक्ट हो रहा है...", "पुनः कनेक्ट हो रहा है...",
            "वर्चुअल मॉनिटर जोड़ें", "वर्चुअल मॉनिटर हटाएँ"
        ),
        "th" to compact(
            "แตะเพื่อแสดง", "กำลังโหลดหน้าจอ...", "จอจริง", "จอเสมือน", "กรอบหนา = เปิดอยู่ (เฟืองมุมขวาบน)",
            "  สตรีม PC หลายหน้าต่างสำหรับ Android XR", "ภาษา", "อัตโนมัติ (ระบบ)",
            "PC: กำลังค้นหา...", "PC: แตะเพื่อเลือก  ▾", "PC: %1\$s  •  เชื่อมต่อแล้ว (%2\$s)  ▾", "PC: %1\$s  •  ไม่ได้เชื่อมต่อ (%2\$s)  ▾",
            "จับคู่ QR", "สลับ PC", "โหลดใหม่",
            "ตั้งค่าการเชื่อมต่อ PC ครั้งแรก", "1. ดาวน์โหลดและเปิด Desk2XR Host บน Windows PC\n   หน้าเว็บ: %1\$s\n2. รหัส QR จะปรากฏบนหน้าจอ PC\n3. แตะด้านล่างเพื่อสแกน QR ด้วยกล้อง AURA",
            "คัดลอก URL", "คัดลอก URL แล้ว", "เปิดหน้าเว็บ", "ไม่สามารถเปิดเบราว์เซอร์ได้", "สแกน QR ด้วยกล้องเพื่อจับคู่", "อัตโนมัติ / IP",
            "โหมด: จอจริง + เสมือน", "โหมด: AR เท่านั้น (ปิดจอจริง)", "  จอเสมือน:", "%1\$d", "0 (ไม่มีจอเสมือน)", "จำนวนจอเสมือน",
            "เปิดทั้งหมด", "ปิดทั้งหมด", "กรุณาเชื่อมต่อกับ PC ก่อน",
            "เสียง PC: AURA เปิด", "เสียง PC: ปิด", "เสียง: มาตรฐาน", "เสียง: +%1\$ddB", "ปิดเสียง PC: เปิด", "ปิดเสียง PC: ปิด", "ไมค์ AURA: เปิด", "ไมค์ AURA: ปิด",
            "คุณภาพ: %1\$d Mbps", "คุณภาพ: %1\$d Mbps (USB)", "สาย USB (ADB)", "สาย USB (LAN)", "สแกน LAN",
            "กำลังค้นหา PC...", "ไม่ได้เชื่อมต่อ — เปิด Desk2XR Host บน PC แล้วสแกน QR", "กำลังเชื่อมต่อ %1\$s...", "AR เท่านั้น", "ปกติ",
            "เชื่อมต่อแล้ว (%1\$s | %2\$s | %3\$s) | %4\$d จอ / %5\$d หน้าต่าง", "ข้อผิดพลาด (%1\$s): %2\$s",
            "เลือก PC", "สแกนใหม่", "เพิ่ม IP...", "ปิด", "เชื่อมต่อ", "ยกเลิก", "จับคู่",
            "สแกนรหัส QR", "จัดวางรหัส QR บนหน้าจอ PC ให้อยู่ในกรอบ",
            "แสดงผล: เปิด (ปิด)", "แสดงผล: ปิด (เปิด)", "จัดหน้าต่างให้อยู่ในกรอบ", "ล็อกสัดส่วน: เปิด", "ล็อกสัดส่วน: ปิด",
            "อินพุต: สัมผัส", "อินพุต: เมาส์", "ควบคุม: เปิด", "ควบคุม: ปิด (ดูอย่างเดียว)",
            "คลิกขวา: พร้อม", "คลิกขวา", "ขนาดจริง 1:1", "คีย์บอร์ด", "คลิปบอร์ด", "ซิงค์ใหม่",
            "หน้าต่างแอป (%1\$d) %2\$s", "ตั้งค่า", "เปิดอยู่ ON", "ปิด OFF", "กำลังเชื่อมต่อ...", "กำลังเชื่อมต่อใหม่...",
            "เพิ่มจอเสมือน", "ลบจอเสมือนนี้"
        ),
        "vi" to compact(
            "Chạm để hiển thị", "Đang tải màn hình...", "Vật lý", "Ảo", "Viền đậm = Đang mở (Bánh răng góc trên)",
            "  Truyền màn hình PC đa cửa sổ Android XR", "Ngôn ngữ", "Tự động (Hệ thống)",
            "PC: Đang tìm...", "PC: Chạm để chọn PC  ▾", "PC: %1\$s  •  Đã kết nối (%2\$s)  ▾", "PC: %1\$s  •  Ngắt kết nối (%2\$s)  ▾",
            "Ghép QR", "Đổi PC", "Tải lại",
            "Thiết lập kết nối PC lần đầu", "1. Tải và chạy Desk2XR Host trên Windows PC\n   Trang tải: %1\$s\n2. Mã QR ghép nối sẽ hiện trên màn hình PC\n3. Nhấn bên dưới để quét mã QR bằng camera AURA",
            "Chép URL", "Đã chép URL tải PC", "Mở trang tải", "Không thể mở trình duyệt", "Quét mã QR bằng camera", "Tự động / IP",
            "Chế độ: Vật lý + Ảo", "Chế độ: Chỉ AR (Tắt màn vật lý)", "  Màn ảo:", "%1\$d", "0 (Không màn ảo)", "Số màn hình ảo",
            "Mở tất cả", "Đóng tất cả", "Hãy kết nối với PC trước",
            "Âm PC: AURA BẬT", "Âm PC: TẮT", "Âm lượng: Chuẩn", "Âm lượng: +%1\$ddB", "Tắt tiếng PC: BẬT", "Tắt tiếng PC: TẮT", "Mic AURA: BẬT", "Mic AURA: TẮT",
            "Chất lượng: %1\$d Mbps", "Chất lượng: %1\$d Mbps (USB)", "Cáp USB (ADB)", "Cáp USB (LAN)", "Quét LAN",
            "Đang tìm máy chủ PC...", "Chưa kết nối — Mở Desk2XR Host trên PC và quét QR", "Đang kết nối %1\$s...", "Chỉ AR", "Thường",
            "Đã kết nối (%1\$s | %2\$s | %3\$s) | %4\$d màn / %5\$d cửa sổ", "Lỗi (%1\$s): %2\$s",
            "Chọn máy PC", "Quét lại", "Thêm IP...", "Đóng", "Kết nối", "Hủy", "Ghép đôi",
            "Quét mã QR", "Đặt mã QR trên màn hình PC vào khung",
            "Hiển thị: BẬT (Đóng)", "Hiển thị: TẮT (Mở)", "Thu gọn cửa sổ vừa màn", "Khóa tỷ lệ: BẬT", "Khóa tỷ lệ: TẮT",
            "Nhập: Cảm ứng", "Nhập: Chuột", "Điều khiển: BẬT", "Điều khiển: TẮT (Chỉ xem)",
            "Chuột phải: Sẵn", "Chuột phải", "Cỡ gốc 1:1", "Bàn phím", "Bộ nhớ tạm", "Đồng bộ lại",
            "Cửa sổ ứng dụng (%1\$d) %2\$s", "Cài đặt", "Đang mở ON", "Đã đóng OFF", "Đang kết nối...", "Đang kết nối lại...",
            "Thêm màn hình ảo", "Xóa màn hình ảo"
        ),
        "id" to compact(
            "Ketuk untuk tampilkan", "Memuat layar...", "Fisik", "Virtual", "Bingkai tebal = Aktif (Roda gigi kanan atas)",
            "  Streaming PC Multi-Jendela Android XR", "Bahasa", "Otomatis (Sistem)",
            "PC: Mencari...", "PC: Ketuk untuk pilih PC  ▾", "PC: %1\$s  •  Terhubung (%2\$s)  ▾", "PC: %1\$s  •  Terputus (%2\$s)  ▾",
            "Pasangkan QR", "Ganti PC", "Muat ulang",
            "Pengaturan Awal PC", "1. Unduh dan jalankan Desk2XR Host di Windows PC\n   Halaman: %1\$s\n2. Kode QR akan muncul di layar PC\n3. Ketuk di bawah untuk memindai QR dengan kamera AURA",
            "Salin URL", "URL unduhan PC disalin", "Buka Halaman", "Tidak dapat membuka browser", "Pindai Kode QR dengan Kamera", "Otomatis / IP",
            "Mode: Fisik + Virtual", "Mode: Hanya AR (Fisik Mati)", "  Virtual:", "%1\$d", "0 (Tanpa virtual)", "Jumlah Layar Virtual",
            "Buka Semua", "Tutup Semua", "Hubungkan ke PC terlebih dahulu",
            "Audio PC: AURA ON", "Audio PC: OFF", "Vol: Standar", "Vol: +%1\$ddB", "Bisukan PC: ON", "Bisukan PC: OFF", "Mik AURA: ON", "Mik AURA: OFF",
            "Kualitas: %1\$d Mbps", "Kualitas: %1\$d Mbps (USB)", "Kabel USB (ADB)", "Kabel USB (LAN)", "Pindai LAN",
            "Mencari host PC...", "Belum terhubung — Jalankan Desk2XR Host di PC lalu pindai QR", "Menghubungkan ke %1\$s...", "Hanya AR", "Normal",
            "Terhubung (%1\$s | %2\$s | %3\$s) | %4\$d monitor / %5\$d jendela", "Kesalahan (%1\$s): %2\$s",
            "Pilih PC", "Pindai Ulang", "Tambah IP...", "Tutup", "Hubungkan", "Batal", "Pasangkan",
            "Pindai Kode QR", "Sejajarkan kode QR di layar PC ke dalam bingkai",
            "Tampilan: ON (Tutup)", "Tampilan: OFF (Buka)", "Paskan Jendela Meluber", "Kunci Rasio: ON", "Kunci Rasio: OFF",
            "Input: Sentuh", "Input: Mouse", "Kontrol: ON", "Kontrol: OFF (Lihat Saja)",
            "Klik Kanan: Siap", "Klik Kanan", "Ukuran Asli 1:1", "Keyboard", "Papan Klip", "Sinkron Ulang",
            "Jendela Aplikasi (%1\$d) %2\$s", "Setelan", "Aktif ON", "Tutup OFF", "Menghubungkan...", "Menghubungkan ulang...",
            "Tambah Monitor Virtual", "Hapus Monitor Virtual"
        ),
    )
}
