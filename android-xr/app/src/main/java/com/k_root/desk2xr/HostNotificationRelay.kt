package com.k_root.desk2xr

import android.Manifest
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import androidx.core.app.NotificationCompat
import androidx.core.app.NotificationManagerCompat
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean

object HostNotificationRelay {
    private const val PREF_FILE = "desk2xr_prefs"
    private const val KEY_ENABLED = "relay_host_notifications_enabled"
    const val CHANNEL_ID = "desk2xr_host_notifications"
    private const val MAX_POST_PER_POLL = 8
    private const val NOTIF_ID_BASE = 20000

    private val lastSeenSeqByHost = ConcurrentHashMap<String, Long>()
    private val inFlightByHost = ConcurrentHashMap<String, AtomicBoolean>()
    private val channelCreated = AtomicBoolean(false)
    private val ioExecutor = Executors.newSingleThreadExecutor { r ->
        Thread(r, "desk2xr-notif-relay").apply { isDaemon = true }
    }

    fun isEnabled(context: Context): Boolean =
        context.getSharedPreferences(PREF_FILE, Context.MODE_PRIVATE)
            .getBoolean(KEY_ENABLED, true)

    fun setEnabled(context: Context, enabled: Boolean) {
        context.getSharedPreferences(PREF_FILE, Context.MODE_PRIVATE)
            .edit()
            .putBoolean(KEY_ENABLED, enabled)
            .apply()
    }

    fun hasNotificationPermission(context: Context): Boolean {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) return true
        return context.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) ==
            PackageManager.PERMISSION_GRANTED
    }

    private fun ensureChannel(context: Context) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return
        if (!channelCreated.compareAndSet(false, true)) return
        val nm = context.getSystemService(Context.NOTIFICATION_SERVICE) as? NotificationManager ?: return
        val label = AppI18n.notificationRelaySettings(context).channelName
        val ch = NotificationChannel(CHANNEL_ID, label, NotificationManager.IMPORTANCE_DEFAULT).apply {
            setSound(null, null)
            enableVibration(false)
            setShowBadge(true)
        }
        nm.createNotificationChannel(ch)
    }

    fun onHostPing(
        context: Context,
        hostKey: String,
        ip: String,
        port: Int,
        token: String,
        notifSeq: Long,
        pingHostName: String,
    ) {
        val cleanKey = hostKey.trim()
        if (cleanKey.isEmpty() || notifSeq < 0L) return
        if (!isEnabled(context) || !hasNotificationPermission(context)) {
            lastSeenSeqByHost[cleanKey] = notifSeq
            return
        }
        val prev = lastSeenSeqByHost[cleanKey]
        if (prev == null || notifSeq < prev) {
            // Seed baseline on first sight or host restart so old notifications do not flood.
            lastSeenSeqByHost[cleanKey] = notifSeq
            return
        }
        if (notifSeq == prev) return
        val guard = inFlightByHost.computeIfAbsent(cleanKey) { AtomicBoolean(false) }
        if (!guard.compareAndSet(false, true)) return
        val app = context.applicationContext
        ioExecutor.execute {
            try {
                val res = Desk2XRProtocol.pollHostNotifications(ip, port, token, prev) ?: return@execute
                val nextSeq = maxOf(notifSeq, res.latestSeq)
                lastSeenSeqByHost[cleanKey] = nextSeq
                if (res.items.isEmpty()) return@execute
                ensureChannel(app)
                val hostLabel = res.hostName.ifEmpty { pingHostName }.ifEmpty { ip }
                val accent = try {
                    HostColorStore.colorIntForHost(app, cleanKey)
                } catch (_: Exception) {
                    0xFF3B82F6.toInt()
                }
                val slice = if (res.items.size > MAX_POST_PER_POLL) {
                    res.items.takeLast(MAX_POST_PER_POLL)
                } else {
                    res.items
                }
                val mgr = NotificationManagerCompat.from(app)
                for (item in slice) {
                    postSingle(app, mgr, cleanKey, hostLabel, accent, item)
                }
            } catch (_: Exception) {
            } finally {
                guard.set(false)
            }
        }
    }

    private fun postSingle(
        context: Context,
        mgr: NotificationManagerCompat,
        hostKey: String,
        hostLabel: String,
        accentColor: Int,
        item: HostNotificationItem,
    ) {
        if (!hasNotificationPermission(context)) return
        val launchIntent = Intent(context, LauncherActivity::class.java).apply {
            flags = Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_SINGLE_TOP
        }
        val pi = PendingIntent.getActivity(
            context,
            0,
            launchIntent,
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
        )
        val subText = if (item.app.isNotEmpty()) "$hostLabel • ${item.app}" else hostLabel
        val title = item.title.ifEmpty { item.app.ifEmpty { hostLabel } }
        val builder = NotificationCompat.Builder(context, CHANNEL_ID)
            .setSmallIcon(android.R.drawable.presence_video_online)
            .setSubText(subText)
            .setContentTitle(title)
            .setColor(accentColor)
            .setAutoCancel(true)
            .setSilent(true)
            .setPriority(NotificationCompat.PRIORITY_DEFAULT)
            .setContentIntent(pi)
        if (item.body.isNotEmpty()) {
            builder.setContentText(item.body)
            builder.setStyle(NotificationCompat.BigTextStyle().bigText(item.body))
        }
        val stableKey = if (item.tag.isNotEmpty()) {
            "$hostKey|${item.app}:${item.group}:${item.tag}"
        } else {
            "$hostKey|id:${item.id}"
        }
        val notifId = NOTIF_ID_BASE + (stableKey.hashCode() and 0x0FFFFFFF)
        try {
            mgr.notify(notifId, builder.build())
        } catch (_: SecurityException) {
        }
    }
}
