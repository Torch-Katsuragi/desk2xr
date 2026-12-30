package com.k_root.desk2xr

import android.content.Context
import android.content.SharedPreferences
import java.util.Locale
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.atomic.AtomicLong

/**
 * Manages scoped Full Space spatial audio preferences:
 * - Global master toggle (legacy `full_space_spatial_audio_enabled`)
 * - Per-host (device) toggle for Monitor mode and background/unmatched audio
 * - Per-app toggle for App Windows (keyed by canonical process/taskbar identifier)
 */
object SpatialAudioPrefs {
    private const val PREFS_NAME = "desk2xr_prefs"
    const val PREF_GLOBAL_MASTER = "full_space_spatial_audio_enabled"

    private val revCounter = AtomicLong(1L)

    @Volatile
    var revision: Long = 1L
        private set

    @Volatile
    private var globalMasterCache: Boolean? = null

    private val windowAppKeyByHostAndId = ConcurrentHashMap<String, String>()
    private val latestWindowIdsByHost = ConcurrentHashMap<String, Map<String, String>>()
    private val aliasByHostAndTbId = ConcurrentHashMap<String, String>()

    private fun bumpRevision() {
        revision = revCounter.incrementAndGet()
    }

    private fun prefs(context: Context?): SharedPreferences? =
        try {
            context?.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
        } catch (_: Throwable) {
            null
        }

    internal fun sanitize(raw: String): String {
        val cleaned = raw.trim().lowercase(Locale.ROOT).replace(Regex("[^a-z0-9._-]"), "_")
        val trimmed = if (cleaned.length > 96) cleaned.substring(0, 96) else cleaned
        return trimmed.ifEmpty { "default" }
    }

    private fun hostPrefKey(hostKey: String): String =
        "full_space_spatial_host_${sanitize(hostKey)}"

    private fun appPrefKey(hostKey: String, appKey: String): String =
        "full_space_spatial_app_${sanitize(hostKey)}__${sanitize(appKey)}"

    private fun aliasPrefKey(hostKey: String, tbAppIdLower: String): String =
        "full_space_spatial_alias_${sanitize(hostKey)}__${sanitize(tbAppIdLower)}"

    internal fun canonicalAppKeyForWindow(
        process: String,
        title: String,
        taskbarAppId: String = "",
    ): String {
        val proc = process.trim()
            .lowercase(Locale.ROOT)
            .removeSuffix(".exe")
            .removeSuffix(".app")
            .trim()
        if (proc.isNotEmpty() && proc != "applicationframehost") {
            return "proc:$proc"
        }
        val tb = taskbarAppId.trim().lowercase(Locale.ROOT)
        if (tb.isNotEmpty()) {
            return "tb:$tb"
        }
        val derived = AppWindowIconGridView.deriveAppDisplayName(
            WindowItem("", title, process, 0, 0)
        ).trim().lowercase(Locale.ROOT)
        return "uwp:${derived.ifEmpty { "app" }}"
    }

    private fun recordAlias(context: Context?, hostKey: String, tbIdLower: String, procAppKey: String) {
        if (hostKey.isEmpty() || tbIdLower.isEmpty() || !procAppKey.startsWith("proc:")) return
        val mapKey = "$hostKey|$tbIdLower"
        val prev = aliasByHostAndTbId.put(mapKey, procAppKey)
        if (prev != procAppKey) {
            prefs(context)?.edit()?.putString(aliasPrefKey(hostKey, tbIdLower), procAppKey)?.apply()
        }
    }

    private fun lookupAlias(context: Context?, hostKey: String, tbIdLower: String): String {
        if (hostKey.isEmpty() || tbIdLower.isEmpty()) return ""
        val mapKey = "$hostKey|$tbIdLower"
        aliasByHostAndTbId[mapKey]?.let { return it }
        val stored = prefs(context)?.getString(aliasPrefKey(hostKey, tbIdLower), null).orEmpty()
        if (stored.isNotEmpty()) {
            aliasByHostAndTbId[mapKey] = stored
        }
        return stored
    }

    fun canonicalAppKeyForEntry(
        context: Context?,
        hostKey: String,
        entry: AppWindowIconGridView.AppGroupEntry,
    ): String {
        if (entry.isSecureDesktop || entry.isVrSpace) return ""
        val tbId = entry.taskbarItem?.appId?.trim()?.lowercase(Locale.ROOT).orEmpty()
        val win = entry.primaryWindow ?: entry.windows.firstOrNull()
        if (win != null) {
            val key = canonicalAppKeyForWindow(win.process, win.title, tbId)
            if (tbId.isNotEmpty() && key.startsWith("proc:")) {
                recordAlias(context, hostKey, tbId, key)
            }
            return key
        }
        if (tbId.isNotEmpty()) {
            val aliased = lookupAlias(context, hostKey, tbId)
            if (aliased.isNotEmpty()) return aliased
            return "tb:$tbId"
        }
        val labelKey = entry.displayLabel.trim().lowercase(Locale.ROOT)
        return if (labelKey.isEmpty()) "" else "uwp:$labelKey"
    }

    fun updateFromSources(context: Context, hostKey: String, res: SourcesResult): Boolean {
        if (hostKey.isEmpty()) return false
        val tbAppIdByWinId = HashMap<String, String>()
        for (item in res.shellTaskbar?.items.orEmpty()) {
            val appId = item.appId.trim().lowercase(Locale.ROOT)
            if (appId.isEmpty()) continue
            for (wid in item.windowIds) {
                if (wid.isNotEmpty()) {
                    tbAppIdByWinId.putIfAbsent(wid, appId)
                }
            }
        }
        val p = prefs(context)
        var migrated = false
        val winMap = HashMap<String, String>(res.windows.size)
        for (w in res.windows) {
            if (w.id.isEmpty()) continue
            val tbId = tbAppIdByWinId[w.id].orEmpty()
            val key = canonicalAppKeyForWindow(w.process, w.title, tbId)
            windowAppKeyByHostAndId["$hostKey|${w.id}"] = key
            winMap[w.id] = key
            if (tbId.isNotEmpty() && key.startsWith("proc:")) {
                recordAlias(context, hostKey, tbId, key)
                if (p != null) {
                    val oldKey = appPrefKey(hostKey, "tb:$tbId")
                    val newKey = appPrefKey(hostKey, key)
                    if (p.contains(oldKey) && !p.contains(newKey)) {
                        val oldVal = p.getBoolean(oldKey, true)
                        p.edit().putBoolean(newKey, oldVal).remove(oldKey).apply()
                        migrated = true
                    }
                }
            }
        }
        if (migrated) {
            bumpRevision()
        }
        val prevMap = latestWindowIdsByHost.put(hostKey, winMap)
        return prevMap != winMap || migrated
    }

    fun registerWindowFromItem(
        context: Context?,
        hostKey: String,
        win: WindowItem,
        taskbarItems: List<ShellTaskbarItem> = emptyList(),
    ) {
        if (hostKey.isEmpty() || win.id.isEmpty()) return
        val tbId = taskbarItems.firstOrNull { win.id in it.windowIds }?.appId?.trim()?.lowercase(Locale.ROOT).orEmpty()
        val key = canonicalAppKeyForWindow(win.process, win.title, tbId)
        windowAppKeyByHostAndId["$hostKey|${win.id}"] = key
        if (tbId.isNotEmpty() && key.startsWith("proc:")) {
            recordAlias(context, hostKey, tbId, key)
        }
    }

    fun resolveAppKeyForWindowId(hostKey: String, windowId: String): String {
        if (hostKey.isEmpty() || windowId.isEmpty()) return ""
        return windowAppKeyByHostAndId["$hostKey|$windowId"].orEmpty()
    }

    fun isGlobalMasterEnabled(context: Context?): Boolean {
        globalMasterCache?.let { return it }
        val p = prefs(context) ?: return true
        val loaded = try {
            p.getBoolean(PREF_GLOBAL_MASTER, true)
        } catch (_: Throwable) {
            true
        }
        globalMasterCache = loaded
        return loaded
    }

    fun setGlobalMasterEnabled(context: Context?, enabled: Boolean) {
        globalMasterCache = enabled
        prefs(context)?.edit()?.putBoolean(PREF_GLOBAL_MASTER, enabled)?.apply()
        bumpRevision()
    }

    fun isHostSpatialAudioEnabled(context: Context?, hostKey: String): Boolean {
        if (!isGlobalMasterEnabled(context)) return false
        if (hostKey.isEmpty()) return true
        return prefs(context)?.getBoolean(hostPrefKey(hostKey), true) ?: true
    }

    fun setHostSpatialAudioEnabled(context: Context?, hostKey: String, enabled: Boolean) {
        if (hostKey.isEmpty()) {
            setGlobalMasterEnabled(context, enabled)
            return
        }
        if (enabled && !isGlobalMasterEnabled(context)) {
            setGlobalMasterEnabled(context, true)
        }
        prefs(context)?.edit()?.putBoolean(hostPrefKey(hostKey), enabled)?.apply()
        bumpRevision()
    }

    fun isAppSpatialAudioEnabled(context: Context?, hostKey: String, appKey: String): Boolean {
        if (!isGlobalMasterEnabled(context)) return false
        if (hostKey.isEmpty() || appKey.isEmpty()) {
            return isHostSpatialAudioEnabled(context, hostKey)
        }
        return prefs(context)?.getBoolean(appPrefKey(hostKey, appKey), true) ?: true
    }

    fun setAppSpatialAudioEnabled(
        context: Context?,
        hostKey: String,
        appKey: String,
        enabled: Boolean,
    ) {
        if (hostKey.isEmpty() || appKey.isEmpty()) {
            setHostSpatialAudioEnabled(context, hostKey, enabled)
            return
        }
        if (enabled && !isGlobalMasterEnabled(context)) {
            setGlobalMasterEnabled(context, true)
        }
        prefs(context)?.edit()?.putBoolean(appPrefKey(hostKey, appKey), enabled)?.apply()
        bumpRevision()
    }

    fun isAppSpatialAudioEnabledForEntry(
        context: Context?,
        hostKey: String,
        entry: AppWindowIconGridView.AppGroupEntry,
    ): Boolean {
        val appKey = canonicalAppKeyForEntry(context, hostKey, entry)
        return if (appKey.isEmpty()) true else isAppSpatialAudioEnabled(context, hostKey, appKey)
    }

    fun isSpatialAudioEnabledForRoute(
        context: Context?,
        hostKey: String,
        targetWindowId: String,
    ): Boolean {
        if (!isGlobalMasterEnabled(context)) return false
        if (targetWindowId.isNotEmpty()) {
            val appKey = resolveAppKeyForWindowId(hostKey, targetWindowId)
            if (appKey.isNotEmpty()) {
                return isAppSpatialAudioEnabled(context, hostKey, appKey)
            }
        }
        return isHostSpatialAudioEnabled(context, hostKey)
    }

    internal fun shouldRequestPerAppRoutingHelper(
        globalMaster: Boolean,
        hostSpatial: Boolean,
        anyTrackedWindowSpatial: Boolean,
    ): Boolean = globalMaster && (hostSpatial || anyTrackedWindowSpatial)

    fun shouldRequestPerAppRoutingForHost(
        context: Context?,
        hostKey: String,
        trackedWindowIds: List<String>,
    ): Boolean {
        val global = isGlobalMasterEnabled(context)
        val hostOn = isHostSpatialAudioEnabled(context, hostKey)
        val anyWinOn = trackedWindowIds.any { isSpatialAudioEnabledForRoute(context, hostKey, it) }
        return shouldRequestPerAppRoutingHelper(global, hostOn, anyWinOn)
    }

    fun knownClosedWindowsWithSpatialOff(
        context: Context?,
        hostKey: String,
        excludeWindowIds: Set<String>,
    ): List<String> {
        if (!isGlobalMasterEnabled(context) || hostKey.isEmpty()) return emptyList()
        val snap = latestWindowIdsByHost[hostKey] ?: return emptyList()
        val pickedByApp = LinkedHashMap<String, String>()
        for ((wid, appKey) in snap.entries.sortedBy { it.key }) {
            if (wid in excludeWindowIds || appKey.isEmpty()) continue
            if (pickedByApp.containsKey(appKey)) continue
            if (!isAppSpatialAudioEnabled(context, hostKey, appKey)) {
                pickedByApp[appKey] = wid
                if (pickedByApp.size >= 8) break
            }
        }
        return pickedByApp.values.toList()
    }
}
