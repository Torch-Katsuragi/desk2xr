package com.k_root.desk2xr

import android.content.Context
import android.content.SharedPreferences
import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import android.net.wifi.WifiManager
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.Inet4Address
import java.net.InetAddress
import java.net.NetworkInterface
import java.util.concurrent.ConcurrentHashMap

data class SavedHost(
    val hostId: String,
    val name: String,
    val port: Int,
    val addresses: List<String>,
    val token: String?,
    val macs: List<String> = emptyList(),
    val wolBroadcasts: List<String> = emptyList(),
    val lastConnectedAtMs: Long = 0L,
)

object HostStore {
    private const val KEY_SAVED_HOSTS = "saved_hosts_v1"
    private const val KEY_LAST_HOST_ID = "last_host_id"

    private val IPV4_SEG_REGEX = Regex("^(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})$")
    private val HOSTNAME_REGEX = Regex("^[A-Za-z0-9]([A-Za-z0-9-]{0,61}[A-Za-z0-9])?(\\.[A-Za-z0-9]([A-Za-z0-9-]{0,61}[A-Za-z0-9])?)*$")

    fun isValidHostAddress(raw: String): Boolean {
        val s = raw.trim()
        if (s.isEmpty() || s.length > 253) return false
        if (s.startsWith("id_", ignoreCase = true)) return false
        if (s.any { it.isWhitespace() || it == '@' || it == '/' || it == '\\' || it == '?' || it == '&' || it == ':' }) {
            return false
        }
        val m = IPV4_SEG_REGEX.matchEntire(s)
        if (m != null) {
            return (1..4).all { idx ->
                val v = m.groupValues[idx].toIntOrNull()
                v != null && v in 0..255
            }
        }
        return HOSTNAME_REGEX.matches(s)
    }

    fun isLoopbackAddress(raw: String): Boolean {
        val s = raw.trim().lowercase()
        return s == "localhost" || s == "::1" || s.startsWith("127.")
    }

    private fun isIpv4Literal(raw: String): Boolean = IPV4_SEG_REGEX.matches(raw.trim())

    private fun isSamePhysicalHost(
        idA: String,
        nameA: String,
        addrsA: List<String>,
        macsA: List<String>,
        idB: String,
        nameB: String,
        addrsB: List<String>,
        macsB: List<String>,
    ): Boolean {
        if (idA.isNotEmpty() && idA == idB) return true
        if ((idA.startsWith("ip:") || idB.startsWith("ip:")) && addrsA.isNotEmpty() && addrsB.any { it in addrsA }) {
            return true
        }
        if (macsA.isNotEmpty() && macsB.any { mb -> macsA.any { it.equals(mb, ignoreCase = true) } }) {
            return true
        }
        if (nameA.isNotBlank() && !isIpv4Literal(nameA) && nameB.isNotBlank() && !isIpv4Literal(nameB) &&
            nameA.equals(nameB, ignoreCase = true)
        ) {
            return true
        }
        return false
    }

    private fun isBogusSavedHost(hostId: String, name: String, addresses: List<String>): Boolean {
        if (hostId.isEmpty() || hostId.contains('@')) return true
        if (name.contains('@')) return true
        if (isLoopbackAddress(name)) return true
        if (hostId.startsWith("ip:id_", ignoreCase = true)) return true
        if (hostId.startsWith("ip:") && name.startsWith("id_", ignoreCase = true)) return true
        if (hostId.startsWith("ip:")) {
            val suffix = hostId.removePrefix("ip:")
            if (isLoopbackAddress(suffix)) return true
            if (!isValidHostAddress(suffix) && addresses.none { isValidHostAddress(it) && !isLoopbackAddress(it) }) {
                return true
            }
        }
        return false
    }

    fun loadAll(prefs: SharedPreferences): List<SavedHost> {
        val raw = prefs.getString(KEY_SAVED_HOSTS, null) ?: return emptyList()
        return try {
            val arr = JSONArray(raw)
            val list = ArrayList<SavedHost>(arr.length())
            for (i in 0 until arr.length()) {
                val o = arr.getJSONObject(i)
                val addrs = ArrayList<String>()
                val aArr = o.optJSONArray("addresses")
                if (aArr != null) {
                    for (j in 0 until aArr.length()) {
                        val a = aArr.optString(j, "").trim()
                        if (isValidHostAddress(a) && !isLoopbackAddress(a) && a !in addrs) addrs.add(a)
                    }
                }
                val macsList = ArrayList<String>()
                val mArr = o.optJSONArray("macs")
                if (mArr != null) {
                    for (j in 0 until mArr.length()) {
                        val m = mArr.optString(j, "").trim()
                        if (m.isNotEmpty() && m !in macsList) macsList.add(m)
                    }
                }
                val wolList = ArrayList<String>()
                val wArr = o.optJSONArray("wolBroadcasts")
                if (wArr != null) {
                    for (j in 0 until wArr.length()) {
                        val wb = wArr.optString(j, "").trim()
                        if (wb.isNotEmpty() && wb !in wolList) wolList.add(wb)
                    }
                }
                val hid = o.optString("hostId", "").trim()
                val hname = o.optString("name", hid).trim()
                if (!isBogusSavedHost(hid, hname, addrs)) {
                    list.add(
                        SavedHost(
                            hostId = hid,
                            name = hname.ifEmpty { hid },
                            port = o.optInt("port", Desk2XRProtocol.DEFAULT_TCP_PORT),
                            addresses = addrs,
                            token = o.optString("token", "").ifEmpty { null },
                            macs = macsList,
                            wolBroadcasts = wolList,
                            lastConnectedAtMs = o.optLong("lastConnectedAtMs", 0L),
                        )
                    )
                }
            }
            list
        } catch (_: Exception) {
            emptyList()
        }
    }

    private fun loadRawAll(prefs: SharedPreferences): List<SavedHost> {
        val raw = prefs.getString(KEY_SAVED_HOSTS, null) ?: return emptyList()
        return try {
            val arr = JSONArray(raw)
            val list = ArrayList<SavedHost>(arr.length())
            for (i in 0 until arr.length()) {
                val o = arr.getJSONObject(i)
                val addrs = ArrayList<String>()
                val aArr = o.optJSONArray("addresses")
                if (aArr != null) {
                    for (j in 0 until aArr.length()) {
                        val a = aArr.optString(j, "")
                        if (a.isNotEmpty() && a !in addrs) addrs.add(a)
                    }
                }
                val macsList = ArrayList<String>()
                val mArr = o.optJSONArray("macs")
                if (mArr != null) {
                    for (j in 0 until mArr.length()) {
                        val m = mArr.optString(j, "").trim()
                        if (m.isNotEmpty() && m !in macsList) macsList.add(m)
                    }
                }
                val wolList = ArrayList<String>()
                val wArr = o.optJSONArray("wolBroadcasts")
                if (wArr != null) {
                    for (j in 0 until wArr.length()) {
                        val wb = wArr.optString(j, "").trim()
                        if (wb.isNotEmpty() && wb !in wolList) wolList.add(wb)
                    }
                }
                val hid = o.optString("hostId", "")
                if (hid.isNotEmpty()) {
                    list.add(
                        SavedHost(
                            hostId = hid,
                            name = o.optString("name", hid),
                            port = o.optInt("port", Desk2XRProtocol.DEFAULT_TCP_PORT),
                            addresses = addrs,
                            token = o.optString("token", "").ifEmpty { null },
                            macs = macsList,
                            wolBroadcasts = wolList,
                            lastConnectedAtMs = o.optLong("lastConnectedAtMs", 0L),
                        )
                    )
                }
            }
            list
        } catch (_: Exception) {
            emptyList()
        }
    }

    private fun saveAll(prefs: SharedPreferences, hosts: List<SavedHost>) {
        val arr = JSONArray()
        for (h in hosts) {
            val o = JSONObject().apply {
                put("hostId", h.hostId)
                put("name", h.name)
                put("port", h.port)
                put("addresses", JSONArray(h.addresses))
                if (!h.token.isNullOrEmpty()) put("token", h.token)
                if (h.macs.isNotEmpty()) put("macs", JSONArray(h.macs))
                if (h.wolBroadcasts.isNotEmpty()) put("wolBroadcasts", JSONArray(h.wolBroadcasts))
                if (h.lastConnectedAtMs > 0L) put("lastConnectedAtMs", h.lastConnectedAtMs)
            }
            arr.put(o)
        }
        prefs.edit().putString(KEY_SAVED_HOSTS, arr.toString()).apply()
    }

    fun sanitizeSavedHosts(prefs: SharedPreferences) {
        val rawList = loadRawAll(prefs)
        val ed = prefs.edit()
        var prefRemoved = false

        val cleaned = ArrayList<SavedHost>(rawList.size)
        for (h in rawList) {
            val validAddrs = h.addresses.filter { isValidHostAddress(it) && !isLoopbackAddress(it) }.distinct()
            if (isBogusSavedHost(h.hostId, h.name, validAddrs)) {
                prefRemoved = true
                if (h.hostId.startsWith("ip:")) {
                    ed.remove("token_${h.hostId.removePrefix("ip:")}")
                }
                for (a in h.addresses) ed.remove("token_$a")
                continue
            }
            if (validAddrs.size != h.addresses.size) {
                prefRemoved = true
            }
            cleaned.add(h.copy(addresses = validAddrs))
        }
        ed.remove("token_127.0.0.1")
        ed.remove("token_localhost")

        // Order most-recently-connected first while preserving existing MRU order for legacy 0L entries,
        // then deduplicate entries belonging to the same physical PC (e.g. re-installed hostId or legacy ip:*).
        val mruSorted = cleaned.withIndex()
            .sortedWith(compareByDescending<IndexedValue<SavedHost>> { it.value.lastConnectedAtMs }.thenBy { it.index })
            .map { it.value }

        val deduped = ArrayList<SavedHost>(mruSorted.size)
        var mergedAny = false
        for (cand in mruSorted) {
            val matchIdx = deduped.indexOfFirst { kept ->
                isSamePhysicalHost(
                    kept.hostId, kept.name, kept.addresses, kept.macs,
                    cand.hostId, cand.name, cand.addresses, cand.macs,
                )
            }
            if (matchIdx >= 0) {
                val kept = deduped[matchIdx]
                val adoptCandId = kept.hostId.startsWith("ip:") && !cand.hostId.startsWith("ip:")
                val resolvedHostId = if (adoptCandId) cand.hostId else kept.hostId
                val resolvedName = if (adoptCandId && cand.name.isNotBlank()) cand.name else kept.name
                val resolvedToken = kept.token?.ifEmpty { null } ?: cand.token?.ifEmpty { null }
                val mergedAddrs = (kept.addresses + cand.addresses).filter { !isLoopbackAddress(it) }.distinct()
                val mergedMacs = (kept.macs + cand.macs).distinct()
                val mergedBcasts = (kept.wolBroadcasts + cand.wolBroadcasts).distinct()
                val mergedTs = maxOf(kept.lastConnectedAtMs, cand.lastConnectedAtMs)
                deduped[matchIdx] = kept.copy(
                    hostId = resolvedHostId,
                    name = resolvedName,
                    addresses = mergedAddrs,
                    token = resolvedToken,
                    macs = mergedMacs,
                    wolBroadcasts = mergedBcasts,
                    lastConnectedAtMs = mergedTs,
                )
                mergedAny = true
            } else {
                deduped.add(cand)
            }
        }

        val lastId = prefs.getString(KEY_LAST_HOST_ID, null)
        if (!lastId.isNullOrEmpty() && deduped.none { it.hostId == lastId }) {
            ed.remove(KEY_LAST_HOST_ID)
        }
        val lastIp = prefs.getString("last_ip", null)
        if (!lastIp.isNullOrEmpty() && (!isValidHostAddress(lastIp) || isLoopbackAddress(lastIp))) {
            ed.remove("last_ip")
        }

        if (prefRemoved || mergedAny || deduped.size != rawList.size || deduped != rawList) {
            saveAll(prefs, deduped)
        }
        ed.apply()
    }

    fun removeHost(prefs: SharedPreferences, hostId: String, addresses: List<String> = emptyList()) {
        val list = loadRawAll(prefs).toMutableList()
        val removed = list.filter { it.hostId == hostId || (hostId.startsWith("ip:") && it.addresses.any { a -> a in addresses }) }
        list.removeAll { it.hostId == hostId }
        saveAll(prefs, list)
        val ed = prefs.edit()
        if (hostId.isNotEmpty()) {
            ed.remove("token_id_$hostId")
            if (hostId.startsWith("ip:")) {
                ed.remove("token_${hostId.removePrefix("ip:")}")
            }
        }
        val allAddrs = (addresses + removed.flatMap { it.addresses }).distinct()
        for (addr in allAddrs) {
            if (addr.isNotEmpty()) {
                ed.remove("token_$addr")
            }
        }
        if (prefs.getString(KEY_LAST_HOST_ID, null) == hostId) {
            ed.remove(KEY_LAST_HOST_ID)
        }
        ed.apply()
        HostColorStore.releaseHostColor(prefs, hostId)
    }

    fun migrateLegacyPrefs(prefs: SharedPreferences) {
        val list = loadRawAll(prefs).toMutableList()
        var changed = false
        val ed = prefs.edit()
        for ((k, v) in prefs.all) {
            if (!k.startsWith("token_") || v !is String || v.isEmpty()) continue
            if (k.startsWith("token_id_")) continue
            val ip = k.removePrefix("token_")
            if (!isValidHostAddress(ip) || isLoopbackAddress(ip)) {
                ed.remove(k)
                continue
            }
            val alreadyKnown = list.any { ip in it.addresses }
            if (!alreadyKnown) {
                list.add(
                    SavedHost(
                        hostId = "ip:$ip",
                        name = ip,
                        port = Desk2XRProtocol.DEFAULT_TCP_PORT,
                        addresses = listOf(ip),
                        token = v,
                    )
                )
                changed = true
            }
        }
        val legacyLastIp = prefs.getString("last_ip", null)
        if (!legacyLastIp.isNullOrEmpty() && prefs.getString(KEY_LAST_HOST_ID, null).isNullOrEmpty()) {
            val matched = list.firstOrNull { legacyLastIp in it.addresses }
            if (matched != null) {
                ed.putString(KEY_LAST_HOST_ID, matched.hostId)
            }
        }
        ed.apply()
        if (changed) {
            saveAll(prefs, list)
        }
        sanitizeSavedHosts(prefs)
    }

    fun getLastHost(prefs: SharedPreferences): SavedHost? {
        val all = loadAll(prefs)
        val lastId = prefs.getString(KEY_LAST_HOST_ID, null)
        if (!lastId.isNullOrEmpty()) {
            all.firstOrNull { it.hostId == lastId }?.let { return it }
        }
        return all.firstOrNull { !it.token.isNullOrEmpty() }
    }

    fun findToken(prefs: SharedPreferences, host: DiscoveredHost): String? {
        return findTokenByIdOrIp(prefs, host.hostId, host.ip, host.addresses)
    }

    fun findTokenByIdOrIp(
        prefs: SharedPreferences,
        hostId: String,
        ip: String,
        addresses: List<String> = emptyList(),
    ): String? {
        val all = loadAll(prefs)
        if (hostId.isNotEmpty() && !hostId.startsWith("ip:")) {
            all.firstOrNull { it.hostId == hostId && !it.token.isNullOrEmpty() }?.token?.let { return it }
            val byId = prefs.getString("token_id_$hostId", null)
            if (!byId.isNullOrEmpty()) return byId
        }
        for (addr in (listOf(ip) + addresses).distinct()) {
            if (addr.isEmpty() || addr == "127.0.0.1") continue
            all.firstOrNull { addr in it.addresses && !it.token.isNullOrEmpty() }?.token?.let { return it }
            val legacy = prefs.getString("token_$addr", null)
            if (!legacy.isNullOrEmpty()) return legacy
        }
        if (ip == "127.0.0.1") {
            val legacyLoopback = prefs.getString("token_127.0.0.1", null)
            if (!legacyLoopback.isNullOrEmpty()) return legacyLoopback
        }
        return null
    }

    fun upsertHost(prefs: SharedPreferences, host: DiscoveredHost, token: String?, setAsLast: Boolean = true) {
        val list = loadAll(prefs).toMutableList()
        val allNewAddrs = (listOf(host.ip) + host.addresses)
            .filter { it.isNotEmpty() && !isLoopbackAddress(it) && isValidHostAddress(it) }
            .distinct()

        // Absorb legacy "ip:<addr>" or duplicate entries belonging to the same physical PC
        var inheritedToken: String? = token
        val inheritedMacs = LinkedHashSet<String>().apply { addAll(host.macs) }
        val inheritedBcasts = LinkedHashSet<String>().apply { addAll(host.wolBroadcasts) }
        val inheritedAddrs = LinkedHashSet<String>()
        var prevLastConnectedMs = 0L
        val iterator = list.iterator()
        while (iterator.hasNext()) {
            val existing = iterator.next()
            val matches = isSamePhysicalHost(
                existing.hostId, existing.name, existing.addresses, existing.macs,
                host.hostId, host.name, allNewAddrs, host.macs,
            )
            if (matches) {
                if (inheritedToken.isNullOrEmpty() && !existing.token.isNullOrEmpty()) {
                    inheritedToken = existing.token
                }
                inheritedMacs.addAll(existing.macs)
                inheritedBcasts.addAll(existing.wolBroadcasts)
                inheritedAddrs.addAll(existing.addresses.filter { !isLoopbackAddress(it) && isValidHostAddress(it) })
                prevLastConnectedMs = maxOf(prevLastConnectedMs, existing.lastConnectedAtMs)
                iterator.remove()
            }
        }

        val combinedAddrs = if (allNewAddrs.isNotEmpty()) allNewAddrs else inheritedAddrs.toList()
        val mergedAddrs = combinedAddrs.sortedBy { if (it.startsWith("100.")) 1 else 0 }
        val nextConnectedMs = if (setAsLast) System.currentTimeMillis() else prevLastConnectedMs
        list.add(
            0,
            SavedHost(
                hostId = host.hostId,
                name = host.name,
                port = host.port,
                addresses = mergedAddrs,
                token = inheritedToken,
                macs = inheritedMacs.toList(),
                wolBroadcasts = inheritedBcasts.toList(),
                lastConnectedAtMs = nextConnectedMs,
            )
        )
        saveAll(prefs, list)

        val ed = prefs.edit()
        if (setAsLast) {
            ed.putString(KEY_LAST_HOST_ID, host.hostId)
            if (!isLoopbackAddress(host.ip)) {
                ed.putString("last_ip", host.ip)
            }
        }
        if (!inheritedToken.isNullOrEmpty()) {
            if (host.hostId.isNotEmpty() && !host.hostId.startsWith("ip:")) {
                ed.putString("token_id_${host.hostId}", inheritedToken)
            }
            for (addr in (mergedAddrs + host.ip).distinct()) {
                if (addr.isNotEmpty() && !isLoopbackAddress(addr)) {
                    ed.putString("token_$addr", inheritedToken)
                }
            }
        }
        ed.apply()
    }

    fun clearToken(prefs: SharedPreferences, host: DiscoveredHost) {
        val list = loadAll(prefs).map { h ->
            if (h.hostId == host.hostId || h.addresses.any { it in host.addresses || it == host.ip }) {
                h.copy(token = null)
            } else {
                h
            }
        }
        saveAll(prefs, list)
        val ed = prefs.edit()
        for (addr in (listOf(host.ip) + host.addresses).distinct()) {
            ed.remove("token_$addr")
        }
        ed.apply()
    }

    @Synchronized
    fun updateWolInfo(
        prefs: SharedPreferences,
        hostId: String,
        macs: List<String>,
        wolBroadcasts: List<String>,
    ) {
        if (hostId.isEmpty() || (macs.isEmpty() && wolBroadcasts.isEmpty())) return
        val list = loadAll(prefs).toMutableList()
        val idx = list.indexOfFirst { it.hostId == hostId }
        if (idx < 0) return
        val cur = list[idx]
        val mergedMacs = (macs + cur.macs).distinct()
        val mergedBcasts = (wolBroadcasts + cur.wolBroadcasts).distinct()
        if (mergedMacs != cur.macs || mergedBcasts != cur.wolBroadcasts) {
            list[idx] = cur.copy(macs = mergedMacs, wolBroadcasts = mergedBcasts)
            saveAll(prefs, list)
        }
    }
}

object HostColorStore {
    const val PREF_MULTI_PC_BORDER = "multi_pc_color_border"
    private const val KEY_HOST_COLORS = "host_color_map_v2"
    private const val KEY_HOST_COLORS_LEGACY = "host_color_map_v1"

    val PALETTE = listOf(
        "#3B82F6", // Royal Blue (~217 deg)
        "#F97316", // Vivid Orange (~25 deg, opposite Blue)
        "#22C55E", // Vivid Green (~142 deg)
        "#EC4899", // Hot Magenta-Pink (~330 deg, opposite Green)
        "#FACC15", // Bright Gold Yellow (~48 deg)
        "#A855F7", // Electric Violet (~271 deg, opposite Yellow)
        "#06B6D4", // Bright Cyan (~189 deg)
        "#EF4444", // Coral Red (~0 deg, opposite Cyan)
    )

    private val PALETTE_HUES: FloatArray by lazy {
        FloatArray(PALETTE.size) { i ->
            val hsv = FloatArray(3)
            android.graphics.Color.colorToHSV(android.graphics.Color.parseColor(PALETTE[i]), hsv)
            hsv[0]
        }
    }

    private fun hueDistanceDeg(h1: Float, h2: Float): Float {
        val d = kotlin.math.abs(h1 - h2) % 360f
        return if (d > 180f) 360f - d else d
    }

    private fun loadColorMap(prefs: SharedPreferences): MutableMap<String, Int> {
        val out = LinkedHashMap<String, Int>()
        val raw = prefs.getString(KEY_HOST_COLORS, null) ?: return out
        try {
            val obj = JSONObject(raw)
            val keys = obj.keys()
            while (keys.hasNext()) {
                val k = keys.next()
                val idx = obj.optInt(k, -1)
                if (k.isNotEmpty() && idx in PALETTE.indices) {
                    out[k] = idx
                }
            }
        } catch (_: Exception) {
        }
        return out
    }

    private fun saveColorMap(prefs: SharedPreferences, map: Map<String, Int>) {
        val obj = JSONObject()
        for ((k, v) in map) {
            obj.put(k, v)
        }
        prefs.edit()
            .putString(KEY_HOST_COLORS, obj.toString())
            .remove(KEY_HOST_COLORS_LEGACY)
            .apply()
    }

    @Synchronized
    fun releaseHostColor(prefs: SharedPreferences, hostKey: String) {
        val k = hostKey.trim()
        if (k.isEmpty()) return
        val map = loadColorMap(prefs)
        if (map.remove(k) != null) {
            saveColorMap(prefs, map)
        }
    }

    @Synchronized
    fun colorIndexForHost(prefs: SharedPreferences, rawHostKey: String): Int {
        val hostKey = rawHostKey.trim()
        if (hostKey.isEmpty()) return 0

        val savedIds = HostStore.loadAll(prefs).map { it.hostId }
        val activeKeys = StreamWindowRegistry.activeHostKeys()
        val keepKeys = LinkedHashSet<String>(savedIds.size + activeKeys.size + 1).apply {
            addAll(savedIds)
            addAll(activeKeys)
            add(hostKey)
        }

        val existing = loadColorMap(prefs)
        val assigned = LinkedHashMap<String, Int>()
        val usedIndices = HashSet<Int>()
        var dirty = prefs.contains(KEY_HOST_COLORS_LEGACY)

        for (k in existing.keys) {
            if (k !in keepKeys) {
                dirty = true
            }
        }

        fun pickWidestHueIndex(): Int {
            if (usedIndices.isEmpty()) return 0
            val activeUsed = activeKeys.mapNotNull { assigned[it] }.toSet()
            var bestIdx = -1
            var bestScore = -1f
            for (cand in PALETTE.indices) {
                if (usedIndices.contains(cand)) continue
                val candHue = PALETTE_HUES[cand]
                val minAll = usedIndices.minOf { hueDistanceDeg(candHue, PALETTE_HUES[it]) }
                val minActive = if (activeUsed.isNotEmpty()) {
                    activeUsed.minOf { hueDistanceDeg(candHue, PALETTE_HUES[it]) }
                } else {
                    minAll
                }
                val score = minActive * 1000f + minAll
                if (score > bestScore) {
                    bestScore = score
                    bestIdx = cand
                }
            }
            return if (bestIdx >= 0) bestIdx else (kotlin.math.abs(hostKey.hashCode()) % PALETTE.size)
        }

        fun assignUniqueFor(key: String) {
            if (key.isEmpty() || assigned.containsKey(key)) return
            val prev = existing[key]
            if (prev != null && prev in PALETTE.indices && !usedIndices.contains(prev)) {
                assigned[key] = prev
                usedIndices.add(prev)
                return
            }
            val chosen = pickWidestHueIndex()
            if (prev != chosen) {
                dirty = true
            }
            assigned[key] = chosen
            usedIndices.add(chosen)
        }

        for (k in activeKeys) {
            assignUniqueFor(k)
        }
        for (id in savedIds) {
            assignUniqueFor(id)
        }
        assignUniqueFor(hostKey)

        if (dirty || assigned != existing) {
            saveColorMap(prefs, assigned)
        }
        return assigned[hostKey] ?: 0
    }

    fun colorHexForHost(context: Context, hostKey: String): String {
        val prefs = context.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
        val idx = colorIndexForHost(prefs, hostKey).coerceIn(PALETTE.indices)
        return PALETTE[idx]
    }

    fun colorIntForHost(context: Context, hostKey: String): Int =
        android.graphics.Color.parseColor(colorHexForHost(context, hostKey))

    fun isMultiPcBorderEnabled(context: Context): Boolean =
        context.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
            .getBoolean(PREF_MULTI_PC_BORDER, true)

    fun setMultiPcBorderEnabled(context: Context, enabled: Boolean) {
        context.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
            .edit()
            .putBoolean(PREF_MULTI_PC_BORDER, enabled)
            .apply()
        StreamWindowRegistry.notifyMultiPcBorderChanged()
    }
}

object HostDiscovery {
    private const val MDNS_SERVICE_TYPE = "_desk2xr._tcp."
    private const val MULTICAST_GROUP = "239.255.75.68"

    fun transportRank(h: DiscoveredHost): Int {
        if (h.isUsbWired && h.ip != "127.0.0.1") return 0
        if (h.ip == "127.0.0.1") return 1
        if (!h.ip.startsWith("100.")) return 2
        return 3
    }

    fun detectUsbInterfaceSubnets(): List<String> {
        val prefixes = LinkedHashSet<String>()
        try {
            val ifaces = NetworkInterface.getNetworkInterfaces()
            while (ifaces != null && ifaces.hasMoreElements()) {
                val ni = ifaces.nextElement()
                if (!ni.isUp || ni.isLoopback) continue
                val n = ni.name.lowercase()
                val isUsbName = n.startsWith("usb") || n.startsWith("ncm") ||
                    n.startsWith("rndis") || n.startsWith("eth") || n.startsWith("p2p")
                if (!isUsbName) continue
                for (ia in ni.interfaceAddresses) {
                    val addr = ia.address
                    if (addr is Inet4Address && !addr.isLoopbackAddress) {
                        val ip = addr.hostAddress ?: continue
                        val parts = ip.split('.')
                        if (parts.size == 4) {
                            prefixes.add("${parts[0]}.${parts[1]}.${parts[2]}.")
                        }
                    }
                }
            }
        } catch (_: Exception) {
        }
        return prefixes.toList()
    }

    private fun readUsbArpNeighbors(): List<String> {
        val ips = LinkedHashSet<String>()
        try {
            val file = java.io.File("/proc/net/arp")
            if (!file.exists()) return emptyList()
            file.forEachLine { line ->
                val cols = line.trim().split(Regex("\\s+"))
                if (cols.size >= 6) {
                    val ip = cols[0]
                    val dev = cols[5].lowercase()
                    if (ip != "IP" && (dev.startsWith("usb") || dev.startsWith("ncm") ||
                            dev.startsWith("rndis") || dev.startsWith("eth") || dev.startsWith("p2p"))) {
                        ips.add(ip)
                    }
                }
            }
        } catch (_: Exception) {
        }
        return ips.toList()
    }

    suspend fun probeUsbFast(
        expectedHostId: String? = null,
        port: Int = Desk2XRProtocol.DEFAULT_TCP_PORT,
    ): DiscoveredHost? = withContext(Dispatchers.IO) {
        val candidates = LinkedHashMap<String, String>()
        for (arpIp in readUsbArpNeighbors()) {
            candidates[arpIp] = "USB有線 (NCM/LAN)"
        }
        for (prefix in detectUsbInterfaceSubnets()) {
            for (tail in listOf("1", "2", "100", "129")) {
                candidates.putIfAbsent("$prefix$tail", "USB有線 (NCM/LAN)")
            }
        }
        candidates["127.0.0.1"] = "USB有線 (ADB)"

        coroutineScope {
            val found = candidates.entries.map { (addr, viaLabel) ->
                async {
                    Desk2XRProtocol.fetchHostInfo(addr, port, 240, via = viaLabel)
                }
            }.awaitAll().filterNotNull()

            val filtered = if (!expectedHostId.isNullOrEmpty() && !expectedHostId.startsWith("ip:")) {
                found.filter { it.hostId == expectedHostId }
            } else {
                found
            }
            filtered.minByOrNull { transportRank(it) }
        }
    }

    suspend fun probeSavedHostFast(host: SavedHost, timeoutMs: Int = 650): DiscoveredHost? = withContext(Dispatchers.IO) {
        val candidates = host.addresses.distinct()
        coroutineScope {
            val usbJob = async { probeUsbFast(host.hostId, host.port) }
            val addrJobs = candidates.map { addr ->
                async {
                    Desk2XRProtocol.fetchHostInfo(addr, host.port, timeoutMs)
                }
            }
            val results = (listOf(usbJob.await()) + addrJobs.awaitAll())
                .filterNotNull()
                .filter { host.hostId.startsWith("ip:") || it.hostId == host.hostId }
            results.minByOrNull { transportRank(it) }
        }
    }

    suspend fun discoverAll(
        context: Context,
        savedHosts: List<SavedHost>,
        includeSubnetSweepFallback: Boolean = true,
    ): List<DiscoveredHost> = withContext(Dispatchers.IO) {
        val found = ConcurrentHashMap<String, DiscoveredHost>()
        fun record(h: DiscoveredHost) {
            found.compute(h.hostId) { _, prev ->
                if (prev == null) {
                    h
                } else {
                    val preferNewIp = transportRank(h) < transportRank(prev)
                    val bestIp = if (preferNewIp) h.ip else prev.ip
                    val bestVia = if (preferNewIp) h.via else prev.via
                    val bestUsb = prev.isUsbWired || h.isUsbWired
                    val mergedAddrs = (listOf(bestIp) + prev.addresses + h.addresses).distinct()
                    prev.copy(
                        ip = bestIp,
                        name = if (h.name.isNotEmpty() && !h.name.startsWith("192.") && !h.name.startsWith("100.") && h.name != "127.0.0.1") h.name else prev.name,
                        addresses = mergedAddrs,
                        via = bestVia,
                        isUsbWired = bestUsb,
                        macs = (prev.macs + h.macs).distinct(),
                        wolBroadcasts = (prev.wolBroadcasts + h.wolBroadcasts).distinct(),
                    )
                }
            }
        }

        val wifi = context.applicationContext.getSystemService(WifiManager::class.java)
        val lock = try {
            wifi?.createMulticastLock("desk2xr_mdns")?.apply {
                setReferenceCounted(false)
                acquire()
            }
        } catch (_: Exception) {
            null
        }

        try {
            coroutineScope {
                // 0. Fast USB Wired probe (ADB reverse 127.0.0.1 + USB NCM/RNDIS)
                val usbJob = launch {
                    probeUsbFast(null)?.let { record(it) }
                    val usbPrefixes = detectUsbInterfaceSubnets()
                    if (usbPrefixes.isNotEmpty()) {
                        val sem = Semaphore(32)
                        val jobs = ArrayList<kotlinx.coroutines.Deferred<DiscoveredHost?>>()
                        for (prefix in usbPrefixes.take(2)) {
                            for (last in 1..254) {
                                val candidate = "$prefix$last"
                                jobs.add(
                                    async(Dispatchers.IO) {
                                        sem.withPermit {
                                            Desk2XRProtocol.fetchHostInfo(candidate, Desk2XRProtocol.DEFAULT_TCP_PORT, 180, via = "USB有線 (NCM/LAN)")
                                        }
                                    }
                                )
                            }
                        }
                        jobs.awaitAll().filterNotNull().forEach { record(it) }
                    }
                }

                // 1. Saved host address probe (handles DHCP + Tailscale)
                val savedJob = launch {
                    val addrsToProbe = savedHosts.flatMap { sh ->
                        sh.addresses.map { it to sh.port }
                    }.distinct()
                    addrsToProbe.map { (addr, port) ->
                        async {
                            Desk2XRProtocol.fetchHostInfo(addr, port, 700)?.let { record(it) }
                        }
                    }.awaitAll()
                }

                // 2. Android NsdManager mDNS discovery (_desk2xr._tcp.)
                val mdnsJob = launch {
                    discoverViaMdns(context, 1100) { h -> record(h) }
                }

                // 3. Directed Subnet Broadcast + Multicast + Limited Broadcast UDP
                val udpJob = launch {
                    discoverViaUdpBurst(1100) { h -> record(h) }
                }

                usbJob.join()
                savedJob.join()
                mdnsJob.join()
                udpJob.join()
            }

            // 4. Fast /24 TCP sweep fallback if multicast/broadcast were isolated by AP/router
            if (found.isEmpty() && includeSubnetSweepFallback) {
                val swept = sweepLocalSubnets(Desk2XRProtocol.DEFAULT_TCP_PORT, 220)
                for (h in swept) {
                    record(h)
                }
            }
        } finally {
            try {
                if (lock?.isHeld == true) lock.release()
            } catch (_: Exception) {
            }
        }

        found.values.sortedWith(
            compareBy<DiscoveredHost> { transportRank(it) }
                .thenBy { it.name.lowercase() }
        )
    }

    private suspend fun discoverViaMdns(
        context: Context,
        durationMs: Long,
        onFound: (DiscoveredHost) -> Unit,
    ) {
        val nsd = try {
            context.applicationContext.getSystemService(NsdManager::class.java)
        } catch (_: Exception) {
            null
        } ?: return

        val listener = object : NsdManager.DiscoveryListener {
            override fun onDiscoveryStarted(regType: String) {}
            override fun onDiscoveryStopped(serviceType: String) {}
            override fun onStartDiscoveryFailed(serviceType: String, errorCode: Int) {}
            override fun onStopDiscoveryFailed(serviceType: String, errorCode: Int) {}
            override fun onServiceLost(serviceInfo: NsdServiceInfo) {}
            override fun onServiceFound(serviceInfo: NsdServiceInfo) {
                try {
                    @Suppress("DEPRECATION")
                    nsd.resolveService(serviceInfo, object : NsdManager.ResolveListener {
                        override fun onResolveFailed(si: NsdServiceInfo, errorCode: Int) {}
                        override fun onServiceResolved(resolved: NsdServiceInfo) {
                            @Suppress("DEPRECATION")
                            val ip = resolved.host?.hostAddress ?: return
                            val port = if (resolved.port > 0) resolved.port else Desk2XRProtocol.DEFAULT_TCP_PORT
                            val info = Desk2XRProtocol.fetchHostInfo(ip, port, 600, via = "mDNS")
                            if (info != null) {
                                onFound(info)
                            }
                        }
                    })
                } catch (_: Exception) {
                }
            }
        }

        var started = false
        try {
            nsd.discoverServices(MDNS_SERVICE_TYPE, NsdManager.PROTOCOL_DNS_SD, listener)
            started = true
            delay(durationMs)
        } catch (_: Exception) {
        } finally {
            if (started) {
                try {
                    nsd.stopServiceDiscovery(listener)
                } catch (_: Exception) {
                }
            }
        }
    }

    private fun discoverViaUdpBurst(timeoutMs: Long, onFound: (DiscoveredHost) -> Unit) {
        var sock: DatagramSocket? = null
        try {
            sock = DatagramSocket()
            sock.broadcast = true
            sock.soTimeout = 250

            val targets = LinkedHashSet<InetAddress>()
            try {
                val ifaces = NetworkInterface.getNetworkInterfaces()
                while (ifaces != null && ifaces.hasMoreElements()) {
                    val ni = ifaces.nextElement()
                    if (!ni.isUp || ni.isLoopback) continue
                    for (ia in ni.interfaceAddresses) {
                        val bcast = ia.broadcast
                        if (bcast is Inet4Address) {
                            targets.add(bcast)
                        }
                    }
                }
            } catch (_: Exception) {
            }
            targets.add(InetAddress.getByName(MULTICAST_GROUP))
            targets.add(InetAddress.getByName("255.255.255.255"))

            val msg = "DESK2XR_DISCOVER".toByteArray(Charsets.UTF_8)
            fun sendBurst() {
                for (t in targets) {
                    try {
                        sock.send(DatagramPacket(msg, msg.size, t, Desk2XRProtocol.DEFAULT_UDP_PORT))
                    } catch (_: Exception) {
                    }
                }
            }

            sendBurst()
            var secondBurstSent = false
            val start = System.currentTimeMillis()
            val buf = ByteArray(2048)
            while (System.currentTimeMillis() - start < timeoutMs) {
                if (!secondBurstSent && System.currentTimeMillis() - start >= 250) {
                    sendBurst()
                    secondBurstSent = true
                }
                val pkt = DatagramPacket(buf, buf.size)
                try {
                    sock.receive(pkt)
                    val ip = pkt.address.hostAddress ?: continue
                    val json = JSONObject(String(pkt.data, 0, pkt.length, Charsets.UTF_8))
                    val hid = json.optString("id", "").ifEmpty { "ip:$ip" }
                    val name = json.optString("name", ip).ifEmpty { ip }
                    val port = json.optInt("port", Desk2XRProtocol.DEFAULT_TCP_PORT)
                    val addrs = ArrayList<String>()
                    addrs.add(ip)
                    val arr = json.optJSONArray("addresses")
                    if (arr != null) {
                        for (i in 0 until arr.length()) {
                            val a = arr.optString(i, "")
                            if (a.isNotEmpty() && a !in addrs) addrs.add(a)
                        }
                    }
                    onFound(
                        DiscoveredHost(
                            hostId = hid,
                            ip = ip,
                            name = name,
                            port = port,
                            addresses = addrs,
                            via = if (ip.startsWith("100.")) "Tailscale" else "LAN",
                        )
                    )
                } catch (_: Exception) {
                }
            }
        } catch (_: Exception) {
        } finally {
            sock?.close()
        }
    }

    private suspend fun sweepLocalSubnets(port: Int, timeoutMs: Int): List<DiscoveredHost> = coroutineScope {
        val prefixes = LinkedHashSet<String>()
        val selfIps = HashSet<String>()
        try {
            val ifaces = NetworkInterface.getNetworkInterfaces()
            while (ifaces != null && ifaces.hasMoreElements()) {
                val ni = ifaces.nextElement()
                if (!ni.isUp || ni.isLoopback) continue
                for (ia in ni.interfaceAddresses) {
                    val addr = ia.address
                    if (addr is Inet4Address && !addr.isLoopbackAddress) {
                        val ip = addr.hostAddress ?: continue
                        selfIps.add(ip)
                        if (ip.startsWith("100.") || ip.startsWith("169.254.")) continue
                        val parts = ip.split('.')
                        if (parts.size == 4) {
                            prefixes.add("${parts[0]}.${parts[1]}.${parts[2]}.")
                        }
                    }
                }
            }
        } catch (_: Exception) {
        }

        if (prefixes.isEmpty()) return@coroutineScope emptyList()

        val sem = Semaphore(32)
        val jobs = ArrayList<kotlinx.coroutines.Deferred<DiscoveredHost?>>()
        for (prefix in prefixes.take(2)) {
            for (last in 1..254) {
                val candidate = "$prefix$last"
                if (candidate in selfIps) continue
                jobs.add(
                    async(Dispatchers.IO) {
                        sem.withPermit {
                            Desk2XRProtocol.fetchHostInfo(candidate, port, timeoutMs, via = "LANスキャン")
                        }
                    }
                )
            }
        }
        jobs.awaitAll().filterNotNull()
    }
}
