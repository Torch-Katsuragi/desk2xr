package com.k_root.desk2xr

import android.app.ActivityManager
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.BatteryManager
import android.os.Debug
import android.os.Handler
import android.os.Looper
import android.os.PowerManager
import android.os.SystemClock
import android.view.Choreographer
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.CopyOnWriteArraySet
import java.util.concurrent.Executors
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.max
import kotlin.math.min

enum class PerfSeverity {
    NORMAL,
    WARN,
    CRITICAL,
}

/**
 * Fixed-capacity float ring buffer with zero per-sample allocation.
 */
internal class PerfRingHistory(val capacity: Int = 60) {
    private val buf = FloatArray(capacity.coerceAtLeast(1))
    private var writeIdx = 0
    private var count = 0

    @Synchronized
    fun push(value: Float) {
        buf[writeIdx] = if (value.isFinite()) value else Float.NaN
        writeIdx = (writeIdx + 1) % buf.size
        if (count < buf.size) count++
    }

    @Synchronized
    fun size(): Int = count

    @Synchronized
    fun get(indexFromOldest: Int): Float {
        if (indexFromOldest < 0 || indexFromOldest >= count) return Float.NaN
        val start = if (count < buf.size) 0 else writeIdx
        return buf[(start + indexFromOldest) % buf.size]
    }

    @Synchronized
    fun latest(): Float {
        if (count == 0) return Float.NaN
        return buf[(writeIdx - 1 + buf.size) % buf.size]
    }

    @Synchronized
    fun minMax(floorMin: Float, floorMax: Float): Pair<Float, Float> {
        var lo = floorMin
        var hi = floorMax
        val start = if (count < buf.size) 0 else writeIdx
        for (i in 0 until count) {
            val v = buf[(start + i) % buf.size]
            if (!v.isFinite()) continue
            if (v < lo) lo = v
            if (v > hi) hi = v
        }
        if (hi <= lo) hi = lo + 1f
        return lo to hi
    }

    @Synchronized
    fun snapshotValues(): FloatArray {
        val out = FloatArray(count)
        val start = if (count < buf.size) 0 else writeIdx
        for (i in 0 until count) {
            out[i] = buf[(start + i) % buf.size]
        }
        return out
    }

    @Synchronized
    fun clear() {
        writeIdx = 0
        count = 0
        buf.fill(0f)
    }
}

internal data class Stream2dMetric(
    val fps: Float,
    val mbps: Float,
    val decMs: Float,
    val updatedAtMs: Long,
)

internal data class Stream2dSummary(
    val count: Int,
    val maxFps: Float,
    val totalMbps: Float,
    val avgDecMs: Float,
)

internal data class AuraPerfSnapshot(
    val timestampMs: Long = 0L,
    val heapUsedMb: Float = 0f,
    val heapMaxMb: Float = 512f,
    val heapPct: Float = 0f,
    val nativeAllocMb: Float = 0f,
    val totalPssMb: Float = 0f,
    val dalvikPssMb: Float = 0f,
    val nativePssMb: Float = 0f,
    val otherPssMb: Float = 0f,
    val deviceAvailRamGb: Float = 0f,
    val deviceTotalRamGb: Float = 0f,
    val displayFps: Float = 0f,
    val fpsSourceLabel: String = "--",
    val vrRxFps: Float = 0f,
    val vrDecFps: Float = 0f,
    val vrMbps: Float = 0f,
    val vrErrDeg: Float = 0f,
    val vrActive: Boolean = false,
    val active2dCount: Int = 0,
    val max2dFps: Float = 0f,
    val total2dMbps: Float = 0f,
    val avg2dDecMs: Float = 0f,
    val batteryTempC: Float = Float.NaN,
    val batteryPct: Int = -1,
    val isCharging: Boolean = false,
    val thermalStatus: Int = 0,
    val thermalHeadroom: Float = Float.NaN,
    val memSeverity: PerfSeverity = PerfSeverity.NORMAL,
    val fpsSeverity: PerfSeverity = PerfSeverity.NORMAL,
    val thermalSeverity: PerfSeverity = PerfSeverity.NORMAL,
    val overallSeverity: PerfSeverity = PerfSeverity.NORMAL,
)

internal data class AuraPerfHistories(
    val heapMb: FloatArray,
    val pssMb: FloatArray,
    val fps: FloatArray,
    val tempC: FloatArray,
)

internal object AuraPerfLogic {
    fun evaluateMemorySeverity(heapUsedMb: Float, heapMaxMb: Float): PerfSeverity {
        if (!heapUsedMb.isFinite() || !heapMaxMb.isFinite() || heapMaxMb <= 0f) return PerfSeverity.NORMAL
        val pct = (heapUsedMb / heapMaxMb) * 100f
        return when {
            pct >= 80f -> PerfSeverity.CRITICAL
            pct >= 60f -> PerfSeverity.WARN
            else -> PerfSeverity.NORMAL
        }
    }

    fun evaluateThermalSeverity(thermalStatus: Int, batteryTempC: Float): PerfSeverity {
        val tempFinite = batteryTempC.isFinite()
        return when {
            thermalStatus >= 3 || (tempFinite && batteryTempC >= 44f) -> PerfSeverity.CRITICAL
            thermalStatus >= 2 || (tempFinite && batteryTempC >= 40f) -> PerfSeverity.WARN
            else -> PerfSeverity.NORMAL
        }
    }

    fun evaluateFpsSeverity(fps: Float, vrActive: Boolean, has2d: Boolean): PerfSeverity {
        if (!fps.isFinite() || fps <= 0f) return PerfSeverity.NORMAL
        return when {
            vrActive && fps < 45f -> PerfSeverity.CRITICAL
            vrActive && fps < 62f -> PerfSeverity.WARN
            has2d && fps < 15f -> PerfSeverity.WARN
            else -> PerfSeverity.NORMAL
        }
    }

    fun maxSeverity(a: PerfSeverity, b: PerfSeverity, c: PerfSeverity): PerfSeverity {
        var m = a
        if (b.ordinal > m.ordinal) m = b
        if (c.ordinal > m.ordinal) m = c
        return m
    }

    fun formatThermalStatusLabel(thermalStatus: Int, isJa: Boolean): String = if (isJa) {
        when (thermalStatus) {
            0 -> "正常"
            1 -> "軽度"
            2 -> "中程度"
            3 -> "高"
            4 -> "危機"
            5 -> "緊急"
            6 -> "停止"
            else -> "不明"
        }
    } else {
        when (thermalStatus) {
            0 -> "None"
            1 -> "Light"
            2 -> "Moderate"
            3 -> "Severe"
            4 -> "Critical"
            5 -> "Emergency"
            6 -> "Shutdown"
            else -> "Unknown"
        }
    }

    fun formatCompactPillText(snap: AuraPerfSnapshot): String {
        val sb = StringBuilder(64)
        sb.append("Heap ")
            .append(snap.heapUsedMb.toInt())
            .append('/')
            .append(snap.heapMaxMb.toInt())
            .append("MB")
        if (snap.totalPssMb > 0f) {
            sb.append(" · PSS ").append(snap.totalPssMb.toInt()).append("MB")
        }
        if (snap.displayFps > 0f) {
            sb.append(" · ").append(snap.displayFps.toInt()).append("fps")
        } else {
            sb.append(" · --fps")
        }
        if (snap.batteryTempC.isFinite()) {
            sb.append(" · ").append("%.1f".format(snap.batteryTempC)).append("°C")
        }
        return sb.toString()
    }

    fun summarize2dStreams(
        entries: Map<String, Stream2dMetric>,
        nowMs: Long,
        ttlMs: Long = 3500L,
    ): Stream2dSummary {
        var count = 0
        var maxFps = 0f
        var totalMbps = 0f
        var decSum = 0f
        var decCount = 0
        for ((_, m) in entries) {
            if (nowMs - m.updatedAtMs > ttlMs) continue
            count++
            if (m.fps.isFinite() && m.fps > maxFps) maxFps = m.fps
            if (m.mbps.isFinite() && m.mbps > 0f) totalMbps += m.mbps
            if (m.decMs.isFinite() && m.decMs > 0f) {
                decSum += m.decMs
                decCount++
            }
        }
        val avgDec = if (decCount > 0) decSum / decCount else 0f
        return Stream2dSummary(
            count = count,
            maxFps = maxFps,
            totalMbps = totalMbps,
            avgDecMs = avgDec,
        )
    }
}

internal object AuraPerfMonitor {
    private const val SAMPLE_INTERVAL_MS = 1000L
    private const val SLOW_SAMPLE_EVERY = 2
    private const val HEADROOM_INTERVAL_MS = 10_000L
    private const val STREAM_TTL_MS = 3500L
    private const val HISTORY_CAPACITY = 60

    private val mainHandler by lazy { Handler(Looper.getMainLooper()) }
    private val listeners = CopyOnWriteArraySet<(AuraPerfSnapshot) -> Unit>()
    private val stream2dMetrics = ConcurrentHashMap<String, Stream2dMetric>()

    private val heapHistory = PerfRingHistory(HISTORY_CAPACITY)
    private val pssHistory = PerfRingHistory(HISTORY_CAPACITY)
    private val fpsHistory = PerfRingHistory(HISTORY_CAPACITY)
    private val tempHistory = PerfRingHistory(HISTORY_CAPACITY)

    private val uiFrameCounter = AtomicInteger(0)
    @Volatile
    private var uiLoopRunning = false
    private var uiLoopStartNs = 0L

    private val lock = Any()
    private var scheduler: ScheduledExecutorService? = null
    private var appContextRef: Context? = null
    private var sampleTickCount = 0
    private var lastHeadroomQueryMs = 0L
    private var cachedHeadroom = Float.NaN

    // Reused sampling objects to minimize GC churn while monitoring.
    private val reusedDebugMem = Debug.MemoryInfo()
    private val reusedActMem = ActivityManager.MemoryInfo()
    private val batteryFilter by lazy { IntentFilter(Intent.ACTION_BATTERY_CHANGED) }

    private var cachedTotalPssMb = 0f
    private var cachedDalvikPssMb = 0f
    private var cachedNativePssMb = 0f
    private var cachedOtherPssMb = 0f
    private var cachedAvailRamGb = 0f
    private var cachedTotalRamGb = 0f
    private var cachedBatteryTempC = Float.NaN
    private var cachedBatteryPct = -1
    private var cachedIsCharging = false

    @Volatile
    var latestSnapshot: AuraPerfSnapshot = AuraPerfSnapshot()
        private set

    private val uiFrameCallback = object : Choreographer.FrameCallback {
        override fun doFrame(frameTimeNanos: Long) {
            if (!uiLoopRunning) return
            uiFrameCounter.incrementAndGet()
            Choreographer.getInstance().postFrameCallback(this)
        }
    }

    fun report2dStreamStats(key: String, fps: Float, mbps: Float, decMs: Float) {
        if (key.isEmpty()) return
        stream2dMetrics[key] = Stream2dMetric(
            fps = if (fps.isFinite() && fps >= 0f) fps else 0f,
            mbps = if (mbps.isFinite() && mbps >= 0f) mbps else 0f,
            decMs = if (decMs.isFinite() && decMs >= 0f) decMs else 0f,
            updatedAtMs = SystemClock.uptimeMillis(),
        )
    }

    fun clear2dStreamStats(key: String) {
        if (key.isEmpty()) return
        stream2dMetrics.remove(key)
    }

    fun copyHistories(): AuraPerfHistories = AuraPerfHistories(
        heapMb = heapHistory.snapshotValues(),
        pssMb = pssHistory.snapshotValues(),
        fps = fpsHistory.snapshotValues(),
        tempC = tempHistory.snapshotValues(),
    )

    fun addListener(context: Context, listener: (AuraPerfSnapshot) -> Unit) {
        val appCtx = context.applicationContext
        val shouldStart: Boolean
        synchronized(lock) {
            appContextRef = appCtx
            listeners.add(listener)
            shouldStart = (scheduler == null)
            if (shouldStart) {
                sampleTickCount = 0
                val exec = Executors.newSingleThreadScheduledExecutor { r ->
                    Thread(r, "desk2xr-perf-mon").apply { isDaemon = true }
                }
                scheduler = exec
                exec.scheduleAtFixedRate({
                    try {
                        sampleOnce(appCtx)
                    } catch (_: Throwable) {
                    }
                }, 0L, SAMPLE_INTERVAL_MS, TimeUnit.MILLISECONDS)
            }
        }
        val cur = latestSnapshot
        if (cur.timestampMs > 0L) {
            mainHandler.post { listener(cur) }
        }
        updateUiFpsLoopState()
    }

    fun removeListener(listener: (AuraPerfSnapshot) -> Unit) {
        val toStop: ScheduledExecutorService?
        synchronized(lock) {
            listeners.remove(listener)
            if (listeners.isEmpty()) {
                toStop = scheduler
                scheduler = null
            } else {
                toStop = null
            }
        }
        if (toStop != null) {
            stopUiFpsLoop()
            runCatching { toStop.shutdownNow() }
        }
    }

    private fun updateUiFpsLoopState() {
        val needUiFps = listeners.isNotEmpty() &&
            !FullSpaceVrSurfaceController.isActive() &&
            stream2dMetrics.isEmpty()
        if (needUiFps && !uiLoopRunning) {
            uiLoopRunning = true
            uiLoopStartNs = SystemClock.elapsedRealtimeNanos()
            uiFrameCounter.set(0)
            mainHandler.post {
                if (uiLoopRunning) {
                    Choreographer.getInstance().postFrameCallback(uiFrameCallback)
                }
            }
        } else if (!needUiFps && uiLoopRunning) {
            stopUiFpsLoop()
        }
    }

    private fun stopUiFpsLoop() {
        if (!uiLoopRunning) return
        uiLoopRunning = false
        mainHandler.post {
            runCatching { Choreographer.getInstance().removeFrameCallback(uiFrameCallback) }
        }
    }

    private fun sampleOnce(appCtx: Context) {
        val nowMs = SystemClock.uptimeMillis()
        val rt = Runtime.getRuntime()
        val usedBytes = (rt.totalMemory() - rt.freeMemory()).coerceAtLeast(0L)
        val maxBytes = rt.maxMemory().coerceAtLeast(1L)
        val heapUsedMb = usedBytes / (1024f * 1024f)
        val heapMaxMb = maxBytes / (1024f * 1024f)
        val heapPct = (heapUsedMb / heapMaxMb * 100f).coerceIn(0f, 100f)
        val nativeAllocMb = Debug.getNativeHeapAllocatedSize().coerceAtLeast(0L) / (1024f * 1024f)

        val doSlow = (sampleTickCount % SLOW_SAMPLE_EVERY) == 0
        sampleTickCount++
        if (doSlow) {
            runCatching {
                Debug.getMemoryInfo(reusedDebugMem)
                cachedTotalPssMb = reusedDebugMem.totalPss / 1024f
                cachedDalvikPssMb = reusedDebugMem.dalvikPss / 1024f
                cachedNativePssMb = reusedDebugMem.nativePss / 1024f
                cachedOtherPssMb = reusedDebugMem.otherPss / 1024f
            }
            runCatching {
                val am = appCtx.getSystemService(ActivityManager::class.java)
                if (am != null) {
                    am.getMemoryInfo(reusedActMem)
                    cachedAvailRamGb = reusedActMem.availMem / (1024f * 1024f * 1024f)
                    cachedTotalRamGb = reusedActMem.totalMem / (1024f * 1024f * 1024f)
                }
            }
            runCatching {
                val bat: Intent? = appCtx.registerReceiver(null, batteryFilter)
                if (bat != null) {
                    val tempTenths = bat.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, Int.MIN_VALUE)
                    if (tempTenths != Int.MIN_VALUE) {
                        cachedBatteryTempC = tempTenths / 10f
                    }
                    val level = bat.getIntExtra(BatteryManager.EXTRA_LEVEL, -1)
                    val scale = bat.getIntExtra(BatteryManager.EXTRA_SCALE, -1)
                    if (level >= 0 && scale > 0) {
                        cachedBatteryPct = min(100, max(0, (level * 100) / scale))
                    }
                    val plugged = bat.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0)
                    cachedIsCharging = plugged != 0
                }
            }
        }

        val pm = appCtx.getSystemService(PowerManager::class.java)
        val thermalStatus = runCatching { pm?.currentThermalStatus ?: 0 }.getOrDefault(0)
        if (pm != null && (lastHeadroomQueryMs == 0L || nowMs - lastHeadroomQueryMs >= HEADROOM_INTERVAL_MS)) {
            lastHeadroomQueryMs = nowMs
            val hr = runCatching { pm.getThermalHeadroom(0) }.getOrDefault(Float.NaN)
            if (hr.isFinite() && hr >= 0f) {
                cachedHeadroom = hr
            }
        }

        // Prune expired 2D stream metrics and aggregate live ones.
        val iter = stream2dMetrics.entries.iterator()
        while (iter.hasNext()) {
            val e = iter.next()
            if (nowMs - e.value.updatedAtMs > STREAM_TTL_MS * 2L) {
                iter.remove()
            }
        }
        val s2d = AuraPerfLogic.summarize2dStreams(stream2dMetrics, nowMs, STREAM_TTL_MS)

        val vrActive = FullSpaceVrSurfaceController.isActive()
        val vrRx = if (vrActive) FullSpaceVrSurfaceController.liveVrRxFps else 0f
        val vrDec = if (vrActive) FullSpaceVrSurfaceController.liveVrDecFps else 0f
        val vrMbps = if (vrActive) FullSpaceVrSurfaceController.liveVrMbps else 0f
        val vrErrDeg = if (vrActive) FullSpaceVrSurfaceController.liveVrErrDeg else 0f

        updateUiFpsLoopState()
        val uiFps = if (!vrActive && s2d.count == 0 && uiLoopRunning) {
            val nowNs = SystemClock.elapsedRealtimeNanos()
            val dtNs = (nowNs - uiLoopStartNs).coerceAtLeast(1L)
            val frames = uiFrameCounter.getAndSet(0)
            uiLoopStartNs = nowNs
            if (dtNs >= 250_000_000L) (frames * 1_000_000_000.0 / dtNs).toFloat() else 0f
        } else {
            0f
        }

        val displayFps: Float
        val fpsSrc: String
        when {
            vrActive -> {
                displayFps = if (vrDec > 0f) vrDec else vrRx
                fpsSrc = "VR"
            }
            s2d.count > 0 -> {
                displayFps = s2d.maxFps
                fpsSrc = "2D"
            }
            uiFps > 0f -> {
                displayFps = uiFps
                fpsSrc = "UI"
            }
            else -> {
                displayFps = 0f
                fpsSrc = "--"
            }
        }

        val memSev = AuraPerfLogic.evaluateMemorySeverity(heapUsedMb, heapMaxMb)
        val fpsSev = AuraPerfLogic.evaluateFpsSeverity(displayFps, vrActive, s2d.count > 0)
        val thmSev = AuraPerfLogic.evaluateThermalSeverity(thermalStatus, cachedBatteryTempC)
        val overall = AuraPerfLogic.maxSeverity(memSev, fpsSev, thmSev)

        val snap = AuraPerfSnapshot(
            timestampMs = nowMs,
            heapUsedMb = heapUsedMb,
            heapMaxMb = heapMaxMb,
            heapPct = heapPct,
            nativeAllocMb = nativeAllocMb,
            totalPssMb = cachedTotalPssMb,
            dalvikPssMb = cachedDalvikPssMb,
            nativePssMb = cachedNativePssMb,
            otherPssMb = cachedOtherPssMb,
            deviceAvailRamGb = cachedAvailRamGb,
            deviceTotalRamGb = cachedTotalRamGb,
            displayFps = displayFps,
            fpsSourceLabel = fpsSrc,
            vrRxFps = vrRx,
            vrDecFps = vrDec,
            vrMbps = vrMbps,
            vrErrDeg = vrErrDeg,
            vrActive = vrActive,
            active2dCount = s2d.count,
            max2dFps = s2d.maxFps,
            total2dMbps = s2d.totalMbps,
            avg2dDecMs = s2d.avgDecMs,
            batteryTempC = cachedBatteryTempC,
            batteryPct = cachedBatteryPct,
            isCharging = cachedIsCharging,
            thermalStatus = thermalStatus,
            thermalHeadroom = cachedHeadroom,
            memSeverity = memSev,
            fpsSeverity = fpsSev,
            thermalSeverity = thmSev,
            overallSeverity = overall,
        )
        latestSnapshot = snap
        heapHistory.push(heapUsedMb)
        pssHistory.push(cachedTotalPssMb)
        fpsHistory.push(displayFps)
        tempHistory.push(if (cachedBatteryTempC.isFinite()) cachedBatteryTempC else Float.NaN)

        if (listeners.isNotEmpty()) {
            mainHandler.post {
                for (l in listeners) {
                    l(snap)
                }
            }
        }
    }
}
