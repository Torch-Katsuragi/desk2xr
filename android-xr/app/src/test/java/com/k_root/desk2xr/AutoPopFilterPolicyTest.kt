package com.k_root.desk2xr

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class AutoPopFilterPolicyTest {
    @Test
    fun needsTransientPersistenceCheck_checksSizeAndForeground() {
        assertFalse(AutoPopFilterPolicy.needsTransientPersistenceCheck(1280, 720, isForeground = true))
        assertFalse(AutoPopFilterPolicy.needsTransientPersistenceCheck(420, 300, isForeground = true))
        assertTrue(AutoPopFilterPolicy.needsTransientPersistenceCheck(419, 720, isForeground = true))
        assertTrue(AutoPopFilterPolicy.needsTransientPersistenceCheck(1280, 299, isForeground = true))
        assertTrue(AutoPopFilterPolicy.needsTransientPersistenceCheck(1280, 720, isForeground = false))
    }

    @Test
    fun shouldAutoPopNewWindowNow_defersSmallOrBackgroundUntilElapsed() {
        assertTrue(AutoPopFilterPolicy.shouldAutoPopNewWindowNow(1280, 720, isForeground = true, elapsedSinceFirstSeenMs = 0L))
        assertFalse(AutoPopFilterPolicy.shouldAutoPopNewWindowNow(380, 440, isForeground = true, elapsedSinceFirstSeenMs = 0L))
        assertFalse(AutoPopFilterPolicy.shouldAutoPopNewWindowNow(380, 440, isForeground = true, elapsedSinceFirstSeenMs = 349L))
        assertTrue(AutoPopFilterPolicy.shouldAutoPopNewWindowNow(380, 440, isForeground = true, elapsedSinceFirstSeenMs = 350L))
        assertFalse(AutoPopFilterPolicy.shouldAutoPopNewWindowNow(1024, 768, isForeground = false, elapsedSinceFirstSeenMs = 200L))
        assertTrue(AutoPopFilterPolicy.shouldAutoPopNewWindowNow(1024, 768, isForeground = false, elapsedSinceFirstSeenMs = 360L))
    }

    @Test
    fun resolveMissing404CloseLimit_closesImmediatelyBeforeFirstFrameForNonMonitor() {
        assertEquals(3, AutoPopFilterPolicy.resolveMissing404CloseLimit("monitor", hasRenderedFirstFrame = false))
        assertEquals(3, AutoPopFilterPolicy.resolveMissing404CloseLimit("monitor", hasRenderedFirstFrame = true))
        assertEquals(1, AutoPopFilterPolicy.resolveMissing404CloseLimit("window", hasRenderedFirstFrame = false))
        assertEquals(2, AutoPopFilterPolicy.resolveMissing404CloseLimit("window", hasRenderedFirstFrame = true))
        assertEquals(1, AutoPopFilterPolicy.resolveMissing404CloseLimit("shell", hasRenderedFirstFrame = false))
        assertEquals(2, AutoPopFilterPolicy.resolveMissing404CloseLimit("shell", hasRenderedFirstFrame = true))
    }

    @Test
    fun resolveFlyoutEmitDelayMs_debouncesSpontaneousOnly() {
        assertEquals(
            0L,
            AutoPopFilterPolicy.resolveFlyoutEmitDelayMs(nowUptimeMs = 5000L, lastTriggerUptimeMs = 4500L),
        )
        assertEquals(
            AutoPopFilterPolicy.FLYOUT_SPONTANEOUS_DEBOUNCE_MS,
            AutoPopFilterPolicy.resolveFlyoutEmitDelayMs(nowUptimeMs = 5000L, lastTriggerUptimeMs = 3200L),
        )
        assertEquals(
            AutoPopFilterPolicy.FLYOUT_SPONTANEOUS_DEBOUNCE_MS,
            AutoPopFilterPolicy.resolveFlyoutEmitDelayMs(nowUptimeMs = 5000L, lastTriggerUptimeMs = 0L),
        )
    }
}
