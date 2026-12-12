package com.k_root.kokage_desk

import android.app.ActivityManager
import android.content.Context
import android.net.Uri
import android.os.Handler
import android.os.Looper
import java.lang.ref.WeakReference
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.CopyOnWriteArraySet

object StreamWindowRegistry {
    private val active = ConcurrentHashMap<String, WeakReference<StreamWindowActivity>>()
    private val pendingLaunches = ConcurrentHashMap<String, Long>()
    private val listeners = CopyOnWriteArraySet<() -> Unit>()
    private val mainHandler = Handler(Looper.getMainLooper())
    private const val LAUNCH_GRACE_MS = 4000L

    fun buildUri(ip: String, type: String, id: String): Uri =
        Uri.parse("kokagedesk://stream/$ip/$type/${Uri.encode(id)}")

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

    internal fun triggerChanged() = notifyListeners()

    fun markLaunching(uri: Uri) {
        pendingLaunches[uri.toString()] = System.currentTimeMillis()
    }

    fun notifyTransportChanged(hostKey: String, newIp: String, newToken: String, isUsbWired: Boolean = false) {
        if (hostKey.isEmpty() || newIp.isEmpty()) return
        val prefix = "kokagedesk://stream/${Uri.encode(hostKey)}/"
        for (entry in active.entries) {
            if (!entry.key.startsWith(prefix)) continue
            val act = entry.value.get() ?: continue
            if (isAlive(act)) {
                act.onTransportUpdated(newIp, newToken, isUsbWired)
            }
        }
    }

    fun register(uriStr: String, activity: StreamWindowActivity) {
        if (uriStr.isEmpty()) return
        pendingLaunches.remove(uriStr)
        val prev = active.put(uriStr, WeakReference(activity))?.get()
        if (prev != null && prev !== activity && !prev.isFinishing && !prev.isDestroyed) {
            prev.runOnUiThread {
                try {
                    if (prev is SpatialStreamActivity) prev.finish() else prev.finishAndRemoveTask()
                } catch (_: Exception) {
                }
            }
        }
        notifyListeners()
    }

    fun unregister(uriStr: String, activity: StreamWindowActivity) {
        if (uriStr.isEmpty()) return
        pendingLaunches.remove(uriStr)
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
        val ts = pendingLaunches[key] ?: return false
        if (now - ts <= LAUNCH_GRACE_MS) return true
        pendingLaunches.remove(key, ts)
        return false
    }

    private fun isStreamTask(info: ActivityManager.RecentTaskInfo): Boolean {
        if (info.baseActivity?.className == LauncherActivity::class.java.name) return false
        val cls = StreamWindowActivity::class.java.name
        if (info.baseIntent?.component?.className == cls) return true
        if (info.topActivity?.className == cls) return true
        if (info.baseIntent?.data?.scheme == "kokagedesk") return true
        return false
    }

    fun isOpen(context: Context, uri: Uri): Boolean {
        val key = uri.toString()
        if (XrSpatialSceneController.hasPanel(key)) {
            return true
        }
        val ref = active[key]?.get()
        if (isAlive(ref)) {
            return true
        }
        if (isPendingLaunch(key)) {
            return true
        }
        val am = context.getSystemService(ActivityManager::class.java)
        if (am != null) {
            for (task in am.appTasks) {
                val info = try {
                    task.taskInfo
                } catch (_: Exception) {
                    null
                } ?: continue
                if (isStreamTask(info) && info.baseIntent?.data == uri) {
                    try {
                        task.finishAndRemoveTask()
                    } catch (_: Exception) {
                    }
                }
            }
        }
        return false
    }

    fun close(context: Context, uri: Uri): Boolean {
        val key = uri.toString()
        pendingLaunches.remove(key)
        var closed = XrSpatialSceneController.closePanel(key)
        val ref = active.remove(key)?.get()
        if (isAlive(ref)) {
            closed = true
            ref?.runOnUiThread {
                try {
                    if (ref is SpatialStreamActivity) ref.finish() else ref.finishAndRemoveTask()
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
            if (now - entry.value > LAUNCH_GRACE_MS + 500L) {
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
            val uriStr = info.baseIntent?.dataString ?: ""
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
            val uriStr = info.baseIntent?.dataString ?: ""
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
        XrSpatialSceneController.closeAllPanels()
        val snapshot = active.values.mapNotNull { it.get() }
        active.clear()
        for (act in snapshot) {
            if (isAlive(act)) {
                act.runOnUiThread {
                    try {
                        if (act is SpatialStreamActivity) act.finish() else act.finishAndRemoveTask()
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
