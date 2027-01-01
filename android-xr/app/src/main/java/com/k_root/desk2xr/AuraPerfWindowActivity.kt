package com.k_root.desk2xr

import android.app.Activity
import android.app.ActivityOptions
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.graphics.Rect
import android.graphics.drawable.ColorDrawable
import android.os.Bundle
import android.util.TypedValue
import java.lang.ref.WeakReference
import java.util.concurrent.CopyOnWriteArraySet

/**
 * Standalone Home Space window hosting [AuraPerfWindowView].
 */
class AuraPerfWindowActivity : Activity() {

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.setBackgroundDrawable(ColorDrawable(Color.parseColor("#161A22")))
        AuraPerfWindowManager.onHomeActivityCreated(this)
        setContentView(
            AuraPerfWindowView(
                context = this,
                onClose = { finish() },
            ),
        )
    }

    override fun onDestroy() {
        AuraPerfWindowManager.onHomeActivityDestroyed(this)
        super.onDestroy()
    }
}

internal object AuraPerfWindowManager {
    private var homeActivityRef: WeakReference<AuraPerfWindowActivity>? = null
    private val stateListeners = CopyOnWriteArraySet<(Boolean) -> Unit>()

    fun addStateListener(listener: (Boolean) -> Unit) {
        stateListeners.add(listener)
    }

    fun removeStateListener(listener: (Boolean) -> Unit) {
        stateListeners.remove(listener)
    }

    fun isHomeActivityOpen(): Boolean {
        val act = homeActivityRef?.get() ?: return false
        return !act.isFinishing && !act.isDestroyed
    }

    fun isOpen(): Boolean =
        isHomeActivityOpen() || FullSpaceSessionController.isPerfMonitorPanelOpen()

    fun toggle(act: LauncherActivity) {
        if (isOpen()) {
            closeAll()
            return
        }
        if (FullSpaceSessionController.isFullSpaceActive) {
            closeHomeActivityIfOpen()
            if (!FullSpaceSessionController.openPerfMonitorPanel(act)) {
                openInHomeSpace(act)
            }
        } else {
            openInHomeSpace(act)
        }
    }

    fun openInHomeSpace(ctx: Context) {
        val density = ctx.resources.displayMetrics
        val boundW = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, 680f, density).toInt()
        val boundH = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, 460f, density).toInt()
        val intent = Intent(ctx, AuraPerfWindowActivity::class.java).apply {
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT)
        }
        val opts = ActivityOptions.makeBasic().apply {
            launchBounds = Rect(0, 0, boundW, boundH)
        }
        runCatching { ctx.startActivity(intent, opts.toBundle()) }
    }

    fun closeHomeActivityIfOpen() {
        val act = homeActivityRef?.get() ?: return
        if (!act.isFinishing && !act.isDestroyed) {
            runCatching { act.finish() }
        }
    }

    fun closeAll() {
        closeHomeActivityIfOpen()
        FullSpaceSessionController.closePerfMonitorPanel()
    }

    fun onHomeActivityCreated(act: AuraPerfWindowActivity) {
        homeActivityRef = WeakReference(act)
        notifyStateChanged()
    }

    fun onHomeActivityDestroyed(act: AuraPerfWindowActivity) {
        if (homeActivityRef?.get() === act) {
            homeActivityRef = null
        }
        notifyStateChanged()
    }

    fun notifyStateChanged() {
        val open = isOpen()
        for (l in stateListeners) {
            l(open)
        }
    }
}
