package com.k_root.desk2xr

/**
 * Pure policy helpers to keep transient/short-lived Windows popups and spontaneous
 * shell flyouts from flashing tiny empty "Connecting..." panels in XR.
 */
object AutoPopFilterPolicy {
    const val AUTO_POP_SMALL_MIN_W = 420
    const val AUTO_POP_SMALL_MIN_H = 300
    const val AUTO_POP_TRANSIENT_DEBOUNCE_MS = 350L
    const val FLYOUT_SPONTANEOUS_DEBOUNCE_MS = 140L
    const val FLYOUT_RECENT_TRIGGER_WINDOW_MS = 1800L
    const val STREAM_WAIT_BANNER_DELAY_MS = 180L

    /**
     * Brand-new windows that are either non-foreground or small should survive
     * at least [AUTO_POP_TRANSIENT_DEBOUNCE_MS] across syncs before auto-popping.
     */
    fun needsTransientPersistenceCheck(
        width: Int,
        height: Int,
        isForeground: Boolean,
    ): Boolean {
        if (!isForeground) return true
        return width < AUTO_POP_SMALL_MIN_W || height < AUTO_POP_SMALL_MIN_H
    }

    /**
     * Returns true when a brand-new window candidate is cleared to auto-open now.
     */
    fun shouldAutoPopNewWindowNow(
        width: Int,
        height: Int,
        isForeground: Boolean,
        elapsedSinceFirstSeenMs: Long,
    ): Boolean {
        if (!needsTransientPersistenceCheck(width, height, isForeground)) {
            return true
        }
        return elapsedSinceFirstSeenMs >= AUTO_POP_TRANSIENT_DEBOUNCE_MS
    }

    /**
     * Close immediately on 404 before the first video frame for non-monitor streams
     * (e.g. short-lived windows/flyouts that vanished before capture started).
     */
    fun resolveMissing404CloseLimit(
        srcType: String,
        hasRenderedFirstFrame: Boolean,
    ): Int {
        if (srcType == "monitor") return 3
        return if (!hasRenderedFirstFrame) 1 else 2
    }

    /**
     * Spontaneous flyouts (not preceded by a recent taskbar/dock interaction) wait
     * briefly before opening so flickering shell surfaces do not spawn ghost panels.
     */
    fun resolveFlyoutEmitDelayMs(
        nowUptimeMs: Long,
        lastTriggerUptimeMs: Long,
    ): Long {
        val hasRecentTrigger = lastTriggerUptimeMs > 0L &&
            (nowUptimeMs - lastTriggerUptimeMs) < FLYOUT_RECENT_TRIGGER_WINDOW_MS
        return if (hasRecentTrigger) 0L else FLYOUT_SPONTANEOUS_DEBOUNCE_MS
    }
}
