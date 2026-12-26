package com.k_root.desk2xr

import android.annotation.SuppressLint
import android.content.Context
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
    private const val TYPE_SPEAKER = 1
    private const val TYPE_MIC = 2
    private const val TYPE_SPEAKER_F32 = 3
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
    var defaultMicGainPercent: Int = 100
        private set

    @Volatile
    private var liveMicMeterLevel: Float = 0f

    @Volatile
    private var liveMicMeterAtUptimeMs: Long = 0L

    fun interface XrViewOtherSpeakerTap {
        fun onSpeakerPcm(hostKey: String, hostIp: String, hostToken: String, pcmBytes: ByteArray, byteLen: Int)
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
    var autoNormalizeOn: Boolean = true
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
        }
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
        }
    }

    fun buildDiagnosticsJson(): JSONArray {
        val arr = JSONArray()
        for ((k, s) in sessions.entries.sortedBy { it.key }) {
            arr.put(JSONObject().apply {
                put("hostKey", k)
                put("speakerOn", s.speakerOn)
                put("micOn", s.micOn)
                put("spatialBehavior", s.lastTrackSpatialBehavior)
                put("anchoredFullSpace", s.lastTrackAnchoredFullSpace)
                put("boundSig", s.boundSpatialSig)
                put("perfMode", s.lastTrackPerfMode)
                put("encoding", s.lastTrackEncoding)
                put("wireFormat", s.lastWireFormat)
                put("volumePct", getVolumePercent(k))
                put("autoNormalizeOn", autoNormalizeOn)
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

            val ok = wrapOk && shrinkOk && xfadeOk && prefillOk && cubicOk && unityOk && quietOk && rebaseOk && f32HeadroomOk
            lastSelfTestDiag = "ok=$ok wrapDelta=$wrapDelta shrinkOut=$outFrames xfade0=$s0 prefillGuard=$prefillOk cubic=$cubicOk unity=${String.format("%.3f", unitySt.agcGain)} quiet=${String.format("%.3f", quietSt.agcGain)} rebase=$rebaseOk f32Hdr=$f32HeadroomOk"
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
                            var v = speechSample * userMicGain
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
        private val rebindTrackFlag = AtomicBoolean(false)
        private val reconnectRequested = AtomicBoolean(false)
        private val writeLock = Any()
        private var workerThread: Thread? = null

        @Volatile
        private var activeSocket: Socket? = null

        @Volatile
        private var activeOut: BufferedOutputStream? = null

        @Volatile
        private var boundTrackCtxRef: WeakReference<Context>? = null

        @Volatile
        var boundSpatialSig: String = ""
            private set

        @Volatile
        var lastTrackSpatialBehavior: Int = -1
            private set

        @Volatile
        var lastTrackAnchoredFullSpace: Boolean = false
            private set

        @Volatile
        var lastTrackPerfMode: Int = -1
            private set

        @Volatile
        var lastTrackEncoding: Int = AudioFormat.ENCODING_INVALID
            private set

        @Volatile
        var lastWireFormat: String = "none"
            private set

        @Volatile
        var currentAgcGain: Float = 1.0f
            private set

        @Volatile
        var isIdlePaused: Boolean = false
            private set

        @Volatile
        var lastTrackBufferFrames: Int = 0
            private set

        @Volatile
        var lastTrackStartThresholdFrames: Int = 0
            private set

        @Volatile
        var livePlayHeadFrames: Long = 0L
            private set

        @Volatile
        var liveQueuedMs: Int = 0
            private set

        @Volatile
        var latencyTrimDrops: Long = 0L
            private set

        @Volatile
        var latencySoftShrinkFrames: Long = 0L
            private set

        @Volatile
        var liveSpkMeterLevel: Float = 0f

        @Volatile
        var lastSpkMeterUptimeMs: Long = 0L

        private val dspState = HostAudioDspState()

        private fun preferredPanelActivity(): Context? {
            val primaryId = primaryMonitorByHost[hostKey].orEmpty()
            return StreamWindowRegistry.preferredAudioActivityForHost(hostKey, primaryId)
        }

        fun checkPanelAnchorChanged() {
            val desired = preferredPanelActivity()
            val current = boundTrackCtxRef?.get()
            val desiredSig = FullSpaceSessionController.currentSpatialAudioBindingSignature(
                hostKey,
                primaryMonitorByHost[hostKey].orEmpty()
            )
            if (desired !== current || desiredSig != boundSpatialSig) {
                rebindTrackFlag.set(true)
            }
        }

        fun forceRebindTrack() {
            rebindTrackFlag.set(true)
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

        private fun createAudioTrack(isUsbLoopback: Boolean): AudioTrack? {
            val panelCtx = preferredPanelActivity()
            val primaryId = primaryMonitorByHost[hostKey].orEmpty()
            val inFullSpace = FullSpaceSessionController.isFullSpaceActive
            val fullSpatialEnabled = FullSpaceSessionController.isSpatialAudioEnabled(panelCtx)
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
            boundTrackCtxRef = panelCtx?.let { WeakReference(it) }
            boundSpatialSig = FullSpaceSessionController.currentSpatialAudioBindingSignature(hostKey, primaryId)
            rebindTrackFlag.set(false)
            lastTrackSpatialBehavior = spatialBehaviorUsed
            lastTrackAnchoredFullSpace = false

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
                        anchored = FullSpaceSessionController.configureSpatialAudioIfAvailable(hostKey, primaryId, tb)
                    }
                } else {
                    // Home Space: attach open monitor panel unconditionally (never LauncherActivity Home).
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
                    Log.w(TAG, "AudioTrack PCM_FLOAT build failed for $hostKey, falling back to PCM_16BIT: ${floatErr.message}")
                    val (t, a) = buildTrackInstance(AudioFormat.ENCODING_PCM_16BIT)
                    Triple(t, a, AudioFormat.ENCODING_PCM_16BIT)
                }
                lastTrackAnchoredFullSpace = anchored
                lastTrackEncoding = runCatching { track.audioFormat }.getOrDefault(actualEnc)
                lastTrackPerfMode = runCatching { track.performanceMode }.getOrDefault(-1)
                lastTrackBufferFrames = runCatching { track.bufferSizeInFrames }.getOrDefault(0)
                val rawDesiredStartFrames = if (isUsbLoopback) 3072 else 3840
                val desiredStartFrames = if (lastTrackBufferFrames > 0) {
                    rawDesiredStartFrames.coerceIn(1, lastTrackBufferFrames)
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
                lastTrackStartThresholdFrames = effectiveStartFrames
                isIdlePaused = false
                track.play()
                Log.i(
                    TAG,
                    "AudioTrack built host=$hostKey inFull=$inFullSpace fullSpatialOn=$fullSpatialEnabled behavior=$spatialBehaviorUsed anchoredFull=$lastTrackAnchoredFullSpace perfMode=$lastTrackPerfMode encoding=$lastTrackEncoding bufFrames=$lastTrackBufferFrames startThresh=$lastTrackStartThresholdFrames sig=$boundSpatialSig"
                )
                track
            } catch (t: Throwable) {
                Log.w(TAG, "AudioTrack init failed for $hostKey: ${t.message}")
                null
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

                val isUsbLoopback = (curIp == "127.0.0.1" || curIp == "localhost")
                fun resolveThresholds(): Triple<Long, Long, Long> {
                    val defaultFloor = if (isUsbLoopback) 3072L else 3840L
                    val floorFrames = lastTrackStartThresholdFrames.toLong().coerceAtLeast(defaultFloor)
                    val tFrames = floorFrames + 960L // 84ms USB / 100ms Wi-Fi
                    val sFrames = tFrames + 3360L // +70ms jitter deadband (154ms USB / 170ms Wi-Fi)
                    val hFrames = sFrames + 4320L // +90ms before hard drain (244ms USB / 260ms Wi-Fi < 320ms ring)
                    return Triple(tFrames, sFrames, hFrames)
                }

                var sock: Socket? = null
                var track: AudioTrack? = null

                try {
                    val s = Socket()
                    s.tcpNoDelay = true
                    try {
                        s.trafficClass = 0x10 // IPTOS_LOWDELAY for Wi-Fi WMM AC_VO/VI prioritization
                    } catch (_: Throwable) {
                    }
                    sock = s
                    activeSocket = s
                    s.connect(InetSocketAddress(curIp, curPort), 4000)
                    s.soTimeout = 15000

                    val out = BufferedOutputStream(s.getOutputStream(), 8192)
                    val encTok = URLEncoder.encode(curTok, "UTF-8")
                    val req = "GET /audio?spk=${if (curSpk) 1 else 0}&mic=${if (curMic) 1 else 0}&mute_pc=${if (curMutePc) 1 else 0}&fmt=f32&token=$encTok HTTP/1.1\r\n" +
                        "Host: $curIp:$curPort\r\n" +
                        "Connection: keep-alive\r\n\r\n"
                    out.write(req.toByteArray(Charsets.US_ASCII))
                    out.flush()

                    val inStream = BufferedInputStream(s.getInputStream(), 32768)
                    val statusLine = readAsciiLine(inStream) ?: throw EOFException("Empty HTTP response")
                    if (!statusLine.contains(" 200 ")) {
                        throw IllegalStateException("Audio HTTP status: $statusLine")
                    }
                    while (true) {
                        val hdrLine = readAsciiLine(inStream) ?: throw EOFException("Truncated HTTP headers")
                        if (hdrLine.isEmpty()) break
                    }

                    backoffMs = 400L
                    Log.i(TAG, "Connected audio stream host=$hostKey ($curIp:$curPort) spk=$curSpk mic=$curMic usb=$isUsbLoopback reqFmt=f32")

                    synchronized(writeLock) {
                        activeOut = if (curMic) out else null
                    }

                    val hdrBytes = ByteArray(8)
                    val hdrBuf = ByteBuffer.wrap(hdrBytes).order(ByteOrder.LITTLE_ENDIAN)
                    var payloadBuf = ByteArray(16384)
                    var floatPayloadBuf = FloatArray(4096 * 2)
                    var floatResampleBuf = FloatArray(4096 * 2)
                    var workPeakEnv = FloatArray(4096)
                    var silencePrerollBuf = FloatArray(4096 * 2)
                    var silencePrerollShorts = ShortArray(4096 * 2)
                    var tapPcm16Buf: ByteArray? = null
                    var fallbackPcm16Shorts: ShortArray? = null
                    var tempSkipBuf: ByteArray? = null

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

                    fun rebasePlayHeadToTrack(t: AudioTrack?) {
                        val rawHead = (runCatching { t?.playbackHeadPosition ?: 0 }.getOrDefault(0).toLong() and 0xFFFFFFFFL)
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

                    fun queryTrackQueuedFrames(t: AudioTrack?): Long {
                        if (t == null) return 0L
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

                    fun drainSocketPackets(
                        initialType: Int,
                        initialPlen: Int,
                        maxQueuedPlusAvail: Long,
                        drainAll: Boolean,
                        countTrimDrop: Boolean
                    ): Pair<Int, Int> {
                        var curType = initialType
                        var curPlen = initialPlen
                        while (running.get() && !reconnectRequested.get()) {
                            val isF32 = (curType == TYPE_SPEAKER_F32)
                            val pktBytes = if (isF32) 3848 else 1928
                            if (inStream.available() < pktBytes) break
                            if (!drainAll) {
                                val tq = queryTrackQueuedFrames(track)
                                val availEst = (inStream.available().coerceAtLeast(0).toLong() * 480L) / pktBytes.toLong()
                                if (tq + availEst <= maxQueuedPlusAvail) break
                            }
                            readFully(inStream, hdrBytes, 8)
                            if (hdrBuf.getInt(0) != KDA1_MAGIC) {
                                throw IllegalStateException("Invalid KDA magic during catchup")
                            }
                            val nextType = hdrBuf.getShort(4).toInt() and 0xFFFF
                            val nextLen = hdrBuf.getShort(6).toInt() and 0xFFFF
                            val validSpeaker = (nextType == TYPE_SPEAKER && nextLen >= 4) ||
                                (nextType == TYPE_SPEAKER_F32 && nextLen >= 8 && (nextLen and 7) == 0)
                            if (validSpeaker) {
                                if (nextLen > payloadBuf.size) {
                                    payloadBuf = ByteArray(nextLen)
                                }
                                readFully(inStream, payloadBuf, nextLen)
                                curType = nextType
                                curPlen = nextLen
                                if (countTrimDrop) {
                                    needCrossfade = true
                                    latencyTrimDrops++
                                }
                            } else if (nextLen > 0) {
                                if (tempSkipBuf == null || tempSkipBuf!!.size < nextLen) {
                                    tempSkipBuf = ByteArray(nextLen)
                                }
                                readFully(inStream, tempSkipBuf!!, nextLen)
                            }
                        }
                        return curType to curPlen
                    }

                    fun writeTrackSamples(activeTrack: AudioTrack, samples: FloatArray, frameCount: Int): Int {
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

                    fun prerollSilenceFrames(activeTrack: AudioTrack, silenceFrames: Int) {
                        var rem = silenceFrames
                        while (rem > 0) {
                            val chunkFrames = minOf(rem, silencePrerollBuf.size / 2)
                            val chunkSamples = chunkFrames * 2
                            val written = if (lastTrackEncoding == AudioFormat.ENCODING_PCM_FLOAT) {
                                activeTrack.write(silencePrerollBuf, 0, chunkSamples, AudioTrack.WRITE_NON_BLOCKING)
                            } else {
                                activeTrack.write(silencePrerollShorts, 0, chunkSamples, AudioTrack.WRITE_NON_BLOCKING)
                            }
                            if (written <= 0) break
                            val wFrames = written / 2
                            writtenFrames += wFrames.toLong()
                            rem -= wFrames
                        }
                    }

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
                        if (magic != KDA1_MAGIC) {
                            throw IllegalStateException("Invalid KDA magic: 0x${Integer.toHexString(magic)}")
                        }
                        val type = hdrBuf.getShort(4).toInt() and 0xFFFF
                        val plen = hdrBuf.getShort(6).toInt() and 0xFFFF
                        if (plen > payloadBuf.size) {
                            payloadBuf = ByteArray(plen)
                        }
                        if (plen > 0) {
                            readFully(inStream, payloadBuf, plen)
                        }
                        if (type == 0) {
                            val activeT = track
                            if (activeT != null && !isIdlePaused &&
                                (SystemClock.uptimeMillis() - lastAudibleUptimeMs) >= IDLE_SILENCE_PAUSE_MS
                            ) {
                                runCatching {
                                    activeT.pause()
                                    activeT.flush()
                                }
                                rebasePlayHeadToTrack(activeT)
                                isIdlePaused = true
                                drainingToTarget = false
                                needCrossfade = false
                                liveSpkMeterLevel = 0f
                                Log.i(TAG, "Paused idle silent AudioTrack host=$hostKey (heartbeat)")
                            }
                            continue
                        }
                        val isSpeakerPkt = (type == TYPE_SPEAKER && plen >= 4) ||
                            (type == TYPE_SPEAKER_F32 && plen >= 8 && (plen and 7) == 0)
                        if (isSpeakerPkt && speakerOn) {
                            var activeType = type
                            var activePlen = plen
                            val wireBytesPerFrame = if (activeType == TYPE_SPEAKER_F32) 8 else 4
                            val wirePacketBytes = if (activeType == TYPE_SPEAKER_F32) 3848 else 1928
                            val pureSocketHardBytes = (SAMPLE_RATE * wireBytesPerFrame * 220) / 1000

                            // 1) Drain socket backlog at whole KDA1 boundaries on pure socket stall (>220ms)
                            //    or when AudioTrack is actively playing and socket + track exceeds hardMax
                            val (preTargetFrames, _, preHardMaxFrames) = resolveThresholds()
                            val preTrackQueued = queryTrackQueuedFrames(track)
                            val availBytes = inStream.available().coerceAtLeast(0)
                            val availEstFrames = (availBytes.toLong() * 480L) / wirePacketBytes.toLong()
                            val shouldDrainSocket = availBytes > pureSocketHardBytes ||
                                (!isIdlePaused && isPlayHeadActivelyAdvancing() && preTrackQueued + availEstFrames > preHardMaxFrames && availBytes >= wirePacketBytes)
                            if (shouldDrainSocket && availBytes >= wirePacketBytes) {
                                val drained = drainSocketPackets(activeType, activePlen, preTargetFrames, drainAll = false, countTrimDrop = true)
                                activeType = drained.first
                                activePlen = drained.second
                            }

                            // 2) Create or rebind AudioTrack, aligning backlog to startThreshold without inflating trimDrops
                            if (track == null || rebindTrackFlag.getAndSet(false)) {
                                try {
                                    track?.stop()
                                    track?.release()
                                } catch (_: Throwable) {
                                }
                                track = createAudioTrack(isUsbLoopback)
                                isIdlePaused = false
                                lastAudibleUptimeMs = SystemClock.uptimeMillis()
                                rebasePlayHeadToTrack(track)
                                drainingToTarget = false
                                needCrossfade = false
                                lastOutL = 0f
                                lastOutR = 0f
                                val initPktBytes = if (activeType == TYPE_SPEAKER_F32) 3848 else 1928
                                if (inStream.available() >= initPktBytes) {
                                    val drained = drainSocketPackets(
                                        activeType,
                                        activePlen,
                                        lastTrackStartThresholdFrames.toLong(),
                                        drainAll = false,
                                        countTrimDrop = false
                                    )
                                    activeType = drained.first
                                    activePlen = drained.second
                                }
                            }

                            val activeBpf = if (activeType == TYPE_SPEAKER_F32) 8 else 4
                            lastWireFormat = if (activeType == TYPE_SPEAKER_F32) "f32" else "s16"
                            val inFrames = activePlen / activeBpf
                            if (inFrames <= 0) continue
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

                            // 3) Decode wire payload -> 32-bit float, then run headroom/program-loudness/limiter DSP
                            decodeWireStereoToFloat(activeType, payloadBuf, activePlen, floatPayloadBuf)
                            val vol = getVolumePercent(hostKey)
                            val (spkLvl, rawPeak) = processStereoFloatLoudnessAndLimit(
                                floatPayloadBuf,
                                inFrames,
                                vol,
                                autoNormalizeOn,
                                dspState,
                                activeTapBuf,
                                workPeakEnv
                            )
                            currentAgcGain = dspState.agcGain
                            val nowMs = SystemClock.uptimeMillis()
                            liveSpkMeterLevel = spkLvl
                            lastSpkMeterUptimeMs = nowMs
                            if (spkTap != null && activeTapBuf != null) {
                                try {
                                    spkTap.onSpeakerPcm(hostKey, curIp, curTok, activeTapBuf, tapByteLen)
                                } catch (_: Throwable) {
                                }
                            }

                            val activeTrack = track ?: continue

                            // 3b) Pause & flush idle silent background PCs after 15s of digital silence;
                            //     pre-roll silence frames before play() on wake so AudioOut_25 has 0 underruns.
                            if (rawPeak >= SILENCE_PEAK_THRESHOLD) {
                                lastAudibleUptimeMs = nowMs
                                if (isIdlePaused) {
                                    rebasePlayHeadToTrack(activeTrack)
                                    val prerollFrames = (lastTrackStartThresholdFrames - inFrames).coerceAtLeast(1024)
                                    prerollSilenceFrames(activeTrack, prerollFrames)
                                    writeTrackSamples(activeTrack, floatPayloadBuf, inFrames)
                                    runCatching { activeTrack.play() }
                                    isIdlePaused = false
                                    drainingToTarget = false
                                    needCrossfade = false
                                    val lastOff = (inFrames - 1) * 2
                                    lastOutL = floatPayloadBuf[lastOff]
                                    lastOutR = floatPayloadBuf[lastOff + 1]
                                    Log.i(TAG, "Resumed AudioTrack host=$hostKey preroll=$prerollFrames wire=$lastWireFormat")
                                    continue
                                }
                            } else {
                                if (isIdlePaused) {
                                    continue
                                }
                                if ((nowMs - lastAudibleUptimeMs) >= IDLE_SILENCE_PAUSE_MS) {
                                    runCatching {
                                        activeTrack.pause()
                                        activeTrack.flush()
                                    }
                                    rebasePlayHeadToTrack(activeTrack)
                                    isIdlePaused = true
                                    drainingToTarget = false
                                    needCrossfade = false
                                    liveSpkMeterLevel = 0f
                                    Log.i(TAG, "Paused idle silent AudioTrack host=$hostKey")
                                    continue
                                }
                            }

                            // 4) Playhead-aware two-stage latency & clock-drift controller (guarded during pre-fill/standby)
                            val (targetFrames, softMaxFrames, hardMaxFrames) = resolveThresholds()
                            val trackQueuedFrames = queryTrackQueuedFrames(activeTrack)
                            liveQueuedMs = ((trackQueuedFrames * 1000L) / SAMPLE_RATE).toInt()
                            val headAdvancing = isPlayHeadActivelyAdvancing()
                            if (!headAdvancing) {
                                drainingToTarget = false
                            } else if (trackQueuedFrames > hardMaxFrames) {
                                drainingToTarget = true
                            }
                            if (drainingToTarget) {
                                if (trackQueuedFrames > targetFrames) {
                                    needCrossfade = true
                                    latencyTrimDrops++
                                    continue
                                } else {
                                    drainingToTarget = false
                                }
                            }

                            var writeFloats = floatPayloadBuf
                            var outFrames = inFrames
                            if (headAdvancing && !drainingToTarget && trackQueuedFrames > softMaxFrames && inFrames >= 80) {
                                val drop = when {
                                    spkLvl <= 0.001f -> (inFrames / 40).coerceAtLeast(6)
                                    trackQueuedFrames > (softMaxFrames + hardMaxFrames) / 2L -> 2
                                    else -> 1
                                }
                                outFrames = (inFrames - drop).coerceAtLeast(1)
                                val neededFloats = outFrames * 2
                                if (floatResampleBuf.size < neededFloats) {
                                    floatResampleBuf = FloatArray(neededFloats)
                                }
                                timeCompressStereoFloatCubic(floatPayloadBuf, inFrames, outFrames, floatResampleBuf)
                                writeFloats = floatResampleBuf
                                latencySoftShrinkFrames += (inFrames - outFrames).toLong()
                            }

                            // 5) Crossfade seam after any drop/drain recovery
                            if (needCrossfade && outFrames > 0) {
                                applyStereoFloatCrossfadeInPlace(writeFloats, outFrames, lastOutL, lastOutR, 64)
                                needCrossfade = false
                            }

                            // 6) Remember last stereo sample for seamless future crossfade
                            if (outFrames > 0) {
                                val lastOff = (outFrames - 1) * 2
                                lastOutL = writeFloats[lastOff]
                                lastOutR = writeFloats[lastOff + 1]
                            }

                            // 7) Non-blocking write prevents thread stalls that ratchet queue delay
                            val floatCount = outFrames * 2
                            val writtenSamples = writeTrackSamples(activeTrack, writeFloats, outFrames)
                            if (writtenSamples < floatCount) {
                                needCrossfade = true
                                latencyTrimDrops++
                            }
                        }
                    }
                } catch (t: Throwable) {
                    if (running.get() && !reconnectRequested.get()) {
                        Log.w(TAG, "Audio loop error for $hostKey: ${t.message}")
                    }
                } finally {
                    liveSpkMeterLevel = 0f
                    liveQueuedMs = 0
                    livePlayHeadFrames = 0L
                    isIdlePaused = false
                    synchronized(writeLock) {
                        activeOut = null
                    }
                    try {
                        track?.stop()
                        track?.release()
                    } catch (_: Throwable) {
                    }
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
            boundTrackCtxRef = null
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
        var off = 0
        while (off < len) {
            val n = inStream.read(dst, off, len - off)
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
        workPeakEnv: FloatArray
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

        if (volPct <= 0) {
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
        val targetTotalGain = (userVolumeToLinearGain(volPct) * UNITY_HEADROOM_GAIN * effAgc).coerceIn(0f, 16.0f)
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
