package com.k_root.desk2xr

import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedInputStream
import java.io.ByteArrayOutputStream
import java.io.OutputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.URL
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.security.MessageDigest
import javax.crypto.Cipher
import javax.crypto.Mac
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec

data class HostUpdateStatus(
    val version: String = "",
    val updateAvailable: Boolean = false,
    val manualUpdateRequired: Boolean = false,
    val latestVersion: String = "",
    val minVddVersion: String = "",
    val state: String = "idle",
    val progress: Int = 0,
    val error: String = "",
    val setupIssue: String = "",
    val vddVersion: String = "",
    val requiredVddVersion: String = "",
    val hostArch: String = "",
    val clipSeq: Long = 0L,
    val clipKind: String = "",
    val clipHash: String = "",
    val clipFilesBytes: Long = 0L,
    val clipFilesCount: Int = 0,
)

data class HostSetupActionResult(
    val ok: Boolean,
    val error: String = "",
    val updateStatus: HostUpdateStatus = HostUpdateStatus(),
)

data class HostClipboardPayload(
    val mimeType: String,
    val bytes: ByteArray,
    val hash: String,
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
    val recommendedCodec: String? = null,
)

data class AdbPairResult(
    val ok: Boolean,
    val connected: Boolean,
    val error: String = "",
    val detail: String = "",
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
    val physicalBlackout: Boolean = false,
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
    const val KDV2_MAGIC = 0x4B445632
    const val KDI1_MAGIC = 0x4B444931
    const val KUI1_MAGIC = 0x4B554931
    const val KDE1_MAGIC = 0x4B444531
    const val KUE1_MAGIC = 0x4B554531
    const val KDE2_MAGIC = 0x4B444532
    const val KUE2_MAGIC = 0x4B554532
    const val PROTO_VER_2 = 2
    const val DIR_C2H = 0
    const val DIR_H2C = 1
    const val CHAN_INPUT = 0
    const val CHAN_FEEDBACK = 1
    const val CHAN_DECK = 2
    const val CHAN_GAMEPAD = 3
    const val CHAN_CONTROL = 4
    const val CHAN_COUNT = 5
    const val TYPE_FEEDBACK_METRICS = 1
    const val TYPE_GAMEPAD_STATE = 1
    const val TYPE_GAMEPAD_FEEDBACK = 2
    const val GAMEPAD_STATUS_OK = 0
    const val GAMEPAD_STATUS_VIGEM_MISSING = 1
    const val XUSB_DPAD_UP = 0x0001
    const val XUSB_DPAD_DOWN = 0x0002
    const val XUSB_DPAD_LEFT = 0x0004
    const val XUSB_DPAD_RIGHT = 0x0008
    const val XUSB_START = 0x0010
    const val XUSB_BACK = 0x0020
    const val XUSB_LEFT_THUMB = 0x0040
    const val XUSB_RIGHT_THUMB = 0x0080
    const val XUSB_LEFT_SHOULDER = 0x0100
    const val XUSB_RIGHT_SHOULDER = 0x0200
    const val XUSB_GUIDE = 0x0400
    const val XUSB_A = 0x1000
    const val XUSB_B = 0x2000
    const val XUSB_X = 0x4000
    const val XUSB_Y = 0x8000
    const val ABR_TIER_USB = 0
    const val ABR_TIER_LAN = 1
    const val ABR_TIER_TAILSCALE_DIRECT = 2
    const val ABR_TIER_WAN_RELAY = 3

    const val TYPE_DECK_STATE = 1
    const val TYPE_DECK_ACTION = 2
    const val MOD_CTRL = 0x01
    const val MOD_SHIFT = 0x02
    const val MOD_ALT = 0x04
    const val MOD_WIN = 0x08
    const val ACT_ESC = 1
    const val ACT_TAB = 2
    const val ACT_COPY = 3
    const val ACT_PASTE = 4
    const val ACT_CUT = 5
    const val ACT_UNDO = 6
    const val ACT_REDO = 7
    const val ACT_SELECT_ALL = 8
    const val ACT_ALT_TAB_STEP = 9
    const val ACT_ALT_TAB_DONE = 10
    const val ACT_SNIP = 11
    const val ACT_TASK_VIEW = 12
    const val ACT_ENTER = 13
    const val ACT_BACKSPACE = 14

    const val FLAG_KEYFRAME = 1
    const val FLAG_RES_CHANGED = 2
    const val FLAG_HEVC = 4
    const val FLAG_10BIT = 8
    const val FLAG_HOST_SHUTDOWN = 16
    const val FLAG_HOST_SHUTDOWN_CANCELLED = 32
    const val FLAG_AV1 = 256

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

    private fun parseHostInfoJson(text: String, ip: String, port: Int, via: String? = null): DiscoveredHost? {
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
            HostDiscovery.isTailscaleOrCgnatAddress(ip) -> "Tailscale"
            else -> "LAN"
        }
        return DiscoveredHost(
            hostId = id,
            ip = ip,
            name = name,
            port = p,
            addresses = addrs,
            via = detectedVia,
            isUsbWired = usbWired || ip == "127.0.0.1" || detectedVia.startsWith("USB"),
            version = json.optString("version", ""),
            updateStatus = parseHostUpdateStatus(json),
            recommendedCodec = json.optString("recommended_codec", "").ifEmpty { null },
        )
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
            parseHostInfoJson(text, ip, port, via)
        } catch (_: Exception) {
            null
        } finally {
            try { conn?.disconnect() } catch (_: Exception) {}
        }
    }

    suspend fun fetchHostInfoCancellable(
        ip: String,
        port: Int = DEFAULT_TCP_PORT,
        timeoutMs: Int = 600,
        via: String? = null,
    ): DiscoveredHost? = withContext(Dispatchers.IO) {
        val sock = Socket()
        val cancelHandle = currentCoroutineContext()[Job]?.invokeOnCompletion { cause ->
            if (cause != null) {
                try { sock.close() } catch (_: Exception) {}
            }
        }
        try {
            sock.connect(InetSocketAddress(ip, port), timeoutMs)
            sock.soTimeout = timeoutMs
            val out = sock.getOutputStream()
            val req = "GET /api/info HTTP/1.1\r\nHost: $ip:$port\r\nConnection: close\r\n\r\n"
            out.write(req.toByteArray(Charsets.US_ASCII))
            out.flush()

            val input = sock.getInputStream()
            val raw = ByteArrayOutputStream(1024)
            val tmp = ByteArray(1024)
            var headerEndIdx = -1
            var contentLength = -1
            while (raw.size() < 16384) {
                val n = input.read(tmp)
                if (n <= 0) break
                raw.write(tmp, 0, n)
                val bytes = raw.toByteArray()
                if (headerEndIdx < 0) {
                    for (i in 0..(bytes.size - 4)) {
                        if (bytes[i] == '\r'.code.toByte() &&
                            bytes[i + 1] == '\n'.code.toByte() &&
                            bytes[i + 2] == '\r'.code.toByte() &&
                            bytes[i + 3] == '\n'.code.toByte()
                        ) {
                            headerEndIdx = i + 4
                            val headStr = String(bytes, 0, i, Charsets.US_ASCII)
                            val clMatch = Regex("(?im)^Content-Length:\\s*(\\d+)").find(headStr)
                            contentLength = clMatch?.groupValues?.getOrNull(1)?.toIntOrNull() ?: -1
                            break
                        }
                    }
                }
                if (headerEndIdx >= 0 && contentLength >= 0 && (bytes.size - headerEndIdx) >= contentLength) {
                    break
                }
            }
            val bytes = raw.toByteArray()
            if (headerEndIdx < 0) return@withContext null
            val headerStr = String(bytes, 0, headerEndIdx - 4, Charsets.US_ASCII)
            val statusCode = headerStr.lineSequence().firstOrNull()?.trim()?.split(' ')?.getOrNull(1)?.toIntOrNull()
            if (statusCode == null || statusCode !in 200..299) return@withContext null
            val bodyLen = if (contentLength >= 0) minOf(contentLength, bytes.size - headerEndIdx) else (bytes.size - headerEndIdx)
            val bodyStr = String(bytes, headerEndIdx, bodyLen, Charsets.UTF_8)
            parseHostInfoJson(bodyStr, ip, port, via)
        } catch (ce: CancellationException) {
            throw ce
        } catch (_: Exception) {
            null
        } finally {
            cancelHandle?.dispose()
            try { sock.close() } catch (_: Exception) {}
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
            physicalBlackout = o.optBoolean("physical_blackout", false),
        )
    }

    fun parseHostUpdateStatus(json: JSONObject): HostUpdateStatus = HostUpdateStatus(
        version = json.optString("version", ""),
        updateAvailable = json.optBoolean("update_available", false),
        manualUpdateRequired = json.optBoolean("manual_update_required", false),
        latestVersion = json.optString("latest_version", ""),
        minVddVersion = json.optString("min_vdd_version", ""),
        state = json.optString("update_state", "idle"),
        progress = json.optInt("update_progress", 0),
        error = json.optString("update_error", ""),
        setupIssue = json.optString("setup_issue", ""),
        vddVersion = json.optString("vdd_version", ""),
        requiredVddVersion = json.optString("required_vdd_version", ""),
        hostArch = json.optString("host_arch", ""),
        clipSeq = json.optLong("clip_seq", 0L),
        clipKind = json.optString("clip_kind", ""),
        clipHash = json.optString("clip_hash", ""),
        clipFilesBytes = json.optLong("clip_files_bytes", 0L),
        clipFilesCount = json.optInt("clip_files_count", 0),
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

    fun pairHostWirelessAdb(
        ip: String,
        port: Int,
        token: String,
        pairPort: Int,
        code: String,
        connectPort: Int = 0,
    ): AdbPairResult {
        val url = URL("http://$ip:$port/api/adb/pair")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            connectTimeout = 5000
            readTimeout = 12000
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        try {
            val payload = JSONObject().apply {
                put("pair_port", pairPort)
                put("code", code)
                if (connectPort > 0) put("connect_port", connectPort)
            }.toString()
            conn.outputStream.use { it.write(payload.toByteArray(Charsets.UTF_8)) }
            val respCode = conn.responseCode
            val text = (if (respCode in 200..299) conn.inputStream else conn.errorStream)
                ?.bufferedReader(Charsets.UTF_8)?.readText() ?: ""
            val obj = try {
                if (text.isNotEmpty()) JSONObject(text) else JSONObject()
            } catch (_: Exception) {
                JSONObject()
            }
            return AdbPairResult(
                ok = (respCode in 200..299) && obj.optBoolean("ok", false),
                connected = obj.optBoolean("connected", false),
                error = obj.optString("error", if (respCode !in 200..299) "HTTP $respCode" else ""),
                detail = obj.optString("detail", ""),
            )
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun applyHostUpdate(ip: String, port: Int, token: String): HostUpdateStatus =
        postHostUpdateAction(ip, port, token, "/api/host/update/apply", 5000)

    fun triggerHostSetupAction(ip: String, port: Int, token: String, action: String): HostSetupActionResult {
        val url = URL("http://$ip:$port/api/host/setup/action")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            connectTimeout = 4000
            readTimeout = 8000
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        try {
            val payload = JSONObject().put("action", action).toString()
            conn.outputStream.use { it.write(payload.toByteArray(Charsets.UTF_8)) }
            val code = conn.responseCode
            val text = (if (code in 200..299) conn.inputStream else conn.errorStream)
                ?.bufferedReader(Charsets.UTF_8)?.readText() ?: ""
            if (code == 401) throw SecurityException("Unauthorized")
            val obj = try {
                if (text.isNotEmpty()) JSONObject(text) else JSONObject()
            } catch (_: Exception) {
                JSONObject()
            }
            val parsed = parseHostUpdateStatus(obj)
            val err = obj.optString("error", if (code !in 200..299 && parsed.error.isEmpty()) "HTTP $code" else parsed.error)
            val ok = (code in 200..299) && obj.optBoolean("ok", false)
            return HostSetupActionResult(ok = ok, error = err, updateStatus = parsed)
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun disconnectHostSession(ip: String, port: Int, token: String): DisplayState? {
        val url = URL("http://$ip:$port/api/session/disconnect")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            connectTimeout = 3000
            readTimeout = 3500
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        val code: Int
        val text: String
        try {
            conn.outputStream.use { it.write("{}".toByteArray(Charsets.UTF_8)) }
            code = conn.responseCode
            text = (if (code in 200..299) conn.inputStream else conn.errorStream)
                ?.bufferedReader(Charsets.UTF_8)?.readText() ?: ""
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
        if (code == 401) throw SecurityException("Unauthorized")
        if (code in 200..299) {
            return try {
                parseDisplayState(text)
            } catch (_: Exception) {
                null
            }
        }
        if (code == 404) {
            // Backward compatibility with v0.3.6 hosts without /api/session/disconnect
            return try {
                val st = setDisplayMode(ip, port, token, arOnly = false, virtualCount = 1)
                if (st.physicalActiveCount > 0 && st.virtualCount > 0) {
                    try {
                        setVirtualCount(ip, port, token, 0)
                    } catch (_: Exception) {
                        st
                    }
                } else {
                    st
                }
            } catch (_: Exception) {
                null
            }
        }
        return null
    }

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

    fun setPhysicalBlackout(ip: String, port: Int, token: String, enabled: Boolean): DisplayState {
        val body = JSONObject().apply { put("enabled", enabled) }
        return postDisplayJson(ip, port, token, "/api/display/blackout", body)
    }

    fun downloadHostClipboardFilesToFile(
        ip: String,
        port: Int,
        token: String,
        destFile: java.io.File,
        maxBytes: Long,
        paceBytesPerSec: Long = 0L,
    ): String? {
        val url = URL("http://$ip:$port/api/clipboard/files")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = 4000
            readTimeout = 20000
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Connection", "close")
        }
        try {
            val code = conn.responseCode
            if (code !in 200..299) return null
            val contentLen = conn.contentLengthLong
            if (contentLen <= 0L || contentLen > maxBytes) return null
            val hash = conn.getHeaderField("X-Desk2XR-Clip-Hash")?.trim() ?: ""
            var total = 0L
            val windowStartNs = System.nanoTime()
            conn.inputStream.use { ins ->
                java.io.FileOutputStream(destFile).use { fos ->
                    val buf = ByteArray(65536)
                    while (true) {
                        val n = ins.read(buf)
                        if (n <= 0) break
                        total += n.toLong()
                        if (total > maxBytes) return null
                        fos.write(buf, 0, n)
                        if (paceBytesPerSec > 0L) {
                            val expectedMs = (total * 1000L) / paceBytesPerSec
                            val elapsedMs = (System.nanoTime() - windowStartNs) / 1_000_000L
                            if (expectedMs > elapsedMs + 4L) {
                                try { Thread.sleep((expectedMs - elapsedMs).coerceAtMost(200L)) } catch (_: InterruptedException) {}
                            }
                        }
                    }
                    fos.flush()
                }
            }
            return if (total > 0L) hash else null
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun uploadHostClipboardFilesFromFile(
        ip: String,
        port: Int,
        token: String,
        srcFile: java.io.File,
        paste: Boolean = false,
        paceBytesPerSec: Long = 0L,
    ): Boolean {
        val len = srcFile.length()
        if (len <= 0L) return false
        val url = URL("http://$ip:$port/api/clipboard/files?paste=${if (paste) 1 else 0}")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            connectTimeout = 4000
            readTimeout = 25000
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/x-desk2xr-files")
            setRequestProperty("Connection", "close")
        }
        try {
            conn.setFixedLengthStreamingMode(len)
            var total = 0L
            val windowStartNs = System.nanoTime()
            conn.outputStream.use { os ->
                java.io.FileInputStream(srcFile).use { fis ->
                    val buf = ByteArray(65536)
                    while (true) {
                        val n = fis.read(buf)
                        if (n <= 0) break
                        os.write(buf, 0, n)
                        total += n.toLong()
                        if (paceBytesPerSec > 0L) {
                            val expectedMs = (total * 1000L) / paceBytesPerSec
                            val elapsedMs = (System.nanoTime() - windowStartNs) / 1_000_000L
                            if (expectedMs > elapsedMs + 4L) {
                                try { Thread.sleep((expectedMs - elapsedMs).coerceAtMost(200L)) } catch (_: InterruptedException) {}
                            }
                        }
                    }
                    os.flush()
                }
            }
            return conn.responseCode in 200..299
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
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
            val ratioMilli = (ratio.coerceIn(0.35f, 3.65f) * 1000f).toInt()
            val areaKpix = (anchorArea.coerceIn(750_000L, 4_800_000L) / 1000L).toInt()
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
        return pushHostClipboardPayload(
            ip = ip,
            port = port,
            token = token,
            mimeType = "text/plain; charset=utf-8",
            bytes = text.toByteArray(Charsets.UTF_8),
            paste = paste,
            preserve = preserve,
        )
    }

    fun fetchHostClipboardPayload(
        ip: String,
        port: Int,
        token: String,
        maxBytes: Int = 10 * 1024 * 1024,
    ): HostClipboardPayload? {
        val url = URL("http://$ip:$port/api/clipboard?accept=any")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = 3000
            readTimeout = 8000
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Connection", "close")
        }
        try {
            val code = conn.responseCode
            if (code !in 200..299) return null
            val contentLen = conn.contentLengthLong
            if (contentLen > maxBytes.toLong()) return null
            val mime = conn.getHeaderField("Content-Type")?.trim()?.ifEmpty { "text/plain; charset=utf-8" }
                ?: "text/plain; charset=utf-8"
            val hash = conn.getHeaderField("X-Desk2XR-Clip-Hash")?.trim() ?: ""
            val bytes = conn.inputStream.use { ins ->
                val bos = ByteArrayOutputStream()
                val buf = ByteArray(16384)
                var total = 0
                while (true) {
                    val n = ins.read(buf)
                    if (n <= 0) break
                    total += n
                    if (total > maxBytes) return null
                    bos.write(buf, 0, n)
                }
                bos.toByteArray()
            }
            return HostClipboardPayload(mimeType = mime, bytes = bytes, hash = hash)
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun pushHostClipboardPayload(
        ip: String,
        port: Int,
        token: String,
        mimeType: String,
        bytes: ByteArray,
        paste: Boolean,
        preserve: Boolean = false,
    ): Boolean {
        val url = URL("http://$ip:$port/api/clipboard?paste=${if (paste) 1 else 0}&preserve=${if (preserve) 1 else 0}")
        val conn = (url.openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            connectTimeout = 3000
            readTimeout = 8000
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", mimeType)
            setRequestProperty("Connection", "close")
        }
        try {
            conn.setFixedLengthStreamingMode(bytes.size)
            conn.outputStream.use { it.write(bytes) }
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

    fun buildKuiPacket(sessionKey: Long, seq: Int, kdi16: ByteArray, dst32: ByteArray? = null): ByteArray {
        val out = if (dst32 != null && dst32.size >= 32) dst32 else ByteArray(32)
        val bb = ByteBuffer.wrap(out).order(ByteOrder.LITTLE_ENDIAN)
        bb.putInt(KUI1_MAGIC)
        bb.putLong(sessionKey)
        bb.putInt(seq)
        bb.put(kdi16, 0, 16)
        return out
    }

    fun deriveInputAesKey(authToken: String, nonceHex: String): SecretKeySpec? {
        if (authToken.isEmpty() || nonceHex.isEmpty()) return null
        val material = "Desk2XR-Input-AES256GCM-v1|$authToken|$nonceHex".toByteArray(Charsets.UTF_8)
        val keyBytes = MessageDigest.getInstance("SHA-256").digest(material)
        return SecretKeySpec(keyBytes, "AES")
    }

    fun buildKdePacket(
        key: SecretKeySpec,
        seq: Long,
        kdi16: ByteArray,
        dst40: ByteArray? = null,
    ): ByteArray {
        val out = if (dst40 != null && dst40.size >= 40) dst40 else ByteArray(40)
        val iv = ByteArray(12)
        iv[0] = 'T'.code.toByte()
        iv[1] = 'C'.code.toByte()
        iv[2] = 'P'.code.toByte()
        iv[3] = '1'.code.toByte()
        ByteBuffer.wrap(iv, 4, 8).order(ByteOrder.LITTLE_ENDIAN).putLong(seq)

        val aad = ByteArray(12)
        ByteBuffer.wrap(aad).order(ByteOrder.LITTLE_ENDIAN).apply {
            putInt(KDE1_MAGIC)
            putLong(seq)
        }

        val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        cipher.init(Cipher.ENCRYPT_MODE, key, GCMParameterSpec(128, iv))
        cipher.updateAAD(aad)
        val encAndTag = cipher.doFinal(kdi16, 4, 12) // 12B ciphertext + 16B tag

        System.arraycopy(aad, 0, out, 0, 12)
        System.arraycopy(encAndTag, 0, out, 12, 28)
        return out
    }

    fun buildKuePacket(
        key: SecretKeySpec,
        sessionKey: Long,
        seq: Int,
        kdi16: ByteArray,
        dst44: ByteArray? = null,
    ): ByteArray {
        val out = if (dst44 != null && dst44.size >= 44) dst44 else ByteArray(44)
        val iv = ByteArray(12)
        iv[0] = 'U'.code.toByte()
        iv[1] = 'D'.code.toByte()
        iv[2] = 'P'.code.toByte()
        iv[3] = '1'.code.toByte()
        ByteBuffer.wrap(iv, 4, 8).order(ByteOrder.LITTLE_ENDIAN).apply {
            putInt((sessionKey and 0xFFFFFFFFL).toInt())
            putInt(seq)
        }

        val aad = ByteArray(16)
        ByteBuffer.wrap(aad).order(ByteOrder.LITTLE_ENDIAN).apply {
            putInt(KUE1_MAGIC)
            putLong(sessionKey)
            putInt(seq)
        }

        val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        cipher.init(Cipher.ENCRYPT_MODE, key, GCMParameterSpec(128, iv))
        cipher.updateAAD(aad)
        val encAndTag = cipher.doFinal(kdi16, 4, 12)

        System.arraycopy(aad, 0, out, 0, 16)
        System.arraycopy(encAndTag, 0, out, 16, 28)
        return out
    }

    private fun hmacSha256(key: ByteArray, data: ByteArray): ByteArray {
        val mac = Mac.getInstance("HmacSHA256")
        mac.init(SecretKeySpec(key, "HmacSHA256"))
        return mac.doFinal(data)
    }

    fun deriveV2ChannelAesKey(
        authToken: String,
        nonceHex: String,
        dir: Int,
        chan: Int,
    ): SecretKeySpec? {
        if (authToken.isEmpty() || nonceHex.isEmpty()) return null
        val salt = "Desk2XR-v2-Salt|$nonceHex".toByteArray(Charsets.UTF_8)
        val prk = hmacSha256(salt, authToken.toByteArray(Charsets.UTF_8))
        val infoPrefix = "d2x/v2|$dir|$chan".toByteArray(Charsets.UTF_8)
        val info = ByteArray(infoPrefix.size + 1)
        System.arraycopy(infoPrefix, 0, info, 0, infoPrefix.size)
        info[infoPrefix.size] = 1
        val okm = hmacSha256(prk, info)
        prk.fill(0)
        return SecretKeySpec(okm, "AES")
    }

    fun deriveV2SessionChannelKeys(
        authToken: String,
        nonceHex: String,
        dir: Int = DIR_C2H,
    ): Array<SecretKeySpec?> {
        return Array(CHAN_COUNT) { ch ->
            deriveV2ChannelAesKey(authToken, nonceHex, dir, ch)
        }
    }

    fun buildKde2Packet(
        key: SecretKeySpec,
        dir: Int,
        chan: Int,
        type: Int,
        flags: Int,
        seq: Long,
        plain: ByteArray,
    ): ByteArray {
        val hdr = ByteArray(20)
        ByteBuffer.wrap(hdr).order(ByteOrder.LITTLE_ENDIAN).apply {
            putInt(KDE2_MAGIC)
            put(PROTO_VER_2.toByte())
            put(chan.toByte())
            putShort(type.toShort())
            putShort(plain.size.toShort())
            putShort(flags.toShort())
            putLong(seq)
        }
        val iv = ByteArray(12)
        iv[0] = 'K'.code.toByte()
        iv[1] = '2'.code.toByte()
        iv[2] = dir.toByte()
        iv[3] = chan.toByte()
        ByteBuffer.wrap(iv, 4, 8).order(ByteOrder.LITTLE_ENDIAN).putLong(seq)

        val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        cipher.init(Cipher.ENCRYPT_MODE, key, GCMParameterSpec(128, iv))
        cipher.updateAAD(hdr)
        val encAndTag = cipher.doFinal(plain)

        val out = ByteArray(20 + encAndTag.size)
        System.arraycopy(hdr, 0, out, 0, 20)
        System.arraycopy(encAndTag, 0, out, 20, encAndTag.size)
        return out
    }

    fun buildKue2Packet(
        key: SecretKeySpec,
        sessionKey: Long,
        dir: Int,
        chan: Int,
        type: Int,
        flags: Int,
        seq: Int,
        plain: ByteArray,
    ): ByteArray {
        val hdr = ByteArray(24)
        ByteBuffer.wrap(hdr).order(ByteOrder.LITTLE_ENDIAN).apply {
            putInt(KUE2_MAGIC)
            putLong(sessionKey)
            put(PROTO_VER_2.toByte())
            put(chan.toByte())
            putShort(type.toShort())
            putShort(plain.size.toShort())
            putShort(flags.toShort())
            putInt(seq)
        }
        val iv = ByteArray(12)
        iv[0] = 'U'.code.toByte()
        iv[1] = '2'.code.toByte()
        iv[2] = dir.toByte()
        iv[3] = chan.toByte()
        ByteBuffer.wrap(iv, 4, 8).order(ByteOrder.LITTLE_ENDIAN).apply {
            putInt((sessionKey and 0xFFFFFFFFL).toInt())
            putInt(seq)
        }

        val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        cipher.init(Cipher.ENCRYPT_MODE, key, GCMParameterSpec(128, iv))
        cipher.updateAAD(hdr)
        val encAndTag = cipher.doFinal(plain)

        val out = ByteArray(24 + encAndTag.size)
        System.arraycopy(hdr, 0, out, 0, 24)
        System.arraycopy(encAndTag, 0, out, 24, encAndTag.size)
        return out
    }

    fun buildFeedbackPayload(
        highestFrameId: Int,
        rxBytesDelta: Int,
        rxFramesDelta: Int,
        decodeAvgUsDiv10: Int,
        owdSlopeUsPerS: Int,
        decodeQueueDepth: Int,
        clientFlags: Int,
        intervalMs: Int,
    ): ByteArray {
        val buf = ByteArray(24)
        ByteBuffer.wrap(buf).order(ByteOrder.LITTLE_ENDIAN).apply {
            putInt(highestFrameId)
            putInt(rxBytesDelta)
            putShort(rxFramesDelta.coerceIn(0, 65535).toShort())
            putShort(decodeAvgUsDiv10.coerceIn(0, 65535).toShort())
            putInt(owdSlopeUsPerS)
            putShort(decodeQueueDepth.coerceIn(0, 65535).toShort())
            putShort(clientFlags.coerceIn(0, 65535).toShort())
            putInt(intervalMs)
        }
        return buf
    }

    fun buildDeckPayload(
        latchedMods: Int,
        lockedMods: Int,
        actionId: Int = 0,
        param1: Int = 0,
        flags: Int = 0,
    ): ByteArray {
        val buf = ByteArray(8)
        ByteBuffer.wrap(buf).order(ByteOrder.LITTLE_ENDIAN).apply {
            put((latchedMods and 0x0F).toByte())
            put((lockedMods and latchedMods and 0x0F).toByte())
            put((actionId and 0xFF).toByte())
            put(0)
            putShort(param1.toShort())
            putShort(flags.toShort())
        }
        return buf
    }

    fun buildGamepadPayload(
        slot: Int,
        active: Boolean,
        buttons: Int,
        lt: Int,
        rt: Int,
        lx: Int,
        ly: Int,
        rx: Int,
        ry: Int,
    ): ByteArray {
        val buf = ByteArray(16)
        ByteBuffer.wrap(buf).order(ByteOrder.LITTLE_ENDIAN).apply {
            put((slot and 0x03).toByte())
            put(if (active) 1.toByte() else 0.toByte())
            putShort((buttons and 0xFFFF).toShort())
            put(lt.coerceIn(0, 255).toByte())
            put(rt.coerceIn(0, 255).toByte())
            putShort(lx.coerceIn(-32768, 32767).toShort())
            putShort(ly.coerceIn(-32768, 32767).toShort())
            putShort(rx.coerceIn(-32768, 32767).toShort())
            putShort(ry.coerceIn(-32768, 32767).toShort())
            putShort(0)
        }
        return buf
    }

    fun decryptKde2Packet(
        key: SecretKeySpec,
        dir: Int,
        expectedChan: Int,
        hdrAfterMagic16: ByteArray,
        seq: Long,
        ctAndTag: ByteArray,
    ): ByteArray? {
        if (hdrAfterMagic16.size != 16 || ctAndTag.size < 16 || seq <= 0L) return null
        val hdr20 = ByteArray(20)
        ByteBuffer.wrap(hdr20, 0, 4).order(ByteOrder.LITTLE_ENDIAN).putInt(KDE2_MAGIC)
        System.arraycopy(hdrAfterMagic16, 0, hdr20, 4, 16)

        val iv = ByteArray(12)
        iv[0] = 'K'.code.toByte()
        iv[1] = '2'.code.toByte()
        iv[2] = dir.toByte()
        iv[3] = expectedChan.toByte()
        ByteBuffer.wrap(iv, 4, 8).order(ByteOrder.LITTLE_ENDIAN).putLong(seq)

        return try {
            val cipher = Cipher.getInstance("AES/GCM/NoPadding")
            cipher.init(Cipher.DECRYPT_MODE, key, GCMParameterSpec(128, iv))
            cipher.updateAAD(hdr20)
            cipher.doFinal(ctAndTag)
        } catch (_: Exception) {
            null
        }
    }

    fun peekKdiCmd(pkt: ByteArray): Short {
        if (pkt.size < 6) return 0
        return ((pkt[4].toInt() and 0xFF) or ((pkt[5].toInt() and 0xFF) shl 8)).toShort()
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

    fun parseSemverTriple(raw: String): IntArray? {
        val cleaned = raw.trim().removePrefix("v").removePrefix("V").substringBefore('-')
        val parts = cleaned.split('.')
        if (parts.size < 2) return null
        val major = parts.getOrNull(0)?.toIntOrNull() ?: return null
        val minor = parts.getOrNull(1)?.toIntOrNull() ?: return null
        val patch = parts.getOrNull(2)?.toIntOrNull() ?: 0
        return intArrayOf(major, minor, patch)
    }

    fun isNewerSemver(currentVer: String, candidateVer: String): Boolean {
        val cur = parseSemverTriple(currentVer) ?: return false
        val cand = parseSemverTriple(candidateVer) ?: return false
        for (i in 0..2) {
            if (cand[i] != cur[i]) return cand[i] > cur[i]
        }
        return false
    }
}

object MonitorControlPrefs {
    private const val PREF_NAME = "desk2xr_prefs"

    private fun key(type: String, id: String) = "$type:$id"

    private fun scopedKey(hostKey: String, type: String, id: String) =
        if (hostKey.isNotEmpty()) "$hostKey|$type:$id" else "$type:$id"

    private fun scopedAreaKey(hostKey: String, id: String) =
        if (hostKey.isNotEmpty()) "pref_px_area_${hostKey}|$id" else "pref_px_area_$id"

    fun isTouchEnabled(context: android.content.Context, type: String, id: String, hostKey: String = ""): Boolean {
        val p = context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
        val sk = "touch_on_${scopedKey(hostKey, type, id)}"
        if (p.contains(sk)) return p.getBoolean(sk, true)
        if (hostKey.isNotEmpty()) {
            val legacyK = "touch_on_${key(type, id)}"
            if (p.contains(legacyK)) return p.getBoolean(legacyK, true)
        }
        if (type == "monitor" && id.startsWith("VIRTUAL")) {
            return getDefaultVirtualPreset(context).touchEnabled
        }
        return true
    }

    fun setTouchEnabled(context: android.content.Context, type: String, id: String, enabled: Boolean, hostKey: String = "") {
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit().putBoolean("touch_on_${scopedKey(hostKey, type, id)}", enabled).apply()
    }

    fun isPreferTouchMode(context: android.content.Context, type: String, id: String, hostKey: String = ""): Boolean {
        val p = context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
        val sk = "prefer_touch_${scopedKey(hostKey, type, id)}"
        if (p.contains(sk)) return p.getBoolean(sk, true)
        if (hostKey.isNotEmpty()) {
            val legacyK = "prefer_touch_${key(type, id)}"
            if (p.contains(legacyK)) return p.getBoolean(legacyK, true)
        }
        if (type == "monitor" && id.startsWith("VIRTUAL")) {
            return getDefaultVirtualPreset(context).preferTouchMode
        }
        return p.getBoolean("prefer_touch_mode", true)
    }

    fun setPreferTouchMode(context: android.content.Context, type: String, id: String, preferTouch: Boolean, hostKey: String = "") {
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit()
            .putBoolean("prefer_touch_${scopedKey(hostKey, type, id)}", preferTouch)
            .putBoolean("prefer_touch_mode", preferTouch)
            .apply()
    }

    fun isAspectLocked(context: android.content.Context, type: String, id: String, hostKey: String = ""): Boolean {
        val p = context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
        val sk = "aspect_lock_${scopedKey(hostKey, type, id)}"
        if (p.contains(sk)) return p.getBoolean(sk, true)
        if (hostKey.isNotEmpty()) {
            val legacyK = "aspect_lock_${key(type, id)}"
            if (p.contains(legacyK)) return p.getBoolean(legacyK, true)
        }
        if (type == "monitor" && id.startsWith("VIRTUAL")) {
            return getDefaultVirtualPreset(context).aspectLocked
        }
        return true
    }

    fun setAspectLocked(context: android.content.Context, type: String, id: String, locked: Boolean, hostKey: String = "") {
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit().putBoolean("aspect_lock_${scopedKey(hostKey, type, id)}", locked).apply()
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
        hostKey: String = "",
    ) {
        val preset = getDefaultVirtualPreset(context)
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit()
            .putBoolean("touch_on_${scopedKey(hostKey, "monitor", monitorId)}", preset.touchEnabled)
            .putBoolean("prefer_touch_${scopedKey(hostKey, "monitor", monitorId)}", preset.preferTouchMode)
            .putBoolean("aspect_lock_${scopedKey(hostKey, "monitor", monitorId)}", preset.aspectLocked)
            .putLong(scopedAreaKey(hostKey, monitorId), actualW.toLong() * actualH.toLong())
            .apply()
    }

    fun clearVirtualMonitorPrefs(context: android.content.Context, monitorId: String, hostKey: String = "") {
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit()
            .remove("touch_on_${scopedKey(hostKey, "monitor", monitorId)}")
            .remove("prefer_touch_${scopedKey(hostKey, "monitor", monitorId)}")
            .remove("aspect_lock_${scopedKey(hostKey, "monitor", monitorId)}")
            .remove(scopedAreaKey(hostKey, monitorId))
            .apply()
    }

    fun getPreferredPixelArea(context: android.content.Context, id: String, hostKey: String = ""): Long {
        val p = context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
        val sk = scopedAreaKey(hostKey, id)
        if (p.contains(sk)) return p.getLong(sk, 0L)
        if (hostKey.isNotEmpty()) {
            return p.getLong("pref_px_area_$id", 0L)
        }
        return 0L
    }

    fun setPreferredPixelArea(context: android.content.Context, id: String, area: Long, hostKey: String = "") {
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit().putLong(scopedAreaKey(hostKey, id), area).apply()
    }

    fun isQuickDeckEnabled(context: android.content.Context, type: String, id: String, hostKey: String = ""): Boolean {
        val p = context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
        val sk = "quick_deck_${scopedKey(hostKey, type, id)}"
        if (p.contains(sk)) return p.getBoolean(sk, false)
        if (hostKey.isNotEmpty()) {
            val legacyK = "quick_deck_${key(type, id)}"
            if (p.contains(legacyK)) return p.getBoolean(legacyK, false)
        }
        return false
    }

    fun setQuickDeckEnabled(context: android.content.Context, type: String, id: String, enabled: Boolean, hostKey: String = "") {
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit().putBoolean("quick_deck_${scopedKey(hostKey, type, id)}", enabled).apply()
    }
}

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
    private const val PREF_NAME = "desk2xr_prefs"
    private const val KEY_PROFILES = "host_display_profiles_v1"
    private const val KEY_NAMED_PRESETS = "host_named_display_profiles_v1"
    private const val KEY_GLOBAL_AR_PRESETS = "global_ar_layout_presets_v1"

    private fun kbSharePrefKey(hostKey: String): String = "kb_share_on_$hostKey"

    fun isSavedKbShareEnabled(context: android.content.Context, hostKey: String): Boolean {
        if (hostKey.isEmpty()) return false
        val p = context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
        val pk = kbSharePrefKey(hostKey)
        if (p.contains(pk)) return p.getBoolean(pk, false)
        return readRoot(context).optJSONObject(hostKey)?.optBoolean("kb_mouse_share", false) ?: false
    }

    @Synchronized
    fun setSavedKbShareEnabled(context: android.content.Context, hostKey: String, enabled: Boolean) {
        if (hostKey.isEmpty()) return
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit().putBoolean(kbSharePrefKey(hostKey), enabled).apply()
        val root = readRoot(context)
        val o = root.optJSONObject(hostKey)
        if (o != null) {
            o.put("kb_mouse_share", enabled)
            writeRoot(context, root)
        }
    }

    fun isAutoRestoreEnabled(context: android.content.Context, hostKey: String): Boolean {
        if (hostKey.isEmpty()) return false
        return context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .getBoolean("auto_restore_host_$hostKey", true)
    }

    fun setAutoRestoreEnabled(context: android.content.Context, hostKey: String, enabled: Boolean) {
        if (hostKey.isEmpty()) return
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit().putBoolean("auto_restore_host_$hostKey", enabled).apply()
    }

    private fun readRoot(context: android.content.Context): JSONObject {
        val raw = context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .getString(KEY_PROFILES, null) ?: return JSONObject()
        return try {
            JSONObject(raw)
        } catch (_: Exception) {
            JSONObject()
        }
    }

    private fun writeRoot(context: android.content.Context, root: JSONObject) {
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit().putString(KEY_PROFILES, root.toString()).apply()
    }

    fun load(context: android.content.Context, hostKey: String): HostDisplayProfile? {
        if (hostKey.isEmpty()) return null
        val o = readRoot(context).optJSONObject(hostKey) ?: return null
        val vArr = o.optJSONArray("virtual_monitors")
        val vList = ArrayList<SavedVirtualMonitorSpec>()
        if (vArr != null) {
            for (i in 0 until vArr.length()) {
                val vo = vArr.optJSONObject(i) ?: continue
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
        val lArr = o.optJSONArray("layout_positions")
        val lList = ArrayList<MonitorPositionSpec>()
        if (lArr != null) {
            for (i in 0 until lArr.length()) {
                val lo = lArr.optJSONObject(i) ?: continue
                val id = lo.optString("id", "")
                if (id.isNotEmpty()) {
                    lList.add(MonitorPositionSpec(id, lo.optInt("x", 0), lo.optInt("y", 0)))
                }
            }
        }
        val p = context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
        val pk = kbSharePrefKey(hostKey)
        val kbShare: Boolean? = when {
            o.has("kb_mouse_share") -> o.optBoolean("kb_mouse_share", false)
            p.contains(pk) -> p.getBoolean(pk, false)
            else -> null
        }
        return HostDisplayProfile(
            hostKey = hostKey,
            arOnlyMode = o.optBoolean("ar_only", false),
            virtualMonitors = vList.sortedBy { it.id },
            layoutPositions = lList,
            updatedAtMs = o.optLong("updated_at_ms", 0L),
            kbMouseShare = kbShare,
        )
    }

    fun clear(context: android.content.Context, hostKey: String) {
        if (hostKey.isEmpty()) return
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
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
        context: android.content.Context,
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
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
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
        context: android.content.Context,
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
            if (kotlin.math.abs(sdx - ldx) > 8 || kotlin.math.abs(sdy - ldy) > 8) {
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
        context: android.content.Context,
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
            MonitorControlPrefs.setPreferTouchMode(context, "monitor", sp.id, sp.preferTouchMode, profile.hostKey)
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
                MonitorControlPrefs.setPreferTouchMode(context, "monitor", lv.id, sp.preferTouchMode, profile.hostKey)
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

    private fun writeGlobalPresets(context: android.content.Context, list: List<ArLayoutPreset>) {
        val arr = JSONArray()
        for (item in list) {
            val obj = serializeProfile(item.toHostProfile(""))
            obj.put("preset_id", item.presetId)
            arr.put(obj)
        }
        context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
            .edit().putString(KEY_GLOBAL_AR_PRESETS, arr.toString()).apply()
    }

    @Synchronized
    fun listGlobalArPresets(context: android.content.Context): List<ArLayoutPreset> {
        val prefs = context.getSharedPreferences(PREF_NAME, android.content.Context.MODE_PRIVATE)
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
        context: android.content.Context,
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
        val pid = matchedPid ?: "ar_${now}_${java.util.UUID.randomUUID().toString().take(6)}"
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
    fun deleteGlobalArPreset(context: android.content.Context, presetId: String) {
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
