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
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.URL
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
    val arOnlyMode: Boolean? = null,
    val physicalBlackout: Boolean? = null,
    val secureDesktopActive: Boolean? = null,
    val windowsEpoch: Long? = null,
    val notifSeq: Long = 0L,
    val hostName: String = "",
)

class HostNotificationItem(
    val seq: Long,
    val id: Long,
    val app: String,
    val title: String,
    val body: String,
    val tag: String,
    val group: String,
    val tsMs: Long,
)

class HostNotificationsPollResult(
    val hostName: String,
    val latestSeq: Long,
    val items: List<HostNotificationItem>,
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
    val minimized: Boolean = false,
    val resizable: Boolean = true,
)

data class WindowResizeResult(
    val appliedWidth: Int,
    val appliedHeight: Int,
    val changed: Boolean,
    val resizable: Boolean,
)

data class ShellTaskbarItem(
    val kind: String,       // "start" | "search" | "app"
    val appId: String,
    val name: String,
    val cx: Int,
    val cy: Int,
    val running: Boolean,
    val windowIds: List<String> = emptyList(),
    val pinned: Boolean = false,
)

data class ShellTaskbarInfo(
    val available: Boolean,
    val monitorId: String,
    val width: Int,
    val height: Int,
    val trayLeft: Int,
    val trayTop: Int,
    val trayRight: Int,
    val trayBottom: Int,
    val flyoutOpen: Boolean,
    val systrayLeft: Int = trayLeft,
    val systrayTop: Int = trayTop,
    val systrayRight: Int = trayRight,
    val systrayBottom: Int = trayBottom,
    val flyoutLeft: Int = 0,
    val flyoutTop: Int = 0,
    val flyoutRight: Int = 0,
    val flyoutBottom: Int = 0,
    val items: List<ShellTaskbarItem> = emptyList(),
    val dockStreamAvailable: Boolean = true,
)

data class TaskbarJumpListItem(
    val title: String,
    val token: String,
)

data class TaskbarJumpListSection(
    val kind: String, // "pinned" | "recent" | "custom" | "tasks"
    val title: String,
    val items: List<TaskbarJumpListItem>,
)

data class ShellTaskbarMenuResult(
    val ok: Boolean,
    val appId: String,
    val appName: String,
    val pinned: Boolean,
    val canPin: Boolean,
    val windowIds: List<String>,
    val sections: List<TaskbarJumpListSection>,
)

data class SourcesResult(
    val monitors: List<MonitorItem>,
    val windows: List<WindowItem>,
    val foregroundWindowId: String = "",
    val shellTaskbar: ShellTaskbarInfo? = null,
    val secureDesktopActive: Boolean = false,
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
    const val FB_FLAG_DECODER_BACKLOG = 0x0002
    const val FB_FLAG_IDLE_KEEPALIVE_ACK = 0x0004
    const val TYPE_GAMEPAD_STATE = 1
    const val TYPE_GAMEPAD_FEEDBACK = 2
    const val TYPE_CTRL_SET_WIN_H_HOOK = 1
    const val TYPE_CTRL_OPEN_AURA_VOICE = 2
    const val TYPE_CTRL_SHELL_VIEWPORT = 3
    const val TYPE_CTRL_SECURE_DESKTOP = 4
    const val TYPE_CTRL_WINDOWS_EPOCH = 5
    const val TYPE_CTRL_IDLE_KEEPALIVE = 6
    const val TYPE_CTRL_STREAM_FPS_CAP = 7
    const val TYPE_CTRL_HOST_NOTIFICATION = 8
    const val TYPE_CTRL_STEREO_HINT = 9
    const val TYPE_CTRL_VR_SESSION_CONFIG = 16
    const val TYPE_CTRL_VR_HMD_HAND_POSE = 17
    const val TYPE_CTRL_VR_INPUT_STATE = 18
    const val TYPE_CTRL_VR_FRAME_POSE_TAG = 19
    const val STEREO_3D_NONE = 0
    const val STEREO_3D_HALF_SBS = 1
    const val STEREO_3D_FULL_SBS = 2
    const val STEREO_3D_HALF_TB = 3
    const val STEREO_3D_FULL_TB = 4
    const val STEREO_HINT_FLAG_TITLE = 1
    const val STEREO_HINT_FLAG_FULL_ASPECT = 2
    const val KDVR_MAGIC = 0x4B445652
    const val KDVR_FLAG_KEYFRAME = 0x0001
    const val KDVR_FLAG_RES_CHANGED = 0x0002
    const val KDVR_FLAG_IDLE_KEEPALIVE = 0x0004
    const val KDVR_FLAG_TEST_PATTERN = 0x0008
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
    const val ACT_VOICE_TYPING = 15
    const val ACT_LOCK_PC = 16

    const val FLAG_KEYFRAME = 1
    const val FLAG_RES_CHANGED = 2
    const val FLAG_IDLE_KEEPALIVE = 0x0004
    const val FLAG_HEVC = 4
    const val FLAG_10BIT = 8
    const val FLAG_HOST_SHUTDOWN = 16
    const val FLAG_HOST_SHUTDOWN_CANCELLED = 32
    const val FLAG_AV1 = 256
    const val FLAG_CURSOR_LOCKED = 512
    const val FLAG_SECURE_DESKTOP_BLOCKED = 0x1000
    const val FLAG_SHELL_FLYOUT_OPEN = 0x2000
    const val FLAG_SECURE_DESKTOP_ACTIVE = 0x4000
    const val FLAG_EPHEMERAL_STREAM_CLOSE = 0x8000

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
    const val CMD_MOUSE_REL: Short = 14
    const val TOUCH_FLAG_FLUSH: Int = 0x0100

    const val REL_MOUSE_BTN_MASK: Int = 0x001F
    const val REL_MOUSE_HAS_BTN_MASK: Int = 0x0020
    const val REL_MOUSE_HWHEEL_FLAG: Int = 0x0040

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
            conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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
        val sockRef = java.util.concurrent.atomic.AtomicReference<Socket?>(null)
        val cancelHandle = currentCoroutineContext()[Job]?.invokeOnCompletion { cause ->
            if (cause != null) {
                try { sockRef.get()?.close() } catch (_: Exception) {}
            }
        }
        var sock: Socket? = null
        try {
            sock = Desk2XRNet.connectTcp(ip, port, timeoutMs, socketHolder = sockRef)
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
            try { sock?.close() } catch (_: Exception) {}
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
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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
        val tMs = if (HostDiscovery.isTailscaleOrCgnatAddress(ip)) 7500 else 4000
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
            requestMethod = "GET"
            connectTimeout = tMs
            readTimeout = tMs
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
                        minimized = o.optBoolean("minimized", false),
                        resizable = o.optBoolean("resizable", true),
                    )
                )
            }
            val fgWinId = root.optString("foreground_window_id", "")
            val secureDesktopActive = root.optBoolean("secure_desktop_active", false)
            val tbObj = root.optJSONObject("shell_taskbar")
            val shellTaskbar = if (tbObj != null) {
                val avail = tbObj.optBoolean("available", false)
                val tbW = tbObj.optInt("width", 0)
                val tbH = tbObj.optInt("height", 0)
                val itemsList = mutableListOf<ShellTaskbarItem>()
                val iArr = tbObj.optJSONArray("items")
                if (iArr != null) {
                    for (idx in 0 until iArr.length()) {
                        val io = iArr.optJSONObject(idx) ?: continue
                        val wIds = mutableListOf<String>()
                        val wiArr = io.optJSONArray("window_ids")
                        if (wiArr != null) {
                            for (j in 0 until wiArr.length()) {
                                val wid = wiArr.optString(j, "")
                                if (wid.isNotEmpty()) wIds.add(wid)
                            }
                        }
                        val isRunning = io.optBoolean("running", false)
                        itemsList.add(
                            ShellTaskbarItem(
                                kind = io.optString("kind", "app"),
                                appId = io.optString("app_id", ""),
                                name = io.optString("name", ""),
                                cx = io.optInt("cx", 0),
                                cy = io.optInt("cy", 0),
                                running = isRunning,
                                windowIds = wIds,
                                pinned = io.optBoolean("pinned", !isRunning),
                            )
                        )
                    }
                }
                val hasDockDims = avail && tbW > 0 && tbH > 0
                val dockStreamAvail = tbObj.optBoolean("dock_stream_available", hasDockDims)
                if (hasDockDims || itemsList.isNotEmpty()) {
                    val trayL = tbObj.optInt("tray_left", 0)
                    val trayT = tbObj.optInt("tray_top", (tbH - 48).coerceAtLeast(0))
                    val trayR = tbObj.optInt("tray_right", tbW)
                    val trayB = tbObj.optInt("tray_bottom", tbH)
                    ShellTaskbarInfo(
                        available = avail,
                        monitorId = tbObj.optString("monitor_id", ""),
                        width = tbW,
                        height = tbH,
                        trayLeft = trayL,
                        trayTop = trayT,
                        trayRight = trayR,
                        trayBottom = trayB,
                        flyoutOpen = tbObj.optBoolean("flyout_open", false),
                        systrayLeft = tbObj.optInt("systray_left", trayL),
                        systrayTop = tbObj.optInt("systray_top", trayT),
                        systrayRight = tbObj.optInt("systray_right", trayR),
                        systrayBottom = tbObj.optInt("systray_bottom", trayB),
                        flyoutLeft = tbObj.optInt("flyout_left", 0),
                        flyoutTop = tbObj.optInt("flyout_top", 0),
                        flyoutRight = tbObj.optInt("flyout_right", 0),
                        flyoutBottom = tbObj.optInt("flyout_bottom", 0),
                        items = itemsList,
                        dockStreamAvailable = dockStreamAvail,
                    )
                } else null
            } else null
            return SourcesResult(mons, wins, fgWinId, shellTaskbar, secureDesktopActive)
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
        arOnlyMode = if (json.has("ar_only_mode")) json.optBoolean("ar_only_mode", false) else null,
        physicalBlackout = if (json.has("physical_blackout")) json.optBoolean("physical_blackout", false) else null,
        secureDesktopActive = if (json.has("secure_desktop_active")) json.optBoolean("secure_desktop_active", false) else null,
        windowsEpoch = if (json.has("windows_epoch")) json.optLong("windows_epoch", 0L).takeIf { it > 0L } else null,
        notifSeq = json.optLong("notif_seq", 0L),
        hostName = json.optString("host_name", ""),
    )

    fun queryHostEditableFocus(ip: String, port: Int, token: String): Boolean? {
        val url = URL("http://$ip:$port/api/input/editable_focus")
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
            requestMethod = "GET"
            connectTimeout = 900
            readTimeout = 900
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Connection", "close")
        }
        return try {
            val code = conn.responseCode
            if (code !in 200..299) return null
            val text = conn.inputStream?.bufferedReader(Charsets.UTF_8)?.readText() ?: return null
            JSONObject(text).optBoolean("editable", false)
        } catch (_: Exception) {
            null
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun pollHostNotifications(ip: String, port: Int, token: String, sinceSeq: Long): HostNotificationsPollResult? {
        val url = URL("http://$ip:$port/api/notifications/poll?since=$sinceSeq")
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
            requestMethod = "GET"
            connectTimeout = 2500
            readTimeout = 2500
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Connection", "close")
        }
        return try {
            val code = conn.responseCode
            if (code !in 200..299) return null
            val text = conn.inputStream?.bufferedReader(Charsets.UTF_8)?.readText() ?: return null
            val root = JSONObject(text)
            val arr = root.optJSONArray("items")
            val list = ArrayList<HostNotificationItem>()
            if (arr != null) {
                for (i in 0 until arr.length()) {
                    val o = arr.optJSONObject(i) ?: continue
                    list.add(
                        HostNotificationItem(
                            seq = o.optLong("seq", 0L),
                            id = o.optLong("id", 0L),
                            app = o.optString("app", ""),
                            title = o.optString("title", ""),
                            body = o.optString("body", ""),
                            tag = o.optString("tag", ""),
                            group = o.optString("group", ""),
                            tsMs = o.optLong("ts_ms", 0L),
                        )
                    )
                }
            }
            HostNotificationsPollResult(
                hostName = root.optString("host_name", ""),
                latestSeq = root.optLong("latest_seq", sinceSeq),
                items = list,
            )
        } catch (_: Exception) {
            null
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun pingHost(ip: String, port: Int, token: String): HostUpdateStatus {
        val url = URL("http://$ip:$port/api/ping")
        val tMs = if (HostDiscovery.isTailscaleOrCgnatAddress(ip)) 5500 else 2500
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
            requestMethod = "GET"
            connectTimeout = tMs
            readTimeout = tMs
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
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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
            conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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

    enum class LockPcResult {
        OK,
        UNSUPPORTED_HOST,
        FAILED,
    }

    fun lockHostWorkstation(ip: String, port: Int, token: String): LockPcResult {
        var conn: HttpURLConnection? = null
        return try {
            val url = URL("http://$ip:$port/api/system/lock")
            conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
                requestMethod = "POST"
                connectTimeout = 2000
                readTimeout = 2000
                doOutput = true
                setRequestProperty("Authorization", "Bearer $token")
                setRequestProperty("Content-Type", "application/json; charset=utf-8")
                setRequestProperty("Connection", "close")
            }
            conn.outputStream.use { it.write("{}".toByteArray(Charsets.UTF_8)) }
            when (conn.responseCode) {
                in 200..299 -> LockPcResult.OK
                404 -> LockPcResult.UNSUPPORTED_HOST
                else -> LockPcResult.FAILED
            }
        } catch (_: Exception) {
            LockPcResult.FAILED
        } finally {
            try { conn?.disconnect() } catch (_: Exception) {}
        }
    }

    fun closeAppWindows(ip: String, port: Int, token: String, ids: List<String>): Boolean {
        if (ids.isEmpty()) return false
        var conn: HttpURLConnection? = null
        return try {
            val arr = org.json.JSONArray()
            for (id in ids) {
                if (id.isNotEmpty()) arr.put(id)
            }
            val body = JSONObject().put("ids", arr)
            val url = URL("http://$ip:$port/api/window/close")
            conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
                requestMethod = "POST"
                connectTimeout = 2500
                readTimeout = 3000
                doOutput = true
                setRequestProperty("Authorization", "Bearer $token")
                setRequestProperty("Content-Type", "application/json")
                setRequestProperty("Connection", "close")
            }
            conn.outputStream.use { it.write(body.toString().toByteArray(Charsets.UTF_8)) }
            conn.responseCode in 200..299
        } catch (_: Exception) {
            false
        } finally {
            try { conn?.disconnect() } catch (_: Exception) {}
        }
    }

    fun fetchShellTaskbarMenu(
        ip: String,
        port: Int,
        token: String,
        appId: String,
        windowId: String = "",
        appName: String = "",
    ): ShellTaskbarMenuResult? {
        var conn: HttpURLConnection? = null
        return try {
            val qApp = java.net.URLEncoder.encode(appId, "UTF-8")
            val qWin = java.net.URLEncoder.encode(windowId, "UTF-8")
            val qName = java.net.URLEncoder.encode(appName, "UTF-8")
            val url = URL("http://$ip:$port/api/shell/taskbar/menu?app_id=$qApp&window_id=$qWin&name=$qName")
            conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
                requestMethod = "GET"
                connectTimeout = 2000
                readTimeout = 2500
                setRequestProperty("Authorization", "Bearer $token")
                setRequestProperty("Connection", "close")
            }
            if (conn.responseCode !in 200..299) return null
            val text = conn.inputStream.bufferedReader(Charsets.UTF_8).readText()
            val o = JSONObject(text)
            if (!o.optBoolean("ok", false)) return null
            val winIds = mutableListOf<String>()
            val wArr = o.optJSONArray("window_ids")
            if (wArr != null) {
                for (i in 0 until wArr.length()) {
                    val s = wArr.optString(i, "")
                    if (s.isNotEmpty()) winIds.add(s)
                }
            }
            val secs = mutableListOf<TaskbarJumpListSection>()
            val sArr = o.optJSONArray("sections")
            if (sArr != null) {
                for (i in 0 until sArr.length()) {
                    val so = sArr.optJSONObject(i) ?: continue
                    val items = mutableListOf<TaskbarJumpListItem>()
                    val iArr = so.optJSONArray("items")
                    if (iArr != null) {
                        for (j in 0 until iArr.length()) {
                            val io = iArr.optJSONObject(j) ?: continue
                            val title = io.optString("title", "").trim()
                            val tok = io.optString("token", "").trim()
                            if (title.isNotEmpty() && tok.isNotEmpty()) {
                                items.add(TaskbarJumpListItem(title, tok))
                            }
                        }
                    }
                    if (items.isNotEmpty()) {
                        secs.add(
                            TaskbarJumpListSection(
                                kind = so.optString("kind", "custom"),
                                title = so.optString("title", ""),
                                items = items,
                            )
                        )
                    }
                }
            }
            ShellTaskbarMenuResult(
                ok = true,
                appId = o.optString("app_id", appId),
                appName = o.optString("app_name", appName),
                pinned = o.optBoolean("pinned", false),
                canPin = o.optBoolean("can_pin", true),
                windowIds = winIds,
                sections = secs,
            )
        } catch (_: Exception) {
            null
        } finally {
            try { conn?.disconnect() } catch (_: Exception) {}
        }
    }

    fun invokeShellTaskbarMenuAction(
        ip: String,
        port: Int,
        token: String,
        action: String,
        appId: String = "",
        windowId: String = "",
        appName: String = "",
        itemToken: String = "",
        cx: Int = 0,
        cy: Int = 0,
    ): Boolean {
        var conn: HttpURLConnection? = null
        return try {
            val body = JSONObject().apply {
                put("action", action)
                if (appId.isNotEmpty()) put("app_id", appId)
                if (windowId.isNotEmpty()) put("window_id", windowId)
                if (appName.isNotEmpty()) put("name", appName)
                if (itemToken.isNotEmpty()) put("token", itemToken)
                if (cx > 0) put("cx", cx)
                if (cy > 0) put("cy", cy)
            }
            val url = URL("http://$ip:$port/api/shell/taskbar/menu/invoke")
            conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
                requestMethod = "POST"
                connectTimeout = 2500
                readTimeout = 4000
                doOutput = true
                setRequestProperty("Authorization", "Bearer $token")
                setRequestProperty("Content-Type", "application/json")
                setRequestProperty("Connection", "close")
            }
            conn.outputStream.use { it.write(body.toString().toByteArray(Charsets.UTF_8)) }
            conn.responseCode in 200..299
        } catch (_: Exception) {
            false
        } finally {
            try { conn?.disconnect() } catch (_: Exception) {}
        }
    }

    fun fetchWindowIcon(ip: String, port: Int, token: String, id: String, sizePx: Int = 64): ByteArray? {
        var conn: HttpURLConnection? = null
        return try {
            val encId = java.net.URLEncoder.encode(id, "UTF-8")
            val url = URL("http://$ip:$port/api/window/icon?id=$encId&size=$sizePx")
            conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
                requestMethod = "GET"
                connectTimeout = 2000
                readTimeout = 2000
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

    fun fetchWindowThumbnail(ip: String, port: Int, token: String, id: String): ByteArray? {
        var conn: HttpURLConnection? = null
        return try {
            val encId = java.net.URLEncoder.encode(id, "UTF-8")
            val url = URL("http://$ip:$port/api/window/thumbnail?id=$encId")
            conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
                requestMethod = "GET"
                connectTimeout = 1800
                readTimeout = 2000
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

    fun fetchShellTaskbarIcon(
        ip: String,
        port: Int,
        token: String,
        appId: String,
        name: String = "",
        sizePx: Int = 64,
    ): ByteArray? {
        var conn: HttpURLConnection? = null
        return try {
            val encAppId = java.net.URLEncoder.encode(appId, "UTF-8")
            val encName = java.net.URLEncoder.encode(name, "UTF-8")
            val url = URL("http://$ip:$port/api/shell/taskbar/icon?app_id=$encAppId&name=$encName&size=$sizePx")
            conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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

    fun triggerShellTaskbarAction(
        ip: String,
        port: Int,
        token: String,
        kind: String,
        appId: String,
        cx: Int,
        cy: Int,
        button: String = "left",
        windowId: String = "",
    ): Boolean {
        var conn: HttpURLConnection? = null
        return try {
            val body = JSONObject().apply {
                put("kind", kind)
                put("app_id", appId)
                put("cx", cx)
                put("cy", cy)
                put("button", button)
                if (windowId.isNotEmpty()) {
                    put("window_id", windowId)
                }
            }
            val url = URL("http://$ip:$port/api/shell/taskbar/action")
            conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
                requestMethod = "POST"
                connectTimeout = 2500
                readTimeout = 3000
                doOutput = true
                setRequestProperty("Authorization", "Bearer $token")
                setRequestProperty("Content-Type", "application/json")
                setRequestProperty("Connection", "close")
            }
            conn.outputStream.use { it.write(body.toString().toByteArray(Charsets.UTF_8)) }
            conn.responseCode in 200..299
        } catch (_: Exception) {
            false
        } finally {
            try { conn?.disconnect() } catch (_: Exception) {}
        }
    }

    fun resizeAppWindow(
        ip: String,
        port: Int,
        token: String,
        id: String,
        width: Int,
        height: Int,
    ): WindowResizeResult {
        val body = JSONObject().apply {
            put("id", id)
            put("width", width)
            put("height", height)
        }
        val url = URL("http://$ip:$port/api/window/resize")
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
            requestMethod = "POST"
            connectTimeout = 3000
            readTimeout = 5000
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        try {
            conn.outputStream.use { it.write(body.toString().toByteArray(Charsets.UTF_8)) }
            val code = conn.responseCode
            val text = (if (code in 200..299) conn.inputStream else conn.errorStream)
                ?.bufferedReader(Charsets.UTF_8)?.readText() ?: ""
            if (code == 401) throw SecurityException("Unauthorized")
            if (code !in 200..299) throw IllegalStateException("HTTP $code: $text")
            val o = JSONObject(text)
            return WindowResizeResult(
                appliedWidth = o.optInt("applied_width", width),
                appliedHeight = o.optInt("applied_height", height),
                changed = o.optBoolean("changed", false),
                resizable = o.optBoolean("resizable", true),
            )
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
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
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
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

    fun buildKdiPacket(cmd: Short, btnOrDelta: Short, normX: Float, normY: Float): ByteArray =
        StreamWireCodec.buildKdiPacket(cmd, btnOrDelta, normX, normY)

    fun buildKuiPacket(sessionKey: Long, seq: Int, kdi16: ByteArray, dst32: ByteArray? = null): ByteArray =
        StreamWireCodec.buildKuiPacket(sessionKey, seq, kdi16, dst32)

    fun deriveInputAesKey(authToken: String, nonceHex: String): SecretKeySpec? =
        StreamWireCodec.deriveInputAesKey(authToken, nonceHex)

    fun buildKdePacket(
        key: SecretKeySpec,
        seq: Long,
        kdi16: ByteArray,
        dst40: ByteArray? = null,
    ): ByteArray = StreamWireCodec.buildKdePacket(key, seq, kdi16, dst40)

    fun buildKuePacket(
        key: SecretKeySpec,
        sessionKey: Long,
        seq: Int,
        kdi16: ByteArray,
        dst44: ByteArray? = null,
    ): ByteArray = StreamWireCodec.buildKuePacket(key, sessionKey, seq, kdi16, dst44)

    fun deriveV2ChannelAesKey(
        authToken: String,
        nonceHex: String,
        dir: Int,
        chan: Int,
    ): SecretKeySpec? = StreamWireCodec.deriveV2ChannelAesKey(authToken, nonceHex, dir, chan)

    fun deriveV2SessionChannelKeys(
        authToken: String,
        nonceHex: String,
        dir: Int = DIR_C2H,
    ): Array<SecretKeySpec?> = StreamWireCodec.deriveV2SessionChannelKeys(authToken, nonceHex, dir)

    fun buildKde2Packet(
        key: SecretKeySpec,
        dir: Int,
        chan: Int,
        type: Int,
        flags: Int,
        seq: Long,
        plain: ByteArray,
    ): ByteArray = StreamWireCodec.buildKde2Packet(key, dir, chan, type, flags, seq, plain)

    fun buildKue2Packet(
        key: SecretKeySpec,
        sessionKey: Long,
        dir: Int,
        chan: Int,
        type: Int,
        flags: Int,
        seq: Int,
        plain: ByteArray,
    ): ByteArray = StreamWireCodec.buildKue2Packet(key, sessionKey, dir, chan, type, flags, seq, plain)

    fun buildFeedbackPayload(
        highestFrameId: Int,
        rxBytesDelta: Int,
        rxFramesDelta: Int,
        decodeAvgUsDiv10: Int,
        owdSlopeUsPerS: Int,
        decodeQueueDepth: Int,
        clientFlags: Int,
        intervalMs: Int,
    ): ByteArray = StreamWireCodec.buildFeedbackPayload(
        highestFrameId, rxBytesDelta, rxFramesDelta, decodeAvgUsDiv10,
        owdSlopeUsPerS, decodeQueueDepth, clientFlags, intervalMs
    )

    fun buildDeckPayload(
        latchedMods: Int,
        lockedMods: Int,
        actionId: Int = 0,
        param1: Int = 0,
        flags: Int = 0,
    ): ByteArray = StreamWireCodec.buildDeckPayload(latchedMods, lockedMods, actionId, param1, flags)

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
    ): ByteArray = StreamWireCodec.buildGamepadPayload(slot, active, buttons, lt, rt, lx, ly, rx, ry)

    fun decryptKde2Packet(
        key: SecretKeySpec,
        dir: Int,
        expectedChan: Int,
        hdrAfterMagic16: ByteArray,
        seq: Long,
        ctAndTag: ByteArray,
    ): ByteArray? = StreamWireCodec.decryptKde2Packet(key, dir, expectedChan, hdrAfterMagic16, seq, ctAndTag)

    fun peekKdiCmd(pkt: ByteArray): Short = StreamWireCodec.peekKdiCmd(pkt)

    fun peekKdiBtnOrDelta(pkt: ByteArray): Int = StreamWireCodec.peekKdiBtnOrDelta(pkt)

    fun packRelativeMouseParam(
        btnMask: Int,
        hasBtnMask: Boolean,
        wheelSteps: Int = 0,
        isHorizontalWheel: Boolean = false,
    ): Short = StreamWireCodec.packRelativeMouseParam(btnMask, hasBtnMask, wheelSteps, isHorizontalWheel)

    fun readExact(input: BufferedInputStream, dst: ByteArray, len: Int = dst.size): Boolean =
        StreamWireCodec.readExact(input, dst, len)

    fun extractSpsPps(annexB: ByteArray, length: Int = annexB.size): Pair<ByteArray?, ByteArray?> =
        StreamWireCodec.extractSpsPps(annexB, length)

    fun extractHevcCsd0(annexB: ByteArray, length: Int = annexB.size): ByteArray? =
        StreamWireCodec.extractHevcCsd0(annexB, length)

    fun parseSemverTriple(raw: String): IntArray? =
        StreamWireCodec.parseSemverTriple(raw)

    data class HostTailscaleStatus(
        val ok: Boolean = false,
        val enabled: Boolean = false,
        val binaryPresent: Boolean = false,
        val mode: String = "off",
        val backendState: String = "Stopped",
        val tailscaleIp: String = "",
        val authUrl: String = "",
        val hostname: String = "",
        val error: String = "",
    )

    fun fetchHostTailscaleStatus(ip: String, port: Int, token: String): HostTailscaleStatus {
        val url = URL("http://$ip:$port/api/tailscale/status")
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
            requestMethod = "GET"
            connectTimeout = 4000
            readTimeout = 4000
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Connection", "close")
        }
        return try {
            val code = conn.responseCode
            val text = (if (code in 200..299) conn.inputStream else conn.errorStream)
                ?.bufferedReader(Charsets.UTF_8)?.readText() ?: ""
            if (code !in 200..299) return HostTailscaleStatus(ok = false, error = "HTTP $code")
            val j = JSONObject(text)
            HostTailscaleStatus(
                ok = j.optBoolean("ok", true),
                enabled = j.optBoolean("enabled", false),
                binaryPresent = j.optBoolean("binary_present", false),
                mode = j.optString("mode", "off"),
                backendState = j.optString("backend_state", "Stopped"),
                tailscaleIp = j.optString("tailscale_ip", ""),
                authUrl = j.optString("auth_url", ""),
                hostname = j.optString("hostname", ""),
                error = j.optString("error", ""),
            )
        } catch (e: Exception) {
            HostTailscaleStatus(ok = false, error = e.message.orEmpty())
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun configureHostTailscale(
        ip: String,
        port: Int,
        token: String,
        enabled: Boolean? = null,
        action: String? = null,
    ): HostTailscaleStatus {
        val url = URL("http://$ip:$port/api/tailscale/config")
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
            requestMethod = "POST"
            connectTimeout = 5000
            readTimeout = 15000
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        return try {
            val payload = JSONObject().apply {
                if (enabled != null) put("enabled", enabled)
                if (!action.isNullOrEmpty()) put("action", action)
            }.toString().toByteArray(Charsets.UTF_8)
            conn.outputStream.use { it.write(payload) }
            val code = conn.responseCode
            val text = (if (code in 200..299) conn.inputStream else conn.errorStream)
                ?.bufferedReader(Charsets.UTF_8)?.readText() ?: ""
            if (code !in 200..299) return HostTailscaleStatus(ok = false, error = "HTTP $code: $text")
            val j = JSONObject(text)
            HostTailscaleStatus(
                ok = j.optBoolean("ok", true),
                enabled = j.optBoolean("enabled", false),
                binaryPresent = j.optBoolean("binary_present", false),
                mode = j.optString("mode", "off"),
                backendState = j.optString("backend_state", "Stopped"),
                tailscaleIp = j.optString("tailscale_ip", ""),
                authUrl = j.optString("auth_url", ""),
                hostname = j.optString("hostname", ""),
                error = j.optString("error", ""),
            )
        } catch (e: Exception) {
            HostTailscaleStatus(ok = false, error = e.message.orEmpty())
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun saveHostWorkspace(ip: String, port: Int, token: String, workspace: String): Boolean {
        val url = URL("http://$ip:$port/api/workspace/save")
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
            requestMethod = "POST"
            connectTimeout = 2500
            readTimeout = 3500
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        return try {
            val payload = JSONObject().apply {
                put("workspace", workspace)
            }.toString().toByteArray(Charsets.UTF_8)
            conn.outputStream.use { it.write(payload) }
            conn.responseCode in 200..299
        } catch (_: Exception) {
            false
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun restoreHostWorkspace(
        ip: String,
        port: Int,
        token: String,
        workspace: String,
        minimizeUnseen: Boolean,
        fallbackFrom: String = "",
    ): Boolean {
        val url = URL("http://$ip:$port/api/workspace/restore")
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
            requestMethod = "POST"
            connectTimeout = 2500
            readTimeout = 4000
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        return try {
            val payload = JSONObject().apply {
                put("workspace", workspace)
                put("minimize_unseen", minimizeUnseen)
                if (fallbackFrom.isNotEmpty()) put("fallback_from", fallbackFrom)
            }.toString().toByteArray(Charsets.UTF_8)
            conn.outputStream.use { it.write(payload) }
            conn.responseCode in 200..299
        } catch (_: Exception) {
            false
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    data class HostVrStatus(
        val ok: Boolean = false,
        val experimentalEnabled: Boolean = false,
        val sessionActive: Boolean = false,
        val driverPresent: Boolean = false,
        val steamvrDetected: Boolean = false,
        val pipeConnected: Boolean = false,
        val qualityTier: Int = 1,
        val vrLuminance: Float = 1.0f,
        val cutoutMode: Int = 0,
        val testPattern: Boolean = false,
        val danceLock: Boolean = false,
        val vrFocused: Boolean = true,
        val micMuted: Boolean = true,
        val vrStreaming: Boolean = false,
        val vrAppName: String = "",
        val virtualCtrlMode: Int = 0,
        val inputProfile: Int = 0,
        val effectiveInputProfile: String = "vrchat",
        val rightTurnMode: Int = 0,
        val effectiveRightTurnStick: Boolean = false,
        val externalControllerCount: Int = 0,
        val virtualControllersActive: Boolean = false,
        val error: String = "",
    )

    data class HostVrDetectInfo(
        val pcvrExperimental: Boolean,
        val vrStreaming: Boolean,
        val vrAppName: String,
        val vrSessionActive: Boolean,
    )

    private fun parseHostVrStatus(j: JSONObject): HostVrStatus = HostVrStatus(
        ok = j.optBoolean("ok", true),
        experimentalEnabled = j.optBoolean("experimental_enabled", false),
        sessionActive = j.optBoolean("session_active", false),
        driverPresent = j.optBoolean("driver_present", false),
        steamvrDetected = j.optBoolean("steamvr_detected", false),
        pipeConnected = j.optBoolean("pipe_connected", false),
        qualityTier = j.optInt("quality_tier", 1).coerceIn(0, 3),
        vrLuminance = j.optDouble("vr_luminance", 1.0).toFloat().coerceIn(0.05f, 1.00f),
        cutoutMode = j.optInt("cutout_mode", 0).coerceIn(0, 2),
        testPattern = j.optBoolean("test_pattern", false),
        danceLock = j.optBoolean("dance_lock", false),
        vrFocused = j.optBoolean("vr_focused", true),
        micMuted = j.optBoolean("mic_muted", true),
        vrStreaming = j.optBoolean("vr_streaming", false),
        vrAppName = j.optString("vr_app_name", ""),
        virtualCtrlMode = j.optInt("virtual_ctrl_mode", 0).coerceIn(0, 2),
        inputProfile = j.optInt("input_profile", 0).coerceIn(0, 2),
        effectiveInputProfile = j.optString("effective_input_profile", "vrchat"),
        rightTurnMode = j.optInt("right_turn_mode", 0).coerceIn(0, 2),
        effectiveRightTurnStick = j.optBoolean("effective_right_turn_stick", false),
        externalControllerCount = j.optInt("external_controller_count", 0).coerceAtLeast(0),
        virtualControllersActive = j.optBoolean("virtual_controllers_active", false),
        error = j.optString("error", ""),
    )

    fun fetchHostVrDetect(ip: String, port: Int, timeoutMs: Int = 1500): HostVrDetectInfo? {
        if (ip.isEmpty()) return null
        val url = URL("http://$ip:$port/api/info")
        val conn = try {
            Desk2XRNet.openHttpUrl(url.toString()).apply {
                requestMethod = "GET"
                connectTimeout = timeoutMs
                readTimeout = timeoutMs
                setRequestProperty("Connection", "close")
            }
        } catch (_: Exception) {
            return null
        }
        return try {
            val code = conn.responseCode
            if (code !in 200..299) return null
            val text = conn.inputStream?.bufferedReader(Charsets.UTF_8)?.readText() ?: return null
            val j = JSONObject(text)
            HostVrDetectInfo(
                pcvrExperimental = j.optBoolean("pcvr_experimental", false),
                vrStreaming = j.optBoolean("vr_streaming", false),
                vrAppName = j.optString("vr_app_name", ""),
                vrSessionActive = j.optBoolean("vr_session_active", false),
            )
        } catch (_: Exception) {
            null
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun fetchHostVrStatus(ip: String, port: Int, token: String): HostVrStatus {
        val url = URL("http://$ip:$port/api/vr/status")
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
            requestMethod = "GET"
            connectTimeout = 4000
            readTimeout = 4000
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Connection", "close")
        }
        return try {
            val code = conn.responseCode
            val text = (if (code in 200..299) conn.inputStream else conn.errorStream)
                ?.bufferedReader(Charsets.UTF_8)?.readText() ?: ""
            if (code !in 200..299) return HostVrStatus(ok = false, error = "HTTP $code")
            parseHostVrStatus(JSONObject(text))
        } catch (e: Exception) {
            HostVrStatus(ok = false, error = e.message.orEmpty())
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun setHostVrExperimental(ip: String, port: Int, token: String, enabled: Boolean): HostVrStatus =
        setHostVrConfig(ip, port, token, enabled = enabled)

    internal fun setHostVrConfig(
        ip: String,
        port: Int,
        token: String,
        enabled: Boolean? = null,
        qualityTier: Int? = null,
        vrLuminance: Float? = null,
        cutoutMode: Int? = null,
        testPattern: Boolean? = null,
        danceLock: Boolean? = null,
        vrFocused: Boolean? = null,
        micMuted: Boolean? = null,
        appAudioMuted: Boolean? = null,
        virtualCtrlMode: Int? = null,
        inputProfile: Int? = null,
        rightTurnMode: Int? = null,
        optics: VrDeviceOptics? = null,
        fovZoom: Float? = null,
    ): HostVrStatus {
        val url = URL("http://$ip:$port/api/vr/config")
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
            requestMethod = "POST"
            connectTimeout = 5000
            readTimeout = 8000
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        return try {
            val payload = JSONObject().apply {
                if (enabled != null) put("enabled", enabled)
                if (qualityTier != null) put("quality_tier", qualityTier.coerceIn(0, 3))
                if (vrLuminance != null) put("vr_luminance", vrLuminance.coerceIn(0.05f, 1.00f).toDouble())
                if (cutoutMode != null) put("cutout_mode", cutoutMode.coerceIn(0, 2))
                if (testPattern != null) put("test_pattern", testPattern)
                if (danceLock != null) put("dance_lock", danceLock)
                if (vrFocused != null) put("vr_focused", vrFocused)
                if (micMuted != null) put("mic_muted", micMuted)
                if (appAudioMuted != null) put("app_audio_muted", appAudioMuted)
                if (virtualCtrlMode != null) put("virtual_ctrl_mode", virtualCtrlMode.coerceIn(0, 2))
                if (inputProfile != null) put("input_profile", inputProfile.coerceIn(0, 2))
                if (rightTurnMode != null) put("right_turn_mode", rightTurnMode.coerceIn(0, 2))
                if (optics != null && optics.valid) {
                    put("optics_tan_h", optics.tanHalfH.toDouble())
                    put("optics_tan_u", optics.tanUp.toDouble())
                    put("optics_tan_d", optics.tanDown.toDouble())
                    put("optics_ipd", optics.ipdMeters.toDouble())
                    put("optics_overscan", optics.overscanScale.toDouble())
                }
                if (fovZoom != null && fovZoom.isFinite()) {
                    put("fov_zoom", fovZoom.coerceIn(1.00f, 2.00f).toDouble())
                }
            }.toString().toByteArray(Charsets.UTF_8)
            conn.outputStream.use { it.write(payload) }
            val code = conn.responseCode
            val text = (if (code in 200..299) conn.inputStream else conn.errorStream)
                ?.bufferedReader(Charsets.UTF_8)?.readText() ?: ""
            if (code !in 200..299) return HostVrStatus(ok = false, error = "HTTP $code: $text")
            parseHostVrStatus(JSONObject(text))
        } catch (e: Exception) {
            HostVrStatus(ok = false, error = e.message.orEmpty())
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun sendHostVrChatbox(
        ip: String,
        port: Int,
        token: String,
        text: String,
        immediate: Boolean = true,
        notify: Boolean = true,
    ): Boolean {
        if (ip.isEmpty() || port <= 0 || token.isEmpty()) return false
        val url = URL("http://$ip:$port/api/vr/chatbox")
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
            requestMethod = "POST"
            connectTimeout = 3000
            readTimeout = 4000
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        return try {
            val payload = JSONObject().apply {
                put("text", text)
                put("immediate", immediate)
                put("notify", notify)
            }.toString().toByteArray(Charsets.UTF_8)
            conn.outputStream.use { it.write(payload) }
            conn.responseCode in 200..299
        } catch (_: Exception) {
            false
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun setHostVrChatboxTyping(
        ip: String,
        port: Int,
        token: String,
        typing: Boolean,
    ): Boolean {
        if (ip.isEmpty() || port <= 0 || token.isEmpty()) return false
        val url = URL("http://$ip:$port/api/vr/chatbox")
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
            requestMethod = "POST"
            connectTimeout = 2000
            readTimeout = 3000
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        return try {
            val payload = JSONObject().apply {
                put("typing", typing)
            }.toString().toByteArray(Charsets.UTF_8)
            conn.outputStream.use { it.write(payload) }
            conn.responseCode in 200..299
        } catch (_: Exception) {
            false
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun sendHostVrTypeText(
        ip: String,
        port: Int,
        token: String,
        text: String,
        pressEnter: Boolean = false,
    ): Boolean {
        if (ip.isEmpty() || port <= 0 || token.isEmpty() || text.isEmpty()) return false
        val url = URL("http://$ip:$port/api/vr/type_text")
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
            requestMethod = "POST"
            connectTimeout = 3000
            readTimeout = 4000
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        return try {
            val payload = JSONObject().apply {
                put("text", text)
                put("press_enter", pressEnter)
            }.toString().toByteArray(Charsets.UTF_8)
            conn.outputStream.use { it.write(payload) }
            conn.responseCode in 200..299
        } catch (_: Exception) {
            false
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun launchHostVr(
        ip: String,
        port: Int,
        token: String,
        registerDriver: Boolean = true,
        launchSteamVr: Boolean = true,
        launchVrChat: Boolean = false,
    ): Pair<Boolean, String> {
        val url = URL("http://$ip:$port/api/vr/launch")
        val conn = Desk2XRNet.openHttpUrl(url.toString()).apply {
            requestMethod = "POST"
            connectTimeout = 5000
            readTimeout = 10000
            doOutput = true
            setRequestProperty("Authorization", "Bearer $token")
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("Connection", "close")
        }
        return try {
            val payload = JSONObject().apply {
                put("register_driver", registerDriver)
                put("launch_steamvr", launchSteamVr)
                put("launch_vrchat", launchVrChat)
            }.toString().toByteArray(Charsets.UTF_8)
            conn.outputStream.use { it.write(payload) }
            val code = conn.responseCode
            val text = (if (code in 200..299) conn.inputStream else conn.errorStream)
                ?.bufferedReader(Charsets.UTF_8)?.readText() ?: ""
            val j = runCatching { JSONObject(text) }.getOrNull()
            val ok = (code in 200..299) && (j?.optBoolean("ok", false) == true)
            ok to (j?.optString("error").orEmpty().ifEmpty { if (ok) "ok" else "HTTP $code" })
        } catch (e: Exception) {
            false to e.message.orEmpty()
        } finally {
            try { conn.disconnect() } catch (_: Exception) {}
        }
    }

    fun isNewerSemver(currentVer: String, candidateVer: String): Boolean =
        StreamWireCodec.isNewerSemver(currentVer, candidateVer)
}
