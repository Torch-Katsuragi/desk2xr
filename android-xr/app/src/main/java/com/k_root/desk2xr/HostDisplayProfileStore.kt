package com.k_root.desk2xr

import android.content.Context
import org.json.JSONArray
import org.json.JSONObject
import java.util.UUID
import kotlin.math.abs

data class SavedVirtualMonitorSpec(
    val id: String,
    val width: Int,
    val height: Int,
    val hz: Int,
    val dpiPercent: Int,
    val aspectLocked: Boolean,
    val touchEnabled: Boolean,
    val preferTouchMode: Boolean,
)

data class HostDisplayProfile(
    val hostKey: String,
    val arOnlyMode: Boolean,
    val virtualMonitors: List<SavedVirtualMonitorSpec>,
    val layoutPositions: List<MonitorPositionSpec>,
    val updatedAtMs: Long,
    val kbMouseShare: Boolean? = null,
)

data class ArLayoutPreset(
    val presetId: String,
    val virtualMonitors: List<SavedVirtualMonitorSpec>,
    val layoutPositions: List<MonitorPositionSpec>,
    val updatedAtMs: Long,
) {
    fun toHostProfile(targetHostKey: String): HostDisplayProfile = HostDisplayProfile(
        hostKey = targetHostKey,
        arOnlyMode = true,
        virtualMonitors = virtualMonitors,
        layoutPositions = layoutPositions,
        updatedAtMs = updatedAtMs,
    )
}

data class MonitorBoxSnapshot(
    val id: String,
    val name: String,
    val x: Int,
    val y: Int,
    val width: Int,
    val height: Int,
    val hz: Int,
    val dpiPercent: Int,
    val isPrimary: Boolean,
    val isVirtual: Boolean,
)

data class SavedSpatialPanelPose(
    val monitorId: String,
    val relX: Float,
    val relY: Float,
    val relZ: Float,
    val qx: Float,
    val qy: Float,
    val qz: Float,
    val qw: Float,
    val widthMeters: Float,
    val heightMeters: Float,
    val scaleRatio: Float = 1f,
)

data class SpatialLayoutPreset(
    val layoutId: String,
    val name: String,
    val isAutosave: Boolean,
    val panels: List<SavedSpatialPanelPose>,
    val updatedAtMs: Long,
    val groupYawOffsetDeg: Float = 0f,
    val viewerRelative: Boolean = false,
    val poseVersion: Int = 1,
)

data class HostMonitorConfigPreset(
    val configId: String,
    val hostKey: String,
    val name: String,
    val isAutosave: Boolean,
    val arOnlyMode: Boolean,
    val allMonitors: List<MonitorBoxSnapshot>,
    val virtualMonitors: List<SavedVirtualMonitorSpec>,
    val layoutPositions: List<MonitorPositionSpec>,
    val openMonitorIds: List<String>,
    val updatedAtMs: Long,
    val spatialLayouts: List<SpatialLayoutPreset>,
) {
    fun toHostProfile(): HostDisplayProfile = HostDisplayProfile(
        hostKey = hostKey,
        arOnlyMode = arOnlyMode,
        virtualMonitors = virtualMonitors,
        layoutPositions = layoutPositions,
        updatedAtMs = updatedAtMs,
    )
}

object HostDisplayProfileStore {
    private val PREF_NAME get() = MonitorControlPrefs.PREF_NAME
    private const val KEY_PROFILES = "host_display_profiles_v1"
    private const val KEY_NAMED_PRESETS = "host_named_display_profiles_v1"
    private const val KEY_GLOBAL_AR_PRESETS = "global_ar_layout_presets_v1"
    private const val KEY_HOST_CONFIG_PRESETS_V2 = "host_monitor_config_presets_v2"
    const val AUTOSAVE_CONFIG_ID = "__autosave__"
    const val AUTOSAVE_LAYOUT_ID = "__autosave__"
    const val SPATIAL_POSE_VERSION_V2 = 2

    private fun kbSharePrefKey(hostKey: String): String = "kb_share_on_$hostKey"

    fun isSavedKbShareEnabled(context: Context, hostKey: String): Boolean {
        if (hostKey.isEmpty()) return false
        val p = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
        val pk = kbSharePrefKey(hostKey)
        if (p.contains(pk)) return p.getBoolean(pk, false)
        return readRoot(context).optJSONObject(hostKey)?.optBoolean("kb_mouse_share", false) ?: false
    }

    @Synchronized
    fun setSavedKbShareEnabled(context: Context, hostKey: String, enabled: Boolean) {
        if (hostKey.isEmpty()) return
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .edit().putBoolean(kbSharePrefKey(hostKey), enabled).apply()
        val root = readRoot(context)
        val o = root.optJSONObject(hostKey)
        if (o != null) {
            o.put("kb_mouse_share", enabled)
            writeRoot(context, root)
        }
    }

    fun isAutoRestoreEnabled(context: Context, hostKey: String): Boolean {
        if (hostKey.isEmpty()) return false
        return context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .getBoolean("auto_restore_host_$hostKey", true)
    }

    fun setAutoRestoreEnabled(context: Context, hostKey: String, enabled: Boolean) {
        if (hostKey.isEmpty()) return
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .edit().putBoolean("auto_restore_host_$hostKey", enabled).apply()
    }

    private fun readRoot(context: Context): JSONObject {
        val raw = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .getString(KEY_PROFILES, null) ?: return JSONObject()
        return try {
            JSONObject(raw)
        } catch (_: Exception) {
            JSONObject()
        }
    }

    private fun writeRoot(context: Context, root: JSONObject) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .edit().putString(KEY_PROFILES, root.toString()).apply()
    }

    fun load(context: Context, hostKey: String): HostDisplayProfile? {
        if (hostKey.isEmpty()) return null
        val o = readRoot(context).optJSONObject(hostKey) ?: return null
        val vList = parseVirtualMonitors(o.optJSONArray("virtual_monitors"))
        val lList = parseLayoutPositions(o.optJSONArray("layout_positions"))
        val p = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
        val pk = kbSharePrefKey(hostKey)
        val kbShare: Boolean? = when {
            o.has("kb_mouse_share") -> o.optBoolean("kb_mouse_share", false)
            p.contains(pk) -> p.getBoolean(pk, false)
            else -> null
        }
        return HostDisplayProfile(
            hostKey = hostKey,
            arOnlyMode = o.optBoolean("ar_only", false),
            virtualMonitors = vList,
            layoutPositions = lList,
            updatedAtMs = o.optLong("updated_at_ms", 0L),
            kbMouseShare = kbShare,
        )
    }

    @Synchronized
    fun clear(context: Context, hostKey: String) {
        if (hostKey.isEmpty()) return
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .edit().remove(kbSharePrefKey(hostKey)).apply()
        val root = readRoot(context)
        if (root.has(hostKey)) {
            root.remove(hostKey)
            writeRoot(context, root)
        }
    }

    private fun serializeProfile(profile: HostDisplayProfile): JSONObject {
        val vArr = JSONArray()
        for (vm in profile.virtualMonitors.sortedBy { it.id }) {
            vArr.put(
                JSONObject().apply {
                    put("id", vm.id)
                    put("width", vm.width)
                    put("height", vm.height)
                    put("hz", vm.hz)
                    put("dpi", vm.dpiPercent)
                    put("aspect_locked", vm.aspectLocked)
                    put("touch_enabled", vm.touchEnabled)
                    put("prefer_touch", vm.preferTouchMode)
                }
            )
        }
        val lArr = JSONArray()
        for (lp in profile.layoutPositions) {
            lArr.put(
                JSONObject().apply {
                    put("id", lp.id)
                    put("x", lp.x)
                    put("y", lp.y)
                }
            )
        }
        return JSONObject().apply {
            put("ar_only", profile.arOnlyMode)
            put("virtual_monitors", vArr)
            put("layout_positions", lArr)
            put("updated_at_ms", profile.updatedAtMs)
            if (profile.kbMouseShare != null) {
                put("kb_mouse_share", profile.kbMouseShare)
            }
        }
    }

    @Synchronized
    fun saveFromLiveState(
        context: Context,
        hostKey: String,
        arOnlyMode: Boolean,
        monitors: List<MonitorItem>,
        explicitKbShare: Boolean? = null,
    ) {
        if (hostKey.isEmpty() || monitors.isEmpty()) return
        val kbShare = explicitKbShare ?: if (PcKeyboardBridge.isRunning && !PcKeyboardBridge.clipboardOnly && PcKeyboardBridge.isActiveForHost(hostKey)) {
            true
        } else {
            isSavedKbShareEnabled(context, hostKey)
        }
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .edit().putBoolean(kbSharePrefKey(hostKey), kbShare).apply()
        val vSpecs = monitors.filter { it.isVirtual }.sortedBy { it.id }.map { m ->
            SavedVirtualMonitorSpec(
                id = m.id,
                width = m.width,
                height = m.height,
                hz = m.refreshHz,
                dpiPercent = m.dpiPercent,
                aspectLocked = MonitorControlPrefs.isAspectLocked(context, "monitor", m.id, hostKey),
                touchEnabled = MonitorControlPrefs.isTouchEnabled(context, "monitor", m.id, hostKey),
                preferTouchMode = MonitorControlPrefs.isPreferTouchMode(context, "monitor", m.id, hostKey),
            )
        }
        val layout = monitors.map { MonitorPositionSpec(it.id, it.x, it.y) }
        val profile = HostDisplayProfile(
            hostKey = hostKey,
            arOnlyMode = arOnlyMode,
            virtualMonitors = vSpecs,
            layoutPositions = layout,
            updatedAtMs = System.currentTimeMillis(),
            kbMouseShare = kbShare,
        )
        val root = readRoot(context)
        root.put(hostKey, serializeProfile(profile))
        writeRoot(context, root)
        updateAutosaveConfigFromLive(
            context = context,
            hostKey = hostKey,
            arOnlyMode = arOnlyMode,
            monitors = monitors,
            openMonitorIds = StreamWindowRegistry.openMonitorIdsForHost(hostKey),
        )
    }

    @Synchronized
    fun updateVirtualMonitorInputPrefs(
        context: Context,
        hostKey: String,
        monitorId: String,
    ) {
        if (hostKey.isEmpty() || !monitorId.startsWith("VIRTUAL")) return
        val cur = load(context, hostKey) ?: return
        var touched = false
        val updatedVms = cur.virtualMonitors.map { vm ->
            if (vm.id == monitorId) {
                touched = true
                vm.copy(
                    aspectLocked = MonitorControlPrefs.isAspectLocked(context, "monitor", monitorId, hostKey),
                    touchEnabled = MonitorControlPrefs.isTouchEnabled(context, "monitor", monitorId, hostKey),
                    preferTouchMode = MonitorControlPrefs.isPreferTouchMode(context, "monitor", monitorId, hostKey),
                )
            } else {
                vm
            }
        }
        if (!touched) return
        val root = readRoot(context)
        root.put(hostKey, serializeProfile(cur.copy(virtualMonitors = updatedVms, updatedAtMs = System.currentTimeMillis())))
        writeRoot(context, root)
    }

    private fun layoutDiffers(
        saved: List<MonitorPositionSpec>,
        liveMonitors: List<MonitorItem>,
    ): Boolean {
        if (saved.size < 2 || liveMonitors.size < 2) return false
        val liveById = liveMonitors.associateBy { it.id }
        val common = saved.filter { it.id in liveById }
        if (common.size < 2) return false
        val anchorId = liveMonitors.firstOrNull { m -> m.isPrimary && common.any { it.id == m.id } }?.id
            ?: common.first().id
        val sRef = common.first { it.id == anchorId }
        val lRef = liveById[anchorId]!!
        for (sp in common) {
            val lm = liveById[sp.id] ?: continue
            val sdx = sp.x - sRef.x
            val sdy = sp.y - sRef.y
            val ldx = lm.x - lRef.x
            val ldy = lm.y - lRef.y
            if (abs(sdx - ldx) > 8 || abs(sdy - ldy) > 8) {
                return true
            }
        }
        return false
    }

    fun needsRestore(
        profile: HostDisplayProfile?,
        st: DisplayState?,
        monitors: List<MonitorItem>,
    ): Boolean {
        if (profile == null || st == null || !st.vddAvailable) return false
        if (st.arOnlyMode != profile.arOnlyMode) return true
        val liveVirt = monitors.filter { it.isVirtual }.sortedBy { it.id }
        val profVirt = profile.virtualMonitors.sortedBy { it.id }
        if (liveVirt.size != profVirt.size) return true
        for (i in profVirt.indices) {
            val lv = liveVirt[i]
            val sp = profVirt[i]
            if (lv.width != sp.width || lv.height != sp.height) return true
            if (sp.dpiPercent in 100..300 && lv.dpiPercent in 100..300 && lv.dpiPercent != sp.dpiPercent) return true
        }
        if (layoutDiffers(profile.layoutPositions, monitors)) return true
        return false
    }

    fun applyProfileToHost(
        context: Context,
        ip: String,
        port: Int,
        token: String,
        profile: HostDisplayProfile,
        initialState: DisplayState,
        initialMonitors: List<MonitorItem>,
    ): Pair<SourcesResult, DisplayState> {
        for (sp in profile.virtualMonitors) {
            MonitorControlPrefs.setAspectLocked(context, "monitor", sp.id, sp.aspectLocked, profile.hostKey)
            MonitorControlPrefs.setTouchEnabled(context, "monitor", sp.id, sp.touchEnabled, profile.hostKey)
            MonitorControlPrefs.setPreferTouchMode(
                context, "monitor", sp.id, sp.preferTouchMode, profile.hostKey, updateGlobalDefault = false
            )
            MonitorControlPrefs.setPreferredPixelArea(
                context, sp.id, sp.width.toLong() * sp.height.toLong(), profile.hostKey
            )
        }

        val def = MonitorControlPrefs.getDefaultVirtualPreset(context)
        val firstSpec = profile.virtualMonitors.minByOrNull { it.id }
        val initW = firstSpec?.width ?: def.width
        val initH = firstSpec?.height ?: def.height
        val initHz = firstSpec?.hz ?: def.hz
        val initDpi = firstSpec?.dpiPercent ?: def.dpi
        val targetVirt = if (profile.arOnlyMode) {
            maxOf(1, profile.virtualMonitors.size)
        } else {
            profile.virtualMonitors.size
        }

        var curSt = initialState
        if (curSt.arOnlyMode != profile.arOnlyMode) {
            curSt = Desk2XRProtocol.setDisplayMode(
                ip, port, token, profile.arOnlyMode, targetVirt, initW, initH, initHz, initDpi
            )
        } else if (curSt.virtualCount != targetVirt) {
            curSt = Desk2XRProtocol.setVirtualCount(
                ip, port, token, targetVirt, initW, initH, initHz, initDpi
            )
        }

        var curSrc = Desk2XRProtocol.fetchSources(ip, port, token)
        val liveVirt = curSrc.monitors.filter { it.isVirtual }.sortedBy { it.id }
        val profVirt = profile.virtualMonitors.sortedBy { it.id }
        var anyModeChanged = false
        for (i in 0 until minOf(liveVirt.size, profVirt.size)) {
            val lv = liveVirt[i]
            val sp = profVirt[i]
            if (lv.id != sp.id) {
                MonitorControlPrefs.setAspectLocked(context, "monitor", lv.id, sp.aspectLocked, profile.hostKey)
                MonitorControlPrefs.setTouchEnabled(context, "monitor", lv.id, sp.touchEnabled, profile.hostKey)
                MonitorControlPrefs.setPreferTouchMode(
                    context, "monitor", lv.id, sp.preferTouchMode, profile.hostKey, updateGlobalDefault = false
                )
                MonitorControlPrefs.setPreferredPixelArea(
                    context, lv.id, sp.width.toLong() * sp.height.toLong(), profile.hostKey
                )
            }
            val dimDiff = lv.width != sp.width || lv.height != sp.height || (sp.hz >= 30 && lv.refreshHz != sp.hz)
            val dpiDiff = sp.dpiPercent in 100..300 && lv.dpiPercent != sp.dpiPercent
            if (dimDiff) {
                curSt = Desk2XRProtocol.setMonitorResolution(
                    ip, port, token, lv.id, sp.width, sp.height, sp.hz.coerceAtLeast(60), sp.dpiPercent
                )
                anyModeChanged = true
            } else if (dpiDiff) {
                curSt = Desk2XRProtocol.setMonitorDpi(ip, port, token, lv.id, sp.dpiPercent)
                anyModeChanged = true
            }
        }
        if (anyModeChanged) {
            curSrc = Desk2XRProtocol.fetchSources(ip, port, token)
        }

        if (profile.layoutPositions.size >= 2 && curSrc.monitors.size >= 2) {
            val liveIds = curSrc.monitors.map { it.id }.toSet()
            val matching = profile.layoutPositions.filter { it.id in liveIds }
            if (matching.size >= 2 && layoutDiffers(matching, curSrc.monitors)) {
                try {
                    curSt = Desk2XRProtocol.setMonitorLayout(ip, port, token, matching)
                    curSrc = Desk2XRProtocol.fetchSources(ip, port, token)
                } catch (_: Exception) {
                }
            }
        }

        curSt = try {
            Desk2XRProtocol.fetchDisplayState(ip, port, token)
        } catch (_: Exception) {
            curSt
        }
        return curSrc to curSt
    }

    private fun parseVirtualMonitors(vArr: JSONArray?): List<SavedVirtualMonitorSpec> {
        val vList = ArrayList<SavedVirtualMonitorSpec>()
        if (vArr != null) {
            for (j in 0 until vArr.length()) {
                val vo = vArr.optJSONObject(j) ?: continue
                val id = vo.optString("id", "")
                val w = vo.optInt("width", 0)
                val h = vo.optInt("height", 0)
                if (id.isEmpty() || w < 480 || h < 480) continue
                vList.add(
                    SavedVirtualMonitorSpec(
                        id = id,
                        width = w,
                        height = h,
                        hz = vo.optInt("hz", 72),
                        dpiPercent = vo.optInt("dpi", 100),
                        aspectLocked = vo.optBoolean("aspect_locked", false),
                        touchEnabled = vo.optBoolean("touch_enabled", true),
                        preferTouchMode = vo.optBoolean("prefer_touch", true),
                    )
                )
            }
        }
        return vList.sortedBy { it.id }
    }

    private fun parseLayoutPositions(lArr: JSONArray?): List<MonitorPositionSpec> {
        val lList = ArrayList<MonitorPositionSpec>()
        if (lArr != null) {
            for (j in 0 until lArr.length()) {
                val lo = lArr.optJSONObject(j) ?: continue
                val id = lo.optString("id", "")
                if (id.isNotEmpty()) {
                    lList.add(MonitorPositionSpec(id, lo.optInt("x", 0), lo.optInt("y", 0)))
                }
            }
        }
        return lList
    }

    private fun canonicalArPresetSignature(
        vms: List<SavedVirtualMonitorSpec>,
        pos: List<MonitorPositionSpec>,
    ): String {
        if (vms.isEmpty()) return ""
        val posMap = pos.associate { it.id to (it.x to it.y) }
        val raw = vms.map { vm ->
            val (x, y) = posMap[vm.id] ?: (0 to 0)
            Triple(x, y, vm)
        }
        val minX = raw.minOf { it.first }
        val minY = raw.minOf { it.second }
        return raw.map { (x, y, vm) -> Triple(x - minX, y - minY, vm) }
            .sortedWith(
                compareBy<Triple<Int, Int, SavedVirtualMonitorSpec>> { it.first }
                    .thenBy { it.second }
                    .thenBy { it.third.width }
                    .thenBy { it.third.height }
                    .thenBy { it.third.hz }
                    .thenBy { it.third.dpiPercent }
            )
            .joinToString("|") { (nx, ny, vm) ->
                "$nx,$ny,${vm.width}x${vm.height}@${vm.hz}/${vm.dpiPercent}"
            }
    }

    private fun writeGlobalPresets(context: Context, list: List<ArLayoutPreset>) {
        val arr = JSONArray()
        for (item in list) {
            val obj = serializeProfile(item.toHostProfile(""))
            obj.put("preset_id", item.presetId)
            arr.put(obj)
        }
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .edit().putString(KEY_GLOBAL_AR_PRESETS, arr.toString()).apply()
    }

    @Synchronized
    fun listGlobalArPresets(context: Context): List<ArLayoutPreset> {
        val prefs = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
        val raw = prefs.getString(KEY_GLOBAL_AR_PRESETS, null)
        if (raw == null) {
            // One-time migration from legacy per-host named AR presets
            val legacyRaw = prefs.getString(KEY_NAMED_PRESETS, null)
            if (legacyRaw.isNullOrEmpty()) return emptyList()
            val migrated = ArrayList<ArLayoutPreset>()
            val seenSigs = HashSet<String>()
            try {
                val root = JSONObject(legacyRaw)
                val keys = root.keys()
                while (keys.hasNext()) {
                    val hostKey = keys.next()
                    val arr = root.optJSONArray(hostKey) ?: continue
                    for (i in 0 until arr.length()) {
                        val o = arr.optJSONObject(i) ?: continue
                        if (!o.optBoolean("ar_only", false)) continue
                        val vList = parseVirtualMonitors(o.optJSONArray("virtual_monitors"))
                        if (vList.isEmpty()) continue
                        val lList = parseLayoutPositions(o.optJSONArray("layout_positions"))
                        val sig = canonicalArPresetSignature(vList, lList)
                        if (sig.isNotEmpty() && seenSigs.add(sig)) {
                            val pid = o.optString("preset_id", "")
                                .ifEmpty { "ar_${o.optLong("updated_at_ms", 0L)}_${migrated.size}" }
                            migrated.add(
                                ArLayoutPreset(
                                    presetId = pid,
                                    virtualMonitors = vList,
                                    layoutPositions = lList,
                                    updatedAtMs = o.optLong("updated_at_ms", 0L),
                                )
                            )
                        }
                    }
                }
            } catch (_: Exception) {
            }
            val sorted = migrated.sortedByDescending { it.updatedAtMs }
            if (sorted.isNotEmpty()) {
                writeGlobalPresets(context, sorted)
            } else {
                prefs.edit().putString(KEY_GLOBAL_AR_PRESETS, "[]").apply()
            }
            return sorted
        }
        return try {
            val arr = JSONArray(raw)
            val out = ArrayList<ArLayoutPreset>(arr.length())
            for (i in 0 until arr.length()) {
                val o = arr.optJSONObject(i) ?: continue
                val vList = parseVirtualMonitors(o.optJSONArray("virtual_monitors"))
                if (vList.isEmpty()) continue
                val lList = parseLayoutPositions(o.optJSONArray("layout_positions"))
                val pid = o.optString("preset_id", "")
                    .ifEmpty { "ar_${i}_${o.optLong("updated_at_ms", 0L)}" }
                out.add(
                    ArLayoutPreset(
                        presetId = pid,
                        virtualMonitors = vList,
                        layoutPositions = lList,
                        updatedAtMs = o.optLong("updated_at_ms", 0L),
                    )
                )
            }
            out
        } catch (_: Exception) {
            emptyList()
        }
    }

    @Synchronized
    fun saveGlobalArPreset(
        context: Context,
        sourceHostKey: String,
        monitors: List<MonitorItem>,
    ): ArLayoutPreset? {
        val virt = monitors.filter { it.isVirtual }.sortedBy { it.id }
        if (virt.isEmpty()) return null
        val anchor = virt.firstOrNull { it.isPrimary } ?: virt.first()
        val vSpecs = ArrayList<SavedVirtualMonitorSpec>(virt.size)
        val layout = ArrayList<MonitorPositionSpec>(virt.size)
        virt.forEachIndexed { idx, m ->
            val normId = "VIRTUAL${idx + 1}"
            vSpecs.add(
                SavedVirtualMonitorSpec(
                    id = normId,
                    width = m.width,
                    height = m.height,
                    hz = m.refreshHz,
                    dpiPercent = m.dpiPercent,
                    aspectLocked = if (sourceHostKey.isNotEmpty()) {
                        MonitorControlPrefs.isAspectLocked(context, "monitor", m.id, sourceHostKey)
                    } else false,
                    touchEnabled = if (sourceHostKey.isNotEmpty()) {
                        MonitorControlPrefs.isTouchEnabled(context, "monitor", m.id, sourceHostKey)
                    } else true,
                    preferTouchMode = if (sourceHostKey.isNotEmpty()) {
                        MonitorControlPrefs.isPreferTouchMode(context, "monitor", m.id, sourceHostKey)
                    } else true,
                )
            )
            layout.add(MonitorPositionSpec(normId, m.x - anchor.x, m.y - anchor.y))
        }
        val sig = canonicalArPresetSignature(vSpecs, layout)
        val existing = listGlobalArPresets(context)
        val matchedPid = existing.firstOrNull {
            canonicalArPresetSignature(it.virtualMonitors, it.layoutPositions) == sig
        }?.presetId
        val now = System.currentTimeMillis()
        val pid = matchedPid ?: "ar_${now}_${UUID.randomUUID().toString().take(6)}"
        val preset = ArLayoutPreset(
            presetId = pid,
            virtualMonitors = vSpecs,
            layoutPositions = layout,
            updatedAtMs = now,
        )
        val filtered = existing.filterNot {
            it.presetId == pid || canonicalArPresetSignature(it.virtualMonitors, it.layoutPositions) == sig
        }
        val nextList = listOf(preset) + filtered
        writeGlobalPresets(context, nextList)
        return preset
    }

    @Synchronized
    fun deleteGlobalArPreset(context: Context, presetId: String) {
        if (presetId.isEmpty()) return
        val nextList = listGlobalArPresets(context).filterNot { it.presetId == presetId }
        writeGlobalPresets(context, nextList)
    }

    fun matchesLiveArState(
        preset: ArLayoutPreset,
        st: DisplayState?,
        monitors: List<MonitorItem>,
    ): Boolean {
        if (st?.arOnlyMode != true) return false
        val virt = monitors.filter { it.isVirtual }.sortedBy { it.id }
        if (virt.size != preset.virtualMonitors.size || virt.isEmpty()) return false
        val liveSpecs = ArrayList<SavedVirtualMonitorSpec>(virt.size)
        val liveLayout = ArrayList<MonitorPositionSpec>(virt.size)
        virt.forEachIndexed { idx, m ->
            val normId = "VIRTUAL${idx + 1}"
            liveSpecs.add(
                SavedVirtualMonitorSpec(
                    id = normId,
                    width = m.width,
                    height = m.height,
                    hz = m.refreshHz,
                    dpiPercent = m.dpiPercent,
                    aspectLocked = false,
                    touchEnabled = true,
                    preferTouchMode = true,
                )
            )
            liveLayout.add(MonitorPositionSpec(normId, m.x, m.y))
        }
        return canonicalArPresetSignature(liveSpecs, liveLayout) ==
            canonicalArPresetSignature(preset.virtualMonitors, preset.layoutPositions)
    }

    // ---- Per-host 2-tier presets (Monitor Config -> Full Space Spatial Layout) ----

    private fun readConfigV2Root(context: Context): JSONObject {
        val raw = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .getString(KEY_HOST_CONFIG_PRESETS_V2, null) ?: return JSONObject()
        return try {
            JSONObject(raw)
        } catch (_: Exception) {
            JSONObject()
        }
    }

    private fun writeConfigV2Root(context: Context, root: JSONObject) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .edit().putString(KEY_HOST_CONFIG_PRESETS_V2, root.toString()).apply()
    }

    private fun serializeMonitorBox(m: MonitorBoxSnapshot): JSONObject = JSONObject().apply {
        put("id", m.id)
        put("name", m.name)
        put("x", m.x)
        put("y", m.y)
        put("w", m.width)
        put("h", m.height)
        put("hz", m.hz)
        put("dpi", m.dpiPercent)
        put("primary", m.isPrimary)
        put("virtual", m.isVirtual)
    }

    private fun parseMonitorBoxes(arr: JSONArray?): List<MonitorBoxSnapshot> {
        if (arr == null) return emptyList()
        val out = ArrayList<MonitorBoxSnapshot>(arr.length())
        for (i in 0 until arr.length()) {
            val o = arr.optJSONObject(i) ?: continue
            val id = o.optString("id", "")
            val w = o.optInt("w", 0)
            val h = o.optInt("h", 0)
            if (id.isEmpty() || w <= 0 || h <= 0) continue
            out.add(
                MonitorBoxSnapshot(
                    id = id,
                    name = o.optString("name", id),
                    x = o.optInt("x", 0),
                    y = o.optInt("y", 0),
                    width = w,
                    height = h,
                    hz = o.optInt("hz", 60),
                    dpiPercent = o.optInt("dpi", 100),
                    isPrimary = o.optBoolean("primary", false),
                    isVirtual = o.optBoolean("virtual", false),
                )
            )
        }
        return out
    }

    private fun serializeSpatialPose(p: SavedSpatialPanelPose): JSONObject = JSONObject().apply {
        put("id", p.monitorId)
        put("rx", p.relX.toDouble())
        put("ry", p.relY.toDouble())
        put("rz", p.relZ.toDouble())
        put("qx", p.qx.toDouble())
        put("qy", p.qy.toDouble())
        put("qz", p.qz.toDouble())
        put("qw", p.qw.toDouble())
        put("wm", p.widthMeters.toDouble())
        put("hm", p.heightMeters.toDouble())
        put("sr", p.scaleRatio.toDouble())
    }

    private fun parseSpatialPoses(arr: JSONArray?): List<SavedSpatialPanelPose> {
        if (arr == null) return emptyList()
        val out = ArrayList<SavedSpatialPanelPose>(arr.length())
        for (i in 0 until arr.length()) {
            val o = arr.optJSONObject(i) ?: continue
            val id = o.optString("id", "")
            val wm = o.optDouble("wm", 0.0).toFloat()
            val hm = o.optDouble("hm", 0.0).toFloat()
            if (id.isEmpty() || wm <= 0.05f || hm <= 0.05f) continue
            val rx = o.optDouble("rx", 0.0).toFloat()
            val ry = o.optDouble("ry", 0.0).toFloat()
            val rz = o.optDouble("rz", 0.0).toFloat()
            val qx = o.optDouble("qx", 0.0).toFloat()
            val qy = o.optDouble("qy", 0.0).toFloat()
            val qz = o.optDouble("qz", 0.0).toFloat()
            val qw = o.optDouble("qw", 1.0).toFloat()
            val sr = o.optDouble("sr", 1.0).toFloat().coerceIn(0.35f, 5.5f)
            if (!rx.isFinite() || !ry.isFinite() || !rz.isFinite() ||
                !qx.isFinite() || !qy.isFinite() || !qz.isFinite() || !qw.isFinite()
            ) continue
            out.add(SavedSpatialPanelPose(id, rx, ry, rz, qx, qy, qz, qw, wm, hm, sr))
        }
        return out
    }

    private fun serializeSpatialLayout(l: SpatialLayoutPreset): JSONObject = JSONObject().apply {
        put("layout_id", l.layoutId)
        put("name", l.name)
        put("is_autosave", l.isAutosave)
        put("updated_at_ms", l.updatedAtMs)
        put("group_yaw_offset_deg", l.groupYawOffsetDeg.toDouble())
        put("viewer_rel", l.viewerRelative)
        put("pose_ver", l.poseVersion)
        val pArr = JSONArray()
        for (p in l.panels) pArr.put(serializeSpatialPose(p))
        put("panels", pArr)
    }

    private fun parseSpatialLayouts(arr: JSONArray?): List<SpatialLayoutPreset> {
        if (arr == null) return emptyList()
        val out = ArrayList<SpatialLayoutPreset>(arr.length())
        for (i in 0 until arr.length()) {
            val o = arr.optJSONObject(i) ?: continue
            val lid = o.optString("layout_id", "")
            if (lid.isEmpty()) continue
            val isAuto = o.optBoolean("is_autosave", lid == AUTOSAVE_LAYOUT_ID)
            out.add(
                SpatialLayoutPreset(
                    layoutId = lid,
                    name = o.optString("name", ""),
                    isAutosave = isAuto,
                    panels = parseSpatialPoses(o.optJSONArray("panels")),
                    updatedAtMs = o.optLong("updated_at_ms", 0L),
                    groupYawOffsetDeg = o.optDouble("group_yaw_offset_deg", 0.0).toFloat(),
                    viewerRelative = o.optBoolean("viewer_rel", false),
                    poseVersion = o.optInt("pose_ver", 1),
                )
            )
        }
        return sortSpatialLayouts(out)
    }

    private fun sortSpatialLayouts(list: List<SpatialLayoutPreset>): List<SpatialLayoutPreset> {
        val auto = list.firstOrNull { it.isAutosave || it.layoutId == AUTOSAVE_LAYOUT_ID }
        val manuals = list.filterNot { it.isAutosave || it.layoutId == AUTOSAVE_LAYOUT_ID }
            .sortedByDescending { it.updatedAtMs }
        return if (auto != null) listOf(auto) + manuals else manuals
    }

    private fun serializeConfigPreset(c: HostMonitorConfigPreset): JSONObject {
        val obj = serializeProfile(c.toHostProfile())
        obj.put("config_id", c.configId)
        obj.put("name", c.name)
        obj.put("is_autosave", c.isAutosave)
        val mArr = JSONArray()
        for (m in c.allMonitors) mArr.put(serializeMonitorBox(m))
        obj.put("all_monitors", mArr)
        val oArr = JSONArray()
        for (id in c.openMonitorIds.distinct()) oArr.put(id)
        obj.put("open_monitor_ids", oArr)
        val sArr = JSONArray()
        for (sl in sortSpatialLayouts(c.spatialLayouts)) sArr.put(serializeSpatialLayout(sl))
        obj.put("spatial_layouts", sArr)
        return obj
    }

    private fun parseConfigPreset(hostKey: String, o: JSONObject): HostMonitorConfigPreset? {
        val cid = o.optString("config_id", "")
        if (cid.isEmpty()) return null
        val isAuto = o.optBoolean("is_autosave", cid == AUTOSAVE_CONFIG_ID)
        val openArr = o.optJSONArray("open_monitor_ids")
        val openIds = ArrayList<String>()
        if (openArr != null) {
            for (i in 0 until openArr.length()) {
                val id = openArr.optString(i, "")
                if (id.isNotEmpty()) openIds.add(id)
            }
        }
        return HostMonitorConfigPreset(
            configId = cid,
            hostKey = hostKey,
            name = o.optString("name", ""),
            isAutosave = isAuto,
            arOnlyMode = o.optBoolean("ar_only", false),
            allMonitors = parseMonitorBoxes(o.optJSONArray("all_monitors")),
            virtualMonitors = parseVirtualMonitors(o.optJSONArray("virtual_monitors")),
            layoutPositions = parseLayoutPositions(o.optJSONArray("layout_positions")),
            openMonitorIds = openIds.distinct(),
            updatedAtMs = o.optLong("updated_at_ms", 0L),
            spatialLayouts = parseSpatialLayouts(o.optJSONArray("spatial_layouts")),
        )
    }

    private fun sortHostConfigs(list: List<HostMonitorConfigPreset>): List<HostMonitorConfigPreset> {
        val auto = list.firstOrNull { it.isAutosave || it.configId == AUTOSAVE_CONFIG_ID }
        val manuals = list.filterNot { it.isAutosave || it.configId == AUTOSAVE_CONFIG_ID }
            .sortedByDescending { it.updatedAtMs }
        return if (auto != null) listOf(auto) + manuals else manuals
    }

    private fun writeHostConfigsList(context: Context, hostKey: String, list: List<HostMonitorConfigPreset>) {
        val root = readConfigV2Root(context)
        val arr = JSONArray()
        for (c in sortHostConfigs(list)) {
            arr.put(serializeConfigPreset(c))
        }
        root.put(hostKey, arr)
        writeConfigV2Root(context, root)
    }

    private fun toMonitorBoxes(monitors: List<MonitorItem>): List<MonitorBoxSnapshot> =
        monitors.map { m ->
            MonitorBoxSnapshot(
                id = m.id,
                name = m.name,
                x = m.x,
                y = m.y,
                width = m.width,
                height = m.height,
                hz = m.refreshHz,
                dpiPercent = m.dpiPercent,
                isPrimary = m.isPrimary,
                isVirtual = m.isVirtual,
            )
        }

    private fun toSavedVirtualSpecs(context: Context, hostKey: String, monitors: List<MonitorItem>): List<SavedVirtualMonitorSpec> =
        monitors.filter { it.isVirtual }.sortedBy { it.id }.map { m ->
            SavedVirtualMonitorSpec(
                id = m.id,
                width = m.width,
                height = m.height,
                hz = m.refreshHz,
                dpiPercent = m.dpiPercent,
                aspectLocked = MonitorControlPrefs.isAspectLocked(context, "monitor", m.id, hostKey),
                touchEnabled = MonitorControlPrefs.isTouchEnabled(context, "monitor", m.id, hostKey),
                preferTouchMode = MonitorControlPrefs.isPreferTouchMode(context, "monitor", m.id, hostKey),
            )
        }

    fun canonicalMonitorConfigSignature(
        arOnlyMode: Boolean,
        allMons: List<MonitorBoxSnapshot>,
        vms: List<SavedVirtualMonitorSpec>,
    ): String {
        val mode = if (arOnlyMode) "AR" else "NORM"
        if (allMons.isNotEmpty()) {
            val part = allMons.sortedBy { it.id }.joinToString("|") {
                "${it.id}:${if (it.isVirtual) "V" else "P"}:${it.width}x${it.height}"
            }
            return "$mode#$part"
        }
        val vPart = vms.sortedBy { it.id }.joinToString("|") { "${it.id}:V:${it.width}x${it.height}" }
        return "$mode#$vPart"
    }

    private fun migrateHostConfigsIfNeeded(context: Context, hostKey: String): List<HostMonitorConfigPreset> {
        val migrated = ArrayList<HostMonitorConfigPreset>()
        val legacy = load(context, hostKey)
        if (legacy != null) {
            val posMap = legacy.layoutPositions.associate { it.id to (it.x to it.y) }
            val boxes = legacy.virtualMonitors.mapIndexed { idx, vm ->
                val (px, py) = posMap[vm.id] ?: (0 to 0)
                MonitorBoxSnapshot(vm.id, vm.id, px, py, vm.width, vm.height, vm.hz, vm.dpiPercent, idx == 0, true)
            }
            migrated.add(
                HostMonitorConfigPreset(
                    configId = AUTOSAVE_CONFIG_ID,
                    hostKey = hostKey,
                    name = "",
                    isAutosave = true,
                    arOnlyMode = legacy.arOnlyMode,
                    allMonitors = boxes,
                    virtualMonitors = legacy.virtualMonitors,
                    layoutPositions = legacy.layoutPositions,
                    openMonitorIds = boxes.map { it.id },
                    updatedAtMs = legacy.updatedAtMs,
                    spatialLayouts = emptyList(),
                )
            )
        }
        val globalAr = listGlobalArPresets(context)
        for (ap in globalAr) {
            val posMap = ap.layoutPositions.associate { it.id to (it.x to it.y) }
            val boxes = ap.virtualMonitors.mapIndexed { idx, vm ->
                val (px, py) = posMap[vm.id] ?: (0 to 0)
                MonitorBoxSnapshot(vm.id, vm.id, px, py, vm.width, vm.height, vm.hz, vm.dpiPercent, idx == 0, true)
            }
            migrated.add(
                HostMonitorConfigPreset(
                    configId = "mig_${ap.presetId}",
                    hostKey = hostKey,
                    name = "AR ${boxes.size}×",
                    isAutosave = false,
                    arOnlyMode = true,
                    allMonitors = boxes,
                    virtualMonitors = ap.virtualMonitors,
                    layoutPositions = ap.layoutPositions,
                    openMonitorIds = boxes.map { it.id },
                    updatedAtMs = ap.updatedAtMs,
                    spatialLayouts = emptyList(),
                )
            )
        }
        if (migrated.isNotEmpty()) {
            writeHostConfigsList(context, hostKey, migrated)
        }
        return sortHostConfigs(migrated)
    }

    @Synchronized
    fun listHostConfigPresets(
        context: Context,
        hostKey: String,
        liveArOnly: Boolean? = null,
        liveMonitors: List<MonitorItem> = emptyList(),
    ): List<HostMonitorConfigPreset> {
        if (hostKey.isEmpty()) return emptyList()
        val root = readConfigV2Root(context)
        val rawArr = root.optJSONArray(hostKey)
        val parsed = if (rawArr == null) {
            migrateHostConfigsIfNeeded(context, hostKey)
        } else {
            val out = ArrayList<HostMonitorConfigPreset>(rawArr.length())
            for (i in 0 until rawArr.length()) {
                val o = rawArr.optJSONObject(i) ?: continue
                parseConfigPreset(hostKey, o)?.let { out.add(it) }
            }
            sortHostConfigs(out)
        }
        if (parsed.none { it.isAutosave || it.configId == AUTOSAVE_CONFIG_ID } && liveMonitors.isNotEmpty()) {
            val synth = HostMonitorConfigPreset(
                configId = AUTOSAVE_CONFIG_ID,
                hostKey = hostKey,
                name = "",
                isAutosave = true,
                arOnlyMode = liveArOnly ?: false,
                allMonitors = toMonitorBoxes(liveMonitors),
                virtualMonitors = toSavedVirtualSpecs(context, hostKey, liveMonitors),
                layoutPositions = liveMonitors.map { MonitorPositionSpec(it.id, it.x, it.y) },
                openMonitorIds = StreamWindowRegistry.openMonitorIdsForHost(hostKey).ifEmpty { liveMonitors.map { it.id } },
                updatedAtMs = System.currentTimeMillis(),
                spatialLayouts = emptyList(),
            )
            return listOf(synth) + parsed
        }
        return parsed
    }

    @Synchronized
    fun updateAutosaveConfigFromLive(
        context: Context,
        hostKey: String,
        arOnlyMode: Boolean,
        monitors: List<MonitorItem>,
        openMonitorIds: List<String>,
    ) {
        if (hostKey.isEmpty() || monitors.isEmpty()) return
        val existing = listHostConfigPresets(context, hostKey)
        val prevAuto = existing.firstOrNull { it.isAutosave || it.configId == AUTOSAVE_CONFIG_ID }
        val liveIdSet = monitors.map { it.id }.toSet()
        val effectiveOpen = when {
            openMonitorIds.isNotEmpty() -> openMonitorIds.filter { it in liveIdSet }.distinct()
            prevAuto != null && prevAuto.openMonitorIds.any { it in liveIdSet } ->
                prevAuto.openMonitorIds.filter { it in liveIdSet }.distinct()
            else -> monitors.map { it.id }
        }
        val nextAuto = HostMonitorConfigPreset(
            configId = AUTOSAVE_CONFIG_ID,
            hostKey = hostKey,
            name = "",
            isAutosave = true,
            arOnlyMode = arOnlyMode,
            allMonitors = toMonitorBoxes(monitors),
            virtualMonitors = toSavedVirtualSpecs(context, hostKey, monitors),
            layoutPositions = monitors.map { MonitorPositionSpec(it.id, it.x, it.y) },
            openMonitorIds = effectiveOpen,
            updatedAtMs = System.currentTimeMillis(),
            spatialLayouts = prevAuto?.spatialLayouts.orEmpty(),
        )
        val manuals = existing.filterNot { it.isAutosave || it.configId == AUTOSAVE_CONFIG_ID }
        writeHostConfigsList(context, hostKey, listOf(nextAuto) + manuals)
    }

    @Synchronized
    fun saveManualConfigPreset(
        context: Context,
        hostKey: String,
        customName: String = "",
        arOnlyMode: Boolean,
        monitors: List<MonitorItem>,
        openMonitorIds: List<String>,
        seedAutosaveSpatial: SpatialLayoutPreset? = null,
    ): HostMonitorConfigPreset? {
        if (hostKey.isEmpty() || monitors.isEmpty()) return null
        val existing = listHostConfigPresets(context, hostKey)
        val liveIdSet = monitors.map { it.id }.toSet()
        val effectiveOpen = openMonitorIds.filter { it in liveIdSet }.distinct().ifEmpty { monitors.map { it.id } }
        val now = System.currentTimeMillis()
        val cid = "cfg_${now}_${UUID.randomUUID().toString().take(6)}"
        val boxes = toMonitorBoxes(monitors)
        val defaultName = customName.trim().ifEmpty {
            val modeTag = if (arOnlyMode) "AR" else "Normal"
            val physCnt = boxes.count { !it.isVirtual }
            val virtCnt = boxes.count { it.isVirtual }
            if (arOnlyMode) "$modeTag ${virtCnt}V" else "$modeTag ${physCnt}P+${virtCnt}V"
        }
        val spatials = if (seedAutosaveSpatial != null && seedAutosaveSpatial.panels.isNotEmpty()) {
            listOf(
                seedAutosaveSpatial.copy(
                    layoutId = AUTOSAVE_LAYOUT_ID,
                    isAutosave = true,
                    updatedAtMs = now,
                )
            )
        } else {
            emptyList()
        }
        val preset = HostMonitorConfigPreset(
            configId = cid,
            hostKey = hostKey,
            name = defaultName,
            isAutosave = false,
            arOnlyMode = arOnlyMode,
            allMonitors = boxes,
            virtualMonitors = toSavedVirtualSpecs(context, hostKey, monitors),
            layoutPositions = monitors.map { MonitorPositionSpec(it.id, it.x, it.y) },
            openMonitorIds = effectiveOpen,
            updatedAtMs = now,
            spatialLayouts = spatials,
        )
        writeHostConfigsList(context, hostKey, existing + preset)
        return preset
    }

    @Synchronized
    fun deleteManualConfigPreset(context: Context, hostKey: String, configId: String) {
        if (hostKey.isEmpty() || configId.isEmpty() || configId == AUTOSAVE_CONFIG_ID) return
        val next = listHostConfigPresets(context, hostKey).filterNot { it.configId == configId }
        writeHostConfigsList(context, hostKey, next)
    }

    @Synchronized
    fun overwriteManualConfigPreset(
        context: Context,
        hostKey: String,
        configId: String,
        arOnlyMode: Boolean,
        monitors: List<MonitorItem>,
        openMonitorIds: List<String>,
        seedAutosaveSpatial: SpatialLayoutPreset? = null,
    ): HostMonitorConfigPreset? {
        if (hostKey.isEmpty() || configId.isEmpty() || configId == AUTOSAVE_CONFIG_ID || monitors.isEmpty()) return null
        val existing = listHostConfigPresets(context, hostKey).toMutableList()
        val idx = existing.indexOfFirst { !it.isAutosave && it.configId == configId }
        if (idx < 0) return null
        val cur = existing[idx]
        val liveIdSet = monitors.map { it.id }.toSet()
        val effectiveOpen = openMonitorIds.filter { it in liveIdSet }.distinct().ifEmpty { monitors.map { it.id } }
        val now = System.currentTimeMillis()
        val nextSpatials = if (seedAutosaveSpatial != null && seedAutosaveSpatial.panels.isNotEmpty()) {
            val autoEntry = seedAutosaveSpatial.copy(
                layoutId = AUTOSAVE_LAYOUT_ID,
                isAutosave = true,
                updatedAtMs = now,
            )
            sortSpatialLayouts(
                cur.spatialLayouts.filterNot { it.isAutosave || it.layoutId == AUTOSAVE_LAYOUT_ID } + autoEntry
            )
        } else {
            cur.spatialLayouts
        }
        val updated = cur.copy(
            arOnlyMode = arOnlyMode,
            allMonitors = toMonitorBoxes(monitors),
            virtualMonitors = toSavedVirtualSpecs(context, hostKey, monitors),
            layoutPositions = monitors.map { MonitorPositionSpec(it.id, it.x, it.y) },
            openMonitorIds = effectiveOpen,
            updatedAtMs = now,
            spatialLayouts = nextSpatials,
        )
        existing[idx] = updated
        writeHostConfigsList(context, hostKey, existing)
        return updated
    }

    @Synchronized
    fun renameManualConfigPreset(
        context: Context,
        hostKey: String,
        configId: String,
        newName: String,
    ): Boolean {
        val trimmed = newName.trim()
        if (hostKey.isEmpty() || configId.isEmpty() || configId == AUTOSAVE_CONFIG_ID || trimmed.isEmpty()) return false
        val existing = listHostConfigPresets(context, hostKey).toMutableList()
        val idx = existing.indexOfFirst { !it.isAutosave && it.configId == configId }
        if (idx < 0) return false
        existing[idx] = existing[idx].copy(name = trimmed, updatedAtMs = System.currentTimeMillis())
        writeHostConfigsList(context, hostKey, existing)
        return true
    }

    fun matchesLiveConfig(
        preset: HostMonitorConfigPreset,
        st: DisplayState?,
        monitors: List<MonitorItem>,
    ): Boolean {
        if (st == null || monitors.isEmpty()) return false
        if (st.arOnlyMode != preset.arOnlyMode) return false
        val liveBoxes = toMonitorBoxes(monitors)
        val liveVirt = monitors.filter { it.isVirtual }.sortedBy { it.id }.map {
            SavedVirtualMonitorSpec(it.id, it.width, it.height, it.refreshHz, it.dpiPercent, false, true, true)
        }
        return canonicalMonitorConfigSignature(st.arOnlyMode, liveBoxes, liveVirt) ==
            canonicalMonitorConfigSignature(preset.arOnlyMode, preset.allMonitors, preset.virtualMonitors)
    }

    fun resolveActiveConfigId(
        context: Context,
        hostKey: String,
        arOnlyMode: Boolean,
        monitors: List<MonitorItem>,
        preferredConfigId: String?,
    ): String {
        val list = listHostConfigPresets(context, hostKey, arOnlyMode, monitors)
        if (!preferredConfigId.isNullOrEmpty()) {
            val pref = list.firstOrNull { it.configId == preferredConfigId }
            if (pref != null && pref.arOnlyMode == arOnlyMode) return pref.configId
        }
        val liveBoxes = toMonitorBoxes(monitors)
        val liveVirt = monitors.filter { it.isVirtual }.sortedBy { it.id }.map {
            SavedVirtualMonitorSpec(it.id, it.width, it.height, it.refreshHz, it.dpiPercent, false, true, true)
        }
        val sig = canonicalMonitorConfigSignature(arOnlyMode, liveBoxes, liveVirt)
        val matchedManual = list.firstOrNull {
            !it.isAutosave && canonicalMonitorConfigSignature(it.arOnlyMode, it.allMonitors, it.virtualMonitors) == sig
        }
        return matchedManual?.configId ?: AUTOSAVE_CONFIG_ID
    }

    @Synchronized
    fun saveSpatialLayoutPreset(
        context: Context,
        hostKey: String,
        configId: String,
        asAutosave: Boolean,
        customName: String = "",
        panels: List<SavedSpatialPanelPose>,
        groupYawOffsetDeg: Float = 0f,
        overwriteLayoutId: String? = null,
        viewerRelative: Boolean = true,
        poseVersion: Int = SPATIAL_POSE_VERSION_V2,
    ): SpatialLayoutPreset? {
        if (hostKey.isEmpty() || panels.isEmpty()) return null
        val targetConfigId = configId.ifEmpty { AUTOSAVE_CONFIG_ID }
        val existing = listHostConfigPresets(context, hostKey).toMutableList()
        val now = System.currentTimeMillis()
        val layoutId = when {
            asAutosave -> AUTOSAVE_LAYOUT_ID
            !overwriteLayoutId.isNullOrEmpty() && overwriteLayoutId != AUTOSAVE_LAYOUT_ID -> overwriteLayoutId
            else -> "spl_${now}_${UUID.randomUUID().toString().take(6)}"
        }
        val name = if (asAutosave) {
            ""
        } else {
            customName.trim().ifEmpty { "Layout ${panels.size}×" }
        }
        val newLayout = SpatialLayoutPreset(
            layoutId = layoutId,
            name = name,
            isAutosave = asAutosave,
            panels = panels,
            updatedAtMs = now,
            groupYawOffsetDeg = groupYawOffsetDeg,
            viewerRelative = viewerRelative,
            poseVersion = poseVersion,
        )
        val mirrorAutosave = SpatialLayoutPreset(
            layoutId = AUTOSAVE_LAYOUT_ID,
            name = "",
            isAutosave = true,
            panels = panels,
            updatedAtMs = now,
            groupYawOffsetDeg = groupYawOffsetDeg,
            viewerRelative = viewerRelative,
            poseVersion = poseVersion,
        )

        var foundTarget = false
        for (i in existing.indices) {
            val c = existing[i]
            if (c.configId == targetConfigId) {
                foundTarget = true
                val nextSpatials = sortSpatialLayouts(
                    c.spatialLayouts.filterNot { it.layoutId == layoutId } + newLayout
                )
                existing[i] = c.copy(spatialLayouts = nextSpatials)
            }
        }
        if (!foundTarget) {
            existing.add(
                0,
                HostMonitorConfigPreset(
                    configId = targetConfigId,
                    hostKey = hostKey,
                    name = "",
                    isAutosave = (targetConfigId == AUTOSAVE_CONFIG_ID),
                    arOnlyMode = false,
                    allMonitors = emptyList(),
                    virtualMonitors = emptyList(),
                    layoutPositions = emptyList(),
                    openMonitorIds = panels.map { it.monitorId }.distinct(),
                    updatedAtMs = now,
                    spatialLayouts = listOf(newLayout),
                )
            )
        }
        if (targetConfigId != AUTOSAVE_CONFIG_ID) {
            val autoIdx = existing.indexOfFirst { it.isAutosave || it.configId == AUTOSAVE_CONFIG_ID }
            if (autoIdx >= 0) {
                val ac = existing[autoIdx]
                val nextAutoSpatials = sortSpatialLayouts(
                    ac.spatialLayouts.filterNot { it.layoutId == AUTOSAVE_LAYOUT_ID } + mirrorAutosave
                )
                existing[autoIdx] = ac.copy(spatialLayouts = nextAutoSpatials)
            }
        }
        writeHostConfigsList(context, hostKey, existing)
        return newLayout
    }

    @Synchronized
    fun deleteSpatialLayoutPreset(context: Context, hostKey: String, configId: String, layoutId: String) {
        if (hostKey.isEmpty() || configId.isEmpty() || layoutId.isEmpty() || layoutId == AUTOSAVE_LAYOUT_ID) return
        val existing = listHostConfigPresets(context, hostKey).map { c ->
            if (c.configId == configId) {
                c.copy(spatialLayouts = c.spatialLayouts.filterNot { it.layoutId == layoutId })
            } else {
                c
            }
        }
        writeHostConfigsList(context, hostKey, existing)
    }

    @Synchronized
    fun renameSpatialLayoutPreset(
        context: Context,
        hostKey: String,
        configId: String,
        layoutId: String,
        newName: String,
    ): Boolean {
        val trimmed = newName.trim()
        if (hostKey.isEmpty() || configId.isEmpty() || layoutId.isEmpty() ||
            layoutId == AUTOSAVE_LAYOUT_ID || trimmed.isEmpty()
        ) {
            return false
        }
        val existing = listHostConfigPresets(context, hostKey).toMutableList()
        val cIdx = existing.indexOfFirst { it.configId == configId }
        if (cIdx < 0) return false
        val c = existing[cIdx]
        val lIdx = c.spatialLayouts.indexOfFirst { !it.isAutosave && it.layoutId == layoutId }
        if (lIdx < 0) return false
        val now = System.currentTimeMillis()
        val nextSpatials = c.spatialLayouts.toMutableList()
        nextSpatials[lIdx] = nextSpatials[lIdx].copy(name = trimmed, updatedAtMs = now)
        existing[cIdx] = c.copy(spatialLayouts = sortSpatialLayouts(nextSpatials))
        writeHostConfigsList(context, hostKey, existing)
        return true
    }

    fun findLatestAutosaveSpatialLayout(
        context: Context,
        hostKey: String,
        openMonitorIds: List<String>,
        arOnlyMode: Boolean? = null,
        preferredConfigId: String? = null,
    ): SpatialLayoutPreset? {
        if (hostKey.isEmpty() || openMonitorIds.isEmpty()) return null
        val want = openMonitorIds.toSet()
        val configs = listHostConfigPresets(context, hostKey)
        var best: SpatialLayoutPreset? = null
        var bestIsPreferred = false
        var bestTime = -1L
        for (c in configs) {
            if (arOnlyMode != null && c.arOnlyMode != arOnlyMode && !(c.isAutosave && c.allMonitors.isEmpty())) {
                continue
            }
            val auto = c.spatialLayouts.firstOrNull { it.isAutosave || it.layoutId == AUTOSAVE_LAYOUT_ID } ?: continue
            if (auto.panels.isEmpty()) continue
            val savedIds = auto.panels.map { it.monitorId }.toSet()
            if (savedIds != want) continue
            val isPref = !preferredConfigId.isNullOrEmpty() && c.configId == preferredConfigId
            if ((isPref && !bestIsPreferred) ||
                (isPref == bestIsPreferred && auto.updatedAtMs > bestTime)
            ) {
                best = auto
                bestIsPreferred = isPref
                bestTime = auto.updatedAtMs
            }
        }
        return best
    }
}
