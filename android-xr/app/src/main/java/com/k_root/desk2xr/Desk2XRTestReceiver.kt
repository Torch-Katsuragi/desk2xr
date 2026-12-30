package com.k_root.desk2xr

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.os.Handler
import android.os.Looper
import android.util.Log

/**
 * Local ADB/shell test-control bridge gated by android.permission.DUMP
 * (signature|privileged|development) so automated E2E tests can drive Full Space
 * and dump live telemetry without re-firing singleTask intents on LauncherActivity.
 */
class Desk2XRTestReceiver : BroadcastReceiver() {
    companion object {
        const val ACTION_TEST_CONTROL = "com.k_root.desk2xr.action.TEST_CONTROL"
    }

    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action != ACTION_TEST_CONTROL) return
        val copy = Intent(intent)
        val appCtx = context.applicationContext
        val handler = Handler(Looper.getMainLooper())
        handler.post {
            val launcher = FullSpaceSessionController.currentLauncher()
            if (launcher != null && !launcher.isFinishing && !launcher.isDestroyed) {
                launcher.handleTestControlIntent(copy)
            } else if (copy.getBooleanExtra("graceful_shutdown", false)) {
                runCatching { FullSpaceSessionController.releaseAllCodecsForShutdown() }
                runCatching { StreamWindowRegistry.closeAll(appCtx) }
                Log.i("Desk2XR", "graceful_shutdown completed (receiver fallback)")
            } else {
                // Retry briefly in case LauncherActivity is mid-recycle (Full Space -> Home Space).
                handler.postDelayed({
                    val retried = FullSpaceSessionController.currentLauncher()
                    if (retried != null && !retried.isFinishing && !retried.isDestroyed) {
                        retried.handleTestControlIntent(copy)
                    }
                }, 280L)
            }
        }
    }
}
