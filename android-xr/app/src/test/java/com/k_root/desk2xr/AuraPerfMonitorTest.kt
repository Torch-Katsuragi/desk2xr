package com.k_root.desk2xr

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class AuraPerfMonitorTest {

    @Test
    fun perfRingHistory_handlesFillWrapMinMaxAndClear() {
        val ring = PerfRingHistory(capacity = 4)
        assertEquals(0, ring.size())
        assertTrue(ring.latest().isNaN())

        ring.push(10f)
        ring.push(20f)
        ring.push(30f)
        assertEquals(3, ring.size())
        assertEquals(10f, ring.get(0), 0.001f)
        assertEquals(30f, ring.latest(), 0.001f)

        ring.push(40f)
        ring.push(50f)
        ring.push(60f)
        assertEquals(4, ring.size())
        assertEquals(30f, ring.get(0), 0.001f)
        assertEquals(60f, ring.get(3), 0.001f)
        assertEquals(60f, ring.latest(), 0.001f)

        val arr = ring.snapshotValues()
        assertEquals(4, arr.size)
        assertEquals(30f, arr[0], 0.001f)
        assertEquals(60f, arr[3], 0.001f)

        val (lo, hi) = ring.minMax(0f, 50f)
        assertEquals(0f, lo, 0.001f)
        assertEquals(60f, hi, 0.001f)

        ring.clear()
        assertEquals(0, ring.size())
        assertTrue(ring.latest().isNaN())
    }

    @Test
    fun severityEvaluators_matchThresholdsAndHandleNaN() {
        assertEquals(PerfSeverity.NORMAL, AuraPerfLogic.evaluateMemorySeverity(100f, 512f))
        assertEquals(PerfSeverity.WARN, AuraPerfLogic.evaluateMemorySeverity(320f, 512f))
        assertEquals(PerfSeverity.CRITICAL, AuraPerfLogic.evaluateMemorySeverity(420f, 512f))
        assertEquals(PerfSeverity.NORMAL, AuraPerfLogic.evaluateMemorySeverity(Float.NaN, 512f))

        assertEquals(PerfSeverity.NORMAL, AuraPerfLogic.evaluateThermalSeverity(0, 36.5f))
        assertEquals(PerfSeverity.WARN, AuraPerfLogic.evaluateThermalSeverity(2, 36.5f))
        assertEquals(PerfSeverity.WARN, AuraPerfLogic.evaluateThermalSeverity(0, 40.5f))
        assertEquals(PerfSeverity.CRITICAL, AuraPerfLogic.evaluateThermalSeverity(3, 36.5f))
        assertEquals(PerfSeverity.CRITICAL, AuraPerfLogic.evaluateThermalSeverity(0, 44.0f))
        assertEquals(PerfSeverity.NORMAL, AuraPerfLogic.evaluateThermalSeverity(0, Float.NaN))

        assertEquals(PerfSeverity.NORMAL, AuraPerfLogic.evaluateFpsSeverity(72f, vrActive = true, has2d = false))
        assertEquals(PerfSeverity.WARN, AuraPerfLogic.evaluateFpsSeverity(55f, vrActive = true, has2d = false))
        assertEquals(PerfSeverity.CRITICAL, AuraPerfLogic.evaluateFpsSeverity(40f, vrActive = true, has2d = false))
        assertEquals(PerfSeverity.WARN, AuraPerfLogic.evaluateFpsSeverity(12f, vrActive = false, has2d = true))
        assertEquals(PerfSeverity.NORMAL, AuraPerfLogic.evaluateFpsSeverity(12f, vrActive = false, has2d = false))
    }

    @Test
    fun formatters_produceExpectedLabelsAndPillText() {
        assertEquals("正常", AuraPerfLogic.formatThermalStatusLabel(0, isJa = true))
        assertEquals("中程度", AuraPerfLogic.formatThermalStatusLabel(2, isJa = true))
        assertEquals("Moderate", AuraPerfLogic.formatThermalStatusLabel(2, isJa = false))
        assertEquals("Severe", AuraPerfLogic.formatThermalStatusLabel(3, isJa = false))

        val snap = AuraPerfSnapshot(
            heapUsedMb = 19.4f,
            heapMaxMb = 512f,
            totalPssMb = 162.8f,
            displayFps = 72.1f,
            batteryTempC = 37.0f,
        )
        assertEquals("Heap 19/512MB · PSS 162MB · 72fps · 37.0°C", AuraPerfLogic.formatCompactPillText(snap))

        val minimal = AuraPerfSnapshot(
            heapUsedMb = 12f,
            heapMaxMb = 256f,
            totalPssMb = 0f,
            displayFps = 0f,
            batteryTempC = Float.NaN,
        )
        assertEquals("Heap 12/256MB · --fps", AuraPerfLogic.formatCompactPillText(minimal))
    }

    @Test
    fun summarize2dStreams_prunesExpiredEntriesAndAggregates() {
        val entries = mapOf(
            "a" to Stream2dMetric(fps = 60f, mbps = 12.5f, decMs = 8.0f, updatedAtMs = 10_000L),
            "b" to Stream2dMetric(fps = 30f, mbps = 4.5f, decMs = 6.0f, updatedAtMs = 9_000L),
            "stale" to Stream2dMetric(fps = 120f, mbps = 99f, decMs = 50f, updatedAtMs = 5_000L),
        )
        val summary = AuraPerfLogic.summarize2dStreams(entries, nowMs = 11_000L, ttlMs = 3500L)
        assertEquals(2, summary.count)
        assertEquals(60f, summary.maxFps, 0.001f)
        assertEquals(17.0f, summary.totalMbps, 0.001f)
        assertEquals(7.0f, summary.avgDecMs, 0.001f)
        assertFalse(summary.totalMbps > 50f)
    }
}
