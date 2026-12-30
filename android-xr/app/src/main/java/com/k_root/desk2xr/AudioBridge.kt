package com.k_root.desk2xr

import android.annotation.SuppressLint
import android.content.Context
import android.content.SharedPreferences
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioRecord
import android.media.AudioTrack
import android.media.MediaRecorder
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.Process
import android.os.SystemClock
import android.provider.Settings
import android.util.Log
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.EOFException
import java.lang.ref.WeakReference
import java.net.InetSocketAddress
import java.net.Socket
import java.net.SocketTimeoutException
import java.net.URLEncoder
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.CopyOnWriteArraySet
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import org.json.JSONArray
import org.json.JSONObject
import kotlin.concurrent.thread
import kotlin.math.abs
import kotlin.math.log10
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt
import kotlin.math.tanh

object AudioBridge {
    private const val TAG = "Desk2XRAudio"
    private const val KDA1_MAGIC = 0x4B444131
    private const val KDA2_MAGIC = 0x4B444132
    private const val TYPE_SPEAKER = 1
    private const val TYPE_MIC = 2
    private const val TYPE_SPEAKER_F32 = 3
    private const val TYPE_ROUTE_CONTROL = 4
    private const val TYPE_ROUTE_MAP = 5
    private const val TYPE_ROUTE_SILENT = 6
    private const val SAMPLE_RATE = 48000
    private const val MIC_CHUNK_BYTES = 1920 // 20ms of 48kHz mono PCM16 (960 samples * 2 bytes)
    private const val IDLE_SILENCE_PAUSE_MS = 15_000L
    private const val SILENCE_PEAK_THRESHOLD = 0.00006f // ~ -84 dBFS digital silence floor
    private const val UNITY_HEADROOM_GAIN = 0.925f // -0.68 dB true-peak headroom matching native XR players

    private val sessions = ConcurrentHashMap<String, HostAudioSession>()
    private val volumeByHost = ConcurrentHashMap<String, Int>()
    private val micGainByHost = ConcurrentHashMap<String, Int>()
    private val primaryMonitorByHost = ConcurrentHashMap<String, String>()
    private val listeners = CopyOnWriteArraySet<() -> Unit>()
    private val mainHandler = Handler(Looper.getMainLooper())
    private val micLifecycleLock = Any()
    private val routeControlExec = Executors.newSingleThreadExecutor { r ->
        Thread(r, "Desk2XR-AudioCtrl").apply { isDaemon = true }
    }

    @Volatile
    private var appContextRef: Context? = null

    @Volatile
    private var activeMicHostKey: String = ""

    @Volatile
    private var sharedMicStop: AtomicBoolean? = null

    @Volatile
    private var sharedMicThread: Thread? = null

    @Volatile
    var defaultVolumePercent: Int = 100
        private set

    @Volatile
    var masterVolumePercent: Int = 100
        private set

    @Volatile
    var masterSpeakerOn: Boolean = true
        private set

    val isMasterSpeakerActive: Boolean
        get() = masterSpeakerOn && masterVolumePercent > 0

    @Volatile
    var masterMicGainPercent: Int = 100
        private set

    @Volatile
    var masterMicOn: Boolean = true
        private set

    val isMasterMicActive: Boolean
        get() = masterMicOn && masterMicGainPercent > 0

    val isMasterAudioAnyActive: Boolean
        get() = isMasterSpeakerActive || isMasterMicActive

    @Volatile
    var defaultMicGainPercent: Int = 100
        private set

    @Volatile
    private var liveMicMeterLevel: Float = 0f

    @Volatile
    private var liveMicMeterAtUptimeMs: Long = 0L

    fun interface XrViewOtherSpeakerTap {
        fun onSpeakerPcm(hostKey: String, hostIp: String, hostToken: String, routeId: Int, pcmBytes: ByteArray, byteLen: Int)
    }

    @Volatile
    private var xrViewMicTapListener: ((ByteArray, Int, Int) -> Unit)? = null

    @Volatile
    private var xrViewOtherSpeakerTap: XrViewOtherSpeakerTap? = null

    /** Registers an optional tap receiving 48kHz mono PCM16LE mic frames (unity gain, pre-userMicGain). */
    fun setXrViewMicTapListener(listener: ((ByteArray, Int, Int) -> Unit)?) {
        xrViewMicTapListener = listener
        syncSharedMicCapture()
    }

    /** Registers an optional tap receiving post-volume 48kHz stereo PCM16LE speaker frames per connected host. */
    fun setXrViewOtherSpeakerTap(tap: XrViewOtherSpeakerTap?) {
        xrViewOtherSpeakerTap = tap
    }

    @Volatile
    var mutePcOn: Boolean = true
        private set

    @Volatile
    var pcvrMicMutedGate: Boolean = false

    @Volatile
    var autoNormalizeOn: Boolean = true
        private set

    @Volatile
    var perAppSpatialAudioOn: Boolean = true
        private set

    @Volatile
    var perAppOnlyOpenWindowsOn: Boolean = false
        private set

    @Volatile
    var lastSelectedHostId: String = ""
        private set

    @Volatile
    var lastSelfTestDiag: String = "none"
        private set

    val speakerOn: Boolean
        get() = sessions.values.any { it.speakerOn }

    val micOn: Boolean
        get() = sessions.values.any { it.micOn }

    val volumePercent: Int
        get() = getVolumePercent(lastSelectedHostId)

    val currentHostId: String
        get() = sessions.keys.firstOrNull() ?: ""

    val currentHostName: String
        get() = sessions.values.firstOrNull { it.speakerOn || it.micOn }?.hostName ?: ""

    init {
        StreamWindowRegistry.addListener { onStreamWindowsChanged() }
    }

    private fun onStreamWindowsChanged() {
        for (s in sessions.values) {
            s.checkPanelAnchorChanged()
            s.enqueueRouteControlUpdate()
        }
    }

    fun initAppContext(context: Context) {
        appContextRef = context.applicationContext
    }

    private fun isPerAppSpatialRoutingSupportedForHost(
        hostKey: String,
        trackedWindowIds: List<String>,
    ): Boolean {
        return FullSpaceSessionController.isFullSpaceActive &&
            SpatialAudioPrefs.shouldRequestPerAppRoutingForHost(appContextRef, hostKey, trackedWindowIds)
    }

    private fun isSpatialAudioActiveNow(): Boolean {
        val ctx = appContextRef
        if (FullSpaceSessionController.isFullSpaceActive) {
            return FullSpaceSessionController.isSpatialAudioEnabled(ctx)
        }
        if (ctx == null) return true
        return runCatching {
            Settings.System.getInt(
                ctx.contentResolver,
                "xr.audio.app.spatial.audio.enabled.${ctx.packageName}",
                1
            ) != 0
        }.getOrDefault(true)
    }

    fun addListener(l: () -> Unit) {
        listeners.add(l)
    }

    fun removeListener(l: () -> Unit) {
        listeners.remove(l)
    }

    private fun notifyListeners() {
        val dispatch = Runnable {
            for (l in listeners) {
                try {
                    l.invoke()
                } catch (_: Throwable) {
                }
            }
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            dispatch.run()
        } else {
            mainHandler.post(dispatch)
        }
    }

    fun updatePrimaryMonitorForHost(hostKey: String, primaryMonitorId: String?) {
        if (hostKey.isEmpty()) return
        val next = primaryMonitorId ?: ""
        val prev = primaryMonitorByHost.put(hostKey, next) ?: ""
        if (prev != next) {
            sessions[hostKey]?.checkPanelAnchorChanged()
        }
    }

    fun getVolumePercent(hostKey: String = ""): Int {
        if (hostKey.isNotEmpty()) {
            volumeByHost[hostKey]?.let { return it }
        }
        return defaultVolumePercent
    }

    fun setVolumePercent(pct: Int, hostKey: String = "", notify: Boolean = true) {
        val clamped = pct.coerceIn(0, 200)
        if (hostKey.isNotEmpty()) {
            volumeByHost[hostKey] = clamped
            lastSelectedHostId = hostKey
        } else {
            defaultVolumePercent = clamped
        }
        if (notify) {
            notifyListeners()
        }
    }

    fun setMasterVolumePercent(pct: Int, notify: Boolean = true) {
        masterVolumePercent = pct.coerceIn(0, 200)
        if (notify) {
            notifyListeners()
        }
    }

    fun setMasterSpeakerOn(on: Boolean, notify: Boolean = true) {
        masterSpeakerOn = on
        if (notify) {
            notifyListeners()
        }
    }

    fun toggleMasterSpeaker(prefs: SharedPreferences? = null): Boolean {
        val nextOn = !isMasterSpeakerActive
        if (nextOn && masterVolumePercent <= 0) {
            masterVolumePercent = 100
            prefs?.edit()?.putInt("audio_master_volume_pct", 100)?.apply()
        }
        masterSpeakerOn = nextOn
        prefs?.edit()?.putBoolean("audio_master_speaker_on", nextOn)?.apply()
        notifyListeners()
        return nextOn
    }

    fun getMasterSpeakerMeterLevel(): Float {
        if (!isMasterSpeakerActive) return 0f
        var best = 0f
        for (k in sessions.keys) {
            val lvl = getSpeakerMeterLevel(k)
            if (lvl > best) best = lvl
        }
        return best
    }

    fun setMasterMicGainPercent(pct: Int, notify: Boolean = true) {
        masterMicGainPercent = pct.coerceIn(0, 200)
        if (notify) {
            notifyListeners()
        }
    }

    fun setMasterMicOn(on: Boolean, notify: Boolean = true) {
        masterMicOn = on
        if (notify) {
            notifyListeners()
        }
    }

    fun toggleMasterMic(prefs: SharedPreferences? = null): Boolean {
        val nextOn = !isMasterMicActive
        if (nextOn && masterMicGainPercent <= 0) {
            masterMicGainPercent = 100
            prefs?.edit()?.putInt("audio_master_mic_gain_pct", 100)?.apply()
        }
        masterMicOn = nextOn
        prefs?.edit()?.putBoolean("audio_master_mic_on", nextOn)?.apply()
        notifyListeners()
        return nextOn
    }

    fun toggleMasterAudioMute(prefs: SharedPreferences? = null): Boolean {
        val nextOn = !isMasterAudioAnyActive
        val ed = prefs?.edit()
        if (nextOn) {
            if (masterVolumePercent <= 0) {
                masterVolumePercent = 100
                ed?.putInt("audio_master_volume_pct", 100)
            }
            if (masterMicGainPercent <= 0) {
                masterMicGainPercent = 100
                ed?.putInt("audio_master_mic_gain_pct", 100)
            }
        }
        masterSpeakerOn = nextOn
        masterMicOn = nextOn
        ed?.putBoolean("audio_master_speaker_on", nextOn)
        ed?.putBoolean("audio_master_mic_on", nextOn)
        ed?.apply()
        notifyListeners()
        return nextOn
    }

    fun getMasterMicMeterLevel(): Float {
        if (!isMasterMicActive) return 0f
        val key = activeMicHostKey
        if (key.isEmpty()) return 0f
        return getMicMeterLevel(key)
    }

    fun getMicGainPercent(hostKey: String = ""): Int {
        if (hostKey.isNotEmpty()) {
            micGainByHost[hostKey]?.let { return it }
        }
        return defaultMicGainPercent
    }

    fun setMicGainPercent(pct: Int, hostKey: String = "", notify: Boolean = true) {
        val clamped = pct.coerceIn(0, 200)
        if (hostKey.isNotEmpty()) {
            micGainByHost[hostKey] = clamped
            lastSelectedHostId = hostKey
        } else {
            defaultMicGainPercent = clamped
        }
        if (notify) {
            notifyListeners()
        }
    }

    fun getSpeakerMeterLevel(hostKey: String): Float {
        if (hostKey.isEmpty()) return 0f
        val s = sessions[hostKey] ?: return 0f
        if (!s.speakerOn) return 0f
        val ageMs = SystemClock.uptimeMillis() - s.lastSpkMeterUptimeMs
        if (ageMs > 240L) return 0f
        return s.liveSpkMeterLevel.coerceIn(0f, 1f)
    }

    fun getMicMeterLevel(hostKey: String): Float {
        if (!isMasterMicActive) return 0f
        if (hostKey.isEmpty()) return 0f
        val s = sessions[hostKey] ?: return 0f
        if (!s.micOn || activeMicHostKey != hostKey) return 0f
        val ageMs = SystemClock.uptimeMillis() - liveMicMeterAtUptimeMs
        if (ageMs > 240L) return 0f
        return liveMicMeterLevel.coerceIn(0f, 1f)
    }

    private fun computePerceptualMeterLevel(rmsNorm: Float, peakNorm: Float): Float {
        val env = maxOf(rmsNorm * 2.1f, peakNorm * 0.82f)
        if (env <= 0.0028f) return 0f
        val db = 20.0f * log10(env.coerceIn(0.0001f, 1.5f))
        return ((db + 48.0f) / 46.0f).coerceIn(0f, 1f)
    }

    fun setMutePcPref(mute: Boolean) {
        mutePcOn = mute
        notifyListeners()
    }

    fun setAutoNormalizePref(enabled: Boolean) {
        autoNormalizeOn = enabled
        notifyListeners()
    }

    fun setPerAppSpatialAudioPref(enabled: Boolean) {
        perAppSpatialAudioOn = enabled
        for (s in sessions.values) {
            s.checkPanelAnchorChanged()
            s.enqueueRouteControlUpdate()
        }
        notifyListeners()
    }

    fun setPerAppOnlyOpenWindowsPref(enabled: Boolean) {
        perAppOnlyOpenWindowsOn = enabled
        for (s in sessions.values) {
            s.enqueueRouteControlUpdate()
        }
        notifyListeners()
    }

    fun isSpeakerOn(hostKey: String): Boolean {
        if (hostKey.isEmpty()) return false
        return sessions[hostKey]?.speakerOn == true
    }

    fun isMicOn(hostKey: String): Boolean {
        if (hostKey.isEmpty()) return false
        return sessions[hostKey]?.micOn == true
    }

    fun isActiveForHost(hostKey: String): Boolean {
        if (hostKey.isEmpty()) return false
        val s = sessions[hostKey] ?: return false
        return s.speakerOn || s.micOn
    }

    fun requestRebindAllTracks() {
        for (s in sessions.values) {
            s.forceRebindTrack()
        }
    }

    fun onFullSpaceRoutingChanged() {
        for (s in sessions.values) {
            s.checkPanelAnchorChanged()
            s.enqueueRouteControlUpdate(force = true)
        }
    }

    internal data class ParsedRouteEntry(
        val routeId: Int,
        val windowId: String,
        val kind: String,
    )

    internal data class ParsedRouteMap(
        val mode: String,
        val singleAnchorWindowId: String,
        val routes: List<ParsedRouteEntry>,
    )

    internal fun parseRouteMapJson(json: String): ParsedRouteMap? {
        return try {
            val obj = JSONObject(json)
            val mode = if (obj.optString("mode", "single") == "split") "split" else "single"
            val singleAnchor = obj.optString("single_anchor_window_id", "")
            val arr = obj.optJSONArray("routes")
            val list = ArrayList<ParsedRouteEntry>()
            if (arr != null) {
                for (i in 0 until arr.length()) {
                    val r = arr.optJSONObject(i) ?: continue
                    val rid = r.optInt("route_id", -1)
                    if (rid < 0) continue
                    list.add(
                        ParsedRouteEntry(
                            routeId = rid,
                            windowId = r.optString("window_id", ""),
                            kind = r.optString("kind", ""),
                        )
                    )
                }
            }
            ParsedRouteMap(mode, singleAnchor, list)
        } catch (_: Throwable) {
            null
        }
    }

    internal fun buildRouteControlJson(
        enabled: Boolean,
        spatial: Boolean,
        onlyOpenWindows: Boolean,
        hasMonitor: Boolean,
        orderedWindows: List<StreamWindowRegistry.OpenAppWindowOrder>,
    ): String {
        val arr = JSONArray()
        for (w in orderedWindows.take(32)) {
            arr.put(JSONObject().apply {
                put("id", w.windowId)
                put("order", w.openOrder)
            })
        }
        return JSONObject().apply {
            put("enabled", enabled)
            put("spatial", spatial)
            put("residual", if (onlyOpenWindows) "drop" else "mix")
            put("has_monitor", hasMonitor)
            put("windows", arr)
        }.toString()
    }

    internal fun pickLatestOpenWindowId(orderedWindows: List<StreamWindowRegistry.OpenAppWindowOrder>): String =
        orderedWindows.maxWithOrNull(compareBy<StreamWindowRegistry.OpenAppWindowOrder> { it.openOrder }.thenBy { it.windowId })
            ?.windowId.orEmpty()

    fun buildDiagnosticsJson(): JSONArray {
        val arr = JSONArray()
        for ((k, s) in sessions.entries.sortedBy { it.key }) {
            arr.put(JSONObject().apply {
                put("hostKey", k)
                put("speakerOn", s.speakerOn)
                put("micOn", s.micOn)
                put("muxNegotiated", s.muxNegotiated)
                put("audioRouteMode", s.audioRouteMode)
                put("singleAnchorWindowId", s.singleAnchorWindowId)
                put("activeRouteCount", s.activeRouteCount)
                put("spatialBehavior", s.lastTrackSpatialBehavior)
                put("anchoredFullSpace", s.lastTrackAnchoredFullSpace)
                put("boundSig", s.boundSpatialSig)
                put("perfMode", s.lastTrackPerfMode)
                put("encoding", s.lastTrackEncoding)
                put("wireFormat", s.lastWireFormat)
                put("volumePct", getVolumePercent(k))
                put("masterSpeakerOn", masterSpeakerOn)
                put("masterVolumePct", masterVolumePercent)
                put("masterMicOn", masterMicOn)
                put("masterMicGainPct", masterMicGainPercent)
                put("autoNormalizeOn", autoNormalizeOn)
                put("perAppSpatialAudioOn", perAppSpatialAudioOn)
                put("perAppOnlyOpenWindowsOn", perAppOnlyOpenWindowsOn)
                put("hostSpatialOn", FullSpaceSessionController.isHostSpatialAudioEnabled(k, appContextRef))
                put("agcGain", s.currentAgcGain.toDouble())
                put("idlePaused", s.isIdlePaused)
                put("bufferFrames", s.lastTrackBufferFrames)
                put("startThresholdFrames", s.lastTrackStartThresholdFrames)
                put("playHeadFrames", s.livePlayHeadFrames)
                put("queuedMs", s.liveQueuedMs)
                put("trimDrops", s.latencyTrimDrops)
                put("softShrinkFrames", s.latencySoftShrinkFrames)
            })
        }
        return arr
    }

    internal fun advanceMonotonicPlayHead(
        rawHeadInt: Int,
        prevRawUnsigned: Long,
        prevWrapOffset: Long
    ): Pair<Long, Long> {
        val raw = rawHeadInt.toLong() and 0xFFFFFFFFL
        val nextWrap = if (raw < prevRawUnsigned) prevWrapOffset + 0x1_0000_0000L else prevWrapOffset
        return raw to (nextWrap + raw)
    }

    internal fun timeCompressStereoPcm16(
        src: ByteArray,
        inFrames: Int,
        outFrames: Int,
        dst: ByteArray
    ) {
        if (inFrames <= 0 || outFrames <= 0) return
        if (outFrames == 1) {
            System.arraycopy(src, 0, dst, 0, 4)
            return
        }
        val scale = (inFrames - 1).toFloat() / (outFrames - 1).toFloat()
        for (i in 0 until outFrames) {
            val pos = i * scale
            val i0 = pos.toInt().coerceIn(0, inFrames - 1)
            val i1 = (i0 + 1).coerceAtMost(inFrames - 1)
            val frac = pos - i0.toFloat()
            val b0 = i0 * 4
            val b1 = i1 * 4
            val l0 = ((src[b0 + 1].toInt() shl 8) or (src[b0].toInt() and 0xFF)).toFloat()
            val r0 = ((src[b0 + 3].toInt() shl 8) or (src[b0 + 2].toInt() and 0xFF)).toFloat()
            val l1 = ((src[b1 + 1].toInt() shl 8) or (src[b1].toInt() and 0xFF)).toFloat()
            val r1 = ((src[b1 + 3].toInt() shl 8) or (src[b1 + 2].toInt() and 0xFF)).toFloat()
            val l = (l0 + (l1 - l0) * frac).toInt().coerceIn(-32768, 32767)
            val r = (r0 + (r1 - r0) * frac).toInt().coerceIn(-32768, 32767)
            val outOff = i * 4
            dst[outOff] = (l and 0xFF).toByte()
            dst[outOff + 1] = ((l ushr 8) and 0xFF).toByte()
            dst[outOff + 2] = (r and 0xFF).toByte()
            dst[outOff + 3] = ((r ushr 8) and 0xFF).toByte()
        }
    }

    internal fun applyStereoCrossfadeInPlace(
        buf: ByteArray,
        frames: Int,
        prevL: Int,
        prevR: Int,
        fadeFrames: Int = 64
    ) {
        val n = minOf(fadeFrames, frames)
        if (n <= 0) return
        val denom = (n + 1).toFloat()
        for (i in 0 until n) {
            val wNew = (i + 1).toFloat() / denom
            val wOld = 1.0f - wNew
            val off = i * 4
            val curL = ((buf[off + 1].toInt() shl 8) or (buf[off].toInt() and 0xFF)).toFloat()
            val curR = ((buf[off + 3].toInt() shl 8) or (buf[off + 2].toInt() and 0xFF)).toFloat()
            val outL = (prevL.toFloat() * wOld + curL * wNew).toInt().coerceIn(-32768, 32767)
            val outR = (prevR.toFloat() * wOld + curR * wNew).toInt().coerceIn(-32768, 32767)
            buf[off] = (outL and 0xFF).toByte()
            buf[off + 1] = ((outL ushr 8) and 0xFF).toByte()
            buf[off + 2] = (outR and 0xFF).toByte()
            buf[off + 3] = ((outR ushr 8) and 0xFF).toByte()
        }
    }

    internal fun timeCompressStereoFloatCubic(
        src: FloatArray,
        inFrames: Int,
        outFrames: Int,
        dst: FloatArray
    ) {
        if (inFrames <= 0 || outFrames <= 0) return
        if (outFrames == 1) {
            dst[0] = src[0].coerceIn(-1.0f, 1.0f)
            dst[1] = src[1].coerceIn(-1.0f, 1.0f)
            return
        }
        val scale = (inFrames - 1).toFloat() / (outFrames - 1).toFloat()
        val lastIdx = inFrames - 1
        for (i in 0 until outFrames) {
            val pos = i * scale
            val i0 = pos.toInt().coerceIn(0, lastIdx)
            val t = pos - i0.toFloat()
            val im1 = (i0 - 1).coerceAtLeast(0)
            val i1 = (i0 + 1).coerceAtMost(lastIdx)
            val i2 = (i0 + 2).coerceAtMost(lastIdx)
            val o0 = im1 * 2
            val o1 = i0 * 2
            val o2 = i1 * 2
            val o3 = i2 * 2

            val lp0 = src[o0]
            val lp1 = src[o1]
            val lp2 = src[o2]
            val lp3 = src[o3]
            val lc0 = lp1
            val lc1 = 0.5f * (lp2 - lp0)
            val lc2 = lp0 - 2.5f * lp1 + 2.0f * lp2 - 0.5f * lp3
            val lc3 = 0.5f * (lp3 - lp0) + 1.5f * (lp1 - lp2)
            val outL = (((lc3 * t + lc2) * t + lc1) * t + lc0).coerceIn(-1.0f, 1.0f)

            val rp0 = src[o0 + 1]
            val rp1 = src[o1 + 1]
            val rp2 = src[o2 + 1]
            val rp3 = src[o3 + 1]
            val rc0 = rp1
            val rc1 = 0.5f * (rp2 - rp0)
            val rc2 = rp0 - 2.5f * rp1 + 2.0f * rp2 - 0.5f * rp3
            val rc3 = 0.5f * (rp3 - rp0) + 1.5f * (rp1 - rp2)
            val outR = (((rc3 * t + rc2) * t + rc1) * t + rc0).coerceIn(-1.0f, 1.0f)

            val outOff = i * 2
            dst[outOff] = outL
            dst[outOff + 1] = outR
        }
    }

    internal fun applyStereoFloatCrossfadeInPlace(
        buf: FloatArray,
        frames: Int,
        prevL: Float,
        prevR: Float,
        fadeFrames: Int = 64
    ) {
        val n = minOf(fadeFrames, frames)
        if (n <= 0) return
        val denom = (n + 1).toFloat()
        for (i in 0 until n) {
            val wNew = (i + 1).toFloat() / denom
            val wOld = 1.0f - wNew
            val off = i * 2
            buf[off] = (prevL * wOld + buf[off] * wNew).coerceIn(-1.0f, 1.0f)
            buf[off + 1] = (prevR * wOld + buf[off + 1] * wNew).coerceIn(-1.0f, 1.0f)
        }
    }

    fun runLowLatencySelfTest(): Boolean {
        return try {
            // 1) 32-bit unsigned playbackHeadPosition wrap check
            val (raw0, mono0) = advanceMonotonicPlayHead(0xFFFFFFF0.toInt(), 0L, 0L)
            val (_, mono1) = advanceMonotonicPlayHead(0x00000020, raw0, mono0 - raw0)
            val wrapDelta = mono1 - mono0
            val wrapOk = wrapDelta == 48L

            // 2) Time-compression check (480 -> 474 frames of 440Hz sine wave)
            val inFrames = 480
            val outFrames = 474
            val src = ByteArray(inFrames * 4)
            val dst = ByteArray(outFrames * 4)
            for (i in 0 until inFrames) {
                val sample = (sin(2.0 * Math.PI * 440.0 * i / SAMPLE_RATE) * 16000.0)
                    .toInt().coerceIn(-32768, 32767)
                val off = i * 4
                src[off] = (sample and 0xFF).toByte()
                src[off + 1] = ((sample ushr 8) and 0xFF).toByte()
                src[off + 2] = (sample and 0xFF).toByte()
                src[off + 3] = ((sample ushr 8) and 0xFF).toByte()
            }
            timeCompressStereoPcm16(src, inFrames, outFrames, dst)
            var maxStep = 0
            var maxAmp = 0
            var prevS = ((dst[1].toInt() shl 8) or (dst[0].toInt() and 0xFF))
            for (i in 0 until outFrames) {
                val off = i * 4
                val s = ((dst[off + 1].toInt() shl 8) or (dst[off].toInt() and 0xFF))
                val a = abs(s)
                if (a > maxAmp) maxAmp = a
                val d = abs(s - prevS)
                if (d > maxStep) maxStep = d
                prevS = s
            }
            val shrinkOk = maxAmp in 12000..16500 && maxStep < 1500

            // 3) Crossfade step discontinuity elimination check (-12000 -> +12000 over 64 frames)
            val xBuf = ByteArray(64 * 4)
            for (i in 0 until 64) {
                val off = i * 4
                val v = 12000
                xBuf[off] = (v and 0xFF).toByte()
                xBuf[off + 1] = ((v ushr 8) and 0xFF).toByte()
                xBuf[off + 2] = (v and 0xFF).toByte()
                xBuf[off + 3] = ((v ushr 8) and 0xFF).toByte()
            }
            applyStereoCrossfadeInPlace(xBuf, 64, -12000, -12000, 64)
            val s0 = ((xBuf[1].toInt() shl 8) or (xBuf[0].toInt() and 0xFF))
            val s63 = ((xBuf[63 * 4 + 1].toInt() shl 8) or (xBuf[63 * 4].toInt() and 0xFF))
            val xfadeOk = s0 in -11800..-11400 && s63 in 11400..11800

            // 4) Pre-fill guard: while playHead has not yet advanced (0), never drop packets
            val prefillAdvancing = isPlayHeadActivelyAdvancingHelper(0L, 0L, SystemClock.uptimeMillis())
            val prefillOk = !prefillAdvancing

            // 5) Cubic float time-compression check (480 -> 479 frames of 1kHz stereo sine)
            val cIn = 480
            val cOut = 479
            val cSrc = FloatArray(cIn * 2)
            val cDst = FloatArray(cOut * 2)
            for (i in 0 until cIn) {
                val v = (sin(2.0 * Math.PI * 1000.0 * i / SAMPLE_RATE) * 0.7).toFloat()
                cSrc[i * 2] = v
                cSrc[i * 2 + 1] = -v
            }
            timeCompressStereoFloatCubic(cSrc, cIn, cOut, cDst)
            var cMaxAmp = 0f
            var cMaxStep = 0f
            var cFinite = true
            var cPrev = cDst[0]
            for (i in 0 until cOut) {
                val lv = cDst[i * 2]
                val rv = cDst[i * 2 + 1]
                if (!lv.isFinite() || !rv.isFinite()) cFinite = false
                if (abs(lv) > cMaxAmp) cMaxAmp = abs(lv)
                val step = abs(lv - cPrev)
                if (step > cMaxStep) cMaxStep = step
                cPrev = lv
            }
            val cubicOk = cFinite && cMaxAmp in 0.65f..0.75f && cMaxStep < 0.14f

            // 6) Program-loudness unity preservation (-12 dBFS music stays locked at ~1.0x gain)
            val musicBuf = ByteArray(480 * 4)
            val floatWork = FloatArray(480 * 2)
            val peakWork = FloatArray(480)
            for (i in 0 until 480) {
                // Crest ~3.4 (0.85 peak, ~0.25 RMS) simulating dynamic mastered music
                val env = if (i % 48 == 0) 0.85 else 0.25
                val s = (sin(2.0 * Math.PI * 440.0 * i / SAMPLE_RATE) * env * 32767.0)
                    .toInt().coerceIn(-32768, 32767)
                val off = i * 4
                musicBuf[off] = (s and 0xFF).toByte()
                musicBuf[off + 1] = ((s ushr 8) and 0xFF).toByte()
                musicBuf[off + 2] = (s and 0xFF).toByte()
                musicBuf[off + 3] = ((s ushr 8) and 0xFF).toByte()
            }
            val unitySt = HostAudioDspState()
            repeat(200) {
                decodeWireStereoToFloat(TYPE_SPEAKER, musicBuf, musicBuf.size, floatWork)
                processStereoFloatLoudnessAndLimit(floatWork, 480, 100, true, unitySt, null, peakWork)
            }
            val unityOk = unitySt.agcGain in 1.0f..1.02f

            // 7) Quiet-signal smooth boost (-32 dBFS speech lifts > 1.8x without clipping)
            val quietBuf = ByteArray(480 * 4)
            for (i in 0 until 480) {
                val s = (sin(2.0 * Math.PI * 300.0 * i / SAMPLE_RATE) * 0.025 * 32767.0)
                    .toInt().coerceIn(-32768, 32767)
                val off = i * 4
                quietBuf[off] = (s and 0xFF).toByte()
                quietBuf[off + 1] = ((s ushr 8) and 0xFF).toByte()
                quietBuf[off + 2] = (s and 0xFF).toByte()
                quietBuf[off + 3] = ((s ushr 8) and 0xFF).toByte()
            }
            val quietSt = HostAudioDspState()
            var quietMaxOut = 0f
            repeat(800) {
                decodeWireStereoToFloat(TYPE_SPEAKER, quietBuf, quietBuf.size, floatWork)
                processStereoFloatLoudnessAndLimit(floatWork, 480, 100, true, quietSt, null, peakWork)
                for (k in 0 until 480 * 2) {
                    val a = abs(floatWork[k])
                    if (a > quietMaxOut) quietMaxOut = a
                }
            }
            val quietOk = quietSt.agcGain > 1.8f && quietMaxOut <= 1.0f

            // 8) Playhead flush-rebase invariance (0L and non-zero 123456L both yield queued==0, no false wrap)
            var rebaseOk = true
            for (headAfterFlush in longArrayOf(0L, 123456L)) {
                val raw0R = headAfterFlush and 0xFFFFFFFFL
                val writtenR = raw0R
                val (rNext, monoNext) = advanceMonotonicPlayHead(raw0R.toInt(), raw0R, 0L)
                if (rNext != raw0R || (writtenR - monoNext) != 0L) {
                    rebaseOk = false
                }
            }

            // 9) Float32 wire decode & +1.06f true-peak linear headroom preservation check
            val f32Bytes = ByteArray(480 * 8)
            val f32bb = ByteBuffer.wrap(f32Bytes).order(ByteOrder.LITTLE_ENDIAN)
            for (i in 0 until 480) {
                val env = if (i % 64 == 0) 1.06f else 0.25f
                val v = (sin(2.0 * Math.PI * 440.0 * i / SAMPLE_RATE) * env).toFloat()
                // Force exact +1.06f peak at i==16 to verify pure linear scaling without limiter
                val lv = if (i == 16) 1.06f else v
                val rv = if (i == 16) -1.06f else -v
                f32bb.putFloat(i * 8, lv)
                f32bb.putFloat(i * 8 + 4, rv)
            }
            val f32St = HostAudioDspState()
            decodeWireStereoToFloat(TYPE_SPEAKER_F32, f32Bytes, f32Bytes.size, floatWork)
            processStereoFloatLoudnessAndLimit(floatWork, 480, 100, true, f32St, null, peakWork)
            val expectedPeak = 1.06f * UNITY_HEADROOM_GAIN
            val peakErr = maxOf(abs(floatWork[16 * 2] - expectedPeak), abs(floatWork[16 * 2 + 1] + expectedPeak))
            val f32HeadroomOk = f32St.agcGain in 1.0f..1.001f && f32St.limEnv >= 0.9999f && peakErr <= 0.002f

            // 10) Route-map JSON parsing and latest-opened-window tie-breaking check
            val parsedMap = parseRouteMapJson(
                "{\"mode\":\"split\",\"single_anchor_window_id\":\"\",\"routes\":[" +
                    "{\"route_id\":0,\"window_id\":\"\",\"kind\":\"residual\"}," +
                    "{\"route_id\":2,\"window_id\":\"0x200\",\"kind\":\"app\",\"pid\":1234}]}"
            )
            val routeMapOk = parsedMap != null &&
                parsedMap.mode == "split" &&
                parsedMap.routes.size == 2 &&
                parsedMap.routes[1].routeId == 2 &&
                parsedMap.routes[1].windowId == "0x200"
            val latestWinOk = pickLatestOpenWindowId(
                listOf(
                    StreamWindowRegistry.OpenAppWindowOrder("0x100", 1L),
                    StreamWindowRegistry.OpenAppWindowOrder("0x200", 5L),
                    StreamWindowRegistry.OpenAppWindowOrder("0x150", 3L),
                )
            ) == "0x200"

            // 11) Scoped spatial audio routing truth table & canonical app key normalization
            val routingOk =
                SpatialAudioPrefs.shouldRequestPerAppRoutingHelper(true, true, true) &&
                    SpatialAudioPrefs.shouldRequestPerAppRoutingHelper(true, true, false) &&
                    SpatialAudioPrefs.shouldRequestPerAppRoutingHelper(true, false, true) &&
                    !SpatialAudioPrefs.shouldRequestPerAppRoutingHelper(true, false, false) &&
                    !SpatialAudioPrefs.shouldRequestPerAppRoutingHelper(false, true, true)
            val appKeyOk =
                SpatialAudioPrefs.canonicalAppKeyForWindow("chrome.exe", "Music") == "proc:chrome" &&
                    SpatialAudioPrefs.canonicalAppKeyForWindow("Discord.exe", "Voice") == "proc:discord" &&
                    SpatialAudioPrefs.canonicalAppKeyForWindow("ApplicationFrameHost.exe", "Settings", "Windows.ImmersiveControlPanel") == "tb:windows.immersivecontrolpanel"

            val ok = wrapOk && shrinkOk && xfadeOk && prefillOk && cubicOk && unityOk && quietOk && rebaseOk && f32HeadroomOk && routeMapOk && latestWinOk && routingOk && appKeyOk
            lastSelfTestDiag = "ok=$ok wrapDelta=$wrapDelta shrinkOut=$outFrames xfade0=$s0 prefillGuard=$prefillOk cubic=$cubicOk unity=${String.format("%.3f", unitySt.agcGain)} quiet=${String.format("%.3f", quietSt.agcGain)} rebase=$rebaseOk f32Hdr=$f32HeadroomOk routeMap=$routeMapOk latestWin=$latestWinOk routing=$routingOk appKey=$appKeyOk"
            Log.i(TAG, "runLowLatencySelfTest: $lastSelfTestDiag")
            ok
        } catch (t: Throwable) {
            lastSelfTestDiag = "err:${t.javaClass.simpleName}:${t.message}"
            Log.w(TAG, "runLowLatencySelfTest failed: $lastSelfTestDiag")
            false
        }
    }

    internal fun isPlayHeadActivelyAdvancingHelper(
        prevObservedMonoHead: Long,
        lastAdvanceUptimeMs: Long,
        nowUptimeMs: Long
    ): Boolean = prevObservedMonoHead > 0L && (nowUptimeMs - lastAdvanceUptimeMs) <= 250L

    fun isActiveForOtherHost(hostKey: String): Boolean {
        return sessions.entries.any { (k, s) -> k != hostKey && (s.speakerOn || s.micOn) }
    }

    fun isMicActiveOnOtherHost(hostKey: String): Boolean {
        return sessions.entries.any { (k, s) -> k != hostKey && s.micOn }
    }

    fun activeMicHostName(): String {
        val entry = sessions.entries.firstOrNull { it.value.micOn } ?: return ""
        return entry.value.hostName.ifEmpty { entry.key }
    }

    fun otherActiveAudioHostNames(excludeHostKey: String): List<String> {
        return sessions.entries
            .filter { (k, s) -> k != excludeHostKey && (s.speakerOn || s.micOn) }
            .map { (k, s) -> s.hostName.ifEmpty { k } }
    }

    fun updateConfig(
        ip: String,
        port: Int,
        token: String,
        spk: Boolean,
        mic: Boolean,
        mutePc: Boolean,
        context: Context? = null,
        hostId: String = "",
        hostName: String = ""
    ) {
        if (context != null) {
            appContextRef = context.applicationContext
        }
        val key = hostId.ifEmpty { ip }
        if (key.isEmpty()) return
        lastSelectedHostId = key
        mutePcOn = mutePc

        // Microphone capture stays exclusive to a single target PC so speech is never
        // unknowingly broadcast to multiple computers simultaneously.
        if (mic) {
            activeMicHostKey = key
            for ((otherKey, other) in sessions.entries) {
                if (otherKey != key && other.micOn) {
                    if (other.speakerOn) {
                        other.reconfigure(other.ip, other.port, other.token, true, false, other.mutePc, other.hostName)
                    } else {
                        sessions.remove(otherKey, other)
                        other.stop()
                    }
                }
            }
        } else if (activeMicHostKey == key) {
            activeMicHostKey = sessions.entries.firstOrNull { it.key != key && it.value.micOn }?.key ?: ""
        }

        if (!spk && !mic) {
            stopHost(key)
            return
        }

        val existing = sessions[key]
        if (existing != null) {
            existing.reconfigure(ip, port, token, spk, mic, mutePc, hostName)
        } else {
            val session = HostAudioSession(
                hostKey = key,
                ip = ip,
                port = port,
                token = token,
                hostName = hostName,
                speakerOn = spk,
                micOn = mic,
                mutePc = mutePc
            )
            sessions[key] = session
            session.start()
        }
        syncSharedMicCapture()
        notifyListeners()
    }

    fun notifyTransportSwitched(
        newIp: String,
        newToken: String,
        context: Context? = null,
        hostId: String = ""
    ) {
        if (context != null) {
            appContextRef = context.applicationContext
        }
        if (newIp.isEmpty()) return
        if (hostId.isNotEmpty()) {
            sessions[hostId]?.onTransportSwitched(newIp, newToken)
        } else {
            for (s in sessions.values) {
                s.onTransportSwitched(newIp, newToken)
            }
        }
    }

    fun stopHost(hostKey: String) {
        if (hostKey.isEmpty()) return
        val removed = sessions.remove(hostKey)
        removed?.stop()
        if (activeMicHostKey == hostKey) {
            activeMicHostKey = sessions.entries.firstOrNull { it.value.micOn }?.key ?: ""
        }
        syncSharedMicCapture()
        notifyListeners()
    }

    fun stopAll() {
        activeMicHostKey = ""
        val keys = sessions.keys.toList()
        for (k in keys) {
            val removed = sessions.remove(k)
            removed?.stop()
        }
        syncSharedMicCapture()
        notifyListeners()
    }

    @SuppressLint("MissingPermission")
    private fun openBestMicAudioRecord(): Pair<AudioRecord, Int>? {
        val framesPerChunk = SAMPLE_RATE / 50
        val minMonoBytes = AudioRecord.getMinBufferSize(
            SAMPLE_RATE,
            AudioFormat.CHANNEL_IN_MONO,
            AudioFormat.ENCODING_PCM_16BIT
        ).coerceAtLeast(framesPerChunk * 2 * 4)

        val quadMask = 0x0F // XREAL AURA USB quad mic (AUDIO_CHANNEL_INDEX_MASK_4 = 0x8000000F)
        val quadSources = intArrayOf(
            MediaRecorder.AudioSource.VOICE_RECOGNITION,
            MediaRecorder.AudioSource.MIC,
        )
        for (src in quadSources) {
            var candidate: AudioRecord? = null
            try {
                val fmt = AudioFormat.Builder()
                    .setSampleRate(SAMPLE_RATE)
                    .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                    .setChannelIndexMask(quadMask)
                    .build()
                candidate = AudioRecord.Builder()
                    .setAudioSource(src)
                    .setAudioFormat(fmt)
                    .setBufferSizeInBytes(minMonoBytes * 4)
                    .build()
                if (candidate.state == AudioRecord.STATE_INITIALIZED && candidate.channelCount == 4) {
                    Log.i(TAG, "Opened 4ch quad mic AudioRecord (source=$src)")
                    return candidate to 4
                }
            } catch (_: Throwable) {
            }
            try {
                candidate?.release()
            } catch (_: Throwable) {
            }
        }

        val monoSources = intArrayOf(
            MediaRecorder.AudioSource.VOICE_RECOGNITION,
            MediaRecorder.AudioSource.VOICE_COMMUNICATION,
            MediaRecorder.AudioSource.MIC,
        )
        for (src in monoSources) {
            var candidate: AudioRecord? = null
            try {
                candidate = AudioRecord(
                    src,
                    SAMPLE_RATE,
                    AudioFormat.CHANNEL_IN_MONO,
                    AudioFormat.ENCODING_PCM_16BIT,
                    minMonoBytes
                )
                if (candidate.state == AudioRecord.STATE_INITIALIZED) {
                    Log.i(TAG, "Opened 1ch mic AudioRecord (source=$src)")
                    return candidate to 1
                }
            } catch (_: Throwable) {
            }
            try {
                candidate?.release()
            } catch (_: Throwable) {
            }
        }
        return null
    }

    @SuppressLint("MissingPermission")
    private fun syncSharedMicCapture() {
        synchronized(micLifecycleLock) {
            val targetSession = activeMicHostKey.takeIf { it.isNotEmpty() }
                ?.let { sessions[it] }
                ?.takeIf { it.micOn }
            val wantTap = (xrViewMicTapListener != null)

            if (targetSession == null && !wantTap) {
                val oldStop = sharedMicStop
                val oldThread = sharedMicThread
                sharedMicStop = null
                sharedMicThread = null
                oldStop?.set(true)
                try {
                    oldThread?.join(1500)
                } catch (_: Throwable) {
                }
                return
            }

            val curStop = sharedMicStop
            val curThread = sharedMicThread
            if (curThread != null && curThread.isAlive && curStop?.get() == false) {
                return
            }

            curStop?.set(true)
            try {
                curThread?.join(1500)
            } catch (_: Throwable) {
            }

            val stopFlag = AtomicBoolean(false)
            sharedMicStop = stopFlag
            sharedMicThread = thread(name = "Desk2XR-Mic-Shared", isDaemon = true) {
                try {
                    Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_AUDIO)
                } catch (_: Throwable) {
                    try {
                        Process.setThreadPriority(Process.THREAD_PRIORITY_AUDIO)
                    } catch (_: Throwable) {
                    }
                }
                var rec: AudioRecord? = null
                try {
                    val opened = openBestMicAudioRecord()
                    if (opened == null) {
                        Log.w(TAG, "Shared AudioRecord init failed")
                        return@thread
                    }
                    rec = opened.first
                    val chCount = opened.second.coerceAtLeast(1)
                    val framesPerChunk = MIC_CHUNK_BYTES / 2
                    val totalShorts = framesPerChunk * chCount
                    val rawSamples = ShortArray(totalShorts)
                    val monoWork = FloatArray(framesPerChunk)
                    val chSmoothEnergy = FloatArray(chCount)
                    var activeCh = 0
                    var curGain = 1.0f

                    rec.startRecording()
                    Log.i(TAG, "Shared AudioRecord started (ch=$chCount)")
                    val frame = ByteArray(8 + MIC_CHUNK_BYTES)
                    val tapBytes = ByteArray(MIC_CHUNK_BYTES)
                    val hdrBuf = ByteBuffer.wrap(frame, 0, 8).order(ByteOrder.LITTLE_ENDIAN)
                    while (!stopFlag.get()) {
                        var off = 0
                        while (off < totalShorts && !stopFlag.get()) {
                            val r = rec.read(rawSamples, off, totalShorts - off, AudioRecord.READ_BLOCKING)
                            if (r <= 0) break
                            off += r
                        }
                        if (off < chCount || stopFlag.get()) continue
                        val gotFrames = off / chCount

                        val prevCh = activeCh
                        if (chCount > 1) {
                            val sumSq = FloatArray(chCount)
                            for (f in 0 until gotFrames) {
                                val base = f * chCount
                                for (c in 0 until chCount) {
                                    val v = rawSamples[base + c].toFloat()
                                    sumSq[c] += v * v
                                }
                            }
                            var bestCh = prevCh
                            for (c in 0 until chCount) {
                                val meanSq = sumSq[c] / gotFrames.toFloat()
                                chSmoothEnergy[c] = chSmoothEnergy[c] * 0.82f + meanSq * 0.18f
                                if (chSmoothEnergy[c] > chSmoothEnergy[bestCh]) {
                                    bestCh = c
                                }
                            }
                            if (bestCh != prevCh &&
                                chSmoothEnergy[bestCh] > chSmoothEnergy[prevCh] * 1.35f + 25.0f
                            ) {
                                activeCh = bestCh
                            }
                        }

                        var monoSumSq = 0.0f
                        var peak = 0.0f
                        val crossfade = (chCount > 1 && activeCh != prevCh && gotFrames > 1)
                        for (f in 0 until gotFrames) {
                            val base = f * chCount
                            val s = if (crossfade) {
                                val t = f.toFloat() / (gotFrames - 1).toFloat()
                                rawSamples[base + prevCh].toFloat() * (1.0f - t) +
                                    rawSamples[base + activeCh].toFloat() * t
                            } else {
                                rawSamples[base + activeCh].toFloat()
                            }
                            monoWork[f] = s
                            monoSumSq += s * s
                            val asVal = abs(s)
                            if (asVal > peak) peak = asVal
                        }

                        val rms = sqrt(monoSumSq / gotFrames.toFloat())
                        val speechGain = (11000.0f / peak.coerceAtLeast(3200.0f)).coerceIn(1.0f, 3.4f)
                        val targetGain = when {
                            rms <= 28.0f -> 1.0f
                            rms < 90.0f -> 1.0f + (speechGain - 1.0f) * ((rms - 28.0f) / 62.0f)
                            else -> speechGain
                        }

                        val dstKey = activeMicHostKey
                        val userMicGain = userVolumeToLinearGain(getMicGainPercent(dstKey))
                        val masterMicGain = if (masterMicOn) userVolumeToLinearGain(masterMicGainPercent) else 0f
                        val effectiveMicGain = userMicGain * masterMicGain
                        val tapListener = xrViewMicTapListener
                        var outSumSq = 0.0f
                        var outPeak = 0.0f
                        for (f in 0 until gotFrames) {
                            curGain += (targetGain - curGain) * 0.008f
                            val speechSample = monoWork[f] * curGain
                            if (tapListener != null) {
                                var tv = speechSample
                                val tav = abs(tv)
                                if (tav > 24000.0f) {
                                    val sgn = if (tv >= 0.0f) 1.0f else -1.0f
                                    tv = sgn * (24000.0f + 8767.0f * tanh((tav - 24000.0f) / 8767.0f))
                                }
                                val tapPcm = tv.toInt().coerceIn(-32768, 32767)
                                val tOff = f * 2
                                tapBytes[tOff] = (tapPcm and 0xFF).toByte()
                                tapBytes[tOff + 1] = ((tapPcm ushr 8) and 0xFF).toByte()
                            }
                            var v = speechSample * effectiveMicGain
                            val av = abs(v)
                            if (av > 24000.0f) {
                                val sgn = if (v >= 0.0f) 1.0f else -1.0f
                                v = sgn * (24000.0f + 8767.0f * tanh((av - 24000.0f) / 8767.0f))
                            }
                            val pcm = v.toInt().coerceIn(-32768, 32767)
                            val pNorm = abs(pcm.toFloat()) / 32768.0f
                            outSumSq += pNorm * pNorm
                            if (pNorm > outPeak) outPeak = pNorm
                            val bOff = 8 + f * 2
                            frame[bOff] = (pcm and 0xFF).toByte()
                            frame[bOff + 1] = ((pcm ushr 8) and 0xFF).toByte()
                        }
                        if (pcvrMicMutedGate || !isMasterMicActive) {
                            liveMicMeterLevel = 0f
                            continue
                        }
                        val outRms = sqrt(outSumSq / gotFrames.toFloat())
                        liveMicMeterLevel = computePerceptualMeterLevel(outRms, outPeak)
                        liveMicMeterAtUptimeMs = SystemClock.uptimeMillis()

                        val payloadBytes = gotFrames * 2
                        if (tapListener != null) {
                            try {
                                tapListener.invoke(tapBytes, 0, gotFrames)
                            } catch (_: Throwable) {
                            }
                        }
                        hdrBuf.putInt(0, KDA1_MAGIC)
                        hdrBuf.putShort(4, TYPE_MIC.toShort())
                        hdrBuf.putShort(6, payloadBytes.toShort())
                        val dst = if (dstKey.isNotEmpty()) sessions[dstKey] else null
                        if (dst != null && dst.micOn) {
                            dst.sendMicFrame(frame, 8 + payloadBytes)
                        }
                    }
                } catch (t: Throwable) {
                    if (!stopFlag.get()) {
                        Log.w(TAG, "Shared mic send loop ended: ${t.message}")
                    }
                } finally {
                    try {
                        rec?.stop()
                    } catch (_: Throwable) {
                    }
                    try {
                        rec?.release()
                    } catch (_: Throwable) {
                    }
                    liveMicMeterLevel = 0f
                    Log.i(TAG, "Shared AudioRecord released")
                }
            }
        }
    }

    private class HostAudioSession(
        val hostKey: String,
        @Volatile var ip: String,
        @Volatile var port: Int,
        @Volatile var token: String,
        @Volatile var hostName: String,
        @Volatile var speakerOn: Boolean,
        @Volatile var micOn: Boolean,
        @Volatile var mutePc: Boolean
    ) {
        private val running = AtomicBoolean(false)
        private val reconnectRequested = AtomicBoolean(false)
        private val writeLock = Any()
        private var workerThread: Thread? = null

        @Volatile
        private var activeSocket: Socket? = null

        @Volatile
        private var activeOut: BufferedOutputStream? = null

        @Volatile
        var muxNegotiated: Boolean = false
            private set

        @Volatile
        var audioRouteMode: String = "single"
            private set

        @Volatile
        var singleAnchorWindowId: String = ""
            private set

        @Volatile
        private var lastSentControlJson: String = ""

        private val routeTargetWindowById = ConcurrentHashMap<Int, String>()
        private val routeSlots = ConcurrentHashMap<Int, RoutePlaybackSlot>()

        val activeRouteCount: Int
            get() = routeSlots.size

        @Volatile
        var liveSpkMeterLevel: Float = 0f

        @Volatile
        var lastSpkMeterUptimeMs: Long = 0L

        private fun primarySlot(): RoutePlaybackSlot? =
            routeSlots[0] ?: routeSlots.entries.minByOrNull { it.key }?.value

        val boundSpatialSig: String
            get() = primarySlot()?.boundSpatialSig.orEmpty()

        val lastTrackSpatialBehavior: Int
            get() = primarySlot()?.lastTrackSpatialBehavior ?: -1

        val lastTrackAnchoredFullSpace: Boolean
            get() = primarySlot()?.lastTrackAnchoredFullSpace ?: false

        val lastTrackPerfMode: Int
            get() = primarySlot()?.lastTrackPerfMode ?: -1

        val lastTrackEncoding: Int
            get() = primarySlot()?.lastTrackEncoding ?: AudioFormat.ENCODING_INVALID

        val lastWireFormat: String
            get() = primarySlot()?.lastWireFormat ?: "none"

        val currentAgcGain: Float
            get() = primarySlot()?.currentAgcGain ?: 1.0f

        val isIdlePaused: Boolean
            get() = routeSlots.values.isNotEmpty() && routeSlots.values.all { it.isIdlePaused }

        val lastTrackBufferFrames: Int
            get() = primarySlot()?.lastTrackBufferFrames ?: 0

        val lastTrackStartThresholdFrames: Int
            get() = primarySlot()?.lastTrackStartThresholdFrames ?: 0

        val livePlayHeadFrames: Long
            get() = primarySlot()?.livePlayHeadFrames ?: 0L

        val liveQueuedMs: Int
            get() = routeSlots.values.maxOfOrNull { it.liveQueuedMs } ?: 0

        val latencyTrimDrops: Long
            get() = routeSlots.values.sumOf { it.latencyTrimDrops }

        val latencySoftShrinkFrames: Long
            get() = routeSlots.values.sumOf { it.latencySoftShrinkFrames }

        private inner class RoutePlaybackSlot(val routeId: Int) {
            var track: AudioTrack? = null
            var boundTrackCtxRef: WeakReference<Context>? = null

            @Volatile
            var targetWindowId: String = ""

            val rebindTrackFlag = AtomicBoolean(false)

            @Volatile
            var boundSpatialSig: String = ""

            @Volatile
            var lastTrackSpatialBehavior: Int = -1

            @Volatile
            var lastTrackAnchoredFullSpace: Boolean = false

            @Volatile
            var lastTrackPerfMode: Int = -1

            @Volatile
            var lastTrackEncoding: Int = AudioFormat.ENCODING_INVALID

            @Volatile
            var lastWireFormat: String = "none"

            @Volatile
            var currentAgcGain: Float = 1.0f

            @Volatile
            var isIdlePaused: Boolean = false

            @Volatile
            var lastTrackBufferFrames: Int = 0

            @Volatile
            var lastTrackStartThresholdFrames: Int = 0

            @Volatile
            var livePlayHeadFrames: Long = 0L

            @Volatile
            var liveQueuedMs: Int = 0

            @Volatile
            var latencyTrimDrops: Long = 0L

            @Volatile
            var latencySoftShrinkFrames: Long = 0L

            @Volatile
            var slotMeterLevel: Float = 0f

            @Volatile
            var slotMeterUptimeMs: Long = 0L

            val dspState = HostAudioDspState()
            var writtenFrames = 0L
            var lastRawPlayHead = 0L
            var playHeadWrapOffset = 0L
            var prevObservedMonoHead = 0L
            var lastHeadAdvanceUptimeMs = 0L
            var lastAudibleUptimeMs = SystemClock.uptimeMillis()
            var drainingToTarget = false
            var needCrossfade = false
            var lastOutL = 0f
            var lastOutR = 0f
            var floatResampleBuf = FloatArray(4096 * 2)
            var fallbackPcm16Shorts: ShortArray? = null

            fun rebasePlayHead() {
                val rawHead = (runCatching { track?.playbackHeadPosition ?: 0 }.getOrDefault(0).toLong() and 0xFFFFFFFFL)
                lastRawPlayHead = rawHead
                playHeadWrapOffset = 0L
                writtenFrames = rawHead
                prevObservedMonoHead = rawHead
                lastHeadAdvanceUptimeMs = 0L
                livePlayHeadFrames = rawHead
                liveQueuedMs = 0
            }

            fun isPlayHeadActivelyAdvancing(): Boolean =
                isPlayHeadActivelyAdvancingHelper(
                    prevObservedMonoHead,
                    lastHeadAdvanceUptimeMs,
                    SystemClock.uptimeMillis()
                )

            fun queryTrackQueuedFrames(): Long {
                val t = track ?: return 0L
                val rawInt = try {
                    t.playbackHeadPosition
                } catch (_: Throwable) {
                    return 0L
                }
                val (rawU, monoHead) = advanceMonotonicPlayHead(rawInt, lastRawPlayHead, playHeadWrapOffset)
                lastRawPlayHead = rawU
                playHeadWrapOffset = monoHead - rawU
                livePlayHeadFrames = monoHead
                if (monoHead > prevObservedMonoHead) {
                    prevObservedMonoHead = monoHead
                    lastHeadAdvanceUptimeMs = SystemClock.uptimeMillis()
                }
                return (writtenFrames - monoHead).coerceAtLeast(0L)
            }

            fun pauseIdle(reason: String) {
                val activeT = track ?: return
                if (isIdlePaused) return
                runCatching {
                    activeT.pause()
                    activeT.flush()
                }
                rebasePlayHead()
                isIdlePaused = true
                drainingToTarget = false
                needCrossfade = false
                slotMeterLevel = 0f
                Log.i(TAG, "Paused idle silent AudioTrack host=$hostKey route=$routeId ($reason)")
            }

            fun writeTrackSamples(samples: FloatArray, frameCount: Int): Int {
                val activeTrack = track ?: return 0
                val floatCount = frameCount * 2
                return if (lastTrackEncoding == AudioFormat.ENCODING_PCM_FLOAT) {
                    val writtenFloats = activeTrack.write(samples, 0, floatCount, AudioTrack.WRITE_NON_BLOCKING)
                    if (writtenFloats > 0) writtenFrames += (writtenFloats / 2).toLong()
                    writtenFloats
                } else {
                    if (fallbackPcm16Shorts == null || fallbackPcm16Shorts!!.size < floatCount) {
                        fallbackPcm16Shorts = ShortArray(floatCount)
                    }
                    val shorts = fallbackPcm16Shorts!!
                    for (i in 0 until floatCount) {
                        shorts[i] = (samples[i] * 32767.0f).roundToInt().coerceIn(-32768, 32767).toShort()
                    }
                    val writtenShorts = activeTrack.write(shorts, 0, floatCount, AudioTrack.WRITE_NON_BLOCKING)
                    if (writtenShorts > 0) writtenFrames += (writtenShorts / 2).toLong()
                    writtenShorts
                }
            }

            fun prerollSilenceFrames(silenceFrames: Int, silBufF: FloatArray, silBufS: ShortArray) {
                val activeTrack = track ?: return
                var rem = silenceFrames
                while (rem > 0) {
                    val chunkFrames = minOf(rem, silBufF.size / 2)
                    val chunkSamples = chunkFrames * 2
                    val written = if (lastTrackEncoding == AudioFormat.ENCODING_PCM_FLOAT) {
                        activeTrack.write(silBufF, 0, chunkSamples, AudioTrack.WRITE_NON_BLOCKING)
                    } else {
                        activeTrack.write(silBufS, 0, chunkSamples, AudioTrack.WRITE_NON_BLOCKING)
                    }
                    if (written <= 0) break
                    val wFrames = written / 2
                    writtenFrames += wFrames.toLong()
                    rem -= wFrames
                }
            }

            fun releaseTrack() {
                try {
                    track?.stop()
                    track?.release()
                } catch (_: Throwable) {
                }
                track = null
                boundTrackCtxRef = null
                isIdlePaused = false
                slotMeterLevel = 0f
                liveQueuedMs = 0
                livePlayHeadFrames = 0L
            }
        }

        private fun shouldPreferLauncherForUnmatchedAudio(): Boolean =
            muxNegotiated && perAppSpatialAudioOn

        private fun preferredPanelActivity(targetWindowId: String): Context? {
            val primaryId = primaryMonitorByHost[hostKey].orEmpty()
            return StreamWindowRegistry.preferredAudioActivityForHost(
                hostKey,
                primaryId,
                targetWindowId,
                preferLauncherWhenNoMonitor = shouldPreferLauncherForUnmatchedAudio()
            )
        }

        fun checkPanelAnchorChanged() {
            val primaryId = primaryMonitorByHost[hostKey].orEmpty()
            val preferLauncher = shouldPreferLauncherForUnmatchedAudio()
            val inFullSpace = FullSpaceSessionController.isFullSpaceActive
            for (slot in routeSlots.values) {
                val winId = slot.targetWindowId
                val desired = preferredPanelActivity(winId)
                val current = slot.boundTrackCtxRef?.get()
                val desiredSig = FullSpaceSessionController.currentSpatialAudioBindingSignature(
                    hostKey,
                    primaryId,
                    winId,
                    preferLauncherWhenNoMonitor = preferLauncher
                )
                val needRebind = if (inFullSpace) {
                    desired !== current || desiredSig != slot.boundSpatialSig
                } else {
                    // In Home Space, AudioTrack.Builder.setContext(panelCtx) does not pin
                    // playback to an unfocused Activity; recreating the track on unrelated
                    // window changes moves audio onto whichever Home Space window has focus.
                    desiredSig != slot.boundSpatialSig
                }
                if (needRebind) {
                    slot.rebindTrackFlag.set(true)
                }
            }
        }

        fun forceRebindTrack() {
            for (slot in routeSlots.values) {
                slot.rebindTrackFlag.set(true)
            }
        }

        fun enqueueRouteControlUpdate(force: Boolean = false) {
            if (!running.get() || !muxNegotiated) return
            routeControlExec.execute {
                sendRouteControlIfNeeded(force)
            }
        }

        private fun sendRouteControlIfNeeded(force: Boolean = false) {
            if (!running.get() || !muxNegotiated) return
            val openWins = StreamWindowRegistry.openAppWindowsOrderedForHost(hostKey)
            val hasMonitor = StreamWindowRegistry.openMonitorCountForHost(hostKey) > 0
            val effectiveWins = if (!hasMonitor && !perAppOnlyOpenWindowsOn) {
                val openIdSet = openWins.map { it.windowId }.toSet()
                val closedOff = SpatialAudioPrefs.knownClosedWindowsWithSpatialOff(
                    appContextRef,
                    hostKey,
                    openIdSet,
                )
                if (closedOff.isEmpty()) {
                    openWins
                } else {
                    openWins + closedOff.map { StreamWindowRegistry.OpenAppWindowOrder(it, 0L) }
                }
            } else {
                openWins
            }
            val spatialFlag = isPerAppSpatialRoutingSupportedForHost(hostKey, effectiveWins.map { it.windowId })
            val json = buildRouteControlJson(
                enabled = perAppSpatialAudioOn,
                spatial = spatialFlag,
                onlyOpenWindows = perAppOnlyOpenWindowsOn,
                hasMonitor = hasMonitor,
                orderedWindows = effectiveWins,
            )
            if (!force && json == lastSentControlJson) return
            val payload = json.toByteArray(Charsets.UTF_8)
            if (payload.size > 8192) return
            val pkt = ByteArray(8 + payload.size)
            ByteBuffer.wrap(pkt, 0, 8).order(ByteOrder.LITTLE_ENDIAN).apply {
                putInt(0, KDA1_MAGIC)
                putShort(4, TYPE_ROUTE_CONTROL.toShort())
                putShort(6, payload.size.toShort())
            }
            System.arraycopy(payload, 0, pkt, 8, payload.size)
            synchronized(writeLock) {
                val out = activeOut ?: return
                try {
                    out.write(pkt, 0, pkt.size)
                    out.flush()
                    lastSentControlJson = json
                } catch (_: Throwable) {
                }
            }
        }

        private fun refreshCombinedHostMeter(nowMs: Long) {
            var maxLvl = 0f
            for (slot in routeSlots.values) {
                if ((nowMs - slot.slotMeterUptimeMs) <= 240L && slot.slotMeterLevel > maxLvl) {
                    maxLvl = slot.slotMeterLevel
                }
            }
            liveSpkMeterLevel = maxLvl
            if (maxLvl > 0f) {
                lastSpkMeterUptimeMs = nowMs
            }
        }

        private fun releaseAllSlots() {
            for (slot in routeSlots.values) {
                slot.releaseTrack()
            }
            routeSlots.clear()
            routeTargetWindowById.clear()
            audioRouteMode = "single"
            singleAnchorWindowId = ""
            liveSpkMeterLevel = 0f
        }

        fun start() {
            if (!running.compareAndSet(false, true)) return
            workerThread = thread(name = "Desk2XR-Audio-$hostKey", isDaemon = true) {
                runLoop()
            }
        }

        fun reconfigure(
            newIp: String,
            newPort: Int,
            newToken: String,
            newSpk: Boolean,
            newMic: Boolean,
            newMutePc: Boolean,
            newHostName: String
        ) {
            val changed = ip != newIp ||
                port != newPort ||
                token != newToken ||
                speakerOn != newSpk ||
                micOn != newMic ||
                mutePc != newMutePc
            ip = newIp
            port = newPort
            token = newToken
            speakerOn = newSpk
            micOn = newMic
            mutePc = newMutePc
            if (newHostName.isNotEmpty()) hostName = newHostName
            if (changed) {
                reconnectRequested.set(true)
                closeActiveSocket()
            }
        }

        fun onTransportSwitched(newIp: String, newToken: String) {
            val effTok = if (newToken.isNotEmpty()) newToken else token
            if (ip != newIp || token != effTok) {
                ip = newIp
                token = effTok
                reconnectRequested.set(true)
                closeActiveSocket()
            }
        }

        fun stop() {
            running.set(false)
            closeActiveSocket()
            try {
                workerThread?.interrupt()
            } catch (_: Throwable) {
            }
            workerThread = null
        }

        private fun closeActiveSocket() {
            val sock = activeSocket
            activeSocket = null
            if (sock != null) {
                try {
                    sock.close()
                } catch (_: Throwable) {
                }
            }
        }

        private fun createAudioTrack(isUsbLoopback: Boolean, slot: RoutePlaybackSlot): AudioTrack? {
            val winId = slot.targetWindowId
            val preferLauncher = shouldPreferLauncherForUnmatchedAudio()
            val panelCtx = preferredPanelActivity(winId)
            val primaryId = primaryMonitorByHost[hostKey].orEmpty()
            val inFullSpace = FullSpaceSessionController.isFullSpaceActive
            val fullSpatialEnabled = FullSpaceSessionController.isSpatialAudioEnabledForRoute(hostKey, winId, panelCtx)
            val attrsBuilder = AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_MEDIA)
                .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
            var spatialBehaviorUsed = -1
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S_V2) {
                spatialBehaviorUsed = if (inFullSpace && !fullSpatialEnabled) {
                    AudioAttributes.SPATIALIZATION_BEHAVIOR_NEVER
                } else {
                    AudioAttributes.SPATIALIZATION_BEHAVIOR_AUTO
                }
                attrsBuilder.setSpatializationBehavior(spatialBehaviorUsed)
            }
            val attrs = attrsBuilder.build()
            slot.boundTrackCtxRef = panelCtx?.let { WeakReference(it) }
            slot.boundSpatialSig = FullSpaceSessionController.currentSpatialAudioBindingSignature(
                hostKey,
                primaryId,
                winId,
                preferLauncherWhenNoMonitor = preferLauncher
            )
            slot.rebindTrackFlag.set(false)
            slot.lastTrackSpatialBehavior = spatialBehaviorUsed
            slot.lastTrackAnchoredFullSpace = false

            fun buildTrackInstance(encoding: Int): Pair<AudioTrack, Boolean> {
                val bytesPerFrame = if (encoding == AudioFormat.ENCODING_PCM_FLOAT) 8 else 4
                val ringBufBytes = AudioTrack.getMinBufferSize(
                    SAMPLE_RATE,
                    AudioFormat.CHANNEL_OUT_STEREO,
                    encoding
                ).coerceAtLeast((SAMPLE_RATE * bytesPerFrame * 320) / 1000)
                val fmt = AudioFormat.Builder()
                    .setEncoding(encoding)
                    .setSampleRate(SAMPLE_RATE)
                    .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
                    .build()
                // Keep default PERFORMANCE_MODE_NONE so Android XR routes through DEEP_BUFFER
                // (32-bit mixing + speaker DSP EQ) instead of bypassing DSP via FAST|RAW.
                val tb = AudioTrack.Builder()
                    .setAudioAttributes(attrs)
                    .setAudioFormat(fmt)
                    .setBufferSizeInBytes(ringBufBytes)
                    .setTransferMode(AudioTrack.MODE_STREAM)
                    .setSessionId(AudioManager.AUDIO_SESSION_ID_GENERATE)
                var anchored = false
                if (inFullSpace) {
                    if (fullSpatialEnabled) {
                        anchored = FullSpaceSessionController.configureSpatialAudioIfAvailable(
                            hostKey,
                            primaryId,
                            tb,
                            winId,
                            preferLauncherWhenNoMonitor = preferLauncher
                        )
                    }
                } else {
                    // Home Space: attach target panel (or LauncherActivity when unmatched audio routes to Home).
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S && panelCtx != null) {
                        tb.setContext(panelCtx)
                    }
                }
                return tb.build() to anchored
            }

            return try {
                val (track, anchored, actualEnc) = try {
                    val (t, a) = buildTrackInstance(AudioFormat.ENCODING_PCM_FLOAT)
                    Triple(t, a, AudioFormat.ENCODING_PCM_FLOAT)
                } catch (floatErr: Throwable) {
                    Log.w(TAG, "AudioTrack PCM_FLOAT build failed for $hostKey route=${slot.routeId}, falling back to PCM_16BIT: ${floatErr.message}")
                    val (t, a) = buildTrackInstance(AudioFormat.ENCODING_PCM_16BIT)
                    Triple(t, a, AudioFormat.ENCODING_PCM_16BIT)
                }
                slot.lastTrackAnchoredFullSpace = anchored
                slot.lastTrackEncoding = runCatching { track.audioFormat }.getOrDefault(actualEnc)
                slot.lastTrackPerfMode = runCatching { track.performanceMode }.getOrDefault(-1)
                slot.lastTrackBufferFrames = runCatching { track.bufferSizeInFrames }.getOrDefault(0)
                val rawDesiredStartFrames = if (isUsbLoopback) 3072 else 3840
                val desiredStartFrames = if (slot.lastTrackBufferFrames > 0) {
                    rawDesiredStartFrames.coerceIn(1, slot.lastTrackBufferFrames)
                } else {
                    rawDesiredStartFrames
                }
                var effectiveStartFrames = desiredStartFrames
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                    effectiveStartFrames = runCatching {
                        track.setStartThresholdInFrames(desiredStartFrames)
                    }.getOrElse {
                        runCatching { track.startThresholdInFrames }.getOrDefault(effectiveStartFrames)
                    }
                }
                slot.lastTrackStartThresholdFrames = effectiveStartFrames
                slot.isIdlePaused = false
                track.play()
                Log.i(
                    TAG,
                    "AudioTrack built host=$hostKey route=${slot.routeId} win='$winId' appKey='${SpatialAudioPrefs.resolveAppKeyForWindowId(hostKey, winId)}' preferLauncher=$preferLauncher inFull=$inFullSpace fullSpatialOn=$fullSpatialEnabled behavior=$spatialBehaviorUsed anchoredFull=$anchored perfMode=${slot.lastTrackPerfMode} encoding=${slot.lastTrackEncoding} bufFrames=${slot.lastTrackBufferFrames} startThresh=${slot.lastTrackStartThresholdFrames} sig=${slot.boundSpatialSig}"
                )
                track
            } catch (t: Throwable) {
                Log.w(TAG, "AudioTrack init failed for $hostKey route=${slot.routeId}: ${t.message}")
                null
            }
        }

        private fun applyRouteMap(parsed: ParsedRouteMap) {
            audioRouteMode = parsed.mode
            singleAnchorWindowId = parsed.singleAnchorWindowId
            if (parsed.mode == "single") {
                val toRemove = routeSlots.keys.filter { it > 0 }
                for (rid in toRemove) {
                    routeSlots.remove(rid)?.releaseTrack()
                }
                routeTargetWindowById.clear()
                if (parsed.singleAnchorWindowId.isNotEmpty()) {
                    routeTargetWindowById[0] = parsed.singleAnchorWindowId
                }
                val slot0 = routeSlots[0]
                if (slot0 != null) {
                    if (slot0.targetWindowId != parsed.singleAnchorWindowId) {
                        slot0.targetWindowId = parsed.singleAnchorWindowId
                        slot0.rebindTrackFlag.set(true)
                    }
                }
                Log.i(TAG, "AudioRouteMap host=$hostKey mode=single anchor='${parsed.singleAnchorWindowId}'")
            } else {
                val nextMap = HashMap<Int, String>()
                for (r in parsed.routes) {
                    nextMap[r.routeId] = if (r.kind == "app") r.windowId else ""
                }
                val activeIds = nextMap.keys
                val toRemove = routeSlots.keys.filter { it > 0 && it !in activeIds }
                for (rid in toRemove) {
                    routeSlots.remove(rid)?.releaseTrack()
                }
                routeTargetWindowById.clear()
                routeTargetWindowById.putAll(nextMap)
                for ((rid, winId) in nextMap) {
                    val slot = routeSlots[rid] ?: continue
                    if (slot.targetWindowId != winId) {
                        slot.targetWindowId = winId
                        slot.rebindTrackFlag.set(true)
                    }
                }
                if (0 !in activeIds) {
                    routeSlots.remove(0)?.releaseTrack()
                }
                Log.i(TAG, "AudioRouteMap host=$hostKey mode=split routes=$nextMap")
            }
        }

        private fun runLoop() {
            try {
                Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_AUDIO)
            } catch (_: Throwable) {
                try {
                    Process.setThreadPriority(Process.THREAD_PRIORITY_AUDIO)
                } catch (_: Throwable) {
                }
            }
            var backoffMs = 400L
            while (running.get() && (speakerOn || micOn)) {
                val curIp = ip
                val curPort = port
                val curTok = token
                val curSpk = speakerOn
                val curMic = micOn
                val curMutePc = mutePc
                if (curIp.isEmpty() || (!curSpk && !curMic)) {
                    break
                }
                reconnectRequested.set(false)
                muxNegotiated = false
                lastSentControlJson = ""

                val isUsbLoopback = (curIp == "127.0.0.1" || curIp == "localhost")
                fun resolveThresholds(slot: RoutePlaybackSlot): Triple<Long, Long, Long> {
                    val defaultFloor = if (isUsbLoopback) 3072L else 3840L
                    val floorFrames = slot.lastTrackStartThresholdFrames.toLong().coerceAtLeast(defaultFloor)
                    val tFrames = floorFrames + 960L // 84ms USB / 100ms Wi-Fi
                    val sFrames = tFrames + 3360L // +70ms jitter deadband (154ms USB / 170ms Wi-Fi)
                    val hFrames = sFrames + 4320L // +90ms before hard drain (244ms USB / 260ms Wi-Fi < 320ms ring)
                    return Triple(tFrames, sFrames, hFrames)
                }

                var sock: Socket? = null

                try {
                    val s = Desk2XRNet.connectTcp(curIp, curPort, 4000) { cs ->
                        cs.tcpNoDelay = true
                        try {
                            cs.trafficClass = 0x10 // IPTOS_LOWDELAY for Wi-Fi WMM AC_VO/VI prioritization
                        } catch (_: Throwable) {
                        }
                        activeSocket = cs
                    }
                    s.tcpNoDelay = true
                    sock = s
                    activeSocket = s
                    s.soTimeout = 15000

                    val out = BufferedOutputStream(s.getOutputStream(), 8192)
                    val encTok = URLEncoder.encode(curTok, "UTF-8")
                    val req = "GET /audio?spk=${if (curSpk) 1 else 0}&mic=${if (curMic) 1 else 0}&mute_pc=${if (curMutePc) 1 else 0}&fmt=f32&mux=1&token=$encTok HTTP/1.1\r\n" +
                        "Host: $curIp:$curPort\r\n" +
                        "Connection: keep-alive\r\n\r\n"
                    out.write(req.toByteArray(Charsets.US_ASCII))
                    out.flush()

                    val inStream = BufferedInputStream(s.getInputStream(), 32768)
                    val statusLine = readAsciiLine(inStream) ?: throw EOFException("Empty HTTP response")
                    if (!statusLine.contains(" 200 ")) {
                        throw IllegalStateException("Audio HTTP status: $statusLine")
                    }
                    var serverMux = false
                    while (true) {
                        val hdrLine = readAsciiLine(inStream) ?: throw EOFException("Truncated HTTP headers")
                        if (hdrLine.isEmpty()) break
                        val colon = hdrLine.indexOf(':')
                        if (colon > 0) {
                            val name = hdrLine.substring(0, colon).trim()
                            val value = hdrLine.substring(colon + 1).trim()
                            if (name.equals("X-Desk2XR-Audio-Mux", ignoreCase = true) && value == "1") {
                                serverMux = true
                            }
                        }
                    }

                    muxNegotiated = serverMux
                    if (muxNegotiated) {
                        checkPanelAnchorChanged()
                    }
                    backoffMs = 400L
                    Log.i(TAG, "Connected audio stream host=$hostKey ($curIp:$curPort) spk=$curSpk mic=$curMic usb=$isUsbLoopback reqFmt=f32 mux=$muxNegotiated")

                    synchronized(writeLock) {
                        activeOut = out
                    }
                    if (muxNegotiated) {
                        enqueueRouteControlUpdate(force = true)
                    }

                    val hdrBytes = ByteArray(12)
                    val hdrBuf = ByteBuffer.wrap(hdrBytes).order(ByteOrder.LITTLE_ENDIAN)
                    var payloadBuf = ByteArray(16384)
                    var floatPayloadBuf = FloatArray(4096 * 2)
                    var workPeakEnv = FloatArray(4096)
                    val silencePrerollBuf = FloatArray(4096 * 2)
                    val silencePrerollShorts = ShortArray(4096 * 2)
                    var tapPcm16Buf: ByteArray? = null

                    while (running.get() && !reconnectRequested.get() && (speakerOn || micOn)) {
                        try {
                            readFully(inStream, hdrBytes, 8)
                        } catch (_: SocketTimeoutException) {
                            if (!speakerOn) {
                                continue
                            }
                            throw SocketTimeoutException("Speaker stream timeout")
                        }
                        val magic = hdrBuf.getInt(0)
                        val type: Int
                        val plen: Int
                        val routeId: Int
                        if (magic == KDA1_MAGIC) {
                            type = hdrBuf.getShort(4).toInt() and 0xFFFF
                            plen = hdrBuf.getShort(6).toInt() and 0xFFFF
                            routeId = 0
                        } else if (magic == KDA2_MAGIC) {
                            readFully(inStream, hdrBytes, 8, 4)
                            type = hdrBuf.getShort(4).toInt() and 0xFFFF
                            plen = hdrBuf.getShort(6).toInt() and 0xFFFF
                            routeId = hdrBuf.getInt(8)
                        } else {
                            throw IllegalStateException("Invalid KDA magic: 0x${Integer.toHexString(magic)}")
                        }

                        if (plen > payloadBuf.size) {
                            payloadBuf = ByteArray(plen)
                        }
                        if (plen > 0) {
                            readFully(inStream, payloadBuf, plen)
                        }

                        if (magic == KDA1_MAGIC && type == 0) {
                            val nowHb = SystemClock.uptimeMillis()
                            for (slot in routeSlots.values) {
                                if (!slot.isIdlePaused && (nowHb - slot.lastAudibleUptimeMs) >= IDLE_SILENCE_PAUSE_MS) {
                                    slot.pauseIdle("heartbeat")
                                }
                            }
                            refreshCombinedHostMeter(nowHb)
                            continue
                        }

                        if (magic == KDA1_MAGIC && type == TYPE_ROUTE_MAP && plen > 0) {
                            val json = String(payloadBuf, 0, plen, Charsets.UTF_8)
                            parseRouteMapJson(json)?.let { applyRouteMap(it) }
                            continue
                        }

                        if (magic == KDA2_MAGIC && type == TYPE_ROUTE_SILENT) {
                            routeSlots[routeId]?.pauseIdle("dtx")
                            refreshCombinedHostMeter(SystemClock.uptimeMillis())
                            continue
                        }

                        val isSpeakerPkt = (type == TYPE_SPEAKER && plen >= 4) ||
                            (type == TYPE_SPEAKER_F32 && plen >= 8 && (plen and 7) == 0)
                        if (isSpeakerPkt && speakerOn) {
                            val activeType = type
                            val activePlen = plen
                            val activeBpf = if (activeType == TYPE_SPEAKER_F32) 8 else 4
                            val inFrames = activePlen / activeBpf
                            if (inFrames <= 0) continue

                            val slot = routeSlots.computeIfAbsent(routeId) { rid ->
                                RoutePlaybackSlot(rid).also {
                                    it.targetWindowId = routeTargetWindowById[rid]
                                        ?: if (rid == 0 && audioRouteMode == "single") singleAnchorWindowId else ""
                                }
                            }

                            if (slot.track == null || slot.rebindTrackFlag.getAndSet(false)) {
                                slot.releaseTrack()
                                slot.track = createAudioTrack(isUsbLoopback, slot)
                                slot.isIdlePaused = false
                                slot.lastAudibleUptimeMs = SystemClock.uptimeMillis()
                                slot.rebasePlayHead()
                                slot.drainingToTarget = false
                                slot.needCrossfade = false
                                slot.lastOutL = 0f
                                slot.lastOutR = 0f
                            }

                            slot.lastWireFormat = if (activeType == TYPE_SPEAKER_F32) "f32" else "s16"
                            if (floatPayloadBuf.size < inFrames * 2) {
                                floatPayloadBuf = FloatArray(inFrames * 2)
                            }
                            if (workPeakEnv.size < inFrames) {
                                workPeakEnv = FloatArray(inFrames)
                            }
                            val spkTap = xrViewOtherSpeakerTap
                            val tapByteLen = inFrames * 4
                            val activeTapBuf = if (spkTap != null) {
                                if (tapPcm16Buf == null || tapPcm16Buf!!.size < tapByteLen) {
                                    tapPcm16Buf = ByteArray(tapByteLen)
                                }
                                tapPcm16Buf
                            } else {
                                null
                            }

                            // Disable independent per-track AGC in split mode so intentional relative app volumes stay intact.
                            val useAutoNorm = (audioRouteMode != "split") && autoNormalizeOn
                            decodeWireStereoToFloat(activeType, payloadBuf, activePlen, floatPayloadBuf)
                            val vol = getVolumePercent(hostKey)
                            val masterGain = if (masterSpeakerOn) userVolumeToLinearGain(masterVolumePercent) else 0f
                            val (spkLvl, rawPeak) = processStereoFloatLoudnessAndLimit(
                                floatPayloadBuf,
                                inFrames,
                                vol,
                                useAutoNorm,
                                slot.dspState,
                                activeTapBuf,
                                workPeakEnv,
                                masterGain = masterGain
                            )
                            slot.currentAgcGain = slot.dspState.agcGain
                            val nowMs = SystemClock.uptimeMillis()
                            slot.slotMeterLevel = spkLvl
                            slot.slotMeterUptimeMs = nowMs
                            refreshCombinedHostMeter(nowMs)
                            if (spkTap != null && activeTapBuf != null) {
                                try {
                                    spkTap.onSpeakerPcm(hostKey, curIp, curTok, routeId, activeTapBuf, tapByteLen)
                                } catch (_: Throwable) {
                                }
                            }

                            if (slot.track == null) continue

                            if (rawPeak >= SILENCE_PEAK_THRESHOLD) {
                                slot.lastAudibleUptimeMs = nowMs
                                if (slot.isIdlePaused) {
                                    slot.rebasePlayHead()
                                    val prerollFrames = (slot.lastTrackStartThresholdFrames - inFrames).coerceAtLeast(1024)
                                    slot.prerollSilenceFrames(prerollFrames, silencePrerollBuf, silencePrerollShorts)
                                    slot.writeTrackSamples(floatPayloadBuf, inFrames)
                                    runCatching { slot.track?.play() }
                                    slot.isIdlePaused = false
                                    slot.drainingToTarget = false
                                    slot.needCrossfade = false
                                    val lastOff = (inFrames - 1) * 2
                                    slot.lastOutL = floatPayloadBuf[lastOff]
                                    slot.lastOutR = floatPayloadBuf[lastOff + 1]
                                    Log.i(TAG, "Resumed AudioTrack host=$hostKey route=$routeId preroll=$prerollFrames wire=${slot.lastWireFormat}")
                                    continue
                                }
                            } else {
                                if (slot.isIdlePaused) {
                                    continue
                                }
                                if ((nowMs - slot.lastAudibleUptimeMs) >= IDLE_SILENCE_PAUSE_MS) {
                                    slot.pauseIdle("silence")
                                    continue
                                }
                            }

                            val (targetFrames, softMaxFrames, hardMaxFrames) = resolveThresholds(slot)
                            val trackQueuedFrames = slot.queryTrackQueuedFrames()
                            slot.liveQueuedMs = ((trackQueuedFrames * 1000L) / SAMPLE_RATE).toInt()
                            val headAdvancing = slot.isPlayHeadActivelyAdvancing()
                            if (!headAdvancing) {
                                slot.drainingToTarget = false
                            } else if (trackQueuedFrames > hardMaxFrames) {
                                slot.drainingToTarget = true
                            }
                            if (slot.drainingToTarget) {
                                if (trackQueuedFrames > targetFrames) {
                                    slot.needCrossfade = true
                                    slot.latencyTrimDrops++
                                    continue
                                } else {
                                    slot.drainingToTarget = false
                                }
                            }

                            var writeFloats = floatPayloadBuf
                            var outFrames = inFrames
                            if (headAdvancing && !slot.drainingToTarget && trackQueuedFrames > softMaxFrames && inFrames >= 80) {
                                val drop = when {
                                    spkLvl <= 0.001f -> (inFrames / 40).coerceAtLeast(6)
                                    trackQueuedFrames > (softMaxFrames + hardMaxFrames) / 2L -> 2
                                    else -> 1
                                }
                                outFrames = (inFrames - drop).coerceAtLeast(1)
                                val neededFloats = outFrames * 2
                                if (slot.floatResampleBuf.size < neededFloats) {
                                    slot.floatResampleBuf = FloatArray(neededFloats)
                                }
                                timeCompressStereoFloatCubic(floatPayloadBuf, inFrames, outFrames, slot.floatResampleBuf)
                                writeFloats = slot.floatResampleBuf
                                slot.latencySoftShrinkFrames += (inFrames - outFrames).toLong()
                            }

                            if (slot.needCrossfade && outFrames > 0) {
                                applyStereoFloatCrossfadeInPlace(writeFloats, outFrames, slot.lastOutL, slot.lastOutR, 64)
                                slot.needCrossfade = false
                            }

                            if (outFrames > 0) {
                                val lastOff = (outFrames - 1) * 2
                                slot.lastOutL = writeFloats[lastOff]
                                slot.lastOutR = writeFloats[lastOff + 1]
                            }

                            val floatCount = outFrames * 2
                            val writtenSamples = slot.writeTrackSamples(writeFloats, outFrames)
                            if (writtenSamples < floatCount) {
                                slot.needCrossfade = true
                                slot.latencyTrimDrops++
                            }
                        }
                    }
                } catch (t: Throwable) {
                    if (running.get() && !reconnectRequested.get()) {
                        Log.w(TAG, "Audio loop error for $hostKey: ${t.message}")
                    }
                } finally {
                    synchronized(writeLock) {
                        activeOut = null
                    }
                    muxNegotiated = false
                    releaseAllSlots()
                    if (activeSocket === sock) activeSocket = null
                    try {
                        sock?.close()
                    } catch (_: Throwable) {
                    }
                }

                if (running.get() && !reconnectRequested.get() && (speakerOn || micOn)) {
                    try {
                        Thread.sleep(backoffMs)
                    } catch (_: InterruptedException) {
                        break
                    }
                    backoffMs = (backoffMs * 2).coerceAtMost(4000L)
                }
            }
        }

        fun sendMicFrame(packet: ByteArray, length: Int) {
            if (!running.get() || !micOn || reconnectRequested.get()) return
            synchronized(writeLock) {
                val out = activeOut ?: return
                try {
                    out.write(packet, 0, length)
                    out.flush()
                } catch (_: Throwable) {
                }
            }
        }
    }

    private fun readAsciiLine(inStream: BufferedInputStream): String? {
        val sb = StringBuilder(64)
        while (true) {
            val b = inStream.read()
            if (b < 0) return if (sb.isEmpty()) null else sb.toString()
            if (b == '\n'.code) {
                if (sb.isNotEmpty() && sb[sb.length - 1] == '\r') {
                    sb.deleteCharAt(sb.length - 1)
                }
                return sb.toString()
            }
            sb.append(b.toChar())
            if (sb.length > 4096) return sb.toString()
        }
    }

    private fun readFully(inStream: BufferedInputStream, dst: ByteArray, len: Int) {
        readFully(inStream, dst, 0, len)
    }

    private fun readFully(inStream: BufferedInputStream, dst: ByteArray, offset: Int, len: Int) {
        var off = 0
        while (off < len) {
            val n = inStream.read(dst, offset + off, len - off)
            if (n < 0) throw EOFException("Unexpected EOF at $off/$len")
            off += n
        }
    }

    private class HostAudioDspState(
        var agcGain: Float = 1.0f,
        var smoothedRms: Float = 0.135f,
        var smoothedPeak: Float = 0.50f,
        var prevBlockGain: Float = -1f,
        var limEnv: Float = 1.0f,
        var silentBlocks: Int = 0
    )

    private fun userVolumeToLinearGain(volPct: Int): Float {
        val v = volPct.coerceIn(0, 200)
        if (v <= 0) return 0f
        if (v <= 100) {
            val f = v / 100f
            return f * (0.35f + 0.65f * f)
        }
        val db = ((v - 100) / 100f) * 18.0f
        return Math.pow(10.0, db / 20.0).toFloat()
    }

    private fun decodeWireStereoToFloat(
        wireType: Int,
        src: ByteArray,
        byteLen: Int,
        dstFloat: FloatArray
    ): Int {
        return if (wireType == TYPE_SPEAKER_F32) {
            val frames = byteLen / 8
            for (f in 0 until frames) {
                val b = f * 8
                val lBits = (src[b].toInt() and 0xFF) or
                    ((src[b + 1].toInt() and 0xFF) shl 8) or
                    ((src[b + 2].toInt() and 0xFF) shl 16) or
                    ((src[b + 3].toInt() and 0xFF) shl 24)
                val rBits = (src[b + 4].toInt() and 0xFF) or
                    ((src[b + 5].toInt() and 0xFF) shl 8) or
                    ((src[b + 6].toInt() and 0xFF) shl 16) or
                    ((src[b + 7].toInt() and 0xFF) shl 24)
                val lv = Float.fromBits(lBits)
                val rv = Float.fromBits(rBits)
                val fIdx = f * 2
                dstFloat[fIdx] = if (lv.isFinite()) lv.coerceIn(-4.0f, 4.0f) else 0f
                dstFloat[fIdx + 1] = if (rv.isFinite()) rv.coerceIn(-4.0f, 4.0f) else 0f
            }
            frames
        } else {
            val frames = byteLen / 4
            for (f in 0 until frames) {
                val idx = f * 4
                val fIdx = f * 2
                dstFloat[fIdx] = ((src[idx + 1].toInt() shl 8) or (src[idx].toInt() and 0xFF)).toFloat() / 32768f
                dstFloat[fIdx + 1] = ((src[idx + 3].toInt() shl 8) or (src[idx + 2].toInt() and 0xFF)).toFloat() / 32768f
            }
            frames
        }
    }

    /**
     * Program-level stereo loudness stabilizer in 32-bit float with -0.68 dB (0.925f) linear
     * true-peak headroom matching native XR music players: mastered songs with peaks up to
     * ~1.064f (+0.54 dBFS) pass linearly without limiter/tanh modulation, quiet speech lifts
     * smoothly (1.0x..4.0x), and excessive boosts are protected by a 64-sample backward-
     * lookahead limiter + smooth tanh ceiling above 0.985f.
     *
     * Returns Pair(meterLevel, rawBlockPeak).
     */
    private fun processStereoFloatLoudnessAndLimit(
        dstFloat: FloatArray,
        frames: Int,
        volPct: Int,
        autoNorm: Boolean,
        st: HostAudioDspState,
        tapPcm16Out: ByteArray?,
        workPeakEnv: FloatArray,
        masterGain: Float = 1.0f
    ): Pair<Float, Float> {
        if (frames <= 0) return 0f to 0f

        // Pass 1: Measure raw RMS / true peak
        var rawSumSq = 0.0
        var rawBlockPeak = 0f
        for (f in 0 until frames) {
            val fIdx = f * 2
            val lNorm = dstFloat[fIdx]
            val rNorm = dstFloat[fIdx + 1]
            rawSumSq += (lNorm * lNorm + rNorm * rNorm).toDouble()
            val pAbs = maxOf(abs(lNorm), abs(rNorm))
            if (pAbs > rawBlockPeak) rawBlockPeak = pAbs
        }

        if (volPct <= 0 || masterGain <= 0f) {
            java.util.Arrays.fill(dstFloat, 0, frames * 2, 0f)
            if (tapPcm16Out != null) {
                java.util.Arrays.fill(tapPcm16Out, 0, frames * 4, 0.toByte())
            }
            st.prevBlockGain = 0f
            st.limEnv = 1.0f
            return 0f to rawBlockPeak
        }

        val blockRms = sqrt(rawSumSq / (frames * 2.0)).toFloat()

        // Program-level loudness stabilizer (never attenuates mastered music below 1.0x)
        val gateRms = 0.0018f
        val targetRms = 0.135f
        val maxAgcGain = 4.0f
        if (autoNorm) {
            if (blockRms >= gateRms) {
                st.silentBlocks = 0
                st.smoothedRms = if (blockRms > st.smoothedRms) {
                    st.smoothedRms * 0.94f + blockRms * 0.06f // ~160ms rise
                } else {
                    st.smoothedRms * 0.996f + blockRms * 0.004f // ~2.5s decay
                }
                st.smoothedPeak = maxOf(rawBlockPeak, st.smoothedPeak * 0.997f) // ~3.3s hold/release
                val rawDesired = (targetRms / st.smoothedRms.coerceAtLeast(gateRms)).coerceIn(1.0f, maxAgcGain)
                val peakHeadroomCap = (0.985f / (st.smoothedPeak * UNITY_HEADROOM_GAIN).coerceAtLeast(0.08f)).coerceIn(1.0f, maxAgcGain)
                val boundedDesired = minOf(rawDesired, peakHeadroomCap)
                val alpha = if (boundedDesired < st.agcGain) 0.08f else 0.005f
                st.agcGain += (boundedDesired - st.agcGain) * alpha
            } else {
                st.silentBlocks++
                if (st.silentBlocks > 500) {
                    st.agcGain += (1.0f - st.agcGain) * 0.01f
                    st.smoothedPeak *= 0.997f
                }
            }
        }

        val effAgc = if (autoNorm) st.agcGain else 1.0f
        val targetTotalGain = (userVolumeToLinearGain(volPct) * masterGain * UNITY_HEADROOM_GAIN * effAgc).coerceIn(0f, 16.0f)
        val startGain = if (st.prevBlockGain >= 0f) st.prevBlockGain else targetTotalGain
        val gainStep = (targetTotalGain - startGain) / frames.toFloat()
        st.prevBlockGain = targetTotalGain

        val needLimiter = maxOf(startGain, targetTotalGain) * rawBlockPeak > 0.985f || st.limEnv < 0.9995f
        var outSumSq = 0.0f
        var outPeak = 0f

        if (!needLimiter) {
            st.limEnv = 1.0f
            for (f in 0 until frames) {
                val g = startGain + gainStep * f
                val fIdx = f * 2
                val lOut = (dstFloat[fIdx] * g).coerceIn(-0.999f, 0.999f)
                val rOut = (dstFloat[fIdx + 1] * g).coerceIn(-0.999f, 0.999f)
                dstFloat[fIdx] = lOut
                dstFloat[fIdx + 1] = rOut
                val al = abs(lOut)
                val ar = abs(rOut)
                outSumSq += al * al + ar * ar
                val p = maxOf(al, ar)
                if (p > outPeak) outPeak = p
                if (tapPcm16Out != null) {
                    val idx = f * 4
                    val ls = (lOut * 32767.0f).roundToInt().coerceIn(-32768, 32767)
                    val rs = (rOut * 32767.0f).roundToInt().coerceIn(-32768, 32767)
                    tapPcm16Out[idx] = (ls and 0xFF).toByte()
                    tapPcm16Out[idx + 1] = ((ls ushr 8) and 0xFF).toByte()
                    tapPcm16Out[idx + 2] = (rs and 0xFF).toByte()
                    tapPcm16Out[idx + 3] = ((rs ushr 8) and 0xFF).toByte()
                }
            }
        } else {
            // Apply gain and compute per-sample peak envelope
            for (f in 0 until frames) {
                val g = startGain + gainStep * f
                val fIdx = f * 2
                val lScaled = dstFloat[fIdx] * g
                val rScaled = dstFloat[fIdx + 1] * g
                dstFloat[fIdx] = lScaled
                dstFloat[fIdx + 1] = rScaled
                workPeakEnv[f] = maxOf(abs(lScaled), abs(rScaled))
            }
            // Zero-latency 64-sample backward-lookahead target gain envelope
            val look = 64
            var limEnv = st.limEnv
            for (f in 0 until frames) {
                val endIdx = minOf(frames, f + look)
                var winPeak = workPeakEnv[f]
                for (j in (f + 1) until endIdx) {
                    val vp = workPeakEnv[j]
                    if (vp > winPeak) winPeak = vp
                }
                val desiredLim = if (winPeak > 0.985f) 0.985f / winPeak else 1.0f
                limEnv = if (desiredLim < limEnv) {
                    limEnv * 0.85f + desiredLim * 0.15f
                } else {
                    limEnv * 0.9996f + 0.0004f
                }
                val fIdx = f * 2
                var lOut = dstFloat[fIdx] * limEnv
                var rOut = dstFloat[fIdx + 1] * limEnv
                // Smooth tanh safety ceiling above 0.985f
                val al0 = abs(lOut)
                if (al0 > 0.985f) {
                    val sgn = if (lOut >= 0f) 1f else -1f
                    lOut = sgn * (0.985f + 0.014f * tanh((al0 - 0.985f) / 0.014f))
                }
                val ar0 = abs(rOut)
                if (ar0 > 0.985f) {
                    val sgn = if (rOut >= 0f) 1f else -1f
                    rOut = sgn * (0.985f + 0.014f * tanh((ar0 - 0.985f) / 0.014f))
                }
                lOut = lOut.coerceIn(-0.999f, 0.999f)
                rOut = rOut.coerceIn(-0.999f, 0.999f)
                dstFloat[fIdx] = lOut
                dstFloat[fIdx + 1] = rOut
                val al = abs(lOut)
                val ar = abs(rOut)
                outSumSq += al * al + ar * ar
                val p = maxOf(al, ar)
                if (p > outPeak) outPeak = p
                if (tapPcm16Out != null) {
                    val idx = f * 4
                    val ls = (lOut * 32767.0f).roundToInt().coerceIn(-32768, 32767)
                    val rs = (rOut * 32767.0f).roundToInt().coerceIn(-32768, 32767)
                    tapPcm16Out[idx] = (ls and 0xFF).toByte()
                    tapPcm16Out[idx + 1] = ((ls ushr 8) and 0xFF).toByte()
                    tapPcm16Out[idx + 2] = (rs and 0xFF).toByte()
                    tapPcm16Out[idx + 3] = ((rs ushr 8) and 0xFF).toByte()
                }
            }
            st.limEnv = limEnv
        }

        val outRms = sqrt(outSumSq / (frames * 2.0f))
        return computePerceptualMeterLevel(outRms, outPeak) to rawBlockPeak
    }
}
