package com.k_root.desk2xr

import android.content.Context
import android.content.res.Resources
import java.util.Locale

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

    fun xrViewSettings(context: Context? = null): XrViewSettingsStrings =
        if (resolvedCode(context) == "ja") jaXrViewSettingsStrings else enXrViewSettingsStrings

    fun handGestureSettings(context: Context? = null): HandGestureSettingsStrings =
        handGestureSettingsTables[resolvedCode(context)] ?: enHandGestureSettingsStrings

    fun notificationRelaySettings(context: Context? = null): NotificationRelaySettingsStrings =
        if (resolvedCode(context) == "ja") jaNotificationRelaySettingsStrings else enNotificationRelaySettingsStrings

    fun keyboardPassthroughSettings(context: Context? = null): KeyboardPassthroughSettingsStrings =
        if (resolvedCode(context) == "ja") jaKeyboardPassthroughSettingsStrings else enKeyboardPassthroughSettingsStrings

    fun perAppAudioSettings(context: Context? = null): PerAppAudioSettingsStrings =
        if (resolvedCode(context) == "ja") jaPerAppAudioSettingsStrings else enPerAppAudioSettingsStrings

    fun discordFeedbackSettings(context: Context? = null): DiscordFeedbackStrings =
        if (resolvedCode(context) == "ja") jaDiscordFeedbackStrings else enDiscordFeedbackStrings

    fun changelogSettings(context: Context? = null): ChangelogSettingsStrings =
        changelogSettingsTables[resolvedCode(context)] ?: enChangelogSettingsStrings

    fun s(context: Context? = null): AppStrings {
        val code = resolvedCode(context)
        return AppI18nTranslations.tables[code] ?: AppI18nTranslations.enStrings
    }
}
