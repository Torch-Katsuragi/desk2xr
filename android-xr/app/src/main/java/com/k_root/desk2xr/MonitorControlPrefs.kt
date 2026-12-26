package com.k_root.desk2xr

import android.content.Context
import android.content.SharedPreferences

object MonitorControlPrefs {
    internal const val PREF_NAME = "desk2xr_prefs"

    private fun prefs(context: Context): SharedPreferences =
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)

    private fun key(type: String, id: String) = "$type:$id"

    private fun scopedKey(hostKey: String, type: String, id: String) =
        if (hostKey.isNotEmpty()) "$hostKey|$type:$id" else "$type:$id"

    private fun scopedAreaKey(hostKey: String, id: String) =
        if (hostKey.isNotEmpty()) "pref_px_area_${hostKey}|$id" else "pref_px_area_$id"

    private fun readScopedBool(
        context: Context,
        prefix: String,
        type: String,
        id: String,
        hostKey: String,
        virtualDefault: ((DefaultVirtualPreset) -> Boolean)?,
        fallback: (SharedPreferences) -> Boolean,
    ): Boolean {
        val p = prefs(context)
        val sk = "${prefix}_${scopedKey(hostKey, type, id)}"
        if (p.contains(sk)) return p.getBoolean(sk, true)
        if (hostKey.isNotEmpty()) {
            val legacyK = "${prefix}_${key(type, id)}"
            if (p.contains(legacyK)) return p.getBoolean(legacyK, true)
        }
        if (virtualDefault != null && type == "monitor" && id.startsWith("VIRTUAL")) {
            return virtualDefault(getDefaultVirtualPreset(context))
        }
        return fallback(p)
    }

    private fun writeScopedBool(
        context: Context,
        prefix: String,
        type: String,
        id: String,
        hostKey: String,
        value: Boolean,
    ) {
        prefs(context).edit().putBoolean("${prefix}_${scopedKey(hostKey, type, id)}", value).apply()
    }

    fun isTouchEnabled(context: Context, type: String, id: String, hostKey: String = ""): Boolean =
        readScopedBool(context, "touch_on", type, id, hostKey, { it.touchEnabled }) { true }

    fun setTouchEnabled(context: Context, type: String, id: String, enabled: Boolean, hostKey: String = "") =
        writeScopedBool(context, "touch_on", type, id, hostKey, enabled)

    fun isPreferTouchMode(context: Context, type: String, id: String, hostKey: String = ""): Boolean =
        readScopedBool(context, "prefer_touch", type, id, hostKey, { it.preferTouchMode }) {
            it.getBoolean("prefer_touch_mode", true)
        }

    fun setPreferTouchMode(
        context: Context,
        type: String,
        id: String,
        preferTouch: Boolean,
        hostKey: String = "",
        updateGlobalDefault: Boolean = true,
    ) {
        prefs(context).edit().apply {
            putBoolean("prefer_touch_${scopedKey(hostKey, type, id)}", preferTouch)
            if (updateGlobalDefault) {
                putBoolean("prefer_touch_mode", preferTouch)
            }
            apply()
        }
    }

    fun isAspectLocked(context: Context, type: String, id: String, hostKey: String = ""): Boolean =
        readScopedBool(context, "aspect_lock", type, id, hostKey, { it.aspectLocked }) { type != "window" }

    fun setAspectLocked(context: Context, type: String, id: String, locked: Boolean, hostKey: String = "") =
        writeScopedBool(context, "aspect_lock", type, id, hostKey, locked)

    data class DefaultVirtualPreset(
        val width: Int,
        val height: Int,
        val hz: Int,
        val dpi: Int,
        val aspectLocked: Boolean = false,
        val touchEnabled: Boolean = true,
        val preferTouchMode: Boolean = true,
    )

    fun getDefaultVirtualPreset(context: Context): DefaultVirtualPreset {
        val p = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
        return DefaultVirtualPreset(
            width = p.getInt("default_virt_w", 1920),
            height = p.getInt("default_virt_h", 1080),
            hz = p.getInt("default_virt_hz", 72),
            dpi = p.getInt("default_virt_dpi", 100),
            aspectLocked = p.getBoolean("default_virt_aspect_lock", false),
            touchEnabled = p.getBoolean("default_virt_touch_on", true),
            preferTouchMode = p.getBoolean("default_virt_prefer_touch", p.getBoolean("prefer_touch_mode", true)),
        )
    }

    fun setDefaultVirtualPreset(
        context: Context,
        width: Int,
        height: Int,
        hz: Int,
        dpi: Int,
        aspectLocked: Boolean? = null,
        touchEnabled: Boolean? = null,
        preferTouchMode: Boolean? = null,
    ) {
        val cur = getDefaultVirtualPreset(context)
        saveDefaultVirtualPreset(
            context,
            cur.copy(
                width = width,
                height = height,
                hz = hz,
                dpi = dpi,
                aspectLocked = aspectLocked ?: cur.aspectLocked,
                touchEnabled = touchEnabled ?: cur.touchEnabled,
                preferTouchMode = preferTouchMode ?: cur.preferTouchMode,
            )
        )
    }

    fun saveDefaultVirtualPreset(context: Context, preset: DefaultVirtualPreset) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .edit()
            .putInt("default_virt_w", preset.width)
            .putInt("default_virt_h", preset.height)
            .putInt("default_virt_hz", preset.hz)
            .putInt("default_virt_dpi", preset.dpi)
            .putBoolean("default_virt_aspect_lock", preset.aspectLocked)
            .putBoolean("default_virt_touch_on", preset.touchEnabled)
            .putBoolean("default_virt_prefer_touch", preset.preferTouchMode)
            .apply()
    }

    fun applyDefaultPresetToNewVirtualMonitor(
        context: Context,
        monitorId: String,
        actualW: Int,
        actualH: Int,
        hostKey: String = "",
    ) {
        val preset = getDefaultVirtualPreset(context)
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .edit()
            .putBoolean("touch_on_${scopedKey(hostKey, "monitor", monitorId)}", preset.touchEnabled)
            .putBoolean("prefer_touch_${scopedKey(hostKey, "monitor", monitorId)}", preset.preferTouchMode)
            .putBoolean("aspect_lock_${scopedKey(hostKey, "monitor", monitorId)}", preset.aspectLocked)
            .putLong(scopedAreaKey(hostKey, monitorId), actualW.toLong() * actualH.toLong())
            .apply()
    }

    fun clearVirtualMonitorPrefs(context: Context, monitorId: String, hostKey: String = "") {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .edit()
            .remove("touch_on_${scopedKey(hostKey, "monitor", monitorId)}")
            .remove("prefer_touch_${scopedKey(hostKey, "monitor", monitorId)}")
            .remove("aspect_lock_${scopedKey(hostKey, "monitor", monitorId)}")
            .remove(scopedAreaKey(hostKey, monitorId))
            .apply()
    }

    fun getPreferredPixelArea(context: Context, id: String, hostKey: String = ""): Long {
        val p = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
        val sk = scopedAreaKey(hostKey, id)
        if (p.contains(sk)) return p.getLong(sk, 0L)
        if (hostKey.isNotEmpty()) {
            return p.getLong("pref_px_area_$id", 0L)
        }
        return 0L
    }

    fun setPreferredPixelArea(context: Context, id: String, area: Long, hostKey: String = "") {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .edit().putLong(scopedAreaKey(hostKey, id), area).apply()
    }

    fun isQuickDeckEnabled(context: Context, type: String, id: String, hostKey: String = ""): Boolean =
        readScopedBool(context, "quick_deck", type, id, hostKey, null) { false }

    fun setQuickDeckEnabled(context: Context, type: String, id: String, enabled: Boolean, hostKey: String = "") =
        writeScopedBool(context, "quick_deck", type, id, hostKey, enabled)

    private const val KEY_BARE_HAND_HOLD_RC = "bare_hand_hold_rc_enabled"

    @Volatile
    private var cachedBareHandHoldRc: Boolean? = null

    fun isBareHandHoldRightClickEnabled(context: Context): Boolean {
        cachedBareHandHoldRc?.let { return it }
        val v = prefs(context).getBoolean(KEY_BARE_HAND_HOLD_RC, true)
        cachedBareHandHoldRc = v
        return v
    }

    fun setBareHandHoldRightClickEnabled(context: Context, enabled: Boolean) {
        cachedBareHandHoldRc = enabled
        prefs(context).edit().putBoolean(KEY_BARE_HAND_HOLD_RC, enabled).apply()
    }

    private const val KEY_AUTO_NATIVE_SOFT_KB_FOLLOW = "auto_native_soft_kb_follow"
    private const val KEY_BT_KB_EVGRAB_ENABLED = "bt_kb_evgrab_enabled"
    private const val KEY_BT_KB_WIN_REMAP_MODE = "bt_kb_win_remap_mode"
    private const val KEY_BT_KB_ALTTAB_FALLBACK = "bt_kb_alttab_fallback"
    private const val KEY_FULL_SPACE_OFF_VIEW_FPS_THROTTLE = "full_space_off_view_fps_throttle"

    const val BT_WIN_REMAP_OFF = 0
    const val BT_WIN_REMAP_RIGHT_CTRL = 1
    const val BT_WIN_REMAP_CAPS_LOCK = 2

    fun isAutoNativeSoftKbFollowEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_AUTO_NATIVE_SOFT_KB_FOLLOW, true)

    fun setAutoNativeSoftKbFollowEnabled(context: Context, enabled: Boolean) {
        prefs(context).edit().putBoolean(KEY_AUTO_NATIVE_SOFT_KB_FOLLOW, enabled).apply()
    }

    fun isBtKbEvgrabEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_BT_KB_EVGRAB_ENABLED, true)

    fun setBtKbEvgrabEnabled(context: Context, enabled: Boolean) {
        prefs(context).edit().putBoolean(KEY_BT_KB_EVGRAB_ENABLED, enabled).apply()
    }

    fun getBtKbWinRemapMode(context: Context): Int =
        prefs(context).getInt(KEY_BT_KB_WIN_REMAP_MODE, BT_WIN_REMAP_RIGHT_CTRL).coerceIn(0, 2)

    fun setBtKbWinRemapMode(context: Context, mode: Int) {
        prefs(context).edit().putInt(KEY_BT_KB_WIN_REMAP_MODE, mode.coerceIn(0, 2)).apply()
    }

    fun isBtKbAltTabFallbackEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_BT_KB_ALTTAB_FALLBACK, true)

    fun setBtKbAltTabFallbackEnabled(context: Context, enabled: Boolean) {
        prefs(context).edit().putBoolean(KEY_BT_KB_ALTTAB_FALLBACK, enabled).apply()
    }

    fun isFullSpaceOffViewFpsThrottleEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_FULL_SPACE_OFF_VIEW_FPS_THROTTLE, true)

    fun setFullSpaceOffViewFpsThrottleEnabled(context: Context, enabled: Boolean) {
        prefs(context).edit().putBoolean(KEY_FULL_SPACE_OFF_VIEW_FPS_THROTTLE, enabled).apply()
    }
}
