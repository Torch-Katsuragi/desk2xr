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
import kotlin.concurrent.thread
import kotlin.math.abs
import kotlin.math.log10
import kotlin.math.sqrt
import kotlin.math.tanh

object AudioBridge {
    private const val TAG = "Desk2XRAudio"
    private const val KDA1_MAGIC = 0x4B444131
    private const val TYPE_SPEAKER = 1
    private const val TYPE_MIC = 2
    private const val SAMPLE_RATE = 48000
    private const val MIC_CHUNK_BYTES = 1920 // 20ms of 48kHz mono PCM16 (960 samples * 2 bytes)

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
            if (desired !== current) {
                rebindTrackFlag.set(true)
            }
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

        private fun createAudioTrack(): AudioTrack? {
            val minBuf = AudioTrack.getMinBufferSize(
                SAMPLE_RATE,
                AudioFormat.CHANNEL_OUT_STEREO,
                AudioFormat.ENCODING_PCM_16BIT
            ).coerceAtLeast(SAMPLE_RATE / 40 * 4)
            val attrs = AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_MEDIA)
                .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                .build()
            val fmt = AudioFormat.Builder()
                .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                .setSampleRate(SAMPLE_RATE)
                .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
                .build()
            val panelCtx = preferredPanelActivity()
            boundTrackCtxRef = panelCtx?.let { WeakReference(it) }
            rebindTrackFlag.set(false)
            return try {
                val tb = AudioTrack.Builder()
                    .setAudioAttributes(attrs)
                    .setAudioFormat(fmt)
                    .setBufferSizeInBytes(minBuf)
                    .setTransferMode(AudioTrack.MODE_STREAM)
                    .setSessionId(AudioManager.AUDIO_SESSION_ID_GENERATE)
                // Spatial audio anchor: only attach an open monitor panel (never LauncherActivity Home).
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S && panelCtx != null) {
                    tb.setContext(panelCtx)
                }
                val track = tb.build()
                track.play()
                track
            } catch (t: Throwable) {
                Log.w(TAG, "AudioTrack init failed for $hostKey: ${t.message}")
                null
            }
        }

        private fun runLoop() {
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

                var sock: Socket? = null
                var track: AudioTrack? = null

                try {
                    val s = Socket()
                    s.tcpNoDelay = true
                    sock = s
                    activeSocket = s
                    s.connect(InetSocketAddress(curIp, curPort), 4000)
                    s.soTimeout = 15000

                    val out = BufferedOutputStream(s.getOutputStream(), 8192)
                    val encTok = URLEncoder.encode(curTok, "UTF-8")
                    val req = "GET /audio?spk=${if (curSpk) 1 else 0}&mic=${if (curMic) 1 else 0}&mute_pc=${if (curMutePc) 1 else 0}&token=$encTok HTTP/1.1\r\n" +
                        "Host: $curIp:$curPort\r\n" +
                        "Connection: keep-alive\r\n\r\n"
                    out.write(req.toByteArray(Charsets.US_ASCII))
                    out.flush()

                    val inStream = BufferedInputStream(s.getInputStream(), 16384)
                    val statusLine = readAsciiLine(inStream) ?: throw EOFException("Empty HTTP response")
                    if (!statusLine.contains(" 200 ")) {
                        throw IllegalStateException("Audio HTTP status: $statusLine")
                    }
                    while (true) {
                        val hdrLine = readAsciiLine(inStream) ?: throw EOFException("Truncated HTTP headers")
                        if (hdrLine.isEmpty()) break
                    }

                    backoffMs = 400L
                    Log.i(TAG, "Connected audio stream host=$hostKey ($curIp:$curPort) spk=$curSpk mic=$curMic")

                    synchronized(writeLock) {
                        activeOut = if (curMic) out else null
                    }

                    val hdrBytes = ByteArray(8)
                    val hdrBuf = ByteBuffer.wrap(hdrBytes).order(ByteOrder.LITTLE_ENDIAN)
                    var payloadBuf = ByteArray(16384)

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
                        if (type == TYPE_SPEAKER && speakerOn && plen >= 4) {
                            var activePlen = plen
                            // Drop stale buffered PCM frames at whole KDA1 boundaries if a Wi-Fi stall built >90ms backlog
                            val maxBacklogBytes = (SAMPLE_RATE * 4 * 90) / 1000
                            val targetBacklogBytes = (SAMPLE_RATE * 4 * 25) / 1000
                            if (inStream.available() > maxBacklogBytes) {
                                var tempSkipBuf: ByteArray? = null
                                while (inStream.available() > targetBacklogBytes &&
                                    running.get() && !reconnectRequested.get()
                                ) {
                                    readFully(inStream, hdrBytes, 8)
                                    if (hdrBuf.getInt(0) != KDA1_MAGIC) {
                                        throw IllegalStateException("Invalid KDA magic during catchup")
                                    }
                                    val nextType = hdrBuf.getShort(4).toInt() and 0xFFFF
                                    val nextLen = hdrBuf.getShort(6).toInt() and 0xFFFF
                                    if (nextType == TYPE_SPEAKER && nextLen >= 4) {
                                        if (nextLen > payloadBuf.size) {
                                            payloadBuf = ByteArray(nextLen)
                                        }
                                        readFully(inStream, payloadBuf, nextLen)
                                        activePlen = nextLen
                                    } else if (nextLen > 0) {
                                        if (tempSkipBuf == null || tempSkipBuf.size < nextLen) {
                                            tempSkipBuf = ByteArray(nextLen)
                                        }
                                        readFully(inStream, tempSkipBuf, nextLen)
                                    }
                                }
                            }
                            if (track == null || rebindTrackFlag.getAndSet(false)) {
                                try {
                                    track?.stop()
                                    track?.release()
                                } catch (_: Throwable) {
                                }
                                track = createAudioTrack()
                            }
                            val vol = getVolumePercent(hostKey)
                            val spkLvl = processStereoLoudnessAndLimit(payloadBuf, activePlen, vol, autoNormalizeOn, dspState)
                            liveSpkMeterLevel = spkLvl
                            lastSpkMeterUptimeMs = SystemClock.uptimeMillis()
                            track?.write(payloadBuf, 0, activePlen)
                            val spkTap = xrViewOtherSpeakerTap
                            if (spkTap != null) {
                                try {
                                    spkTap.onSpeakerPcm(hostKey, curIp, curTok, payloadBuf, activePlen)
                                } catch (_: Throwable) {
                                }
                            }
                        }
                    }
                } catch (t: Throwable) {
                    if (running.get() && !reconnectRequested.get()) {
                        Log.w(TAG, "Audio loop error for $hostKey: ${t.message}")
                    }
                } finally {
                    liveSpkMeterLevel = 0f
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
        var agcGain: Float = 2.0f,
        var smoothedRms: Float = 0.07f,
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

    /**
     * Measures active short-term stereo loudness per PC session, lifts quiet PC audio toward a
     * comfortable 100% baseline while gating silence/noise, applies perceptual +18 dB max boost
     * for 100%..200%, and protects against clipping via a stereo-linked instant-attack limiter.
     */
    private fun processStereoLoudnessAndLimit(
        buf: ByteArray,
        byteLen: Int,
        volPct: Int,
        autoNorm: Boolean,
        st: HostAudioDspState
    ): Float {
        val frames = byteLen / 4
        if (frames <= 0) return 0f
        if (volPct <= 0) {
            java.util.Arrays.fill(buf, 0, byteLen, 0.toByte())
            st.prevBlockGain = 0f
            return 0f
        }
        if (!autoNorm && volPct == 100) {
            st.prevBlockGain = 1.0f
            st.limEnv = 1.0f
            var sumSq = 0.0f
            var peak = 0f
            for (f in 0 until frames) {
                val idx = f * 4
                val lNorm = abs(((buf[idx + 1].toInt() shl 8) or (buf[idx].toInt() and 0xFF)).toFloat()) / 32768f
                val rNorm = abs(((buf[idx + 3].toInt() shl 8) or (buf[idx + 2].toInt() and 0xFF)).toFloat()) / 32768f
                sumSq += lNorm * lNorm + rNorm * rNorm
                val m = maxOf(lNorm, rNorm)
                if (m > peak) peak = m
            }
            val rms = sqrt(sumSq / (frames * 2.0f))
            return computePerceptualMeterLevel(rms, peak)
        }

        // Pass 1: Measure active stereo RMS & block peak
        var sumSq = 0.0
        var blockPeak = 0f
        for (f in 0 until frames) {
            val idx = f * 4
            val lRaw = ((buf[idx + 1].toInt() shl 8) or (buf[idx].toInt() and 0xFF)).toFloat()
            val rRaw = ((buf[idx + 3].toInt() shl 8) or (buf[idx + 2].toInt() and 0xFF)).toFloat()
            val lNorm = lRaw / 32768f
            val rNorm = rRaw / 32768f
            sumSq += (lNorm * lNorm + rNorm * rNorm).toDouble()
            val pAbs = maxOf(abs(lNorm), abs(rNorm))
            if (pAbs > blockPeak) blockPeak = pAbs
        }
        val blockRms = kotlin.math.sqrt(sumSq / (frames * 2.0)).toFloat()

        // Update silent-gated automatic makeup gain toward -16.8 dBFS (0.145f RMS)
        val gateRms = 0.0018f
        val targetRms = 0.145f
        val maxAgcGain = 8.0f
        if (autoNorm) {
            if (blockRms >= gateRms) {
                st.silentBlocks = 0
                st.smoothedRms = if (blockRms > st.smoothedRms) {
                    st.smoothedRms * 0.72f + blockRms * 0.28f
                } else {
                    st.smoothedRms * 0.90f + blockRms * 0.10f
                }
                val rawDesired = (targetRms / st.smoothedRms.coerceAtLeast(gateRms)).coerceIn(0.85f, maxAgcGain)
                val peakHeadroomCap = (0.95f / blockPeak.coerceAtLeast(0.06f)).coerceIn(1.0f, 8.5f)
                val boundedDesired = minOf(rawDesired, peakHeadroomCap)
                val alpha = if (boundedDesired < st.agcGain) 0.20f else 0.05f
                st.agcGain += (boundedDesired - st.agcGain) * alpha
            } else {
                st.silentBlocks++
                if (st.silentBlocks > 500) {
                    st.agcGain += (2.2f - st.agcGain) * 0.01f
                }
            }
        }

        val effAgc = if (autoNorm) st.agcGain else 1.0f
        val targetTotalGain = (userVolumeToLinearGain(volPct) * effAgc).coerceIn(0f, 20.0f)
        val startGain = if (st.prevBlockGain >= 0f) st.prevBlockGain else targetTotalGain
        val gainStep = (targetTotalGain - startGain) / frames.toFloat()
        st.prevBlockGain = targetTotalGain

        // Pass 2: Interpolated gain + stereo-linked instant-attack / smooth-release peak limiter
        var limEnv = st.limEnv
        var outSumSq = 0.0f
        var outPeak = 0f
        for (f in 0 until frames) {
            val idx = f * 4
            val g = startGain + gainStep * f
            val lRaw = ((buf[idx + 1].toInt() shl 8) or (buf[idx].toInt() and 0xFF)).toFloat()
            val rRaw = ((buf[idx + 3].toInt() shl 8) or (buf[idx + 2].toInt() and 0xFF)).toFloat()
            val lScaled = lRaw * g
            val rScaled = rRaw * g
            val framePeak = maxOf(abs(lScaled), abs(rScaled))
            val neededLim = if (framePeak > 30500f) 30500f / framePeak else 1.0f
            limEnv = if (neededLim < limEnv) {
                neededLim
            } else {
                limEnv * 0.9993f + 0.0007f
            }
            val lOut = (lScaled * limEnv).toInt().coerceIn(-32768, 32767)
            val rOut = (rScaled * limEnv).toInt().coerceIn(-32768, 32767)
            val lOutNorm = abs(lOut.toFloat()) / 32768f
            val rOutNorm = abs(rOut.toFloat()) / 32768f
            outSumSq += lOutNorm * lOutNorm + rOutNorm * rOutNorm
            val pOut = maxOf(lOutNorm, rOutNorm)
            if (pOut > outPeak) outPeak = pOut
            buf[idx] = (lOut and 0xFF).toByte()
            buf[idx + 1] = ((lOut ushr 8) and 0xFF).toByte()
            buf[idx + 2] = (rOut and 0xFF).toByte()
            buf[idx + 3] = ((rOut ushr 8) and 0xFF).toByte()
        }
        st.limEnv = limEnv
        val outRms = sqrt(outSumSq / (frames * 2.0f))
        return computePerceptualMeterLevel(outRms, outPeak)
    }
}
