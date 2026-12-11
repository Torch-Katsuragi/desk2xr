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
    private val listeners = CopyOnWriteArraySet<() -> Unit>()
    private val mainHandler = Handler(Looper.getMainLooper())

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

    fun register(uriStr: String, activity: StreamWindowActivity) {
        if (uriStr.isEmpty()) return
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

    fun isOpen(context: Context, uri: Uri): Boolean {
        val key = uri.toString()
        val ref = active[key]?.get()
        if (ref != null && !ref.isFinishing && !ref.isDestroyed) {
            return true
        }
        val am = context.getSystemService(ActivityManager::class.java) ?: return false
        for (task in am.appTasks) {
            val info = try {
                task.taskInfo
            } catch (_: Exception) {
                null
            } ?: continue
            if (info.numActivities > 0 && info.baseIntent?.data == uri) {
                return true
            }
        }
        return false
    }

    fun close(context: Context, uri: Uri): Boolean {
        val key = uri.toString()
        var closed = false
        val ref = active.remove(key)?.get()
        if (ref != null && !ref.isFinishing && !ref.isDestroyed) {
            closed = true
            ref.runOnUiThread {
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
}
