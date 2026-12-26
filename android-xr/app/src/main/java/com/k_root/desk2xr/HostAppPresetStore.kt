package com.k_root.desk2xr

import android.content.Context
import org.json.JSONArray
import org.json.JSONObject
import java.util.Locale
import java.util.UUID

data class SavedPinnedAppSpec(
    val slotKey: String,
    val appId: String,
    val appName: String,
    val process: String,
    val instanceIndex: Int,
    val width: Int,
    val height: Int,
    val resizable: Boolean = true,
)

data class HostAppConfigPreset(
    val presetId: String,
    val hostKey: String,
    val name: String,
    val apps: List<SavedPinnedAppSpec>,
    val updatedAtMs: Long,
    val spatialLayouts: List<SpatialLayoutPreset>,
)

object HostAppPresetStore {
    private val PREF_NAME get() = MonitorControlPrefs.PREF_NAME
    private const val KEY_APP_PRESETS = "host_app_config_presets_v1"

    private fun readRoot(context: Context): JSONObject {
        val raw = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .getString(KEY_APP_PRESETS, null) ?: return JSONObject()
        return try {
            JSONObject(raw)
        } catch (_: Exception) {
            JSONObject()
        }
    }

    private fun writeRoot(context: Context, root: JSONObject) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .edit().putString(KEY_APP_PRESETS, root.toString()).apply()
    }

    private fun normalizeName(s: String): String =
        s.lowercase(Locale.ROOT).filter { it.isLetterOrDigit() }

    private fun findPinnedTaskbarItemForWindow(
        win: WindowItem,
        pinnedItems: List<ShellTaskbarItem>,
    ): ShellTaskbarItem? {
        pinnedItems.firstOrNull { win.id in it.windowIds }?.let { return it }
        val appDispNorm = normalizeName(AppWindowIconGridView.deriveAppDisplayName(win))
        if (appDispNorm.length >= 2) {
            pinnedItems.firstOrNull { tb ->
                val tbNorm = normalizeName(tb.name)
                tbNorm.length >= 2 && (tbNorm == appDispNorm || tbNorm.contains(appDispNorm) || appDispNorm.contains(tbNorm))
            }?.let { return it }
        }
        return null
    }

    /**
     * Resolves open XR app windows belonging to taskbar-pinned apps into stable appId#instanceIndex specs.
     * Returns Triple(savedSpecs, slotKeyByWindowId, skippedUnpinnedCount).
     */
    fun resolvePinnedSpecsFromOpenWindows(
        openWindowIds: List<String>,
        windows: List<WindowItem>,
        taskbarItems: List<ShellTaskbarItem>,
    ): Triple<List<SavedPinnedAppSpec>, Map<String, String>, Int> {
        val pinnedItems = taskbarItems.filter { it.kind == "app" && it.pinned && it.appId.isNotEmpty() }
        val winById = windows.associateBy { it.id }
        val instanceByAppIdLower = HashMap<String, Int>()
        val specs = ArrayList<SavedPinnedAppSpec>()
        val slotByWinId = LinkedHashMap<String, String>()
        var skippedUnpinned = 0

        for (wid in openWindowIds) {
            val w = winById[wid] ?: continue
            val tb = findPinnedTaskbarItemForWindow(w, pinnedItems)
            if (tb == null) {
                skippedUnpinned++
                continue
            }
            val appIdLower = tb.appId.lowercase(Locale.ROOT)
            val instIdx = instanceByAppIdLower[appIdLower] ?: 0
            instanceByAppIdLower[appIdLower] = instIdx + 1
            val slotKey = "$appIdLower#$instIdx"
            val cleanName = tb.name.ifBlank { AppWindowIconGridView.deriveAppDisplayName(w) }.ifBlank { tb.appId }
            specs.add(
                SavedPinnedAppSpec(
                    slotKey = slotKey,
                    appId = tb.appId,
                    appName = cleanName,
                    process = w.process,
                    instanceIndex = instIdx,
                    width = w.width.coerceAtLeast(360),
                    height = w.height.coerceAtLeast(240),
                    resizable = w.resizable,
                )
            )
            slotByWinId[w.id] = slotKey
        }
        return Triple(specs, slotByWinId, skippedUnpinned)
    }

    /**
     * Matches saved preset slots to live running Windows windows, preferring already-open XR windows.
     */
    fun matchWindowsToPresetSlots(
        presetApps: List<SavedPinnedAppSpec>,
        sources: SourcesResult?,
        preferredOpenWindowIds: Set<String> = emptySet(),
    ): Map<String, WindowItem> {
        if (sources == null || presetApps.isEmpty()) return emptyMap()
        val appTbItems = sources.shellTaskbar?.items.orEmpty().filter { it.kind == "app" }
        val winById = sources.windows.associateBy { it.id }
        val usedWinIds = HashSet<String>()
        val matched = LinkedHashMap<String, WindowItem>()

        for (spec in presetApps) {
            val tb = appTbItems.firstOrNull { it.appId.equals(spec.appId, ignoreCase = true) }
                ?: appTbItems.firstOrNull {
                    val sn = normalizeName(spec.appName)
                    val tn = normalizeName(it.name)
                    sn.length >= 2 && tn.length >= 2 && (sn == tn || tn.contains(sn) || sn.contains(tn))
                }
            val candidateWins = ArrayList<WindowItem>()
            if (tb != null && tb.windowIds.isNotEmpty()) {
                for (wid in tb.windowIds) {
                    val w = winById[wid] ?: continue
                    if (w.id !in usedWinIds) candidateWins.add(w)
                }
            }
            if (candidateWins.isEmpty() && spec.process.isNotEmpty()) {
                for (w in sources.windows) {
                    if (w.id !in usedWinIds && w.process.equals(spec.process, ignoreCase = true)) {
                        candidateWins.add(w)
                    }
                }
            }
            if (candidateWins.isEmpty()) continue
            val picked = candidateWins.sortedWith(
                compareByDescending<WindowItem> { it.id in preferredOpenWindowIds }
                    .thenBy { it.minimized }
            ).first()
            usedWinIds.add(picked.id)
            matched[spec.slotKey] = picked
        }
        return matched
    }

    private fun buildDefaultPresetName(specs: List<SavedPinnedAppSpec>): String {
        val names = specs.map { it.appName.trim() }.filter { it.isNotEmpty() }.distinct()
        if (names.isEmpty()) return "App Preset"
        return when {
            names.size <= 3 -> names.joinToString(" + ")
            else -> "${names[0]} + ${names[1]} +${names.size - 2}"
        }
    }

    private fun specToJson(s: SavedPinnedAppSpec): JSONObject = JSONObject().apply {
        put("slot_key", s.slotKey)
        put("app_id", s.appId)
        put("app_name", s.appName)
        put("process", s.process)
        put("instance_index", s.instanceIndex)
        put("width", s.width)
        put("height", s.height)
        put("resizable", s.resizable)
    }

    private fun jsonToSpec(o: JSONObject): SavedPinnedAppSpec? {
        val appId = o.optString("app_id", "")
        val slotKey = o.optString("slot_key", "").ifEmpty {
            if (appId.isEmpty()) return null
            "${appId.lowercase(Locale.ROOT)}#${o.optInt("instance_index", 0)}"
        }
        if (appId.isEmpty() || slotKey.isEmpty()) return null
        return SavedPinnedAppSpec(
            slotKey = slotKey,
            appId = appId,
            appName = o.optString("app_name", appId),
            process = o.optString("process", ""),
            instanceIndex = o.optInt("instance_index", 0),
            width = o.optInt("width", 1280).coerceAtLeast(360),
            height = o.optInt("height", 800).coerceAtLeast(240),
            resizable = o.optBoolean("resizable", true),
        )
    }

    private fun spatialToJson(sl: SpatialLayoutPreset): JSONObject = JSONObject().apply {
        put("layout_id", sl.layoutId)
        put("name", sl.name)
        put("is_autosave", sl.isAutosave)
        put("updated_at_ms", sl.updatedAtMs)
        put("group_yaw_offset_deg", sl.groupYawOffsetDeg.toDouble())
        put("viewer_relative", sl.viewerRelative)
        put("pose_ver", sl.poseVersion)
        val arr = JSONArray()
        for (p in sl.panels) {
            arr.put(JSONObject().apply {
                put("monitor_id", p.monitorId)
                put("rel_x", p.relX.toDouble())
                put("rel_y", p.relY.toDouble())
                put("rel_z", p.relZ.toDouble())
                put("qx", p.qx.toDouble())
                put("qy", p.qy.toDouble())
                put("qz", p.qz.toDouble())
                put("qw", p.qw.toDouble())
                put("width_meters", p.widthMeters.toDouble())
                put("height_meters", p.heightMeters.toDouble())
                put("scale_ratio", p.scaleRatio.toDouble())
            })
        }
        put("panels", arr)
    }

    private fun jsonToSpatial(o: JSONObject): SpatialLayoutPreset? {
        val id = o.optString("layout_id", "")
        if (id.isEmpty()) return null
        val pArr = o.optJSONArray("panels") ?: JSONArray()
        val panels = ArrayList<SavedSpatialPanelPose>(pArr.length())
        for (i in 0 until pArr.length()) {
            val po = pArr.optJSONObject(i) ?: continue
            val mid = po.optString("monitor_id", "")
            if (mid.isEmpty()) continue
            panels.add(
                SavedSpatialPanelPose(
                    monitorId = mid,
                    relX = po.optDouble("rel_x", 0.0).toFloat(),
                    relY = po.optDouble("rel_y", 0.0).toFloat(),
                    relZ = po.optDouble("rel_z", -1.4).toFloat(),
                    qx = po.optDouble("qx", 0.0).toFloat(),
                    qy = po.optDouble("qy", 0.0).toFloat(),
                    qz = po.optDouble("qz", 0.0).toFloat(),
                    qw = po.optDouble("qw", 1.0).toFloat(),
                    widthMeters = po.optDouble("width_meters", 1.0).toFloat(),
                    heightMeters = po.optDouble("height_meters", 0.65).toFloat(),
                    scaleRatio = po.optDouble("scale_ratio", 1.0).toFloat().coerceIn(0.35f, 5.5f),
                )
            )
        }
        return SpatialLayoutPreset(
            layoutId = id,
            name = o.optString("name", ""),
            isAutosave = o.optBoolean("is_autosave", id == HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID),
            panels = panels,
            updatedAtMs = o.optLong("updated_at_ms", 0L),
            groupYawOffsetDeg = o.optDouble("group_yaw_offset_deg", 0.0).toFloat(),
            viewerRelative = o.optBoolean("viewer_relative", true),
            poseVersion = o.optInt("pose_ver", 1),
        )
    }

    private fun presetToJson(p: HostAppConfigPreset): JSONObject = JSONObject().apply {
        put("preset_id", p.presetId)
        put("host_key", p.hostKey)
        put("name", p.name)
        put("updated_at_ms", p.updatedAtMs)
        val aArr = JSONArray()
        for (s in p.apps) aArr.put(specToJson(s))
        put("apps", aArr)
        val lArr = JSONArray()
        for (sl in p.spatialLayouts) lArr.put(spatialToJson(sl))
        put("spatial_layouts", lArr)
    }

    private fun jsonToPreset(o: JSONObject, fallbackHostKey: String): HostAppConfigPreset? {
        val pid = o.optString("preset_id", "")
        if (pid.isEmpty()) return null
        val aArr = o.optJSONArray("apps") ?: JSONArray()
        val apps = ArrayList<SavedPinnedAppSpec>(aArr.length())
        for (i in 0 until aArr.length()) {
            aArr.optJSONObject(i)?.let { jsonToSpec(it) }?.let { apps.add(it) }
        }
        if (apps.isEmpty()) return null
        val lArr = o.optJSONArray("spatial_layouts") ?: JSONArray()
        val layouts = ArrayList<SpatialLayoutPreset>(lArr.length())
        for (i in 0 until lArr.length()) {
            lArr.optJSONObject(i)?.let { jsonToSpatial(it) }?.let { layouts.add(it) }
        }
        return HostAppConfigPreset(
            presetId = pid,
            hostKey = o.optString("host_key", fallbackHostKey).ifEmpty { fallbackHostKey },
            name = o.optString("name", buildDefaultPresetName(apps)),
            apps = apps,
            updatedAtMs = o.optLong("updated_at_ms", 0L),
            spatialLayouts = layouts,
        )
    }

    @Synchronized
    fun listPresets(context: Context, hostKey: String): List<HostAppConfigPreset> {
        if (hostKey.isEmpty()) return emptyList()
        val arr = readRoot(context).optJSONArray(hostKey) ?: return emptyList()
        val list = ArrayList<HostAppConfigPreset>(arr.length())
        for (i in 0 until arr.length()) {
            arr.optJSONObject(i)?.let { jsonToPreset(it, hostKey) }?.let { list.add(it) }
        }
        return list.sortedByDescending { it.updatedAtMs }
    }

    @Synchronized
    fun savePreset(
        context: Context,
        hostKey: String,
        specs: List<SavedPinnedAppSpec>,
        customName: String = "",
        seedAutosaveSpatial: SpatialLayoutPreset? = null,
    ): HostAppConfigPreset? {
        if (hostKey.isEmpty() || specs.isEmpty()) return null
        val now = System.currentTimeMillis()
        val layouts = if (seedAutosaveSpatial != null && seedAutosaveSpatial.panels.isNotEmpty()) {
            listOf(seedAutosaveSpatial)
        } else {
            emptyList()
        }
        val preset = HostAppConfigPreset(
            presetId = UUID.randomUUID().toString(),
            hostKey = hostKey,
            name = customName.trim().ifEmpty { buildDefaultPresetName(specs) },
            apps = specs,
            updatedAtMs = now,
            spatialLayouts = layouts,
        )
        val root = readRoot(context)
        val existing = listPresets(context, hostKey).toMutableList()
        existing.add(0, preset)
        val outArr = JSONArray()
        for (p in existing.take(24)) outArr.put(presetToJson(p))
        root.put(hostKey, outArr)
        writeRoot(context, root)
        return preset
    }

    @Synchronized
    fun deletePreset(context: Context, hostKey: String, presetId: String) {
        if (hostKey.isEmpty() || presetId.isEmpty()) return
        val root = readRoot(context)
        val next = listPresets(context, hostKey).filterNot { it.presetId == presetId }
        val outArr = JSONArray()
        for (p in next) outArr.put(presetToJson(p))
        root.put(hostKey, outArr)
        writeRoot(context, root)
    }

    @Synchronized
    fun overwritePreset(
        context: Context,
        hostKey: String,
        presetId: String,
        specs: List<SavedPinnedAppSpec>,
        seedAutosaveSpatial: SpatialLayoutPreset? = null,
    ): HostAppConfigPreset? {
        if (hostKey.isEmpty() || presetId.isEmpty() || specs.isEmpty()) return null
        val root = readRoot(context)
        val list = listPresets(context, hostKey).toMutableList()
        val idx = list.indexOfFirst { it.presetId == presetId }
        if (idx < 0) return null
        val cur = list[idx]
        val now = System.currentTimeMillis()
        val nextLayouts = if (seedAutosaveSpatial != null && seedAutosaveSpatial.panels.isNotEmpty()) {
            val autoEntry = seedAutosaveSpatial.copy(
                layoutId = HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID,
                isAutosave = true,
                updatedAtMs = now,
            )
            listOf(autoEntry) + cur.spatialLayouts.filterNot {
                it.isAutosave || it.layoutId == HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID
            }
        } else {
            cur.spatialLayouts
        }
        val updated = cur.copy(
            apps = specs,
            updatedAtMs = now,
            spatialLayouts = nextLayouts,
        )
        list[idx] = updated
        val outArr = JSONArray()
        for (p in list) outArr.put(presetToJson(p))
        root.put(hostKey, outArr)
        writeRoot(context, root)
        return updated
    }

    @Synchronized
    fun renamePreset(
        context: Context,
        hostKey: String,
        presetId: String,
        newName: String,
    ): Boolean {
        val trimmed = newName.trim()
        if (hostKey.isEmpty() || presetId.isEmpty() || trimmed.isEmpty()) return false
        val root = readRoot(context)
        val list = listPresets(context, hostKey).toMutableList()
        val idx = list.indexOfFirst { it.presetId == presetId }
        if (idx < 0) return false
        list[idx] = list[idx].copy(name = trimmed, updatedAtMs = System.currentTimeMillis())
        val outArr = JSONArray()
        for (p in list) outArr.put(presetToJson(p))
        root.put(hostKey, outArr)
        writeRoot(context, root)
        return true
    }

    @Synchronized
    fun saveSpatialLayout(
        context: Context,
        hostKey: String,
        presetId: String,
        asAutosave: Boolean,
        panels: List<SavedSpatialPanelPose>,
        customName: String = "",
        overwriteLayoutId: String? = null,
        viewerRelative: Boolean = true,
        poseVersion: Int = HostDisplayProfileStore.SPATIAL_POSE_VERSION_V2,
    ): SpatialLayoutPreset? {
        if (hostKey.isEmpty() || presetId.isEmpty() || panels.isEmpty()) return null
        val root = readRoot(context)
        val list = listPresets(context, hostKey).toMutableList()
        val idx = list.indexOfFirst { it.presetId == presetId }
        if (idx < 0) return null
        val cur = list[idx]
        val now = System.currentTimeMillis()
        val targetId = when {
            asAutosave -> HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID
            !overwriteLayoutId.isNullOrEmpty() -> overwriteLayoutId
            else -> UUID.randomUUID().toString()
        }
        val prevManualCount = cur.spatialLayouts.count { !it.isAutosave && it.layoutId != HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID }
        val finalName = when {
            asAutosave -> ""
            customName.trim().isNotEmpty() -> customName.trim()
            else -> "Layout ${prevManualCount + 1}"
        }
        val newSl = SpatialLayoutPreset(
            layoutId = targetId,
            name = finalName,
            isAutosave = asAutosave,
            panels = panels,
            updatedAtMs = now,
            groupYawOffsetDeg = 0f,
            viewerRelative = viewerRelative,
            poseVersion = poseVersion,
        )
        val nextLayouts = cur.spatialLayouts.filterNot {
            it.layoutId == targetId || (asAutosave && it.isAutosave)
        }.toMutableList()
        if (asAutosave) {
            nextLayouts.add(0, newSl)
        } else {
            val auto = nextLayouts.filter { it.isAutosave || it.layoutId == HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID }
            val manuals = nextLayouts.filterNot { it.isAutosave || it.layoutId == HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID }
            nextLayouts.clear()
            nextLayouts.addAll(auto)
            nextLayouts.add(newSl)
            nextLayouts.addAll(manuals.take(11))
        }
        list[idx] = cur.copy(updatedAtMs = now, spatialLayouts = nextLayouts)
        val outArr = JSONArray()
        for (p in list) outArr.put(presetToJson(p))
        root.put(hostKey, outArr)
        writeRoot(context, root)
        return newSl
    }

    @Synchronized
    fun deleteSpatialLayout(
        context: Context,
        hostKey: String,
        presetId: String,
        layoutId: String,
    ) {
        if (hostKey.isEmpty() || presetId.isEmpty() || layoutId.isEmpty()) return
        val root = readRoot(context)
        val list = listPresets(context, hostKey).toMutableList()
        val idx = list.indexOfFirst { it.presetId == presetId }
        if (idx < 0) return
        val cur = list[idx]
        list[idx] = cur.copy(spatialLayouts = cur.spatialLayouts.filterNot { it.layoutId == layoutId })
        val outArr = JSONArray()
        for (p in list) outArr.put(presetToJson(p))
        root.put(hostKey, outArr)
        writeRoot(context, root)
    }

    @Synchronized
    fun renameSpatialLayout(
        context: Context,
        hostKey: String,
        presetId: String,
        layoutId: String,
        newName: String,
    ): Boolean {
        val trimmed = newName.trim()
        if (hostKey.isEmpty() || presetId.isEmpty() || layoutId.isEmpty() ||
            layoutId == HostDisplayProfileStore.AUTOSAVE_LAYOUT_ID || trimmed.isEmpty()
        ) {
            return false
        }
        val root = readRoot(context)
        val list = listPresets(context, hostKey).toMutableList()
        val idx = list.indexOfFirst { it.presetId == presetId }
        if (idx < 0) return false
        val cur = list[idx]
        val lIdx = cur.spatialLayouts.indexOfFirst { !it.isAutosave && it.layoutId == layoutId }
        if (lIdx < 0) return false
        val nextLayouts = cur.spatialLayouts.toMutableList()
        nextLayouts[lIdx] = nextLayouts[lIdx].copy(name = trimmed, updatedAtMs = System.currentTimeMillis())
        list[idx] = cur.copy(spatialLayouts = nextLayouts)
        val outArr = JSONArray()
        for (p in list) outArr.put(presetToJson(p))
        root.put(hostKey, outArr)
        writeRoot(context, root)
        return true
    }
}
