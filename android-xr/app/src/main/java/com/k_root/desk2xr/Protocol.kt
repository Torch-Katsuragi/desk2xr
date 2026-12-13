package com.k_root.desk2xr

import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedInputStream
import java.io.ByteArrayOutputStream
import java.io.OutputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.URL
import java.nio.ByteBuffer
import java.nio.ByteOrder

data class HostUpdateStatus(
    val version: String = "",
    val updateAvailable: Boolean = false,
    val latestVersion: String = "",
    val state: String = "idle",
    val progress: Int = 0,
    val error: String = "",
)

data class DiscoveredHost(
    val hostId: String,
    val ip: String,
    val name: String,
    val port: Int,
    val addresses: List<String> = listOf(ip),
    val via: String = "LAN",
    val isUsbWired: Boolean = false,
    val version: String = "",
    val updateStatus: HostUpdateStatus = HostUpdateStatus(),
)

data class PairResult(
    val token: String,
    val hostId: String,
    val name: String,
    val addresses: List<String>,
    val vddAvailable: Boolean? = null,
    val recommendedCodec: String? = null,
)

data class QrPairPayload(
    val hostId: String,
    val name: String,
    val port: Int,
    val ips: List<String>,
    val otk: String,
    val pin: String,
    val recommendedCodec: String?,
    val vddAvailable: Boolean?,
)

data class MonitorItem(
    val id: String,
    val name: String,
    val device: String,
    val x: Int,
    val y: Int,
    val width: Int,
    val height: Int,
    val refreshHz: Int,
    val dpiPercent: Int = 100,
    val isPrimary: Boolean,
    val isVirtual: Boolean,
)

data class MonitorPositionSpec(
    val id: String,
    val x: Int,
    val y: Int,
)

data class FitWindowResult(
    val fittedCount: Int,
    val titles: List<String>,
)

data class DisplayModeOption(
    val width: Int,
    val height: Int,
    val hz: Int,
    val label: String,
    val dpi: Int = 0,
)

data class DisplayState(
    val vddAvailable: Boolean,
    val arOnlyMode: Boolean,
    val virtualCount: Int,
    val physicalActiveCount: Int,
)

data class WindowItem(
    val id: String,
    val title: String,
    val process: String,
    val width: Int,
    val height: Int,
)

data class SourcesResult(
    val monitors: List<MonitorItem>,
    val windows: List<WindowItem>,
)

object Desk2XRProtocol {
    const val PC_HOST_DOWNLOAD_URL = "https://github.com/Torch-Katsuragi/desk2xr/releases/latest"
    const val PC_HOST_DISPLAY_URL = "github.com/Torch-Katsuragi/desk2xr/releases"
    const val DEFAULT_TCP_PORT = 49152
    const val DEFAULT_UDP_PORT = 49153
    const val KDV1_MAGIC = 0x4B445631
    const val KDI1_MAGIC = 0x4B444931

    const val FLAG_KEYFRAME = 1
    const val FLAG_RES_CHANGED = 2
    const val FLAG_HEVC = 4
    const val FLAG_10BIT = 8

    const val CMD_REQUEST_IDR: Short = 1
    const val CMD_MOUSE_MOVE: Short = 2
    const val CMD_MOUSE_DOWN: Short = 3
    const val CMD_MOUSE_UP: Short = 4
    const val CMD_MOUSE_WHEEL: Short = 5
    const val CMD_WINDOW_FOCUS: Short = 6
    const val CMD_KEY_EVENT: Short = 7
    const val CMD_UNICODE_CHAR: Short = 8
    const val CMD_MOUSE_HWHEEL: Short = 9
    const val CMD_TOUCH_DOWN: Short = 10
    const val CMD_TOUCH_MOVE: Short = 11
    const val CMD_TOUCH_UP: Short = 12
    const val CMD_TOUCH_CANCEL: Short = 13
    const val TOUCH_FLAG_FLUSH: Int = 0x0100

    fun discoverHosts(timeoutMs: Int = 1500): List<DiscoveredHost> {
        val found = LinkedHashMap<String, DiscoveredHost>()
        var sock: DatagramSocket? = null
        try {
            sock = DatagramSocket()
            sock.broadcast = true
            sock.soTimeout = timeoutMs
            val msg = "DESK2XR_DISCOVER".toByteArray(Charsets.UTF_8)
            val bcast = InetAddress.getByName("255.255.255.255")
            sock.send(DatagramPacket(msg, msg.size, bcast, DEFAULT_UDP_PORT))

            val buf = ByteArray(1024)
            val deadline = System.currentTimeMillis() + timeoutMs
            while (System.currentTimeMillis() < deadline) {
                val pkt = DatagramPacket(buf, buf.size)
                try {
                    sock.receive(pkt)
                    val ip = pkt.address.hostAddress ?: continue
                    val json = JSONObject(String(pkt.data, 0, pkt.length, Charsets.UTF_8))
                    found[ip] = DiscoveredHost(
                        hostId = json.optString("id", "").ifEmpty { "ip:$ip" },
                        ip = ip,
                        name = json.optString("name", ip),
                        port = json.optInt("port", DEFAULT_TCP_PORT),
                    )
                } catch (_: Exception) {
                    break
                }
            }
        } catch (_: Exception) {
        } finally {
            sock?.close()
        }
        return found.values.toList()
    }

    fun fetchHostInfo(ip: String, port: Int = DEFAULT_TCP_PORT, timeoutMs: Int = 600, via: String? = null): DiscoveredHost? {
        var conn: HttpURLConnection? = null
        return try {
            val url = URL("http://$ip:$port/api/info")
            conn = (url.openConnection() as HttpURLConnection).apply {
                requestMethod = "GET"
                connectTimeout = timeoutMs
                readTimeout = timeoutMs
                setRequestProperty("Connection", "close")
            }
            if (conn.responseCode !in 200..299) return null
            val text = conn.inputStream.bufferedReader(Charsets.UTF_8).readText()
            val json = JSONObject(text)
            val id = json.optString("id", "").ifEmpty { "ip:$ip" }
            val name = json.optString("name", ip).ifEmpty { ip }
            val p = json.optInt("port", port)
            val addrs = ArrayList<String>()
            addrs.add(ip)
            val arr = json.optJSONArray("addresses")
            if (arr != null) {
                for (i in 0 until arr.length()) {
                    val a = arr.optString(i, "")
                    if (a.isNotEmpty() && a !in addrs) {
                        addrs.add(a)
                    }
                }
            }
            val usbWired = json.optBoolean("usb_wired", ip == "127.0.0.1")
            val detectedVia = when {
                ip == "127.0.0.1" -> "USB有線 (ADB)"
                usbWired -> if (via != null && via.startsWith("USB")) via else "USB有線 (LAN)"
                via != null -> via
                ip.startsWith("100.") -> "Tailscale"
                else -> "LAN"
            }
            DiscoveredHost(
                hostId = id,
                ip = ip,
                name = name,
                port = p,
                addresses = addrs,
                via = detectedVia,
                isUsbWired = usbWired || ip == "127.0.0.1" || detectedVia.startsWith("USB"),
                version = json.optString("version", ""),
                updateStatus = parseHostUpdateStatus(json),
            )
        } catch (_: Exception) {
            null
        } finally {
            try { conn?.disconnect() } catch (_: Exception) {}
        }
    }

    fun parsePairingQr(raw: String): QrPairPayload? {
        val trimmed = raw.trim()
        if (!trimmed.startsWith("desk2xr://pair", ignoreCase = true)) return null
        return try {
            val uri = android.net.Uri.parse(trimmed)
            val hostId = uri.getQueryParameter("id")?.trim() ?: ""
            val name = uri.getQueryParameter("n")?.trim().orEmpty().ifEmpty { "Windows PC" }
            val port = uri.getQueryParameter("p")?.toIntOrNull() ?: DEFAULT_TCP_PORT
            val ipCsv = uri.getQueryParameter("ip") ?: ""
            val ips = ipCsv.split(',').map { it.trim() }.filter { it.isNotEmpty() }.distinct()
            val otk = (uri.getQueryParameter("k") ?: uri.getQueryParameter("otk"))?.trim() ?: ""
            val pin = uri.getQueryParameter("pin")?.trim() ?: ""
            if (otk.isEmpty() && pin.isEmpty()) return null
            val codec = uri.getQueryParameter("c")?.trim()?.takeIf { it.isNotEmpty() }
            val vdd = when (uri.getQueryParameter("vdd")) {
                "1", "true" -> true
                "0", "false" -> false
                else -> null
            }
            QrPairPayload(
                hostId = hostId,
                name = name,
                port = port,
                ips = ips,
                otk = otk,
                pin = pin,
                recommendedCodec = codec,
                vddAvailable = vdd,
            )
        } catch (_: Exception) {
            null
        }
    }

    fun pair(ip: String, port: Int, secret: String, deviceName: String, isOneTimeKey: Boolean = false): PairResult {
        val url = URL("http://$ip:$port/api/pair")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            connectTimeout = 4000
            readTimeout = 4000
            doOutput = true
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        try {
            val body = JSONObject().apply {
                if (isOneTimeKey) {
                    put("otk", secret)
                } else {
                    put("pin", secret)
                }
                put("device_name", deviceName)
            }.toString().toByteArray(Charsets.UTF_8)
            conn.outputStream.use { it.write(body) }
            val code = conn.responseCode
            val text = (if (code in 200..299) conn.inputStream else conn.errorStream)
                ?.bufferedReader(Charsets.UTF_8)?.readText() ?: ""
            if (code !in 200..299) {
                throw IllegalStateException("Pair failed ($code): $text")
            }
            val json = JSONObject(text)
            val token = json.getString("token")
            val hostId = json.optString("id", "").ifEmpty { "ip:$ip" }
            val name = json.optString("name", ip).ifEmpty { ip }
            val addrs = ArrayList<String>()
            addrs.add(ip)
            val arr = json.optJSONArray("addresses")
            if (arr != null) {
                for (i in 0 until arr.length()) {
                    val a = arr.optString(i, "")
                    if (a.isNotEmpty() && a !in addrs) {
                        addrs.add(a)
                    }
                }
            }
            val vddAvail = if (json.has("vdd_available")) json.optBoolean("vdd_available") else null
            val recCodec = json.optString("recommended_codec", "").ifEmpty { null }
            return PairResult(
                token = token,
                hostId = hostId,
                name = name,
                addresses = addrs,
                vddAvailable = vddAvail,
                recommendedCodec = recCodec,
            )
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun fetchSources(ip: String, port: Int, token: String): SourcesResult {
        val url = URL("http://$ip:$port/api/sources")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = 4000
            readTimeout = 4000
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Connection", "close")
        }
        try {
            val code = conn.responseCode
            if (code == 401) throw SecurityException("Unauthorized")
            if (code !in 200..299) throw IllegalStateException("HTTP $code")
            val text = conn.inputStream.bufferedReader(Charsets.UTF_8).readText()
            val root = JSONObject(text)

            val mons = mutableListOf<MonitorItem>()
            val mArr = root.getJSONArray("monitors")
            for (i in 0 until mArr.length()) {
                val o = mArr.getJSONObject(i)
                mons.add(
                    MonitorItem(
                        id = o.getString("id"),
                        name = o.getString("name"),
                        device = o.optString("device", ""),
                        x = o.optInt("x", 0),
                        y = o.optInt("y", 0),
                        width = o.getInt("width"),
                        height = o.getInt("height"),
                        refreshHz = o.optInt("refresh_hz", 60),
                        dpiPercent = o.optInt("dpi_percent", 100),
                        isPrimary = o.optBoolean("is_primary", false),
                        isVirtual = o.optBoolean("is_virtual", false),
                    )
                )
            }

            val wins = mutableListOf<WindowItem>()
            val wArr = root.getJSONArray("windows")
            for (i in 0 until wArr.length()) {
                val o = wArr.getJSONObject(i)
                wins.add(
                    WindowItem(
                        id = o.getString("id"),
                        title = o.getString("title"),
                        process = o.optString("process", ""),
                        width = o.getInt("width"),
                        height = o.getInt("height"),
                    )
                )
            }
            return SourcesResult(mons, wins)
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    private fun parseDisplayState(text: String): DisplayState {
        val o = JSONObject(text)
        return DisplayState(
            vddAvailable = o.optBoolean("vdd_available", false),
            arOnlyMode = o.optBoolean("ar_only_mode", false),
            virtualCount = o.optInt("virtual_count", 0),
            physicalActiveCount = o.optInt("physical_active_count", 0),
        )
    }

    fun parseHostUpdateStatus(json: JSONObject): HostUpdateStatus = HostUpdateStatus(
        version = json.optString("version", ""),
        updateAvailable = json.optBoolean("update_available", false),
        latestVersion = json.optString("latest_version", ""),
        state = json.optString("update_state", "idle"),
        progress = json.optInt("update_progress", 0),
        error = json.optString("update_error", ""),
    )

    fun pingHost(ip: String, port: Int, token: String): HostUpdateStatus {
        val url = URL("http://$ip:$port/api/ping")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = 2500
            readTimeout = 2500
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Connection", "close")
        }
        try {
            val code = conn.responseCode
            if (code == 401) throw SecurityException("Unauthorized")
            val text = conn.inputStream?.bufferedReader(Charsets.UTF_8)?.readText() ?: ""
            return try {
                if (text.isNotEmpty()) parseHostUpdateStatus(JSONObject(text)) else HostUpdateStatus()
            } catch (_: Exception) {
                HostUpdateStatus()
            }
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    private fun postHostUpdateAction(ip: String, port: Int, token: String, path: String, readTimeoutMs: Int): HostUpdateStatus {
        val url = URL("http://$ip:$port$path")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            connectTimeout = 4000
            readTimeout = readTimeoutMs
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        try {
            conn.outputStream.use { it.write("{}".toByteArray(Charsets.UTF_8)) }
            val code = conn.responseCode
            val text = (if (code in 200..299) conn.inputStream else conn.errorStream)
                ?.bufferedReader(Charsets.UTF_8)?.readText() ?: ""
            if (code == 401) throw SecurityException("Unauthorized")
            if (code !in 200..299) {
                val parsedErr = try {
                    parseHostUpdateStatus(JSONObject(text))
                } catch (_: Exception) {
                    HostUpdateStatus(state = "error", error = "HTTP $code")
                }
                if (parsedErr.error.isEmpty()) {
                    return parsedErr.copy(state = "error", error = "HTTP $code")
                }
                return parsedErr
            }
            return parseHostUpdateStatus(JSONObject(text))
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun checkHostUpdate(ip: String, port: Int, token: String): HostUpdateStatus =
        postHostUpdateAction(ip, port, token, "/api/host/update/check", 7000)

    fun applyHostUpdate(ip: String, port: Int, token: String): HostUpdateStatus =
        postHostUpdateAction(ip, port, token, "/api/host/update/apply", 5000)

    fun fetchDisplayState(ip: String, port: Int, token: String): DisplayState {
        val url = URL("http://$ip:$port/api/display/state")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = 4000
            readTimeout = 4000
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Connection", "close")
        }
        try {
            val code = conn.responseCode
            if (code == 401) throw SecurityException("Unauthorized")
            if (code !in 200..299) throw IllegalStateException("HTTP $code")
            return parseDisplayState(conn.inputStream.bufferedReader(Charsets.UTF_8).readText())
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    private fun postDisplayJson(ip: String, port: Int, token: String, path: String, bodyObj: JSONObject): DisplayState {
        val url = URL("http://$ip:$port$path")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            connectTimeout = 5000
            readTimeout = 10000
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        try {
            conn.outputStream.use { it.write(bodyObj.toString().toByteArray(Charsets.UTF_8)) }
            val code = conn.responseCode
            val text = (if (code in 200..299) conn.inputStream else conn.errorStream)
                ?.bufferedReader(Charsets.UTF_8)?.readText() ?: ""
            if (code == 401) throw SecurityException("Unauthorized")
            if (code !in 200..299) throw IllegalStateException("HTTP $code: $text")
            return parseDisplayState(text)
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun fetchMonitorThumbnail(ip: String, port: Int, token: String, id: String, maxW: Int = 256): ByteArray? {
        var conn: HttpURLConnection? = null
        return try {
            val encId = java.net.URLEncoder.encode(id, "UTF-8")
            val url = URL("http://$ip:$port/api/thumbnail?id=$encId&w=$maxW")
            conn = (url.openConnection() as HttpURLConnection).apply {
                requestMethod = "GET"
                connectTimeout = 2000
                readTimeout = 2500
                setRequestProperty("Authorization", "Bearer $token")
                setRequestProperty("Connection", "close")
            }
            if (conn.responseCode == 200) {
                conn.inputStream.use { it.readBytes() }
            } else {
                null
            }
        } catch (_: Exception) {
            null
        } finally {
            try { conn?.disconnect() } catch (_: Exception) {}
        }
    }

    fun setDisplayMode(
        ip: String,
        port: Int,
        token: String,
        arOnly: Boolean,
        virtualCount: Int,
        width: Int = 0,
        height: Int = 0,
        hz: Int = 0,
        dpi: Int = 0,
    ): DisplayState {
        val body = JSONObject().apply {
            put("ar_only", arOnly)
            put("virtual_count", virtualCount)
            if (width >= 640 && height >= 480) {
                put("width", width)
                put("height", height)
                if (hz >= 30) put("hz", hz)
                if (dpi >= 100) put("dpi", dpi)
            }
        }
        return postDisplayJson(ip, port, token, "/api/display/mode", body)
    }

    fun setVirtualCount(
        ip: String,
        port: Int,
        token: String,
        count: Int,
        width: Int = 0,
        height: Int = 0,
        hz: Int = 0,
        dpi: Int = 0,
    ): DisplayState {
        val body = JSONObject().apply {
            put("count", count)
            if (width >= 640 && height >= 480) {
                put("width", width)
                put("height", height)
                if (hz >= 30) put("hz", hz)
                if (dpi >= 100) put("dpi", dpi)
            }
        }
        return postDisplayJson(ip, port, token, "/api/display/virtual_count", body)
    }

    fun addVirtualMonitor(
        ip: String,
        port: Int,
        token: String,
        width: Int = 0,
        height: Int = 0,
        hz: Int = 0,
        dpi: Int = 0
    ): DisplayState {
        val body = JSONObject().apply {
            if (width >= 640 && height >= 480) {
                put("width", width)
                put("height", height)
                if (hz >= 30) put("hz", hz)
                if (dpi >= 100) put("dpi", dpi)
            }
        }
        return postDisplayJson(ip, port, token, "/api/display/add_virtual", body)
    }

    fun removeVirtualMonitor(ip: String, port: Int, token: String, id: String): DisplayState {
        val body = JSONObject().apply {
            put("id", id)
        }
        return postDisplayJson(ip, port, token, "/api/display/remove_virtual", body)
    }

    fun setMonitorResolution(ip: String, port: Int, token: String, id: String, width: Int, height: Int, hz: Int, dpi: Int = 0): DisplayState {
        val body = JSONObject().apply {
            put("id", id)
            put("width", width)
            put("height", height)
            put("hz", hz)
            if (dpi > 0) put("dpi", dpi)
        }
        return postDisplayJson(ip, port, token, "/api/display/resolution", body)
    }

    fun setMonitorDpi(ip: String, port: Int, token: String, id: String, dpi: Int): DisplayState {
        val body = JSONObject().apply {
            put("id", id)
            put("dpi", dpi)
        }
        return postDisplayJson(ip, port, token, "/api/display/dpi", body)
    }

    data class AdaptAspectResult(
        val appliedWidth: Int,
        val appliedHeight: Int,
        val appliedHz: Int,
        val changed: Boolean
    )

    fun adaptMonitorAspect(
        ip: String,
        port: Int,
        token: String,
        id: String,
        ratio: Float,
        anchorArea: Long
    ): AdaptAspectResult {
        val url = URL("http://$ip:$port/api/display/adapt_aspect")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            connectTimeout = 5000
            readTimeout = 8000
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        try {
            val ratioMilli = (ratio.coerceIn(0.35f, 3.0f) * 1000f).toInt()
            val areaKpix = (anchorArea.coerceIn(750_000L, 4_200_000L) / 1000L).toInt()
            val body = JSONObject().apply {
                put("id", id)
                put("ratio_milli", ratioMilli)
                put("area_kpix", areaKpix)
            }.toString().toByteArray(Charsets.UTF_8)
            conn.outputStream.use { it.write(body) }
            val code = conn.responseCode
            val text = (if (code in 200..299) conn.inputStream else conn.errorStream)
                ?.bufferedReader(Charsets.UTF_8)?.readText() ?: ""
            if (code == 401) throw SecurityException("Unauthorized")
            if (code !in 200..299) throw IllegalStateException("HTTP $code: $text")
            val json = JSONObject(text)
            return AdaptAspectResult(
                appliedWidth = json.optInt("applied_width", 0),
                appliedHeight = json.optInt("applied_height", 0),
                appliedHz = json.optInt("applied_hz", 60),
                changed = json.optBoolean("changed", false)
            )
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun setMonitorLayout(ip: String, port: Int, token: String, positions: List<MonitorPositionSpec>): DisplayState {
        val arr = JSONArray()
        for (p in positions) {
            arr.put(JSONObject().apply {
                put("id", p.id)
                put("x", p.x)
                put("y", p.y)
            })
        }
        val body = JSONObject().apply {
            put("monitors", arr)
        }
        return postDisplayJson(ip, port, token, "/api/display/layout", body)
    }

    fun fitMonitorWindows(ip: String, port: Int, token: String, id: String): FitWindowResult {
        val url = URL("http://$ip:$port/api/display/fit_window")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            connectTimeout = 5000
            readTimeout = 8000
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        try {
            val body = JSONObject().apply { put("id", id) }.toString().toByteArray(Charsets.UTF_8)
            conn.outputStream.use { it.write(body) }
            val code = conn.responseCode
            val text = (if (code in 200..299) conn.inputStream else conn.errorStream)
                ?.bufferedReader(Charsets.UTF_8)?.readText() ?: ""
            if (code == 401) throw SecurityException("Unauthorized")
            if (code !in 200..299) throw IllegalStateException("HTTP $code: $text")
            val json = JSONObject(text)
            val titles = ArrayList<String>()
            val arr = json.optJSONArray("titles")
            if (arr != null) {
                for (i in 0 until arr.length()) {
                    val t = arr.optString(i, "")
                    if (t.isNotEmpty()) titles.add(t)
                }
            }
            return FitWindowResult(
                fittedCount = json.optInt("fitted_count", 0),
                titles = titles
            )
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun fetchHostClipboard(ip: String, port: Int, token: String): String {
        val url = URL("http://$ip:$port/api/clipboard")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = 3000
            readTimeout = 3000
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Connection", "close")
        }
        try {
            val code = conn.responseCode
            if (code !in 200..299) throw IllegalStateException("HTTP $code")
            return conn.inputStream.bufferedReader(Charsets.UTF_8).readText()
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun pushHostClipboard(ip: String, port: Int, token: String, text: String, paste: Boolean, preserve: Boolean = false): Boolean {
        val url = URL("http://$ip:$port/api/clipboard?paste=${if (paste) 1 else 0}&preserve=${if (preserve) 1 else 0}")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            connectTimeout = 3000
            readTimeout = 3000
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "text/plain; charset=utf-8")
            setRequestProperty("Connection", "close")
        }
        try {
            conn.outputStream.use { it.write(text.toByteArray(Charsets.UTF_8)) }
            return conn.responseCode in 200..299
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun buildKdiPacket(cmd: Short, btnOrDelta: Short, normX: Float, normY: Float): ByteArray {
        val bb = ByteBuffer.allocate(16).order(ByteOrder.LITTLE_ENDIAN)
        bb.putInt(KDI1_MAGIC)
        bb.putShort(cmd)
        bb.putShort(btnOrDelta)
        bb.putFloat(normX)
        bb.putFloat(normY)
        return bb.array()
    }

    fun readExact(input: BufferedInputStream, dst: ByteArray, len: Int = dst.size): Boolean {
        var off = 0
        while (off < len) {
            val n = input.read(dst, off, len - off)
            if (n <= 0) return false
            off += n
        }
        return true
    }

    fun extractSpsPps(annexB: ByteArray, length: Int = annexB.size): Pair<ByteArray?, ByteArray?> {
        val len = length.coerceAtMost(annexB.size)
        val starts = ArrayList<Int>()
        var i = 0
        while (i + 3 < len) {
            if (annexB[i].toInt() == 0 && annexB[i + 1].toInt() == 0) {
                if (annexB[i + 2].toInt() == 1) {
                    starts.add(i)
                    i += 3
                    continue
                } else if (i + 3 < len && annexB[i + 2].toInt() == 0 && annexB[i + 3].toInt() == 1) {
                    starts.add(i)
                    i += 4
                    continue
                }
            }
            i++
        }
        var sps: ByteArray? = null
        var pps: ByteArray? = null
        for (idx in starts.indices) {
            val s = starts[idx]
            val scLen = if (annexB[s + 2].toInt() == 1) 3 else 4
            val e = if (idx + 1 < starts.size) starts[idx + 1] else len
            if (s + scLen >= e) continue
            val nalType = annexB[s + scLen].toInt() and 0x1F
            if (nalType == 7) {
                sps = annexB.copyOfRange(s, e)
            } else if (nalType == 8) {
                pps = annexB.copyOfRange(s, e)
            }
        }
        return sps to pps
    }

    fun extractHevcCsd0(annexB: ByteArray, length: Int = annexB.size): ByteArray? {
        val len = length.coerceAtMost(annexB.size)
        val starts = ArrayList<Int>()
        var i = 0
        while (i + 3 < len) {
            if (annexB[i].toInt() == 0 && annexB[i + 1].toInt() == 0) {
                if (annexB[i + 2].toInt() == 1) {
                    starts.add(i)
                    i += 3
                    continue
                } else if (i + 3 < len && annexB[i + 2].toInt() == 0 && annexB[i + 3].toInt() == 1) {
                    starts.add(i)
                    i += 4
                    continue
                }
            }
            i++
        }
        var vps: ByteArray? = null
        var sps: ByteArray? = null
        var pps: ByteArray? = null
        for (idx in starts.indices) {
            val s = starts[idx]
            val scLen = if (annexB[s + 2].toInt() == 1) 3 else 4
            val e = if (idx + 1 < starts.size) starts[idx + 1] else len
            if (s + scLen >= e) continue
            val nalType = (annexB[s + scLen].toInt() ushr 1) and 0x3F
            when (nalType) {
                32 -> vps = annexB.copyOfRange(s, e)
                33 -> sps = annexB.copyOfRange(s, e)
                34 -> pps = annexB.copyOfRange(s, e)
            }
        }
        if (vps == null || sps == null || pps == null) return null
        return ByteArrayOutputStream(vps.size + sps.size + pps.size).apply {
            write(vps)
            write(sps)
            write(pps)
        }.toByteArray()
    }
}

object MonitorControlPrefs {
    private const val PREF_NAME = "desk2xr_prefs"

    private fun key(type: String, id: String) = "$type:$id"

    fun isTouchEnabled(context: android.content.Context, type: String, id: String): Boolean {
        val p = context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
        val k = "touch_on_${key(type, id)}"
        if (p.contains(k)) return p.getBoolean(k, true)
        if (type == "monitor" && id.startsWith("VIRTUAL")) {
            return getDefaultVirtualPreset(context).touchEnabled
        }
        return true
    }

    fun setTouchEnabled(context: android.content.Context, type: String, id: String, enabled: Boolean) {
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit().putBoolean("touch_on_${key(type, id)}", enabled).apply()
    }

    fun isPreferTouchMode(context: android.content.Context, type: String, id: String): Boolean {
        val p = context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
        val k = "prefer_touch_${key(type, id)}"
        if (p.contains(k)) return p.getBoolean(k, true)
        if (type == "monitor" && id.startsWith("VIRTUAL")) {
            return getDefaultVirtualPreset(context).preferTouchMode
        }
        return p.getBoolean("prefer_touch_mode", true)
    }

    fun setPreferTouchMode(context: android.content.Context, type: String, id: String, preferTouch: Boolean) {
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit()
            .putBoolean("prefer_touch_${key(type, id)}", preferTouch)
            .putBoolean("prefer_touch_mode", preferTouch)
            .apply()
    }

    fun isAspectLocked(context: android.content.Context, type: String, id: String): Boolean {
        val p = context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
        val k = "aspect_lock_${key(type, id)}"
        if (p.contains(k)) return p.getBoolean(k, true)
        if (type == "monitor" && id.startsWith("VIRTUAL")) {
            return getDefaultVirtualPreset(context).aspectLocked
        }
        return true
    }

    fun setAspectLocked(context: android.content.Context, type: String, id: String, locked: Boolean) {
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit().putBoolean("aspect_lock_${key(type, id)}", locked).apply()
    }

    data class DefaultVirtualPreset(
        val width: Int,
        val height: Int,
        val hz: Int,
        val dpi: Int,
        val aspectLocked: Boolean = false,
        val touchEnabled: Boolean = true,
        val preferTouchMode: Boolean = true,
    )

    fun getDefaultVirtualPreset(context: android.content.Context): DefaultVirtualPreset {
        val p = context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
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
        context: android.content.Context,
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

    fun saveDefaultVirtualPreset(context: android.content.Context, preset: DefaultVirtualPreset) {
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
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
        context: android.content.Context,
        monitorId: String,
        actualW: Int,
        actualH: Int,
    ) {
        val preset = getDefaultVirtualPreset(context)
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit()
            .putBoolean("touch_on_${key("monitor", monitorId)}", preset.touchEnabled)
            .putBoolean("prefer_touch_${key("monitor", monitorId)}", preset.preferTouchMode)
            .putBoolean("aspect_lock_${key("monitor", monitorId)}", preset.aspectLocked)
            .putLong("pref_px_area_$monitorId", actualW.toLong() * actualH.toLong())
            .apply()
    }

    fun clearVirtualMonitorPrefs(context: android.content.Context, monitorId: String) {
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit()
            .remove("touch_on_${key("monitor", monitorId)}")
            .remove("prefer_touch_${key("monitor", monitorId)}")
            .remove("aspect_lock_${key("monitor", monitorId)}")
            .remove("pref_px_area_$monitorId")
            .apply()
    }

    fun getPreferredPixelArea(context: android.content.Context, id: String): Long {
        val p = context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
        return p.getLong("pref_px_area_$id", 0L)
    }

    fun setPreferredPixelArea(context: android.content.Context, id: String, area: Long) {
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit().putLong("pref_px_area_$id", area).apply()
    }
}
