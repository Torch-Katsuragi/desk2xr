package com.k_root.desk2xr

import android.content.Context
import android.content.SharedPreferences

enum class PalmBarAction(val id: String) {
    LAUNCHER_TOGGLE("launcher"),
    PRESETS("presets"),
    START_MENU("start_menu"),
    STASH_ALL_MONITORS("stash_all_monitors"),
    SPEAKER_MUTE("speaker_mute"),
    VR_TOGGLE("vr_toggle"),
    MIC_MUTE("mic_mute"),
    FOLLOW_TOGGLE("follow"),
    HOME_SPACE("home_space"),
    SOFT_KB("soft_kb"),
    CONTROL_CENTER("control_center");

    companion object {
        fun fromId(id: String): PalmBarAction? = when (id) {
            "group_move" -> STASH_ALL_MONITORS
            else -> entries.firstOrNull { it.id == id }
        }
    }
}

data class PalmBarLayout(
    val slots: List<PalmBarAction>,
    val centerIndex: Int,
) {
    val leftCount: Int get() = centerIndex
    val rightCount: Int get() = (slots.lastIndex - centerIndex).coerceAtLeast(0)
    val maxWing: Int get() = maxOf(leftCount, rightCount)
    val centerAction: PalmBarAction get() = slots[centerIndex]

    companion object {
        const val MAX_WING = 3

        val DEFAULT = PalmBarLayout(
            slots = listOf(
                PalmBarAction.LAUNCHER_TOGGLE,
                PalmBarAction.PRESETS,
                PalmBarAction.STASH_ALL_MONITORS,
                PalmBarAction.SPEAKER_MUTE,
            ),
            centerIndex = 2,
        )

        fun sanitize(rawSlots: List<PalmBarAction>, rawCenter: Int): PalmBarLayout {
            val dedup = ArrayList<PalmBarAction>(rawSlots.size)
            for (a in rawSlots) {
                if (a !in dedup) dedup.add(a)
            }
            if (dedup.isEmpty()) return DEFAULT
            var cIdx = rawCenter.coerceIn(0, dedup.lastIndex)
            while (cIdx > MAX_WING) {
                dedup.removeAt(0)
                cIdx--
            }
            while ((dedup.lastIndex - cIdx) > MAX_WING) {
                dedup.removeAt(dedup.lastIndex)
            }
            return PalmBarLayout(dedup, cIdx)
        }
    }
}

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
    private const val KEY_FULL_SPACE_PALM_GESTURE_ENABLED = "full_space_palm_gesture_enabled"
    private const val KEY_FULL_SPACE_PALM_HAND_MODE = "full_space_palm_hand_mode"
    private const val KEY_FULL_SPACE_PALM_BAR_SLOTS = "full_space_palm_bar_slots"
    private const val KEY_FULL_SPACE_PALM_BAR_CENTER = "full_space_palm_bar_center"
    private const val KEY_FULL_SPACE_PALM_BAR_DEFAULT_V2 = "full_space_palm_bar_default_v2"
    private const val KEY_FULL_SPACE_PALM_BAR_DEFAULT_V3 = "full_space_palm_bar_default_v3"

    const val BT_WIN_REMAP_OFF = 0
    const val BT_WIN_REMAP_RIGHT_CTRL = 1
    const val BT_WIN_REMAP_CAPS_LOCK = 2

    const val PALM_HAND_AUTO = 0
    const val PALM_HAND_LEFT = 1
    const val PALM_HAND_RIGHT = 2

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

    fun isFullSpacePalmGestureEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_FULL_SPACE_PALM_GESTURE_ENABLED, true)

    fun setFullSpacePalmGestureEnabled(context: Context, enabled: Boolean) {
        prefs(context).edit().putBoolean(KEY_FULL_SPACE_PALM_GESTURE_ENABLED, enabled).apply()
    }

    fun getFullSpacePalmHandMode(context: Context): Int =
        prefs(context).getInt(KEY_FULL_SPACE_PALM_HAND_MODE, PALM_HAND_AUTO).coerceIn(0, 2)

    fun setFullSpacePalmHandMode(context: Context, mode: Int) {
        prefs(context).edit().putInt(KEY_FULL_SPACE_PALM_HAND_MODE, mode.coerceIn(0, 2)).apply()
    }

    fun getFullSpacePalmBarLayout(context: Context): PalmBarLayout {
        val p = prefs(context)
        val raw = p.getString(KEY_FULL_SPACE_PALM_BAR_SLOTS, null)
        val migratedV2 = p.getBoolean(KEY_FULL_SPACE_PALM_BAR_DEFAULT_V2, false)
        val migratedV3 = p.getBoolean(KEY_FULL_SPACE_PALM_BAR_DEFAULT_V3, false)
        if (raw.isNullOrBlank()) {
            if (!migratedV2 || !migratedV3) {
                p.edit()
                    .putBoolean(KEY_FULL_SPACE_PALM_BAR_DEFAULT_V2, true)
                    .putBoolean(KEY_FULL_SPACE_PALM_BAR_DEFAULT_V3, true)
                    .apply()
            }
            return PalmBarLayout.DEFAULT
        }
        val parsed = raw.split(',').mapNotNull { PalmBarAction.fromId(it.trim()) }
        if (parsed.isEmpty()) return PalmBarLayout.DEFAULT
        val rawCenter = p.getInt(KEY_FULL_SPACE_PALM_BAR_CENTER, parsed.size / 2)
        val clean = PalmBarLayout.sanitize(parsed, rawCenter)
        if (!migratedV3) {
            val v1DefaultSlots = listOf(
                PalmBarAction.STASH_ALL_MONITORS,
                PalmBarAction.PRESETS,
                PalmBarAction.LAUNCHER_TOGGLE,
                PalmBarAction.START_MENU,
                PalmBarAction.SPEAKER_MUTE,
            )
            val v2DefaultSlots = listOf(
                PalmBarAction.LAUNCHER_TOGGLE,
                PalmBarAction.PRESETS,
                PalmBarAction.STASH_ALL_MONITORS,
                PalmBarAction.START_MENU,
                PalmBarAction.SPEAKER_MUTE,
            )
            if (clean.centerIndex == 2 && (clean.slots == v1DefaultSlots || clean.slots == v2DefaultSlots)) {
                p.edit()
                    .remove(KEY_FULL_SPACE_PALM_BAR_SLOTS)
                    .remove(KEY_FULL_SPACE_PALM_BAR_CENTER)
                    .putBoolean(KEY_FULL_SPACE_PALM_BAR_DEFAULT_V2, true)
                    .putBoolean(KEY_FULL_SPACE_PALM_BAR_DEFAULT_V3, true)
                    .apply()
                return PalmBarLayout.DEFAULT
            }
            p.edit()
                .putBoolean(KEY_FULL_SPACE_PALM_BAR_DEFAULT_V2, true)
                .putBoolean(KEY_FULL_SPACE_PALM_BAR_DEFAULT_V3, true)
                .apply()
        }
        return clean
    }

    fun setFullSpacePalmBarLayout(context: Context, layout: PalmBarLayout) {
        val clean = PalmBarLayout.sanitize(layout.slots, layout.centerIndex)
        prefs(context).edit()
            .putString(KEY_FULL_SPACE_PALM_BAR_SLOTS, clean.slots.joinToString(",") { it.id })
            .putInt(KEY_FULL_SPACE_PALM_BAR_CENTER, clean.centerIndex)
            .putBoolean(KEY_FULL_SPACE_PALM_BAR_DEFAULT_V2, true)
            .putBoolean(KEY_FULL_SPACE_PALM_BAR_DEFAULT_V3, true)
            .apply()
    }

    private const val KEY_EXPERIMENTAL_PCVR_ENABLED = "experimental_pcvr_enabled"
    private const val KEY_PCVR_QUALITY_TIER = "pcvr_quality_tier"
    private const val KEY_PCVR_LUMINANCE = "pcvr_luminance"
    private const val KEY_PCVR_CUTOUT_MODE = "pcvr_cutout_mode"
    private const val KEY_PCVR_DANCE_LOCK = "pcvr_dance_lock"
    private const val KEY_PCVR_MIC_MUTED = "pcvr_mic_muted"
    private const val KEY_PCVR_SEATED_MODE = "pcvr_seated_mode"
    private const val KEY_PCVR_HAND_AIM_MODE = "pcvr_hand_aim_mode"
    private const val KEY_PCVR_VIRTUAL_CTRL_MODE = "pcvr_virtual_ctrl_mode"
    private const val KEY_PCVR_INPUT_PROFILE = "pcvr_input_profile"
    private const val KEY_PCVR_RIGHT_TURN_MODE = "pcvr_right_turn_mode"
    private const val KEY_PCVR_FOV_FIT_MODE = "pcvr_fov_fit_mode_v3"
    private const val KEY_CACHED_OPTICS_FP = "pcvr_cached_optics_fp"
    private const val KEY_CACHED_OPTICS_TAN_H = "pcvr_cached_optics_tan_h"
    private const val KEY_CACHED_OPTICS_TAN_U = "pcvr_cached_optics_tan_u"
    private const val KEY_CACHED_OPTICS_TAN_D = "pcvr_cached_optics_tan_d"
    private const val KEY_CACHED_OPTICS_IPD = "pcvr_cached_optics_ipd"
    private const val KEY_CACHED_OPTICS_H_DEG = "pcvr_cached_optics_h_deg"
    private const val KEY_CACHED_OPTICS_V_DEG = "pcvr_cached_optics_v_deg"

    const val PCVR_TIER_LIGHT = 0
    const val PCVR_TIER_STANDARD = 1
    const val PCVR_TIER_NATIVE = 2
    const val PCVR_TIER_SMOOTH_90 = 3

    const val PCVR_CUTOUT_OFF = 0
    const val PCVR_CUTOUT_DESK = 1
    const val PCVR_CUTOUT_FLOOR = 2

    const val PCVR_HAND_AIM_PRE_PINCH = 0
    const val PCVR_HAND_AIM_REAL_1TO1 = 1
    const val PCVR_HAND_AIM_PINCH_RAY = 2

    const val PCVR_VIRTUAL_CTRL_AUTO = 0
    const val PCVR_VIRTUAL_CTRL_ALWAYS_ON = 1
    const val PCVR_VIRTUAL_CTRL_OFF = 2

    const val PCVR_INPUT_PROFILE_AUTO = 0
    const val PCVR_INPUT_PROFILE_VRCHAT = 1
    const val PCVR_INPUT_PROFILE_GENERIC = 2

    const val PCVR_RIGHT_TURN_FOLLOW_PROFILE = 0
    const val PCVR_RIGHT_TURN_STICK_X = 1
    const val PCVR_RIGHT_TURN_HMD_YAW = 2

    const val PCVR_FOV_FIT_PUSH_FRAME = 0
    const val PCVR_FOV_FIT_DIRECT_100 = 1
    const val PCVR_FOV_FIT_WIDE_FISHEYE = 2

    fun isExperimentalPcvrEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_EXPERIMENTAL_PCVR_ENABLED, false)

    fun setExperimentalPcvrEnabled(context: Context, enabled: Boolean) {
        prefs(context).edit().putBoolean(KEY_EXPERIMENTAL_PCVR_ENABLED, enabled).apply()
    }

    fun getPcvrQualityTier(context: Context): Int =
        prefs(context).getInt(KEY_PCVR_QUALITY_TIER, PCVR_TIER_STANDARD).coerceIn(0, 3)

    fun setPcvrQualityTier(context: Context, tier: Int) {
        prefs(context).edit().putInt(KEY_PCVR_QUALITY_TIER, tier.coerceIn(0, 3)).apply()
    }

    fun getPcvrLuminance(context: Context): Float =
        prefs(context).getFloat(KEY_PCVR_LUMINANCE, 1.0f).coerceIn(0.05f, 1.00f)

    fun setPcvrLuminance(context: Context, luminance: Float) {
        prefs(context).edit().putFloat(KEY_PCVR_LUMINANCE, luminance.coerceIn(0.05f, 1.00f)).apply()
    }

    fun getPcvrCutoutMode(context: Context): Int =
        prefs(context).getInt(KEY_PCVR_CUTOUT_MODE, PCVR_CUTOUT_OFF).coerceIn(0, 2)

    fun setPcvrCutoutMode(context: Context, mode: Int) {
        prefs(context).edit().putInt(KEY_PCVR_CUTOUT_MODE, mode.coerceIn(0, 2)).apply()
    }

    fun isPcvrDanceLockEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_PCVR_DANCE_LOCK, false)

    fun setPcvrDanceLockEnabled(context: Context, enabled: Boolean) {
        prefs(context).edit().putBoolean(KEY_PCVR_DANCE_LOCK, enabled).apply()
    }

    // Default ON when entering VR space (the VR client applies its own mic brake / mute state).
    fun isPcvrMicMuted(context: Context): Boolean =
        prefs(context).getBoolean(KEY_PCVR_MIC_MUTED, false)

    fun setPcvrMicMuted(context: Context, muted: Boolean) {
        prefs(context).edit().putBoolean(KEY_PCVR_MIC_MUTED, muted).apply()
    }

    // Default to seated mode: eye height stays locked to natural standing height while looking around.
    fun isPcvrSeatedMode(context: Context): Boolean =
        prefs(context).getBoolean(KEY_PCVR_SEATED_MODE, true)

    fun setPcvrSeatedMode(context: Context, seated: Boolean) {
        prefs(context).edit().putBoolean(KEY_PCVR_SEATED_MODE, seated).apply()
    }

    // Default to Pre-Pinch: 1:1 real-hand tracking while open, smooth laser alignment when index and thumb approach.
    fun getPcvrHandAimMode(context: Context): Int =
        prefs(context).getInt(KEY_PCVR_HAND_AIM_MODE, PCVR_HAND_AIM_PRE_PINCH).coerceIn(0, 2)

    fun setPcvrHandAimMode(context: Context, mode: Int) {
        prefs(context).edit().putInt(KEY_PCVR_HAND_AIM_MODE, mode.coerceIn(0, 2)).apply()
    }

    fun getPcvrVirtualCtrlMode(context: Context): Int =
        prefs(context).getInt(KEY_PCVR_VIRTUAL_CTRL_MODE, PCVR_VIRTUAL_CTRL_AUTO).coerceIn(0, 2)

    fun setPcvrVirtualCtrlMode(context: Context, mode: Int) {
        prefs(context).edit().putInt(KEY_PCVR_VIRTUAL_CTRL_MODE, mode.coerceIn(0, 2)).apply()
    }

    fun getPcvrInputProfile(context: Context): Int =
        prefs(context).getInt(KEY_PCVR_INPUT_PROFILE, PCVR_INPUT_PROFILE_AUTO).coerceIn(0, 2)

    fun setPcvrInputProfile(context: Context, profile: Int) {
        prefs(context).edit().putInt(KEY_PCVR_INPUT_PROFILE, profile.coerceIn(0, 2)).apply()
    }

    fun getPcvrRightTurnMode(context: Context): Int =
        prefs(context).getInt(KEY_PCVR_RIGHT_TURN_MODE, PCVR_RIGHT_TURN_FOLLOW_PROFILE).coerceIn(0, 2)

    fun setPcvrRightTurnMode(context: Context, mode: Int) {
        prefs(context).edit().putInt(KEY_PCVR_RIGHT_TURN_MODE, mode.coerceIn(0, 2)).apply()
    }

    fun getPcvrFovFitMode(context: Context): Int =
        prefs(context).getInt(KEY_PCVR_FOV_FIT_MODE, PCVR_FOV_FIT_PUSH_FRAME).coerceIn(0, 2)

    fun setPcvrFovFitMode(context: Context, mode: Int) {
        prefs(context).edit().putInt(KEY_PCVR_FOV_FIT_MODE, mode.coerceIn(0, 2)).apply()
    }

    private fun currentOpticsFingerprint(): String = "${android.os.Build.DEVICE}|${android.os.Build.MODEL}|v2"

    internal fun getCachedDeviceOptics(context: Context): VrDeviceOptics? {
        val p = prefs(context)
        if (p.getString(KEY_CACHED_OPTICS_FP, null) != currentOpticsFingerprint()) return null
        val th = p.getFloat(KEY_CACHED_OPTICS_TAN_H, 0f)
        val tu = p.getFloat(KEY_CACHED_OPTICS_TAN_U, 0f)
        val td = p.getFloat(KEY_CACHED_OPTICS_TAN_D, 0f)
        if (!th.isFinite() || !tu.isFinite() || !td.isFinite() ||
            th < 0.15f || tu < 0.15f || td < 0.15f
        ) return null
        val ipd = p.getFloat(KEY_CACHED_OPTICS_IPD, VrOpticsCalibration.DEFAULT_IPD_M)
            .takeIf { it.isFinite() && it in 0.045f..0.085f } ?: VrOpticsCalibration.DEFAULT_IPD_M
        val hDeg = p.getFloat(KEY_CACHED_OPTICS_H_DEG, 0f)
        val vDeg = p.getFloat(KEY_CACHED_OPTICS_V_DEG, 0f)
        return VrDeviceOptics(
            valid = true,
            tanHalfH = th,
            tanUp = tu,
            tanDown = td,
            ipdMeters = ipd,
            overscanScale = VrOpticsCalibration.ATW_OVERSCAN_SCALE,
            horizontalFovDeg = hDeg,
            verticalFovDeg = vDeg,
        )
    }

    internal fun saveCachedDeviceOptics(context: Context, optics: VrDeviceOptics) {
        if (!optics.valid) return
        prefs(context).edit()
            .putString(KEY_CACHED_OPTICS_FP, currentOpticsFingerprint())
            .putFloat(KEY_CACHED_OPTICS_TAN_H, optics.tanHalfH)
            .putFloat(KEY_CACHED_OPTICS_TAN_U, optics.tanUp)
            .putFloat(KEY_CACHED_OPTICS_TAN_D, optics.tanDown)
            .putFloat(KEY_CACHED_OPTICS_IPD, optics.ipdMeters)
            .putFloat(KEY_CACHED_OPTICS_H_DEG, optics.horizontalFovDeg)
            .putFloat(KEY_CACHED_OPTICS_V_DEG, optics.verticalFovDeg)
            .apply()
    }

    fun resolvePcvrEffectiveGenericProfile(inputProfile: Int, activeVrAppName: String): Boolean = when (inputProfile) {
        PCVR_INPUT_PROFILE_VRCHAT -> false
        PCVR_INPUT_PROFILE_GENERIC -> true
        else -> activeVrAppName.isNotBlank() && !activeVrAppName.equals("VRChat", ignoreCase = true)
    }

    fun resolvePcvrRightTurnUsesThumbstickX(
        inputProfile: Int,
        rightTurnMode: Int,
        activeVrAppName: String,
    ): Boolean = when (rightTurnMode) {
        PCVR_RIGHT_TURN_STICK_X -> true
        PCVR_RIGHT_TURN_HMD_YAW -> false
        else -> resolvePcvrEffectiveGenericProfile(inputProfile, activeVrAppName)
    }

    private const val KEY_PCVR_MOUSE_TURN = "pcvr_mouse_turn"

    fun isPcvrMouseTurnEnabled(context: Context): Boolean =
        prefs(context).getBoolean(KEY_PCVR_MOUSE_TURN, true)

    fun setPcvrMouseTurnEnabled(context: Context, enabled: Boolean) {
        prefs(context).edit().putBoolean(KEY_PCVR_MOUSE_TURN, enabled).apply()
    }

    private const val KEY_HOST_PANEL_OPACITY_PREFIX = "host_panel_opacity_"

    fun getHostPanelOpacity(context: Context, hostKey: String): Float {
        if (hostKey.isEmpty()) return 1.0f
        return prefs(context).getFloat("$KEY_HOST_PANEL_OPACITY_PREFIX$hostKey", 1.0f).coerceIn(0.05f, 1.0f)
    }

    fun setHostPanelOpacity(context: Context, hostKey: String, alpha: Float) {
        if (hostKey.isEmpty()) return
        prefs(context).edit().putFloat("$KEY_HOST_PANEL_OPACITY_PREFIX$hostKey", alpha.coerceIn(0.05f, 1.0f)).apply()
    }
}
