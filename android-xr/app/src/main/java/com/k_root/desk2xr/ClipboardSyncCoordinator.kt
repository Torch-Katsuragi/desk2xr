package com.k_root.desk2xr

import android.app.Activity
import android.content.ClipData
import android.content.ClipDescription
import android.content.ClipboardManager
import android.content.ContentProvider
import android.content.ContentResolver
import android.content.ContentUris
import android.content.ContentValues
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.database.ContentObserver
import android.database.Cursor
import android.database.MatrixCursor
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.ParcelFileDescriptor
import android.os.SystemClock
import android.provider.MediaStore
import android.provider.OpenableColumns
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputConnection
import android.view.inputmethod.InputContentInfo
import android.webkit.MimeTypeMap
import android.widget.Toast
import java.io.BufferedOutputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileInputStream
import java.io.FileNotFoundException
import java.io.FileOutputStream
import java.io.RandomAccessFile
import java.net.URLDecoder
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.security.MessageDigest
import java.text.Normalizer
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicLong

class ClipboardImageProvider : ContentProvider() {
    companion object {
        const val AUTHORITY = "com.k_root.desk2xr.clipprovider"
        private const val SUBDIR = "shared_clip"

        fun sharedDir(context: Context): File =
            File(context.cacheDir, SUBDIR).apply { mkdirs() }

        fun buildUri(fileName: String): Uri =
            Uri.Builder()
                .scheme("content")
                .authority(AUTHORITY)
                .appendPath(fileName)
                .build()
    }

    override fun onCreate(): Boolean = true

    private fun resolveSafeFile(uri: Uri): File? {
        val ctx = context ?: return null
        val name = uri.lastPathSegment?.trim().orEmpty()
        if (name.isEmpty() || name.contains('/') || name.contains('\\') || name.contains("..")) return null
        val dir = sharedDir(ctx)
        val file = File(dir, name)
        return try {
            val dirCanon = dir.canonicalPath + File.separator
            if (file.canonicalPath.startsWith(dirCanon)) file else null
        } catch (_: Exception) {
            null
        }
    }

    override fun getType(uri: Uri): String = "image/png"

    override fun query(
        uri: Uri,
        projection: Array<out String>?,
        selection: String?,
        selectionArgs: Array<out String>?,
        sortOrder: String?,
    ): Cursor {
        val file = resolveSafeFile(uri)
        val cols = projection ?: arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE)
        val cursor = MatrixCursor(cols, 1)
        if (file != null && file.exists()) {
            val row = arrayOfNulls<Any>(cols.size)
            for (i in cols.indices) {
                row[i] = when (cols[i]) {
                    OpenableColumns.DISPLAY_NAME -> file.name
                    OpenableColumns.SIZE -> file.length()
                    else -> null
                }
            }
            cursor.addRow(row)
        }
        return cursor
    }

    override fun openFile(uri: Uri, mode: String): ParcelFileDescriptor {
        val file = resolveSafeFile(uri)
        if (file == null || !file.exists()) {
            throw FileNotFoundException("Clipboard image not found")
        }
        return ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY)
    }

    override fun insert(uri: Uri, values: ContentValues?): Uri? = null
    override fun delete(uri: Uri, selection: String?, selectionArgs: Array<out String>?): Int = 0
    override fun update(uri: Uri, values: ContentValues?, selection: String?, selectionArgs: Array<out String>?): Int = 0
}

object ClipboardSyncCoordinator {
    const val MAX_SYNC_BYTES = 10 * 1024 * 1024
    private const val AUTO_FILE_SYNC_MAX_BYTES = 32L * 1024L * 1024L
    private const val MANUAL_FILE_SYNC_MAX_BYTES = 64L * 1024L * 1024L
    private const val WIRELESS_RELAY_PACE_BPS = 4L * 1024L * 1024L // 32 Mbps
    const val PREF_AUTO_SYNC_SCREENSHOTS = "auto_sync_xr_screenshots"
    private const val POLL_INTERVAL_MS = 1200L

    data class SyncHostEndpoint(
        val hostKey: String,
        val ip: String,
        val port: Int,
        val token: String,
    )

    private val mainHandler = Handler(Looper.getMainLooper())
    private val ioExecutor = Executors.newSingleThreadExecutor { r ->
        Thread(r, "desk2xr-clipsync").apply { isDaemon = true }
    }
    private val fileRelayExecutor = Executors.newSingleThreadExecutor { r ->
        Thread(r, "desk2xr-fileclip").apply { isDaemon = true }
    }
    private val initialized = AtomicBoolean(false)
    private val screenshotObserverRegistered = AtomicBoolean(false)
    private val syncLock = Any()
    private val fileGen = AtomicLong(0L)
    private val activeFileRelayCount = AtomicInteger(0)
    private val hostKnownHashes = ConcurrentHashMap<String, String>()
    private val handledScreenshotIds = java.util.Collections.synchronizedSet(HashSet<Long>())

    @Volatile
    private var appCtx: Context? = null

    @Volatile
    private var baselineMaxMediaId: Long = 0L

    @Volatile
    private var lastHandledScreenshotId: Long = 0L

    private var screenshotObserver: ContentObserver? = null

    @Volatile
    private var primaryEndpoint: SyncHostEndpoint? = null

    @Volatile
    private var lastGlobalHash: String = ""

    @Volatile
    private var lastObservedXrClipHash: String = ""

    @Volatile
    private var xrBaselineSeeded: Boolean = false

    @Volatile
    private var activeGlobalKind: String = ""

    @Volatile
    private var lastFilesSourceHost: SyncHostEndpoint? = null

    @Volatile
    private var lastFilesBytes: Long = 0L

    @Volatile
    private var lastFilesEventElapsedMs: Long = 0L

    @Volatile
    private var lastFilesTopNames: Set<String> = emptySet()

    @Volatile
    private var lastWrittenXrUriStr: String = ""

    @Volatile
    private var lastWrittenXrImageUri: Uri? = null

    private var pollThread: Thread? = null

    fun init(context: Context) {
        val app = context.applicationContext
        appCtx = app
        if (!initialized.compareAndSet(false, true)) return

        mainHandler.post {
            try {
                checkLocalXrClipboardNow(app, fromListener = false)
                val cm = app.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
                cm?.addPrimaryClipChangedListener {
                    checkLocalXrClipboardNow(app, fromListener = true)
                }
            } catch (_: Exception) {
            }
        }
        ensureScreenshotObserverRegistered(app)

        pollThread = Thread({
            while (true) {
                try {
                    val endpoints = collectActiveEndpoints()
                    if (endpoints.isNotEmpty()) {
                        val polled = ArrayList<Pair<SyncHostEndpoint, HostUpdateStatus>>(endpoints.size)
                        for (ep in endpoints) {
                            try {
                                val st = Desk2XRProtocol.pingHost(ep.ip, ep.port, ep.token)
                                HostNotificationRelay.onHostPing(
                                    app, ep.hostKey, ep.ip, ep.port, ep.token, st.notifSeq, st.hostName
                                )
                                if (st.clipHash.isNotEmpty() && st.clipKind != "none") {
                                    polled.add(ep to st)
                                }
                            } catch (_: Exception) {
                            }
                        }

                        val changed = ArrayList<Pair<SyncHostEndpoint, HostUpdateStatus>>()
                        synchronized(syncLock) {
                            for ((ep, st) in polled) {
                                if (!hostKnownHashes.containsKey(ep.hostKey)) {
                                    hostKnownHashes[ep.hostKey] = st.clipHash
                                    if (lastGlobalHash.isEmpty()) {
                                        lastGlobalHash = st.clipHash
                                    }
                                    continue
                                }
                                if (st.clipHash != hostKnownHashes[ep.hostKey] && st.clipHash != lastGlobalHash) {
                                    changed.add(ep to st)
                                }
                            }
                        }

                        // Boundary re-check: if a multi-host session sees only "text" changes,
                        // briefly re-ping the other endpoints to catch a simultaneous "files" copy
                        // before hypervisor clipboard sync (e.g. SPICE) leaks a raw path string.
                        if (changed.isNotEmpty() && endpoints.size > 1 && changed.none { it.second.clipKind == "files" }) {
                            val allText = changed.all { it.second.clipKind == "text" }
                            if (allText) {
                                try {
                                    Thread.sleep(50L)
                                } catch (_: InterruptedException) {
                                    break
                                }
                                val changedKeys = changed.map { it.first.hostKey }.toSet()
                                for (ep in endpoints) {
                                    if (changedKeys.contains(ep.hostKey)) continue
                                    try {
                                        val st = Desk2XRProtocol.pingHost(ep.ip, ep.port, ep.token)
                                        if (st.clipKind == "files" && st.clipHash.isNotEmpty()) {
                                            val isNewFile = synchronized(syncLock) {
                                                st.clipHash != hostKnownHashes[ep.hostKey] && st.clipHash != lastGlobalHash
                                            }
                                            if (isNewFile) {
                                                changed.add(ep to st)
                                            }
                                        }
                                    } catch (_: Exception) {
                                    }
                                }
                            }
                        }

                        if (changed.isNotEmpty()) {
                            val primaryKey = primaryEndpoint?.hostKey
                            val fileCandidates = changed.filter {
                                it.second.clipKind == "files" && it.second.clipFilesBytes <= AUTO_FILE_SYNC_MAX_BYTES
                            }
                            if (fileCandidates.isNotEmpty()) {
                                val winner = fileCandidates.firstOrNull { primaryKey != null && it.first.hostKey == primaryKey }
                                    ?: fileCandidates.first()
                                handleRemoteMeta(
                                    winner.first,
                                    winner.second.clipKind,
                                    winner.second.clipHash,
                                    isInstantPush = false,
                                    filesBytes = winner.second.clipFilesBytes,
                                )
                            } else {
                                for ((ep, st) in changed) {
                                    handleRemoteMeta(
                                        ep,
                                        st.clipKind,
                                        st.clipHash,
                                        isInstantPush = false,
                                        filesBytes = st.clipFilesBytes,
                                    )
                                }
                            }
                        }

                        var catchUpSrc: SyncHostEndpoint? = null
                        var catchUpHash = ""
                        synchronized(syncLock) {
                            val src = lastFilesSourceHost
                            if (activeFileRelayCount.get() == 0 &&
                                activeGlobalKind == "files" && src != null && lastGlobalHash.isNotEmpty() &&
                                lastFilesBytes in 1..AUTO_FILE_SYNC_MAX_BYTES
                            ) {
                                val hasMissing = endpoints.any { ep ->
                                    ep.hostKey != src.hostKey &&
                                        hostKnownHashes.containsKey(ep.hostKey) &&
                                        hostKnownHashes[ep.hostKey] != lastGlobalHash
                                }
                                if (hasMissing) {
                                    catchUpSrc = src
                                    catchUpHash = lastGlobalHash
                                }
                            }
                        }
                        if (catchUpSrc != null && catchUpHash.isNotEmpty()) {
                            val srcEp = catchUpSrc!!
                            val targetHash = catchUpHash
                            activeFileRelayCount.incrementAndGet()
                            fileRelayExecutor.execute {
                                try {
                                    relayFilesBetweenHosts(app, srcEp, targetHash)
                                } finally {
                                    activeFileRelayCount.decrementAndGet()
                                }
                            }
                        }
                    }
                } catch (_: Exception) {
                }
                try {
                    Thread.sleep(POLL_INTERVAL_MS)
                } catch (_: InterruptedException) {
                    break
                }
            }
        }, "desk2xr-clip-poll").apply {
            isDaemon = true
            start()
        }
    }

    fun mediaPermissionName(): String =
        if (Build.VERSION.SDK_INT >= 33) {
            android.Manifest.permission.READ_MEDIA_IMAGES
        } else {
            android.Manifest.permission.READ_EXTERNAL_STORAGE
        }

    fun hasMediaImagePermission(context: Context): Boolean =
        context.checkSelfPermission(mediaPermissionName()) == PackageManager.PERMISSION_GRANTED

    fun isAutoScreenshotSyncEnabled(context: Context): Boolean =
        context.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
            .getBoolean(PREF_AUTO_SYNC_SCREENSHOTS, true)

    fun ensureScreenshotObserverRegistered(context: Context) {
        val app = context.applicationContext
        appCtx = app
        if (!hasMediaImagePermission(app) || !isAutoScreenshotSyncEnabled(app)) return
        if (!screenshotObserverRegistered.compareAndSet(false, true)) return

        ioExecutor.execute {
            baselineMaxMediaId = queryLatestMediaId(app)
            if (lastHandledScreenshotId < baselineMaxMediaId) {
                lastHandledScreenshotId = baselineMaxMediaId
            }
            mainHandler.post {
                try {
                    val obs = object : ContentObserver(mainHandler) {
                        override fun onChange(selfChange: Boolean, uri: Uri?) {
                            val ctxNow = appCtx ?: return
                            if (!isAutoScreenshotSyncEnabled(ctxNow) || !hasMediaImagePermission(ctxNow)) return
                            mainHandler.postDelayed({ ioExecutor.execute { scanForNewScreenshot(ctxNow) } }, 120L)
                            mainHandler.postDelayed({ ioExecutor.execute { scanForNewScreenshot(ctxNow) } }, 500L)
                            mainHandler.postDelayed({ ioExecutor.execute { scanForNewScreenshot(ctxNow) } }, 1050L)
                        }
                    }
                    screenshotObserver = obs
                    app.contentResolver.registerContentObserver(
                        MediaStore.Images.Media.EXTERNAL_CONTENT_URI,
                        true,
                        obs
                    )
                } catch (_: Exception) {
                    screenshotObserverRegistered.set(false)
                }
            }
        }
    }

    private fun queryLatestMediaId(context: Context): Long {
        return try {
            val args = Bundle().apply {
                putString(ContentResolver.QUERY_ARG_SQL_SORT_ORDER, "${MediaStore.Images.Media._ID} DESC")
                putInt(ContentResolver.QUERY_ARG_LIMIT, 1)
            }
            context.contentResolver.query(
                MediaStore.Images.Media.EXTERNAL_CONTENT_URI,
                arrayOf(MediaStore.Images.Media._ID),
                args,
                null
            )?.use { c ->
                if (c.moveToFirst()) c.getLong(0) else 0L
            } ?: 0L
        } catch (_: Exception) {
            0L
        }
    }

    private fun scanForNewScreenshot(context: Context) {
        if (!isAutoScreenshotSyncEnabled(context) || !hasMediaImagePermission(context)) return
        val nowSec = System.currentTimeMillis() / 1000L
        val proj = arrayOf(
            MediaStore.Images.Media._ID,
            MediaStore.Images.Media.DISPLAY_NAME,
            MediaStore.Images.Media.RELATIVE_PATH,
            MediaStore.Images.Media.DATE_ADDED,
            MediaStore.Images.Media.DATE_MODIFIED,
            MediaStore.Images.Media.SIZE,
            MediaStore.Images.Media.IS_PENDING,
        )
        val args = Bundle().apply {
            putString(ContentResolver.QUERY_ARG_SQL_SORT_ORDER, "${MediaStore.Images.Media._ID} DESC")
            putInt(ContentResolver.QUERY_ARG_LIMIT, 6)
        }
        val candidates = ArrayList<Pair<Long, Uri>>()
        try {
            context.contentResolver.query(
                MediaStore.Images.Media.EXTERNAL_CONTENT_URI,
                proj,
                args,
                null
            )?.use { c ->
                val idxId = c.getColumnIndexOrThrow(MediaStore.Images.Media._ID)
                val idxName = c.getColumnIndex(MediaStore.Images.Media.DISPLAY_NAME)
                val idxRel = c.getColumnIndex(MediaStore.Images.Media.RELATIVE_PATH)
                val idxAdded = c.getColumnIndex(MediaStore.Images.Media.DATE_ADDED)
                val idxMod = c.getColumnIndex(MediaStore.Images.Media.DATE_MODIFIED)
                val idxSize = c.getColumnIndex(MediaStore.Images.Media.SIZE)
                val idxPend = c.getColumnIndex(MediaStore.Images.Media.IS_PENDING)
                while (c.moveToNext()) {
                    val id = c.getLong(idxId)
                    if (id <= baselineMaxMediaId || id <= lastHandledScreenshotId || handledScreenshotIds.contains(id)) {
                        continue
                    }
                    val pending = if (idxPend >= 0) c.getInt(idxPend) else 0
                    val size = if (idxSize >= 0) c.getLong(idxSize) else 0L
                    if (pending != 0 || size <= 0L || size > (MAX_SYNC_BYTES + 2 * 1024 * 1024).toLong()) {
                        continue
                    }
                    val added = if (idxAdded >= 0) c.getLong(idxAdded) else 0L
                    val modified = if (idxMod >= 0) c.getLong(idxMod) else 0L
                    val ts = maxOf(added, modified)
                    if (ts > 0L && (nowSec - ts) > 30L) {
                        continue
                    }
                    val name = if (idxName >= 0) c.getString(idxName).orEmpty() else ""
                    val rel = if (idxRel >= 0) c.getString(idxRel).orEmpty() else ""
                    val isScreenshot = rel.contains("Screenshot", ignoreCase = true) ||
                        name.contains("Screenshot", ignoreCase = true) ||
                        name.startsWith("スクリーンショット")
                    if (!isScreenshot) continue
                    candidates.add(id to ContentUris.withAppendedId(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, id))
                }
            }
        } catch (_: Exception) {
            return
        }

        for ((id, uri) in candidates) {
            val pngBytes = readImageUriAsPngBytes(context, uri) ?: continue
            if (pngBytes.isEmpty() || pngBytes.size > MAX_SYNC_BYTES) continue
            handledScreenshotIds.add(id)
            if (id > lastHandledScreenshotId) lastHandledScreenshotId = id
            val hash = sha256Hex16("I:", pngBytes)
            synchronized(syncLock) {
                if (hash == lastGlobalHash) return
                lastGlobalHash = hash
                activeGlobalKind = "image"
                lastFilesSourceHost = null
            }
            writePayloadToXrClipboard(context, "image/png", pngBytes)
            var targets = collectActiveEndpoints()
            if (targets.isEmpty()) {
                targets = discoverReachableSavedEndpoints(context)
            }
            for (t in targets) {
                hostKnownHashes[t.hostKey] = hash
                try {
                    Desk2XRProtocol.pushHostClipboardPayload(
                        ip = t.ip,
                        port = t.port,
                        token = t.token,
                        mimeType = "image/png",
                        bytes = pngBytes,
                        paste = false,
                    )
                } catch (_: Exception) {
                }
            }
            mainHandler.post {
                try {
                    Toast.makeText(context, AppI18n.s(context).autoSyncedScreenshotToast, Toast.LENGTH_SHORT).show()
                } catch (_: Exception) {
                }
            }
            break
        }
    }

    fun setPrimaryHost(hostKey: String, ip: String, port: Int, token: String) {
        val cleanKey = hostKey.trim()
        val cleanIp = ip.trim()
        val cleanTok = token.trim()
        if (cleanKey.isEmpty() || cleanIp.isEmpty() || cleanTok.isEmpty()) {
            primaryEndpoint = null
            return
        }
        val ep = SyncHostEndpoint(cleanKey, cleanIp, port, cleanTok)
        val prev = primaryEndpoint
        primaryEndpoint = ep
        if (prev == null || prev.hostKey != ep.hostKey || prev.ip != ep.ip) {
            ioExecutor.execute {
                try {
                    val st = Desk2XRProtocol.pingHost(ep.ip, ep.port, ep.token)
                    appCtx?.let { ctx ->
                        HostNotificationRelay.onHostPing(
                            ctx, ep.hostKey, ep.ip, ep.port, ep.token, st.notifSeq, st.hostName
                        )
                    }
                    if (st.clipHash.isNotEmpty() && st.clipKind != "none") {
                        handleRemoteMeta(ep, st.clipKind, st.clipHash, isInstantPush = false, filesBytes = st.clipFilesBytes)
                    }
                } catch (_: Exception) {
                }
            }
        }
    }

    fun collectActiveEndpoints(): List<SyncHostEndpoint> {
        val byKey = LinkedHashMap<String, SyncHostEndpoint>()
        fun addEp(ep: SyncHostEndpoint?) {
            if (ep == null || ep.hostKey.isEmpty() || ep.ip.isEmpty() || ep.token.isEmpty()) return
            val existing = byKey[ep.hostKey]
            if (existing == null || (ep.ip == "127.0.0.1" && existing.ip != "127.0.0.1")) {
                byKey[ep.hostKey] = ep
            }
        }
        addEp(primaryEndpoint)
        for (ep in StreamWindowRegistry.activeHostEndpoints()) {
            addEp(ep)
        }
        addEp(PcKeyboardBridge.activeSyncEndpoint())
        return ArrayList(byKey.values)
    }

    fun sha256Hex16(prefix: String, bytes: ByteArray): String {
        val md = MessageDigest.getInstance("SHA-256")
        if (prefix.isNotEmpty()) {
            md.update(prefix.toByteArray(Charsets.US_ASCII))
        }
        md.update(bytes)
        val digest = md.digest()
        val sb = StringBuilder(16)
        for (i in 0 until 8) {
            sb.append(String.format("%02x", digest[i].toInt() and 0xFF))
        }
        return sb.toString()
    }

    private fun computeCanonicalD2xfFilesHash(entries: List<Pair<String, Long>>): String {
        val sorted = entries.sortedWith { a, b ->
            val ba = a.first.toByteArray(Charsets.UTF_8)
            val bb = b.first.toByteArray(Charsets.UTF_8)
            val minLen = minOf(ba.size, bb.size)
            var cmp = 0
            for (i in 0 until minLen) {
                val ua = ba[i].toInt() and 0xFF
                val ub = bb[i].toInt() and 0xFF
                if (ua != ub) {
                    cmp = ua - ub
                    break
                }
            }
            if (cmp != 0) cmp else (ba.size - bb.size)
        }
        val bos = ByteArrayOutputStream()
        val lenBuf = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN)
        for ((relPath, sz) in sorted) {
            bos.write('F'.code)
            bos.write(relPath.toByteArray(Charsets.UTF_8))
            bos.write(0)
            lenBuf.clear()
            lenBuf.putLong(sz)
            bos.write(lenBuf.array())
        }
        return sha256Hex16("F:", bos.toByteArray())
    }

    fun markTextWrittenToXr(text: String) {
        if (text.isEmpty()) return
        val bytes = text.toByteArray(Charsets.UTF_8)
        if (bytes.size > MAX_SYNC_BYTES) return
        val hash = sha256Hex16("T:", bytes)
        synchronized(syncLock) {
            lastGlobalHash = hash
            lastObservedXrClipHash = hash
            xrBaselineSeeded = true
            activeGlobalKind = "text"
            lastFilesSourceHost = null
        }
    }

    fun onInstantHostClipboardNotification(
        hostKey: String,
        ip: String,
        port: Int,
        token: String,
        kind: String,
        hash: String,
    ) {
        if (hostKey.isEmpty() || ip.isEmpty() || token.isEmpty() || hash.isEmpty() || kind == "none") return
        val ep = SyncHostEndpoint(hostKey, ip, port, token)
        ioExecutor.execute {
            handleRemoteMeta(ep, kind, hash, isInstantPush = true)
        }
    }

    private fun extractD2xfTopNames(d2xfFile: File): Set<String> {
        val out = HashSet<String>()
        try {
            RandomAccessFile(d2xfFile, "r").use { raf ->
                if (raf.length() < 16L) return emptySet()
                val hdr = ByteArray(16)
                raf.readFully(hdr)
                val hbb = ByteBuffer.wrap(hdr).order(ByteOrder.LITTLE_ENDIAN)
                val magic = hbb.getInt()
                val ver = hbb.getInt()
                val count = hbb.getInt()
                if (magic != 0x46583244 || ver != 1 || count <= 0 || count > 256) return emptySet()

                val ehdr = ByteArray(20)
                for (i in 0 until count) {
                    if (raf.filePointer + 20L > raf.length()) break
                    raf.readFully(ehdr)
                    val ebb = ByteBuffer.wrap(ehdr).order(ByteOrder.LITTLE_ENDIAN)
                    ebb.get() // typ
                    ebb.get() // flags
                    val pathLen = ebb.short.toInt() and 0xFFFF
                    ebb.getLong() // mtime
                    val dataLen = ebb.getLong()
                    if (pathLen <= 0 || dataLen < 0L || raf.filePointer + pathLen.toLong() + dataLen + 4L > raf.length()) {
                        break
                    }
                    val pathBytes = ByteArray(pathLen)
                    raf.readFully(pathBytes)
                    val relPath = String(pathBytes, Charsets.UTF_8)
                    val top = Normalizer.normalize(relPath.substringBefore('/'), Normalizer.Form.NFC)
                    if (top.isNotEmpty()) out.add(top)
                    raf.seek(raf.filePointer + dataLen + 4L)
                }
            }
        } catch (_: Exception) {
            return emptySet()
        }
        return out
    }

    private fun isLikelyVmLeakedFileText(rawText: String, topNamesNfc: Set<String>, ageMs: Long): Boolean {
        val trimmed = rawText.trim()
        if (trimmed.isEmpty()) return false
        val lines = trimmed.lines().map { it.trim() }.filter { it.isNotEmpty() }
        if (lines.isEmpty() || lines.size > 256) return false
        for (line in lines) {
            val decoded = if (line.startsWith("file://", ignoreCase = true)) {
                val withoutScheme = line.substring(7)
                try {
                    URLDecoder.decode(withoutScheme.replace("+", "%2B"), "UTF-8")
                } catch (_: Exception) {
                    withoutScheme
                }
            } else {
                line
            }
            val baseName = Normalizer.normalize(
                decoded.substringAfterLast('/').substringAfterLast('\\'),
                Normalizer.Form.NFC
            )
            val isPathOrUri = line.startsWith("/") ||
                line.startsWith("file://", ignoreCase = true) ||
                (line.length >= 3 && line[1] == ':' && (line[2] == '\\' || line[2] == '/'))
            val matchesTopPathAnyAge = isPathOrUri && baseName.isNotEmpty() && topNamesNfc.contains(baseName)
            val matchesTopRecent = ageMs in 0L until 4500L && baseName.isNotEmpty() && topNamesNfc.contains(baseName)
            val looksLikeLocalPath = ageMs in 0L until 2500L &&
                (line.startsWith("/") || line.startsWith("file:///", ignoreCase = true)) &&
                !line.contains('\t')
            if (!matchesTopPathAnyAge && !matchesTopRecent && !looksLikeLocalPath) return false
        }
        return true
    }

    private fun handleRemoteMeta(
        host: SyncHostEndpoint,
        kind: String,
        hash: String,
        isInstantPush: Boolean,
        filesBytes: Long = 0L,
    ) {
        if (hash.isEmpty() || kind == "none") return
        if (kind == "files") {
            if (filesBytes > AUTO_FILE_SYNC_MAX_BYTES) return
            synchronized(syncLock) {
                val prevHostHash = hostKnownHashes.put(host.hostKey, hash)
                if (prevHostHash == null && !isInstantPush) {
                    if (lastGlobalHash.isEmpty()) {
                        lastGlobalHash = hash
                    }
                    return
                }
                if (!isInstantPush && hash == prevHostHash) return
                if (hash == lastGlobalHash) return
                lastGlobalHash = hash
                activeGlobalKind = "files"
                lastFilesSourceHost = host
                lastFilesBytes = filesBytes
                lastFilesEventElapsedMs = SystemClock.elapsedRealtime()
                lastFilesTopNames = emptySet()
            }
            val targets = collectActiveEndpoints().filter {
                it.hostKey != host.hostKey && hostKnownHashes[it.hostKey] != hash
            }
            if (targets.isEmpty()) return
            val ctx = appCtx ?: return
            activeFileRelayCount.incrementAndGet()
            fileRelayExecutor.execute {
                try {
                    relayFilesBetweenHosts(ctx, host, hash)
                } finally {
                    activeFileRelayCount.decrementAndGet()
                }
            }
            return
        }

        synchronized(syncLock) {
            val prevHostHash = hostKnownHashes[host.hostKey]
            if (prevHostHash == null && !isInstantPush) {
                hostKnownHashes[host.hostKey] = hash
                if (lastGlobalHash.isEmpty()) {
                    lastGlobalHash = hash
                }
                return
            }
            if (!isInstantPush && hash == prevHostHash) return
            if (hash == lastGlobalHash) {
                hostKnownHashes[host.hostKey] = hash
                return
            }
            // Guard A: never let a competing host's text change clobber an active file relay
            // (e.g. hypervisor clipboard forwarding raw paths while D2XF is in flight).
            if (kind == "text" &&
                activeGlobalKind == "files" &&
                activeFileRelayCount.get() > 0 &&
                host.hostKey != lastFilesSourceHost?.hostKey
            ) {
                return
            }
        }

        val payload = try {
            Desk2XRProtocol.fetchHostClipboardPayload(host.ip, host.port, host.token, MAX_SYNC_BYTES)
        } catch (_: Exception) {
            null
        } ?: return

        if (payload.bytes.isEmpty() || payload.bytes.size > MAX_SYNC_BYTES) return
        val isImage = payload.mimeType.startsWith("image/", ignoreCase = true)
        val actualHash = payload.hash.ifEmpty {
            sha256Hex16(if (isImage) "I:" else "T:", payload.bytes)
        }
        synchronized(syncLock) {
            if (actualHash.isEmpty() || actualHash == lastGlobalHash) {
                hostKnownHashes[host.hostKey] = actualHash
                return
            }
            // Guard B: reject hypervisor-leaked file path/name text for the active file bundle.
            if (!isImage &&
                activeGlobalKind == "files" &&
                lastFilesSourceHost != null &&
                host.hostKey != lastFilesSourceHost?.hostKey
            ) {
                val ageMs = maxOf(0L, SystemClock.elapsedRealtime() - lastFilesEventElapsedMs)
                val txt = String(payload.bytes, Charsets.UTF_8)
                if (isLikelyVmLeakedFileText(txt, lastFilesTopNames, ageMs)) {
                    hostKnownHashes[host.hostKey] = ""
                    return
                }
            }
            lastGlobalHash = actualHash
            activeGlobalKind = if (isImage) "image" else "text"
            lastFilesSourceHost = null
            lastFilesTopNames = emptySet()
            hostKnownHashes[host.hostKey] = actualHash
        }

        val ctx = appCtx
        if (ctx != null) {
            writePayloadToXrClipboard(ctx, payload.mimeType, payload.bytes)
        }
        fanOutToHosts(
            mimeType = if (isImage) "image/png" else "text/plain; charset=utf-8",
            bytes = payload.bytes,
            hash = actualHash,
            excludeHostKey = host.hostKey,
        )
    }

    private fun relayFilesBetweenHosts(
        context: Context,
        sourceHost: SyncHostEndpoint,
        expectedHash: String,
    ) {
        val pendingTargets = collectActiveEndpoints().filter {
            it.hostKey != sourceHost.hostKey && hostKnownHashes[it.hostKey] != expectedHash
        }
        if (pendingTargets.isEmpty()) return
        val tmpFile = File(context.cacheDir, "clip_files_relay_${System.nanoTime()}.d2xf")
        try {
            val hasWireless = sourceHost.ip != "127.0.0.1" || pendingTargets.any { it.ip != "127.0.0.1" }
            val paceBps = if (hasWireless) WIRELESS_RELAY_PACE_BPS else 0L
            val actualHash = Desk2XRProtocol.downloadHostClipboardFilesToFile(
                ip = sourceHost.ip,
                port = sourceHost.port,
                token = sourceHost.token,
                destFile = tmpFile,
                maxBytes = AUTO_FILE_SYNC_MAX_BYTES + 262144L,
                paceBytesPerSec = paceBps,
            )?.ifEmpty { expectedHash } ?: return

            if (!tmpFile.exists() || tmpFile.length() <= 0L) return
            val topNames = extractD2xfTopNames(tmpFile)
            synchronized(syncLock) {
                hostKnownHashes[sourceHost.hostKey] = actualHash
                lastGlobalHash = actualHash
                activeGlobalKind = "files"
                lastFilesSourceHost = sourceHost
                lastFilesBytes = tmpFile.length()
                lastFilesEventElapsedMs = SystemClock.elapsedRealtime()
                if (topNames.isNotEmpty()) {
                    lastFilesTopNames = topNames
                }
            }
            val latestTargets = collectActiveEndpoints().filter {
                it.hostKey != sourceHost.hostKey && hostKnownHashes[it.hostKey] != actualHash
            }
            for (target in latestTargets) {
                try {
                    val ok = Desk2XRProtocol.uploadHostClipboardFilesFromFile(
                        ip = target.ip,
                        port = target.port,
                        token = target.token,
                        srcFile = tmpFile,
                        paste = false,
                        paceBytesPerSec = paceBps,
                    )
                    if (ok) {
                        hostKnownHashes[target.hostKey] = actualHash
                    }
                } catch (_: Exception) {
                }
            }
        } catch (_: Exception) {
        } finally {
            try {
                if (tmpFile.exists()) tmpFile.delete()
            } catch (_: Exception) {
            }
        }
    }

    private fun fanOutToHosts(
        mimeType: String,
        bytes: ByteArray,
        hash: String,
        excludeHostKey: String? = null,
    ) {
        val targets = collectActiveEndpoints()
        for (target in targets) {
            if (excludeHostKey != null && target.hostKey == excludeHostKey) continue
            hostKnownHashes[target.hostKey] = hash
            try {
                Desk2XRProtocol.pushHostClipboardPayload(
                    ip = target.ip,
                    port = target.port,
                    token = target.token,
                    mimeType = mimeType,
                    bytes = bytes,
                    paste = false,
                )
            } catch (_: Exception) {
            }
        }
    }

    private fun isPngSignature(bytes: ByteArray): Boolean {
        return bytes.size >= 8 &&
            bytes[0] == 0x89.toByte() &&
            bytes[1] == 0x50.toByte() &&
            bytes[2] == 0x4E.toByte() &&
            bytes[3] == 0x47.toByte() &&
            bytes[4] == 0x0D.toByte() &&
            bytes[5] == 0x0A.toByte() &&
            bytes[6] == 0x1A.toByte() &&
            bytes[7] == 0x0A.toByte()
    }

    private fun writePayloadToXrClipboard(context: Context, mimeType: String, bytes: ByteArray): Boolean {
        val isImage = mimeType.startsWith("image/", ignoreCase = true)
        val localHash = sha256Hex16(if (isImage) "I:" else "T:", bytes)
        synchronized(syncLock) {
            lastObservedXrClipHash = localHash
            xrBaselineSeeded = true
        }
        return if (isImage) {
            val dir = ClipboardImageProvider.sharedDir(context)
            val gen = fileGen.incrementAndGet()
            val file = File(dir, "clip_$gen.png")
            try {
                file.writeBytes(bytes)
                dir.listFiles()?.forEach { old ->
                    if (old.name.startsWith("clip_") && old.name != file.name && old.name != "clip_${gen - 1}.png") {
                        old.delete()
                    }
                }
            } catch (_: Exception) {
                return false
            }
            val uri = ClipboardImageProvider.buildUri(file.name)
            mainHandler.post {
                try {
                    val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager ?: return@post
                    lastWrittenXrUriStr = uri.toString()
                    lastWrittenXrImageUri = uri
                    cm.setPrimaryClip(ClipData.newUri(context.contentResolver, "Desk2XR Image", uri))
                } catch (_: Exception) {
                }
            }
            true
        } else {
            val text = String(bytes, Charsets.UTF_8)
            mainHandler.post {
                try {
                    val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager ?: return@post
                    cm.setPrimaryClip(ClipData.newPlainText("Desk2XR", text))
                } catch (_: Exception) {
                }
            }
            true
        }
    }

    fun checkLocalXrClipboardNow(context: Context, fromListener: Boolean = false) {
        val ctx = context.applicationContext
        appCtx = ctx
        mainHandler.post {
            try {
                val cm = ctx.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager ?: return@post
                val clip = cm.primaryClip ?: return@post
                if (clip.itemCount <= 0) return@post
                val item = clip.getItemAt(0) ?: return@post
                val uri = item.uri
                if (uri != null) {
                    val uriStr = uri.toString()
                    if (uriStr == lastWrittenXrUriStr) return@post
                    val descType = (0 until clip.description.mimeTypeCount)
                        .map { clip.description.getMimeType(it) }
                        .firstOrNull { it.startsWith("image/", ignoreCase = true) }
                    val resolvedType = try { ctx.contentResolver.getType(uri) } catch (_: Exception) { null }
                    val isImg = (resolvedType?.startsWith("image/", ignoreCase = true) == true) || descType != null
                    if (isImg) {
                        ioExecutor.execute {
                            val pngBytes = readImageUriAsPngBytes(ctx, uri) ?: return@execute
                            val hash = sha256Hex16("I:", pngBytes)
                            synchronized(syncLock) {
                                if (!xrBaselineSeeded && !fromListener) {
                                    xrBaselineSeeded = true
                                    lastObservedXrClipHash = hash
                                    return@execute
                                }
                                xrBaselineSeeded = true
                                if (hash == lastObservedXrClipHash) return@execute
                                lastObservedXrClipHash = hash
                                if (hash == lastGlobalHash) return@execute
                                lastGlobalHash = hash
                                activeGlobalKind = "image"
                                lastFilesSourceHost = null
                            }
                            fanOutToHosts("image/png", pngBytes, hash)
                        }
                    }
                    return@post
                }

                val text = item.text?.toString()
                    ?: item.coerceToText(ctx)?.toString()
                    ?: return@post
                if (text.isEmpty()) return@post
                val utf8 = text.toByteArray(Charsets.UTF_8)
                if (utf8.size > MAX_SYNC_BYTES) return@post
                val hash = sha256Hex16("T:", utf8)
                synchronized(syncLock) {
                    if (!xrBaselineSeeded && !fromListener) {
                        xrBaselineSeeded = true
                        lastObservedXrClipHash = hash
                        return@post
                    }
                    xrBaselineSeeded = true
                    if (hash == lastObservedXrClipHash) return@post
                    lastObservedXrClipHash = hash
                    if (hash == lastGlobalHash) return@post
                    lastGlobalHash = hash
                    activeGlobalKind = "text"
                    lastFilesSourceHost = null
                }
                ioExecutor.execute {
                    fanOutToHosts("text/plain; charset=utf-8", utf8, hash)
                }
            } catch (_: Exception) {
            }
        }
    }

    private fun readImageUriAsPngBytes(context: Context, uri: Uri): ByteArray? {
        val raw = try {
            context.contentResolver.openInputStream(uri)?.use { ins ->
                val bos = ByteArrayOutputStream()
                val buf = ByteArray(16384)
                var total = 0
                while (true) {
                    val n = ins.read(buf)
                    if (n <= 0) break
                    total += n
                    if (total > MAX_SYNC_BYTES + 2 * 1024 * 1024) return null
                    bos.write(buf, 0, n)
                }
                bos.toByteArray()
            }
        } catch (_: Exception) {
            null
        } ?: return null
        if (raw.isEmpty()) return null
        if (isPngSignature(raw) && raw.size <= MAX_SYNC_BYTES) {
            return raw
        }
        val bmp = try {
            BitmapFactory.decodeByteArray(raw, 0, raw.size)
        } catch (_: Exception) {
            null
        } ?: return null

        var curBmp: Bitmap = bmp
        return try {
            while (true) {
                val out = ByteArrayOutputStream()
                curBmp.compress(Bitmap.CompressFormat.PNG, 100, out)
                val png = out.toByteArray()
                if (png.size <= MAX_SYNC_BYTES) {
                    return png
                }
                if (curBmp.width < 128 || curBmp.height < 128) return null
                val next = Bitmap.createScaledBitmap(
                    curBmp,
                    (curBmp.width * 3) / 4,
                    (curBmp.height * 3) / 4,
                    true
                )
                if (curBmp !== bmp) curBmp.recycle()
                curBmp = next
            }
            @Suppress("UNREACHABLE_CODE")
            null
        } catch (_: Exception) {
            null
        } finally {
            if (curBmp !== bmp && !curBmp.isRecycled) curBmp.recycle()
            if (!bmp.isRecycled) bmp.recycle()
        }
    }

    fun tryCommitCurrentImageToEditor(
        context: Context,
        ic: InputConnection,
        editorInfo: EditorInfo?,
    ): Boolean {
        val uri = lastWrittenXrImageUri ?: return false
        val cm = context.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager ?: return false
        val primaryUri = try { cm.primaryClip?.getItemAt(0)?.uri } catch (_: Exception) { null }
        if (primaryUri == null || primaryUri.toString() != uri.toString()) return false
        val acceptedMimes = editorInfo?.contentMimeTypes ?: return false
        val supportsPng = acceptedMimes.any {
            ClipDescription.compareMimeTypes(it, "image/png") || ClipDescription.compareMimeTypes(it, "image/*")
        }
        if (!supportsPng) return false
        return try {
            val contentInfo = InputContentInfo(
                uri,
                ClipDescription("Desk2XR Image", arrayOf("image/png")),
                null
            )
            ic.commitContent(contentInfo, InputConnection.INPUT_CONTENT_GRANT_READ_URI_PERMISSION, null)
        } catch (_: Exception) {
            false
        }
    }

    private fun extractSharedUris(intent: Intent): List<Uri> {
        val out = ArrayList<Uri>()
        val seen = HashSet<String>()
        fun addUnique(u: Uri?) {
            if (u != null && seen.add(u.toString())) {
                out.add(u)
            }
        }
        if (intent.action == Intent.ACTION_SEND_MULTIPLE) {
            val list = if (Build.VERSION.SDK_INT >= 33) {
                intent.getParcelableArrayListExtra(Intent.EXTRA_STREAM, Uri::class.java)
            } else {
                @Suppress("DEPRECATION")
                intent.getParcelableArrayListExtra<Uri>(Intent.EXTRA_STREAM)
            }
            list?.forEach(::addUnique)
        } else {
            val single = if (Build.VERSION.SDK_INT >= 33) {
                intent.getParcelableExtra(Intent.EXTRA_STREAM, Uri::class.java)
            } else {
                @Suppress("DEPRECATION")
                intent.getParcelableExtra(Intent.EXTRA_STREAM)
            }
            addUnique(single)
        }
        intent.clipData?.let { cd ->
            for (i in 0 until cd.itemCount) {
                addUnique(cd.getItemAt(i)?.uri)
            }
        }
        return out
    }

    private fun sanitizeD2xfFileName(rawName: String?, fallbackExt: String?, index: Int): String {
        val sb = StringBuilder()
        val baseInput = rawName?.substringAfterLast('/')?.substringAfterLast('\\')?.trim().orEmpty()
        for (ch in baseInput) {
            val bad = ch.code < 0x20 || ch == '/' || ch == '\\' || ch == ':' || ch == '<' ||
                ch == '>' || ch == '"' || ch == '|' || ch == '?' || ch == '*'
            sb.append(if (bad) '_' else ch)
        }
        var clean = sb.toString().trimEnd('.', ' ')
        if (clean.isEmpty() || clean == "." || clean == "..") {
            clean = if (!fallbackExt.isNullOrBlank()) "shared_${index + 1}.$fallbackExt" else "shared_${index + 1}"
        }
        val dot = clean.indexOf('.')
        val stem = if (dot >= 0) clean.substring(0, dot) else clean
        val up = stem.uppercase(java.util.Locale.US)
        val isReserved = up == "CON" || up == "PRN" || up == "AUX" || up == "NUL" ||
            (up.length == 4 && (up.startsWith("COM") || up.startsWith("LPT")) && up[3] in '1'..'9')
        if (isReserved) {
            clean = "_$clean"
        }
        while (clean.toByteArray(Charsets.UTF_8).size > 200) {
            val lastDot = clean.lastIndexOf('.')
            clean = if (lastDot > 1 && clean.length - lastDot <= 16) {
                clean.substring(0, lastDot - 1) + clean.substring(lastDot)
            } else {
                clean.dropLast(1)
            }
        }
        return clean.trimEnd('.', ' ').ifEmpty { "file_${index + 1}" }
    }

    private fun resolveDisplayNameForUri(context: Context, uri: Uri, index: Int): String {
        var name: String? = null
        try {
            context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
                if (c.moveToFirst()) {
                    val idx = c.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                    if (idx >= 0) name = c.getString(idx)
                }
            }
        } catch (_: Exception) {
        }
        if (name.isNullOrBlank()) {
            name = uri.lastPathSegment
        }
        val mime = try { context.contentResolver.getType(uri) } catch (_: Exception) { null }
        val ext = if (!mime.isNullOrBlank()) MimeTypeMap.getSingleton().getExtensionFromMimeType(mime) else null
        return sanitizeD2xfFileName(name, ext, index)
    }

    private fun ingestSharedUrisAsD2xfFiles(
        ctx: Context,
        uris: List<Uri>,
        onComplete: (Boolean) -> Unit,
    ) {
        val stageDir = File(ctx.cacheDir, "share_stage_${System.nanoTime()}").apply { mkdirs() }
        val d2xfFile = File(stageDir, "bundle.d2xf")
        try {
            data class StagedFile(val relName: String, val tempFile: File, val length: Long)
            val staged = ArrayList<StagedFile>(uris.size)
            val usedNames = HashSet<String>()
            var totalBytes = 0L
            val buf = ByteArray(65536)

            for ((idx, uri) in uris.withIndex()) {
                val baseName = resolveDisplayNameForUri(ctx, uri, idx)
                var uniqueName = baseName
                var dupIdx = 2
                while (!usedNames.add(uniqueName.lowercase(java.util.Locale.US))) {
                    val dot = baseName.lastIndexOf('.')
                    uniqueName = if (dot > 0) {
                        "${baseName.substring(0, dot)} ($dupIdx)${baseName.substring(dot)}"
                    } else {
                        "$baseName ($dupIdx)"
                    }
                    dupIdx++
                }

                val tmpCopy = File(stageDir, "item_$idx.bin")
                var itemBytes = 0L
                val inp = ctx.contentResolver.openInputStream(uri) ?: throw FileNotFoundException("open failed")
                inp.use { src ->
                    FileOutputStream(tmpCopy).use { fos ->
                        while (true) {
                            val n = src.read(buf)
                            if (n <= 0) break
                            totalBytes += n.toLong()
                            if (totalBytes > MANUAL_FILE_SYNC_MAX_BYTES) {
                                throw IllegalStateException("file_bundle_too_large")
                            }
                            fos.write(buf, 0, n)
                            itemBytes += n.toLong()
                        }
                        fos.flush()
                    }
                }
                staged.add(StagedFile(uniqueName, tmpCopy, itemBytes))
            }

            if (staged.isEmpty()) {
                mainHandler.post { onComplete(false) }
                return
            }

            BufferedOutputStream(FileOutputStream(d2xfFile), 65536).use { out ->
                val hdr = ByteBuffer.allocate(16).order(ByteOrder.LITTLE_ENDIAN)
                hdr.putInt(0x46583244) // "D2XF"
                hdr.putInt(1)
                hdr.putInt(staged.size)
                hdr.putInt(0)
                out.write(hdr.array())

                val entryHdr = ByteBuffer.allocate(20).order(ByteOrder.LITTLE_ENDIAN)
                val endMagic = ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN).putInt(0x46444E45).array() // "ENDF"
                for (sf in staged) {
                    val pathBytes = sf.relName.toByteArray(Charsets.UTF_8)
                    entryHdr.clear()
                    entryHdr.put(0.toByte()) // file
                    entryHdr.put(1.toByte()) // MOTW
                    entryHdr.putShort(pathBytes.size.toShort())
                    entryHdr.putLong(0L)
                    entryHdr.putLong(sf.length)
                    out.write(entryHdr.array())
                    out.write(pathBytes)
                    FileInputStream(sf.tempFile).use { fis ->
                        while (true) {
                            val n = fis.read(buf)
                            if (n <= 0) break
                            out.write(buf, 0, n)
                        }
                    }
                    out.write(endMagic)
                    sf.tempFile.delete()
                }
                out.flush()
            }

            var targets = collectActiveEndpoints()
            if (targets.isEmpty()) {
                targets = discoverReachableSavedEndpoints(ctx)
            }
            if (targets.isEmpty()) {
                mainHandler.post { onComplete(false) }
                return
            }

            val bundleHash = computeCanonicalD2xfFilesHash(staged.map { it.relName to it.length })
            synchronized(syncLock) {
                lastGlobalHash = bundleHash
                activeGlobalKind = "files"
                lastFilesSourceHost = null
                lastFilesBytes = totalBytes
            }

            var anyOk = false
            for (t in targets) {
                val pace = if (t.ip != "127.0.0.1") WIRELESS_RELAY_PACE_BPS else 0L
                try {
                    if (Desk2XRProtocol.uploadHostClipboardFilesFromFile(
                            ip = t.ip,
                            port = t.port,
                            token = t.token,
                            srcFile = d2xfFile,
                            paste = false,
                            paceBytesPerSec = pace,
                        )
                    ) {
                        hostKnownHashes[t.hostKey] = bundleHash
                        anyOk = true
                    }
                } catch (_: Exception) {
                }
            }
            mainHandler.post { onComplete(anyOk) }
        } catch (_: Exception) {
            mainHandler.post { onComplete(false) }
        } finally {
            try { stageDir.deleteRecursively() } catch (_: Exception) {}
        }
    }

    fun ingestSharedIntent(
        context: Context,
        intent: Intent,
        onComplete: (Boolean) -> Unit,
    ) {
        val ctx = context.applicationContext
        init(ctx)
        val uris = extractSharedUris(intent)

        if (uris.size == 1 && intent.action == Intent.ACTION_SEND) {
            val singleUri = uris[0]
            val mime = (try { ctx.contentResolver.getType(singleUri) } catch (_: Exception) { null } ?: intent.type ?: "")
                .lowercase(java.util.Locale.US)
            if (mime.startsWith("image/")) {
                ioExecutor.execute {
                    val pngBytes = readImageUriAsPngBytes(ctx, singleUri)
                    if (pngBytes == null || pngBytes.isEmpty()) {
                        fileRelayExecutor.execute { ingestSharedUrisAsD2xfFiles(ctx, uris, onComplete) }
                        return@execute
                    }
                    val hash = sha256Hex16("I:", pngBytes)
                    synchronized(syncLock) {
                        lastGlobalHash = hash
                        activeGlobalKind = "image"
                        lastFilesSourceHost = null
                    }
                    writePayloadToXrClipboard(ctx, "image/png", pngBytes)
                    var targets = collectActiveEndpoints()
                    if (targets.isEmpty()) {
                        targets = discoverReachableSavedEndpoints(ctx)
                    }
                    if (targets.isNotEmpty()) {
                        for (t in targets) {
                            hostKnownHashes[t.hostKey] = hash
                            try {
                                Desk2XRProtocol.pushHostClipboardPayload(
                                    ip = t.ip,
                                    port = t.port,
                                    token = t.token,
                                    mimeType = "image/png",
                                    bytes = pngBytes,
                                    paste = false,
                                )
                            } catch (_: Exception) {
                            }
                        }
                    }
                    mainHandler.post { onComplete(true) }
                }
                return
            }
        }

        if (uris.isNotEmpty()) {
            fileRelayExecutor.execute { ingestSharedUrisAsD2xfFiles(ctx, uris, onComplete) }
            return
        }

        val sharedText = intent.getCharSequenceExtra(Intent.EXTRA_TEXT)?.toString()
            ?: intent.clipData?.let { cd -> if (cd.itemCount > 0) cd.getItemAt(0)?.text?.toString() else null }
        if (!sharedText.isNullOrEmpty()) {
            val bytes = sharedText.toByteArray(Charsets.UTF_8)
            if (bytes.size <= MAX_SYNC_BYTES) {
                ioExecutor.execute {
                    val hash = sha256Hex16("T:", bytes)
                    synchronized(syncLock) {
                        lastGlobalHash = hash
                        activeGlobalKind = "text"
                        lastFilesSourceHost = null
                    }
                    writePayloadToXrClipboard(ctx, "text/plain; charset=utf-8", bytes)
                    var targets = collectActiveEndpoints()
                    if (targets.isEmpty()) {
                        targets = discoverReachableSavedEndpoints(ctx)
                    }
                    for (t in targets) {
                        hostKnownHashes[t.hostKey] = hash
                        try {
                            Desk2XRProtocol.pushHostClipboardPayload(
                                ip = t.ip,
                                port = t.port,
                                token = t.token,
                                mimeType = "text/plain; charset=utf-8",
                                bytes = bytes,
                                paste = false,
                            )
                        } catch (_: Exception) {
                        }
                    }
                    mainHandler.post { onComplete(true) }
                }
                return
            }
        }
        mainHandler.post { onComplete(false) }
    }

    private fun discoverReachableSavedEndpoints(context: Context): List<SyncHostEndpoint> {
        val prefs = context.getSharedPreferences("desk2xr_prefs", Context.MODE_PRIVATE)
        val saved = HostStore.loadAll(prefs)
        val out = ArrayList<SyncHostEndpoint>()
        for (sh in saved) {
            val tok = sh.token
            if (tok.isNullOrEmpty()) continue
            var foundIp = ""
            var foundPort = sh.port
            var foundKey = sh.hostId
            for (addr in sh.addresses) {
                val disc = try {
                    Desk2XRProtocol.fetchHostInfo(addr, sh.port, 900)
                } catch (_: Exception) {
                    null
                }
                if (disc != null) {
                    foundIp = disc.ip
                    foundPort = disc.port
                    foundKey = disc.hostId.ifEmpty { sh.hostId }
                    break
                }
            }
            if (foundIp.isNotEmpty()) {
                out.add(SyncHostEndpoint(foundKey, foundIp, foundPort, tok))
            }
        }
        return out
    }
}

class ShareToClipboardActivity : Activity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val incoming = intent
        if (incoming == null ||
            (incoming.action != Intent.ACTION_SEND && incoming.action != Intent.ACTION_SEND_MULTIPLE)
        ) {
            finish()
            return
        }
        ClipboardSyncCoordinator.ingestSharedIntent(this, incoming) { ok ->
            val uiS = AppI18n.s(this)
            val msg = if (ok) uiS.sharedToPcClipboardToast else uiS.sendToPcFailedToast
            Toast.makeText(applicationContext, msg, Toast.LENGTH_SHORT).show()
            finish()
        }
    }
}
