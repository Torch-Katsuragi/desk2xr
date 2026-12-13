package com.k_root.desk2xr

import android.app.ActivityManager
import android.content.Context
import android.net.Uri
import android.os.Handler
import android.os.Looper
import java.lang.ref.WeakReference
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.CopyOnWriteArraySet
import java.util.concurrent.atomic.AtomicLong

object StreamWindowRegistry {
    private data class PendingLaunch(val seq: Long, val timeMs: Long)

    private val active = ConcurrentHashMap<String, WeakReference<StreamWindowActivity>>()
    private val pendingLaunches = ConcurrentHashMap<String, PendingLaunch>()
    private val nextLaunchSeq = AtomicLong(1L)
    private val listeners = CopyOnWriteArraySet<() -> Unit>()
    private val mainHandler = Handler(Looper.getMainLooper())
    private const val LAUNCH_GRACE_MS = 6500L

    @Volatile
    var onSourceInvalidated: ((String) -> Unit)? = null

    fun notifySourceInvalidated(hostKey: String) {
        val cb = onSourceInvalidated ?: return
        mainHandler.post { cb.invoke(hostKey) }
    }

    fun notifyNonStreamWindowFocused() {
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act)) {
                act.runOnUiThread {
                    if (!act.isFinishing && !act.isDestroyed) {
                        act.pushWindowFocusState(forceUnfocused = true)
                    }
                }
            }
        }
    }

    fun buildUri(ip: String, type: String, id: String): Uri =
        Uri.parse("desk2xr://stream/$ip/$type/${Uri.encode(id)}")

    fun addListener(listener: () -> Unit) {
        listeners.add(listener)
    }

    fun removeListener(listener: () -> Unit) {
        listeners.remove(listener)
    }

    private fun notifyListeners() {
        mainHandler.post {
            for (l in listeners) {
                l.invoke()
            }
        }
    }

    fun markLaunching(uri: Uri): Long {
        val seq = nextLaunchSeq.getAndIncrement()
        pendingLaunches[uri.toString()] = PendingLaunch(seq, System.currentTimeMillis())
        return seq
    }

    fun notifyTransportChanged(hostKey: String, newIp: String, newToken: String, isUsbWired: Boolean = false) {
        if (hostKey.isEmpty() || newIp.isEmpty()) return
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act) && act.matchesHostKey(hostKey)) {
                act.onTransportUpdated(newIp, newToken, isUsbWired)
            }
        }
    }

    fun register(uriStr: String, activity: StreamWindowActivity, launchSeq: Long = 0L) {
        if (uriStr.isEmpty()) return
        val curPend = pendingLaunches[uriStr]
        if (curPend != null && (launchSeq == 0L || curPend.seq <= launchSeq)) {
            pendingLaunches.remove(uriStr, curPend)
        }
        val prev = active.put(uriStr, WeakReference(activity))?.get()
        if (prev != null && prev !== activity && !prev.isFinishing && !prev.isDestroyed) {
            prev.runOnUiThread {
                try {
                    prev.finishAndRemoveTask()
                } catch (_: Exception) {
                }
            }
        }
        notifyListeners()
    }

    fun unregister(uriStr: String, activity: StreamWindowActivity) {
        if (uriStr.isEmpty()) return
        val cur = active[uriStr]?.get()
        if (cur == null || cur === activity) {
            active.remove(uriStr)
        }
        notifyListeners()
    }

    private fun isAlive(activity: StreamWindowActivity?): Boolean {
        return activity != null && !activity.isFinishing && !activity.isDestroyed
    }

    private fun isPendingLaunch(key: String, now: Long = System.currentTimeMillis()): Boolean {
        val p = pendingLaunches[key] ?: return false
        if (now - p.timeMs <= LAUNCH_GRACE_MS) return true
        pendingLaunches.remove(key, p)
        return false
    }

    private fun isStreamTask(info: ActivityManager.RecentTaskInfo): Boolean {
        val cls = StreamWindowActivity::class.java.name
        if (info.baseIntent?.component?.className == cls) return true
        if (info.topActivity?.className == cls) return true
        if (info.baseIntent?.data?.scheme == "desk2xr") return true
        return false
    }

    fun getActivity(uri: Uri): StreamWindowActivity? {
        val act = active[uri.toString()]?.get()
        return if (isAlive(act)) act else null
    }

    fun firstAliveActivity(): StreamWindowActivity? =
        active.values.asSequence().mapNotNull { it.get() }.firstOrNull { isAlive(it) }

    fun closeAllSettingsOverlays() {
        for (ref in active.values) {
            val act = ref.get() ?: continue
            if (isAlive(act)) {
                act.runOnUiThread { act.hideSettingsOverlay() }
            }
        }
    }

    fun isOpen(context: Context, uri: Uri): Boolean {
        val key = uri.toString()
        val ref = active[key]?.get()
        if (isAlive(ref)) {
            return true
        }
        return isPendingLaunch(key)
    }

    fun close(context: Context, uri: Uri): Boolean {
        val key = uri.toString()
        pendingLaunches.remove(key)
        var closed = false
        val ref = active.remove(key)?.get()
        if (isAlive(ref)) {
            closed = true
            ref?.runOnUiThread {
                try {
                    ref.finishAndRemoveTask()
                } catch (_: Exception) {
                }
            }
        }
        val am = context.getSystemService(ActivityManager::class.java)
        if (am != null) {
            for (task in am.appTasks) {
                val info = try {
                    task.taskInfo
                } catch (_: Exception) {
                    null
                } ?: continue
                if (info.baseIntent?.data == uri) {
                    try {
                        task.finishAndRemoveTask()
                        closed = true
                    } catch (_: Exception) {
                    }
                }
            }
        }
        notifyListeners()
        return closed
    }

    fun purgeZombieTasks(context: Context) {
        val now = System.currentTimeMillis()
        for (entry in active.entries) {
            if (!isAlive(entry.value.get())) {
                active.remove(entry.key, entry.value)
            }
        }
        for (entry in pendingLaunches.entries) {
            if (now - entry.value.timeMs > LAUNCH_GRACE_MS + 500L) {
                pendingLaunches.remove(entry.key, entry.value)
            }
        }
        val am = context.getSystemService(ActivityManager::class.java) ?: return
        var removedAny = false
        for (task in am.appTasks) {
            val info = try {
                task.taskInfo
            } catch (_: Exception) {
                null
            } ?: continue
            if (!isStreamTask(info)) continue
            val rawUri = info.baseIntent?.data
            val uriStr = rawUri?.buildUpon()?.clearQuery()?.build()?.toString() ?: ""
            val hasLive = uriStr.isNotEmpty() && isAlive(active[uriStr]?.get())
            val launching = uriStr.isNotEmpty() && isPendingLaunch(uriStr, now)
            if (!hasLive && !launching) {
                try {
                    task.finishAndRemoveTask()
                    removedAny = true
                } catch (_: Exception) {
                }
            }
        }
        if (removedAny) {
            notifyListeners()
        }
    }

    fun reconcileWithSources(context: Context, currentIp: String, res: SourcesResult) {
        purgeZombieTasks(context)
        val validUris = HashSet<String>()
        for (m in res.monitors) {
            validUris.add(buildUri(currentIp, "monitor", m.id).toString())
        }
        for (w in res.windows) {
            validUris.add(buildUri(currentIp, "window", w.id).toString())
        }

        val toClose = HashSet<String>()
        for (uriStr in active.keys) {
            if (uriStr !in validUris) {
                toClose.add(uriStr)
            }
        }
        for (uriStr in toClose) {
            close(context, Uri.parse(uriStr))
        }

        val am = context.getSystemService(ActivityManager::class.java) ?: return
        val now = System.currentTimeMillis()
        for (task in am.appTasks) {
            val info = try {
                task.taskInfo
            } catch (_: Exception) {
                null
            } ?: continue
            if (!isStreamTask(info)) continue
            val rawUri = info.baseIntent?.data
            val uriStr = rawUri?.buildUpon()?.clearQuery()?.build()?.toString() ?: ""
            if (uriStr.isEmpty() || (uriStr !in validUris && !isPendingLaunch(uriStr, now))) {
                try {
                    task.finishAndRemoveTask()
                } catch (_: Exception) {
                }
            }
        }
    }

    fun closeAll(context: Context) {
        pendingLaunches.clear()
        val snapshot = active.values.mapNotNull { it.get() }
        active.clear()
        for (act in snapshot) {
            if (isAlive(act)) {
                act.runOnUiThread {
                    try {
                        act.finishAndRemoveTask()
                    } catch (_: Exception) {
                    }
                }
            }
        }
        val am = context.getSystemService(ActivityManager::class.java)
        if (am != null) {
            for (task in am.appTasks) {
                val info = try {
                    task.taskInfo
                } catch (_: Exception) {
                    null
                } ?: continue
                if (isStreamTask(info)) {
                    try {
                        task.finishAndRemoveTask()
                    } catch (_: Exception) {
                    }
                }
            }
        }
        notifyListeners()
    }
}
