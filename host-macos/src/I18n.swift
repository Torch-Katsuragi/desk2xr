import Foundation

enum HostI18n {
    static var isJapanese: Bool {
        (Locale.preferredLanguages.first ?? "en").lowercased().hasPrefix("ja")
    }

    static func t(_ key: String) -> String {
        let ja = isJapanese
        switch key {
        case "active_streams":   return ja ? "接続中のストリーム" : "Active Streams"
        case "show_qr":          return ja ? "ペアリング QR を表示..." : "Show Pairing QR..."
        case "copy_pin":         return ja ? "PIN をコピー" : "Copy PIN"
        case "open_log":         return ja ? "ログファイルを開く" : "Open Log File"
        case "check_update":     return ja ? "アップデートを確認..." : "Check for Updates..."
        case "update_avail":     return ja ? "新しいバージョンがあります" : "Update Available"
        case "launch_at_login":  return ja ? "ログイン時に自動起動" : "Launch at Login"
        case "perm_screen":      return ja ? "画面収録" : "Screen Recording"
        case "perm_input":       return ja ? "入力制御" : "Input Control"
        case "perm_ok":          return ja ? "許可済み" : "OK"
        case "perm_req":         return ja ? "要許可" : "Required"
        case "quit":             return ja ? "Desk2XR Host を終了" : "Quit Desk2XR Host"
        case "qr_title":         return ja ? "Desk2XR Host — ペアリング QR" : "Desk2XR Host — Pairing QR"
        case "qr_hint":          return ja ? "Android XR の Desk2XR アプリでスキャンしてください" : "Scan with Desk2XR on Android XR"
        case "up_to_date":       return ja ? "最新バージョンです" : "You're up to date"
        case "update_dl":        return ja ? "リリースページを開く" : "Open Release Page"
        default:                 return key
        }
    }
}
