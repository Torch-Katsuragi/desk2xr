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

object HostDisplayProfileStore {
    private val PREF_NAME get() = MonitorControlPrefs.PREF_NAME
    private const val KEY_PROFILES = "host_display_profiles_v1"
    private const val KEY_NAMED_PRESETS = "host_named_display_profiles_v1"
    private const val KEY_GLOBAL_AR_PRESETS = "global_ar_layout_presets_v1"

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
}
