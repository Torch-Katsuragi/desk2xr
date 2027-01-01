package com.k_root.desk2xr

import android.content.Context

class ChangelogSettingsStrings(
    val changelogBtn: String = "Changelog",
    val changelogSummary: String = "Open version history in your browser",
)

internal val enChangelogSettingsStrings = ChangelogSettingsStrings()

internal val changelogSettingsTables: Map<String, ChangelogSettingsStrings> = mapOf(
    "en" to enChangelogSettingsStrings,
    "ja" to ChangelogSettingsStrings("更新履歴", "ブラウザで変更内容を見る"),
    "zh-CN" to ChangelogSettingsStrings("更新日志", "在浏览器中查看版本历史"),
    "zh-TW" to ChangelogSettingsStrings("更新日誌", "在瀏覽器中檢視版本紀錄"),
    "ko" to ChangelogSettingsStrings("변경 로그", "브라우저에서 버전 기록 보기"),
    "de" to ChangelogSettingsStrings("Änderungsprotokoll", "Versionsverlauf im Browser öffnen"),
    "fr" to ChangelogSettingsStrings("Historique", "Ouvrir l'historique des versions dans le navigateur"),
    "es" to ChangelogSettingsStrings("Historial de cambios", "Abrir el historial de versiones en el navegador"),
    "it" to ChangelogSettingsStrings("Cronologia", "Apri la cronologia delle versioni nel browser"),
    "pt" to ChangelogSettingsStrings("Histórico", "Abrir o histórico de versões no navegador"),
    "nl" to ChangelogSettingsStrings("Wijzigingen", "Versiegeschiedenis openen in je browser"),
    "ru" to ChangelogSettingsStrings("История изменений", "Открыть историю версий в браузере"),
    "uk" to ChangelogSettingsStrings("Історія змін", "Відкрити історію версій у браузері"),
    "pl" to ChangelogSettingsStrings("Historia zmian", "Otwórz historię wersji w przeglądarce"),
    "cs" to ChangelogSettingsStrings("Seznam změn", "Otevřít historii verzí v prohlížeči"),
    "sk" to ChangelogSettingsStrings("Zoznam zmien", "Otvoriť históriu verzií v prehliadači"),
    "hu" to ChangelogSettingsStrings("Változásnapló", "Verzióelőzmények megnyitása a böngészőben"),
    "ro" to ChangelogSettingsStrings("Istoric modificări", "Deschide istoricul versiunilor în browser"),
    "bg" to ChangelogSettingsStrings("История на промените", "Отворете историята на версиите в браузъра"),
    "hr" to ChangelogSettingsStrings("Povijest promjena", "Otvori povijest verzija u pregledniku"),
    "sl" to ChangelogSettingsStrings("Dnevnik sprememb", "Odpri zgodovino različic v brskalniku"),
    "el" to ChangelogSettingsStrings("Ιστορικό αλλαγών", "Άνοιγμα ιστορικού εκδόσεων στο πρόγραμμα περιήγησης"),
    "sv" to ChangelogSettingsStrings("Ändringslogg", "Öppna versionshistoriken i webbläsaren"),
    "da" to ChangelogSettingsStrings("Ændringslog", "Åbn versionshistorikken i browseren"),
    "fi" to ChangelogSettingsStrings("Muutosloki", "Avaa versiohistoria selaimessa"),
    "nb" to ChangelogSettingsStrings("Endringslogg", "Åpne versjonshistorikken i nettleseren"),
    "et" to ChangelogSettingsStrings("Muudatused", "Ava versiooniajalugu brauseris"),
    "lt" to ChangelogSettingsStrings("Pakeitimų istorija", "Atverti versijų istoriją naršyklėje"),
    "lv" to ChangelogSettingsStrings("Izmaiņu vēsture", "Atvērt versiju vēsturi pārlūkprogrammā"),
    "tr" to ChangelogSettingsStrings("Değişiklikler", "Sürüm geçmişini tarayıcıda aç"),
    "ar" to ChangelogSettingsStrings("سجل التغييرات", "افتح سجل الإصدارات في المتصفح"),
    "hi" to ChangelogSettingsStrings("बदलाव इतिहास", "ब्राउज़र में संस्करण इतिहास खोलें"),
    "th" to ChangelogSettingsStrings("ประวัติการอัปเดต", "เปิดประวัติเวอร์ชันในเบราว์เซอร์"),
    "vi" to ChangelogSettingsStrings("Nhật ký thay đổi", "Mở lịch sử phiên bản trong trình duyệt"),
    "id" to ChangelogSettingsStrings("Riwayat perubahan", "Buka riwayat versi di browser"),
)
