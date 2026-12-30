package com.k_root.desk2xr

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.ColorFilter
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PixelFormat
import android.graphics.RectF
import android.graphics.Typeface
import android.graphics.drawable.Drawable
import android.graphics.drawable.GradientDrawable
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.text.TextUtils
import android.util.LruCache
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.ViewOutlineProvider
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import java.lang.ref.WeakReference
import java.util.Locale
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.max

/**
 * Responsive Windows-taskbar-inspired icon squircle grid unifying pinned taskbar apps and grouped PC app windows.
 * - Groups multiple windows of the same app into a single tile with diagonally overlapping double icons.
 * - Shows a sticky interactive hover preview card with side-by-side thumbnails and top-right close (×) buttons.
 * - Long-press / right-click renders a native structured JumpList & taskbar action menu chip instead of a raw cropped window.
 */
class AppWindowIconGridView(context: Context) : FrameLayout(context) {
    data class AppGroupEntry(
        val groupKey: String,
        val displayLabel: String,
        val taskbarItem: ShellTaskbarItem?,
        val windows: List<WindowItem>,
        val isSecureDesktop: Boolean = false,
        val isVrSpace: Boolean = false,
    ) {
        val primaryWindow: WindowItem? get() = windows.firstOrNull { !it.minimized } ?: windows.firstOrNull()
        val isPinned: Boolean get() = taskbarItem?.pinned == true || (taskbarItem != null && !taskbarItem.running)
        val isRunning: Boolean get() = windows.isNotEmpty() || taskbarItem?.running == true
        val appId: String get() = taskbarItem?.appId.orEmpty()
    }

    data class ContextMenuRequest(
        val action: String, // "jumplist_item" | "launch_app" | "toggle_pin" | "toggle_spatial_audio" | "close_all" | "close_window"
        val entry: AppGroupEntry,
        val itemToken: String = "",
        val windowId: String = "",
    )

    private class HoverCardLayout(context: Context) : LinearLayout(context) {
        var onCardHoverStateChanged: ((Boolean) -> Unit)? = null
        var isTouchActive: Boolean = false
            private set
        private var hovering = false

        override fun dispatchTouchEvent(ev: MotionEvent): Boolean {
            when (ev.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    isTouchActive = true
                    if (!hovering) {
                        hovering = true
                        onCardHoverStateChanged?.invoke(true)
                    }
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                    isTouchActive = false
                    val stillInside = ev.x >= 0f && ev.y >= 0f && xInBounds(ev.x) && yInBounds(ev.y)
                    if (!stillInside && hovering) {
                        hovering = false
                        onCardHoverStateChanged?.invoke(false)
                    }
                }
            }
            return super.dispatchTouchEvent(ev)
        }

        private fun xInBounds(x: Float): Boolean = x <= width.toFloat()
        private fun yInBounds(y: Float): Boolean = y <= height.toFloat()

        override fun dispatchHoverEvent(ev: MotionEvent): Boolean {
            when (ev.actionMasked) {
                MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                    if (!hovering) {
                        hovering = true
                        onCardHoverStateChanged?.invoke(true)
                    }
                }
                MotionEvent.ACTION_HOVER_EXIT -> {
                    if (isTouchActive) {
                        return super.dispatchHoverEvent(ev)
                    }
                    val x = ev.x
                    val y = ev.y
                    val stillInside = x >= 0f && y >= 0f && x <= width.toFloat() && y <= height.toFloat()
                    if (!stillInside && hovering) {
                        hovering = false
                        onCardHoverStateChanged?.invoke(false)
                    }
                }
            }
            return super.dispatchHoverEvent(ev)
        }

        override fun onGenericMotionEvent(ev: MotionEvent): Boolean {
            if (ev.actionMasked == MotionEvent.ACTION_SCROLL) {
                hovering = true
                onCardHoverStateChanged?.invoke(true)
                return true
            }
            return super.onGenericMotionEvent(ev)
        }

        fun resetHoverState() {
            hovering = false
            isTouchActive = false
        }
    }

    companion object {
        private const val TILE_SIZE_DP = 80
        private const val TILE_ICON_DP = 48
        private const val TILE_FALLBACK_DP = 46
        private const val STACK_ICON_DP = 36
        private const val STACK_PLATE_DP = 40
        private const val STACK_OFFSET_DP = 5
        private const val TILE_GAP_DP = 10
        private const val GRID_PAD_DP = 16
        private const val ICON_CACHE_MAX = 128
        private const val THUMB_CACHE_MAX = 48
        private const val THUMB_REFRESH_MS = 2500L
        private const val THUMB_SINGLE_MAX_W_DP = 216
        private const val THUMB_SINGLE_MAX_H_DP = 134
        private const val THUMB_MULTI_MAX_W_DP = 180
        private const val THUMB_MULTI_MAX_H_DP = 112
        private const val HOVER_EXIT_GRACE_MS = 220L
        private const val CARD_EXIT_GRACE_MS = 160L

        private val FALLBACK_TILE_PALETTE = intArrayOf(
            Color.parseColor("#24344D"),
            Color.parseColor("#1F3D3F"),
            Color.parseColor("#302B4F"),
            Color.parseColor("#422845"),
            Color.parseColor("#223D30"),
            Color.parseColor("#443422"),
            Color.parseColor("#45272D"),
            Color.parseColor("#2C3545"),
        )

        private val iconCache = LruCache<String, Bitmap>(ICON_CACHE_MAX)
        private val loadedCount = AtomicInteger(0)
        private val iconExecutor = Executors.newFixedThreadPool(3) { r ->
            Thread(r, "Desk2XR-AppIcon").apply { isDaemon = true }
        }
        private val thumbCache = LruCache<String, Bitmap>(THUMB_CACHE_MAX)
        private val thumbFetchedAtMs = ConcurrentHashMap<String, Long>()
        private val thumbInFlight = ConcurrentHashMap.newKeySet<String>()
        private val thumbExecutor = Executors.newSingleThreadExecutor { r ->
            Thread(r, "Desk2XR-WinThumb").apply { isDaemon = true }
        }
        private val menuExecutor = Executors.newSingleThreadExecutor { r ->
            Thread(r, "Desk2XR-TbMenu").apply { isDaemon = true }
        }

        private val TITLE_SEP_REGEX = Regex("\\s[-–—]\\s")

        fun deriveAppDisplayName(w: WindowItem): String {
            val rawStem = w.process.trim()
                .removeSuffix(".exe")
                .removeSuffix(".EXE")
                .removeSuffix(".app")
                .trim()
            val key = rawStem.lowercase(Locale.ROOT)
            val title = w.title.trim()

            if (key.isEmpty() || key == "applicationframehost") {
                val tail = title.split(TITLE_SEP_REGEX).lastOrNull()?.trim().orEmpty()
                return tail.ifEmpty { title.ifEmpty { "App" } }
            }

            when (key) {
                "chrome" -> return "Google Chrome"
                "msedge" -> return "Microsoft Edge"
                "firefox" -> return "Firefox"
                "brave" -> return "Brave"
                "vivaldi" -> return "Vivaldi"
                "opera" -> return "Opera"
                "code" -> return "VS Code"
                "devenv" -> return "Visual Studio"
                "steam", "steamwebhelper" -> return "Steam"
                "windowsterminal", "wt" -> return "Windows Terminal"
                "powershell", "pwsh" -> return "PowerShell"
                "cmd" -> return "Command Prompt"
                "explorer" -> return if (title.endsWith("エクスプローラー")) "エクスプローラー" else "Explorer"
                "notepad" -> return if (title.endsWith("メモ帳")) "メモ帳" else "Notepad"
                "mspaint" -> return if (title.endsWith("ペイント")) "ペイント" else "Paint"
                "snippingtool", "screenclippinghost" -> return "Snipping Tool"
                "taskmgr" -> return if (title.contains("タスク マネージャー")) "タスク マネージャー" else "Task Manager"
                "systemsettings" -> return if (title.contains("設定")) "設定" else "Settings"
                "calculatorapp", "calc" -> return if (title.contains("電卓")) "電卓" else "Calculator"
                "winstore.app" -> return "Microsoft Store"
                "obs64", "obs32" -> return "OBS Studio"
            }

            val cleaned = rawStem
                .replace(Regex("(?i)-bin$"), "")
                .replace('_', ' ')
                .trim()
            if (cleaned.isEmpty()) return "App"

            val tail = title.split(TITLE_SEP_REGEX).lastOrNull()?.trim().orEmpty()
            if (tail.isNotEmpty() &&
                tail.replace(" ", "").equals(cleaned.replace(" ", ""), ignoreCase = true)
            ) {
                return tail
            }

            return if (cleaned == cleaned.lowercase(Locale.ROOT)) {
                cleaned.replaceFirstChar { ch ->
                    if (ch.isLowerCase()) ch.titlecase(Locale.ROOT) else ch.toString()
                }
            } else {
                cleaned
            }
        }
    }

    var onWindowTap: ((WindowItem) -> Unit)? = null
    var onCloseWindow: ((WindowItem) -> Unit)? = null
    var onPinnedTaskbarAppTap: ((ShellTaskbarItem) -> Unit)? = null
    var onContextMenuAction: ((ContextMenuRequest) -> Unit)? = null
    var onToggleAppSpatialAudio: ((AppGroupEntry) -> Unit)? = null
    var onHoverWindowChanged: ((WindowItem?) -> Unit)? = null
    var onSecureDesktopTap: (() -> Unit)? = null
    var onVrSpaceTap: (() -> Unit)? = null

    private val mainHandler = Handler(Looper.getMainLooper())
    private var bottomDockInsetPx: Int = 0

    private val gridContainer = LinearLayout(context).apply {
        orientation = LinearLayout.VERTICAL
        setPadding(dp(GRID_PAD_DP), dp(GRID_PAD_DP), dp(GRID_PAD_DP), dp(GRID_PAD_DP))
    }
    private val scrollView = ScrollView(context).apply {
        isVerticalScrollBarEnabled = true
        isFillViewport = true
        addView(
            gridContainer,
            LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT)
        )
    }

    private val floatingDismissScrim = View(context).apply {
        visibility = View.GONE
        isClickable = true
        isFocusable = false
        setBackgroundColor(Color.TRANSPARENT)
        setOnClickListener {
            hideAllFloatingOverlays()
        }
    }

    private val hoverPreviewRow = LinearLayout(context).apply {
        orientation = LinearLayout.HORIZONTAL
        gravity = Gravity.CENTER_VERTICAL
    }
    private val hoverPreviewScroll = HorizontalScrollView(context).apply {
        isHorizontalScrollBarEnabled = false
        overScrollMode = View.OVER_SCROLL_NEVER
        addView(
            hoverPreviewRow,
            LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT)
        )
    }
    private val hoverPreviewCard = HoverCardLayout(context).apply {
        orientation = LinearLayout.VERTICAL
        visibility = View.GONE
        isClickable = true
        isFocusable = false
        elevation = dp(12).toFloat()
        background = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = dp(12).toFloat()
            setColor(Color.parseColor("#F71A1E28"))
            setStroke(max(1, dp(1)), Color.parseColor("#8CA0BC"))
        }
        onCardHoverStateChanged = { inside ->
            isHoveringPreviewCard = inside
            if (inside) {
                mainHandler.removeCallbacks(hideTooltipRunnable)
            } else if (!isHoveringActiveTile && !isPreviewPinnedByTap) {
                mainHandler.removeCallbacks(hideTooltipRunnable)
                mainHandler.postDelayed(hideTooltipRunnable, CARD_EXIT_GRACE_MS)
            }
        }
    }

    private val contextMenuInner = LinearLayout(context).apply {
        orientation = LinearLayout.VERTICAL
        setPadding(dp(6), dp(6), dp(6), dp(6))
    }
    private val contextMenuScroll = ScrollView(context).apply {
        isVerticalScrollBarEnabled = true
        addView(
            contextMenuInner,
            LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT)
        )
    }
    private val contextMenuCard = HoverCardLayout(context).apply {
        orientation = LinearLayout.VERTICAL
        visibility = View.GONE
        isClickable = true
        isFocusable = false
        elevation = dp(14).toFloat()
        background = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = dp(14).toFloat()
            setColor(Color.parseColor("#FA191D26"))
            setStroke(max(1, dp(1)), Color.parseColor("#8CA0BC"))
        }
        addView(
            contextMenuScroll,
            LinearLayout.LayoutParams(dp(248), LinearLayout.LayoutParams.WRAP_CONTENT)
        )
        onCardHoverStateChanged = { inside ->
            isHoveringMenuCard = inside
            if (inside) {
                cancelScheduledContextMenuHide()
            } else if (!isHoveringMenuTile) {
                scheduleContextMenuHide(CARD_EXIT_GRACE_MS)
            }
        }
    }

    private var hoveredGroupKey: String? = null
    private var hoveredEntryWindows: MutableList<WindowItem> = ArrayList()
    private var hoveredEntry: AppGroupEntry? = null
    private var hoveredIconBmp: Bitmap? = null
    private var activeHoverTileRef: WeakReference<View>? = null
    private var activeMenuTileRef: WeakReference<View>? = null
    private var lastPointerHoveredTileRef: WeakReference<View>? = null
    private var lastPointerHoveredEntry: AppGroupEntry? = null
    private val thumbImageViewsByWinId = HashMap<String, Pair<ImageView, FrameLayout>>()
    private var isHoveringActiveTile = false
    private var isHoveringPreviewCard = false
    private var isPreviewPinnedByTap = false
    private var isHoveringMenuTile = false
    private var isHoveringMenuCard = false
    private var isDismissMenuScheduled = false
    private val menuRequestSeq = AtomicInteger(0)
    private var activeMenuGroupKey: String? = null

    private val hideTooltipRunnable: Runnable = Runnable {
        if (!hoverPreviewCard.isTouchActive && !isHoveringActiveTile && !isHoveringPreviewCard && !isPreviewPinnedByTap) {
            hideHoverPreviewImmediate()
        }
    }

    private val hideContextMenuRunnable: Runnable = Runnable {
        isDismissMenuScheduled = false
        if (!contextMenuCard.isTouchActive && !isHoveringMenuTile && !isHoveringMenuCard) {
            val prevMenuGroup = activeMenuGroupKey
            hideContextMenuImmediate()
            val nextEntry = lastPointerHoveredEntry
            val nextTile = lastPointerHoveredTileRef?.get()
            if (nextEntry != null && nextTile != null && nextTile.isAttachedToWindow &&
                nextEntry.groupKey != prevMenuGroup
            ) {
                showHoverPreviewForGroup(nextTile, nextEntry, getCachedIconForGroup(curHostKey, nextEntry))
            }
        }
    }

    private fun cancelScheduledContextMenuHide() {
        isDismissMenuScheduled = false
        mainHandler.removeCallbacks(hideContextMenuRunnable)
    }

    private fun scheduleContextMenuHide(delayMs: Long) {
        if (contextMenuCard.visibility != View.VISIBLE) return
        mainHandler.removeCallbacks(hideContextMenuRunnable)
        isDismissMenuScheduled = true
        mainHandler.postDelayed(hideContextMenuRunnable, delayMs)
    }

    private fun isPointInFloatingCard(card: View, x: Float, y: Float, padPx: Int = 0): Boolean {
        if (card.visibility != View.VISIBLE || card.width <= 0 || card.height <= 0) return false
        val l = card.translationX - padPx
        val t = card.translationY - padPx
        val r = card.translationX + card.width + padPx
        val b = card.translationY + card.height + padPx
        return x >= l && x <= r && y >= t && y <= b
    }

    private fun isPointInChildView(child: View?, x: Float, y: Float, padPx: Int = 0): Boolean {
        if (child == null || !child.isAttachedToWindow || child.width <= 0 || child.height <= 0) return false
        val selfLoc = IntArray(2)
        val childLoc = IntArray(2)
        getLocationInWindow(selfLoc)
        child.getLocationInWindow(childLoc)
        val relX = (childLoc[0] - selfLoc[0]).toFloat()
        val relY = (childLoc[1] - selfLoc[1]).toFloat()
        return x >= (relX - padPx) && x <= (relX + child.width + padPx) &&
            y >= (relY - padPx) && y <= (relY + child.height + padPx)
    }

    override fun dispatchHoverEvent(ev: MotionEvent): Boolean {
        val action = ev.actionMasked
        if (contextMenuCard.visibility == View.VISIBLE) {
            when (action) {
                MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                    if (contextMenuCard.isTouchActive) {
                        cancelScheduledContextMenuHide()
                    } else {
                        val inCard = isPointInFloatingCard(contextMenuCard, ev.x, ev.y, dp(2))
                        val inTile = isPointInChildView(activeMenuTileRef?.get(), ev.x, ev.y, dp(4))
                        isHoveringMenuCard = inCard
                        isHoveringMenuTile = inTile
                        if (inCard || inTile) {
                            cancelScheduledContextMenuHide()
                        } else if (!isDismissMenuScheduled) {
                            scheduleContextMenuHide(HOVER_EXIT_GRACE_MS)
                        }
                    }
                }
                MotionEvent.ACTION_HOVER_EXIT -> {
                    if (contextMenuCard.isTouchActive) {
                        cancelScheduledContextMenuHide()
                    } else {
                        val stillInSelf = ev.x >= 0f && ev.y >= 0f && ev.x <= width.toFloat() && ev.y <= height.toFloat()
                        if (!stillInSelf) {
                            isHoveringMenuTile = false
                            isHoveringMenuCard = false
                            lastPointerHoveredTileRef = null
                            lastPointerHoveredEntry = null
                            scheduleContextMenuHide(CARD_EXIT_GRACE_MS)
                        }
                    }
                }
            }
        }
        if (hoverPreviewCard.visibility == View.VISIBLE && isPreviewPinnedByTap) {
            when (action) {
                MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                    if (hoverPreviewCard.isTouchActive) {
                        mainHandler.removeCallbacks(hideTooltipRunnable)
                    } else {
                        val inCard = isPointInFloatingCard(hoverPreviewCard, ev.x, ev.y, dp(2))
                        val inTile = isPointInChildView(activeHoverTileRef?.get(), ev.x, ev.y, dp(4))
                        isHoveringPreviewCard = inCard
                        isHoveringActiveTile = inTile
                        if (inCard || inTile) {
                            mainHandler.removeCallbacks(hideTooltipRunnable)
                        } else {
                            isPreviewPinnedByTap = false
                            mainHandler.removeCallbacks(hideTooltipRunnable)
                            mainHandler.postDelayed(hideTooltipRunnable, HOVER_EXIT_GRACE_MS)
                        }
                    }
                }
                MotionEvent.ACTION_HOVER_EXIT -> {
                    if (hoverPreviewCard.isTouchActive) {
                        mainHandler.removeCallbacks(hideTooltipRunnable)
                    } else {
                        val stillInSelf = ev.x >= 0f && ev.y >= 0f && ev.x <= width.toFloat() && ev.y <= height.toFloat()
                        if (!stillInSelf) {
                            isHoveringActiveTile = false
                            isHoveringPreviewCard = false
                            isPreviewPinnedByTap = false
                            mainHandler.removeCallbacks(hideTooltipRunnable)
                            mainHandler.postDelayed(hideTooltipRunnable, CARD_EXIT_GRACE_MS)
                        }
                    }
                }
            }
        }
        return super.dispatchHoverEvent(ev)
    }

    override fun dispatchTouchEvent(ev: MotionEvent): Boolean {
        if (ev.actionMasked == MotionEvent.ACTION_DOWN) {
            if (contextMenuCard.visibility == View.VISIBLE &&
                !isPointInFloatingCard(contextMenuCard, ev.x, ev.y, 0)
            ) {
                val onSameTile = isPointInChildView(activeMenuTileRef?.get(), ev.x, ev.y, 0)
                hideContextMenuImmediate()
                if (onSameTile) {
                    return true
                }
            }
            if (isPreviewPinnedByTap && hoverPreviewCard.visibility == View.VISIBLE &&
                !isPointInFloatingCard(hoverPreviewCard, ev.x, ev.y, 0)
            ) {
                val onSameTile = isPointInChildView(activeHoverTileRef?.get(), ev.x, ev.y, 0)
                hideHoverPreviewImmediate()
                if (onSameTile) {
                    return true
                }
            }
        }
        return super.dispatchTouchEvent(ev)
    }

    private var curHostKey: String = ""
    private var curIp: String = ""
    private var curPort: Int = Desk2XRProtocol.DEFAULT_TCP_PORT
    private var curToken: String = ""
    private var curWindows: List<WindowItem> = emptyList()
    private var curTaskbarItems: List<ShellTaskbarItem> = emptyList()
    private var curEntries: List<AppGroupEntry> = emptyList()
    private var curOpenIds: Set<String> = emptySet()
    private var curAccentColor: Int = Color.parseColor(MonochromeTokens.ACCENT_LIGHT)
    private var curSecureDesktopActive: Boolean = false
    private var curSecureDesktopOpen: Boolean = false
    private var curVrSpaceActive: Boolean = false
    private var curVrSpaceOpen: Boolean = false
    private var curVrSpaceAppName: String = ""
    private var lastColumns: Int = -1
    private var lastRenderSig: String = ""

    init {
        setBackgroundColor(Color.parseColor("#13151A"))
        addView(
            scrollView,
            LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT)
        )
        addView(
            floatingDismissScrim,
            LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT)
        )
        addView(
            hoverPreviewCard,
            LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT, Gravity.TOP or Gravity.START)
        )
        addView(
            contextMenuCard,
            LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT, Gravity.TOP or Gravity.START)
        )
        scrollView.setOnScrollChangeListener { _, sx, sy, oldSx, oldSy ->
            if (sx != oldSx || sy != oldSy) {
                hideAllFloatingOverlays()
            }
        }
    }

    fun setBottomDockInsetPx(insetPx: Int) {
        bottomDockInsetPx = insetPx.coerceAtLeast(0)
        val targetBottom = dp(GRID_PAD_DP) + bottomDockInsetPx
        if (gridContainer.paddingBottom != targetBottom) {
            gridContainer.setPadding(dp(GRID_PAD_DP), dp(GRID_PAD_DP), dp(GRID_PAD_DP), targetBottom)
        }
    }

    fun totalEntriesCount(): Int = curEntries.size

    fun loadedIconsCountForCurrentHost(): Int {
        if (curHostKey.isEmpty() || curEntries.isEmpty()) return loadedCount.get()
        var count = 0
        for (entry in curEntries) {
            if (getCachedIconForGroup(curHostKey, entry) != null) count++
        }
        return count
    }

    fun clear() {
        hideAllFloatingOverlays()
        curHostKey = ""
        curIp = ""
        curToken = ""
        curWindows = emptyList()
        curTaskbarItems = emptyList()
        curEntries = emptyList()
        curOpenIds = emptySet()
        curSecureDesktopActive = false
        curSecureDesktopOpen = false
        curVrSpaceActive = false
        curVrSpaceOpen = false
        curVrSpaceAppName = ""
        lastRenderSig = ""
        gridContainer.removeAllViews()
    }

    fun setState(
        hostKey: String,
        ip: String,
        port: Int,
        token: String,
        windows: List<WindowItem>,
        openWindowIds: Set<String>,
        accentColor: Int,
        taskbarItems: List<ShellTaskbarItem> = emptyList(),
        secureDesktopActive: Boolean = false,
        isSecureDesktopOpen: Boolean = false,
        vrSpaceActive: Boolean = false,
        isVrSpaceOpen: Boolean = false,
        vrSpaceAppName: String = "",
    ) {
        val cols = computeColumns(width)
        val appTbItems = taskbarItems.filter { it.kind == "app" }
        val sig = buildString {
            append(hostKey).append('|').append(ip).append('|').append(port)
                .append('|').append(accentColor).append('|').append(cols)
                .append("|sp:").append(SpatialAudioPrefs.revision)
                .append('|').append(if (secureDesktopActive) '1' else '0')
                .append(':').append(if (isSecureDesktopOpen) '1' else '0')
                .append('|').append(if (vrSpaceActive) '1' else '0')
                .append(':').append(if (isVrSpaceOpen) '1' else '0')
                .append(':').append(vrSpaceAppName)
                .append('|')
            for (tb in appTbItems) {
                append("tb:").append(tb.appId).append(':').append(tb.name)
                    .append(':').append(if (tb.running) 'r' else 'p')
                    .append(':').append(if (tb.pinned) '1' else '0')
                    .append(':').append(tb.windowIds.joinToString(","))
                    .append(';')
            }
            append('|')
            for (w in windows) {
                append(w.id).append(':').append(w.title).append(':').append(w.process)
                    .append(':').append(w.width).append('x').append(w.height)
                    .append(':').append(if (w.minimized) 'm' else 'v')
                    .append(':').append(if (w.id in openWindowIds) '1' else '0')
                    .append(';')
            }
        }
        curHostKey = hostKey
        curIp = ip
        curPort = port
        curToken = token
        curWindows = windows
        curTaskbarItems = appTbItems
        curSecureDesktopActive = secureDesktopActive
        curSecureDesktopOpen = isSecureDesktopOpen
        curVrSpaceActive = vrSpaceActive
        curVrSpaceOpen = isVrSpaceOpen
        curVrSpaceAppName = vrSpaceAppName
        curEntries = buildGroupedEntries(windows, appTbItems, secureDesktopActive, vrSpaceActive, vrSpaceAppName)
        curOpenIds = openWindowIds
        curAccentColor = accentColor
        if (sig == lastRenderSig && gridContainer.childCount > 0) return
        lastRenderSig = sig
        lastColumns = cols
        rebuildGrid(cols)
        prewarmVisibleWindowThumbnails()
    }

    private fun normalizeAppMatchKey(raw: String): String =
        raw.lowercase(Locale.ROOT).filter { it.isLetterOrDigit() }

    private fun buildGroupedEntries(
        windows: List<WindowItem>,
        appTaskbarItems: List<ShellTaskbarItem>,
        secureDesktopActive: Boolean,
        vrSpaceActive: Boolean,
        vrSpaceAppName: String,
    ): List<AppGroupEntry> {
        val dedupedTaskbarItems = ArrayList<ShellTaskbarItem>(appTaskbarItems.size)
        val tbIndexByAppId = HashMap<String, Int>()
        for (tb in appTaskbarItems) {
            val idKey = tb.appId.trim().lowercase(Locale.ROOT)
            if (idKey.isEmpty()) {
                dedupedTaskbarItems.add(tb)
                continue
            }
            val existingIdx = tbIndexByAppId[idKey]
            if (existingIdx == null) {
                tbIndexByAppId[idKey] = dedupedTaskbarItems.size
                dedupedTaskbarItems.add(tb)
            } else {
                val prev = dedupedTaskbarItems[existingIdx]
                val mergedIds = LinkedHashSet<String>(prev.windowIds.size + tb.windowIds.size)
                mergedIds.addAll(prev.windowIds)
                mergedIds.addAll(tb.windowIds)
                dedupedTaskbarItems[existingIdx] = prev.copy(
                    name = prev.name.ifBlank { tb.name },
                    running = prev.running || tb.running,
                    pinned = prev.pinned || tb.pinned,
                    windowIds = mergedIds.toList(),
                )
            }
        }

        val windowsById = windows.associateBy { it.id }
        val consumedWinIds = HashSet<String>()
        val entries = ArrayList<AppGroupEntry>(
            dedupedTaskbarItems.size + windows.size +
                (if (secureDesktopActive) 1 else 0) +
                (if (vrSpaceActive) 1 else 0)
        )

        if (secureDesktopActive) {
            entries.add(
                AppGroupEntry(
                    groupKey = "__special_secure_desktop__",
                    displayLabel = AppI18n.s(context).secureDesktopWindowTitle,
                    taskbarItem = null,
                    windows = emptyList(),
                    isSecureDesktop = true,
                )
            )
        }

        if (vrSpaceActive) {
            val appLabel = vrSpaceAppName.ifBlank { "SteamVR" }
            entries.add(
                AppGroupEntry(
                    groupKey = "__special_vr_space__",
                    displayLabel = "VR: $appLabel",
                    taskbarItem = null,
                    windows = emptyList(),
                    isVrSpace = true,
                )
            )
        }

        for (tb in dedupedTaskbarItems) {
            val matched = tb.windowIds.mapNotNull { wid ->
                windowsById[wid]?.takeIf { consumedWinIds.add(wid) }
            }
            val label = when {
                matched.isNotEmpty() -> {
                    val derived = deriveAppDisplayName(matched[0])
                    if (derived == "App" && tb.name.isNotBlank()) tb.name else derived
                }
                else -> tb.name.ifEmpty { tb.appId }.ifEmpty { "App" }
            }
            val gKey = "tb:${tb.appId.ifEmpty { "${tb.cx},${tb.cy}" }.lowercase(Locale.ROOT)}"
            entries.add(
                AppGroupEntry(
                    groupKey = gKey,
                    displayLabel = label,
                    taskbarItem = tb,
                    windows = matched,
                )
            )
        }

        val unmatchedByGroup = LinkedHashMap<String, MutableList<WindowItem>>()
        for (w in windows) {
            if (w.id in consumedWinIds) continue
            val procLower = w.process.lowercase(Locale.ROOT).trim()
            val gKey = if (procLower.isEmpty() || procLower == "applicationframehost.exe") {
                "uwp:${deriveAppDisplayName(w).lowercase(Locale.ROOT)}"
            } else {
                "proc:$procLower"
            }
            unmatchedByGroup.getOrPut(gKey) { ArrayList() }.add(w)
        }
        for ((gKey, wins) in unmatchedByGroup) {
            val winLabel = deriveAppDisplayName(wins[0])
            val winKey = normalizeAppMatchKey(winLabel)
            val winTitleKey = normalizeAppMatchKey(wins[0].title)
            var matchedEntryIdx = -1
            var matchCount = 0
            for (i in entries.indices) {
                val e = entries[i]
                val tb = e.taskbarItem ?: continue
                if (e.isSecureDesktop || e.isVrSpace || e.windows.isNotEmpty() || !tb.running) continue
                val tbLabelKey = normalizeAppMatchKey(e.displayLabel)
                val tbNameKey = normalizeAppMatchKey(tb.name)
                val isMatch = (winKey.length >= 2 && (tbLabelKey == winKey || tbNameKey == winKey)) ||
                    (tbNameKey.length >= 2 && winTitleKey == tbNameKey)
                if (isMatch) {
                    matchedEntryIdx = i
                    matchCount++
                    if (matchCount > 1) break
                }
            }
            if (matchCount == 1 && matchedEntryIdx >= 0) {
                entries[matchedEntryIdx] = entries[matchedEntryIdx].copy(windows = wins)
                continue
            }
            entries.add(
                AppGroupEntry(
                    groupKey = gKey,
                    displayLabel = winLabel,
                    taskbarItem = null,
                    windows = wins,
                )
            )
        }
        return entries
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        if (w <= 0 || curEntries.isEmpty()) return
        val cols = computeColumns(w)
        if (cols != lastColumns) {
            lastColumns = cols
            lastRenderSig = ""
            rebuildGrid(cols)
        }
    }

    override fun onDetachedFromWindow() {
        hideAllFloatingOverlays()
        super.onDetachedFromWindow()
    }

    private fun hideAllFloatingOverlays() {
        hideHoverPreviewImmediate()
        hideContextMenuImmediate()
    }

    private fun hideHoverPreviewImmediate() {
        mainHandler.removeCallbacks(hideTooltipRunnable)
        isHoveringActiveTile = false
        isHoveringPreviewCard = false
        isPreviewPinnedByTap = false
        hoverPreviewCard.resetHoverState()
        activeHoverTileRef = null
        hoveredEntry = null
        hoveredEntryWindows.clear()
        thumbImageViewsByWinId.clear()
        if (hoverPreviewCard.visibility != View.GONE) {
            hoverPreviewCard.visibility = View.GONE
        }
        if (hoveredGroupKey != null) {
            hoveredGroupKey = null
            onHoverWindowChanged?.invoke(null)
        }
        syncDismissScrimVisibility()
    }

    private fun hideContextMenuImmediate() {
        cancelScheduledContextMenuHide()
        menuRequestSeq.incrementAndGet()
        activeMenuGroupKey = null
        activeMenuTileRef = null
        isHoveringMenuTile = false
        isHoveringMenuCard = false
        contextMenuCard.resetHoverState()
        if (contextMenuCard.visibility != View.GONE) {
            contextMenuCard.visibility = View.GONE
        }
        syncDismissScrimVisibility()
    }

    private fun syncDismissScrimVisibility() {
        // Keep scrim hidden so hover events always pass freely to tiles and floating cards.
        // Outside-tap dismissal is handled in dispatchTouchEvent().
        floatingDismissScrim.visibility = View.GONE
    }

    private fun thumbCacheKey(hostKey: String, winId: String): String =
        "win_thumb|$hostKey|$winId"

    private fun windowCacheKey(hostKey: String, w: WindowItem): String =
        "v3|$hostKey|${w.id}|${w.process.lowercase(Locale.ROOT)}"

    private fun taskbarCacheKey(hostKey: String, item: ShellTaskbarItem): String =
        "v3_tb|$hostKey|${item.appId.lowercase(Locale.ROOT)}"

    private fun getCachedIconForGroup(hostKey: String, entry: AppGroupEntry): Bitmap? {
        entry.primaryWindow?.let { w ->
            iconCache.get(windowCacheKey(hostKey, w))?.let { return it }
        }
        for (w in entry.windows) {
            iconCache.get(windowCacheKey(hostKey, w))?.let { return it }
        }
        entry.taskbarItem?.let { tb ->
            iconCache.get(taskbarCacheKey(hostKey, tb))?.let { return it }
        }
        return null
    }

    private fun computeThumbBoxPx(srcW: Int, srcH: Int, isMulti: Boolean): Pair<Int, Int> {
        val maxW = dp(if (isMulti) THUMB_MULTI_MAX_W_DP else THUMB_SINGLE_MAX_W_DP)
        val maxH = dp(if (isMulti) THUMB_MULTI_MAX_H_DP else THUMB_SINGLE_MAX_H_DP)
        val safeW = srcW.coerceAtLeast(1)
        val safeH = srcH.coerceAtLeast(1)
        val ar = (safeW.toFloat() / safeH.toFloat()).coerceIn(0.65f, 2.35f)
        val boxW: Int
        val boxH: Int
        if (ar >= maxW.toFloat() / maxH.toFloat()) {
            boxW = maxW
            boxH = (maxW / ar).toInt().coerceIn(dp(60), maxH)
        } else {
            boxH = maxH
            boxW = (maxH * ar).toInt().coerceIn(dp(80), maxW)
        }
        return boxW to boxH
    }

    private fun positionFloatingCard(card: View, tile: View, preferBelowOnTight: Boolean = false) {
        val availW = (width - dp(12)).coerceAtLeast(dp(140))
        val safeBottom = (height - bottomDockInsetPx - dp(6)).coerceAtLeast(dp(80))
        val availH = (safeBottom - dp(6)).coerceAtLeast(dp(80))
        card.measure(
            MeasureSpec.makeMeasureSpec(availW, MeasureSpec.AT_MOST),
            MeasureSpec.makeMeasureSpec(availH, MeasureSpec.AT_MOST),
        )
        val tw = card.measuredWidth.coerceAtMost(availW)
        val th = card.measuredHeight.coerceAtMost(availH)

        val selfLoc = IntArray(2)
        val tileLoc = IntArray(2)
        getLocationInWindow(selfLoc)
        tile.getLocationInWindow(tileLoc)
        val relX = tileLoc[0] - selfLoc[0]
        val relY = tileLoc[1] - selfLoc[1]

        val maxLeft = (width - tw - dp(6)).coerceAtLeast(dp(6))
        val tx = (relX + tile.width / 2 - tw / 2).coerceIn(dp(6), maxLeft)
        val spaceAbove = relY - dp(12)
        val spaceBelow = safeBottom - (relY + tile.height + dp(8))
        var ty = if (preferBelowOnTight && spaceBelow >= th) {
            relY + tile.height + dp(6)
        } else if (spaceAbove >= th) {
            relY - th - dp(6)
        } else if (spaceBelow >= th) {
            relY + tile.height + dp(6)
        } else {
            (safeBottom - th).coerceAtLeast(dp(6))
        }
        ty = ty.coerceIn(dp(6), (safeBottom - th).coerceAtLeast(dp(6)))
        card.translationX = tx.toFloat()
        card.translationY = ty.toFloat()
    }

    private fun requestWindowThumbnailAsync(
        hostKey: String,
        ip: String,
        port: Int,
        token: String,
        win: WindowItem,
        groupKeyForUi: String?,
        isMulti: Boolean,
        collapseOnFail: Boolean,
    ) {
        if (hostKey.isEmpty() || ip.isEmpty() || token.isEmpty() || win.id.isEmpty()) return
        val tKey = thumbCacheKey(hostKey, win.id)
        if (!thumbInFlight.add(tKey)) return
        thumbExecutor.execute {
            var bmp: Bitmap? = null
            try {
                val bytes = Desk2XRProtocol.fetchWindowThumbnail(ip, port, token, win.id)
                if (bytes != null && bytes.isNotEmpty()) {
                    bmp = BitmapFactory.decodeByteArray(bytes, 0, bytes.size)
                }
            } catch (_: Exception) {
            } finally {
                thumbInFlight.remove(tKey)
                thumbFetchedAtMs[tKey] = SystemClock.uptimeMillis()
            }
            if (bmp != null) {
                thumbCache.put(tKey, bmp)
            }
            if (groupKeyForUi != null) {
                val finalBmp = bmp
                mainHandler.post {
                    if (hoveredGroupKey == groupKeyForUi && hoverPreviewCard.visibility == View.VISIBLE) {
                        val slot = thumbImageViewsByWinId[win.id]
                        if (slot != null) {
                            val (iv, wrap) = slot
                            if (finalBmp != null) {
                                val (bw, bh) = computeThumbBoxPx(finalBmp.width, finalBmp.height, isMulti)
                                (wrap.layoutParams as? LinearLayout.LayoutParams)?.let { lp ->
                                    if (lp.width != bw || lp.height != bh) {
                                        lp.width = bw
                                        lp.height = bh
                                        wrap.layoutParams = lp
                                    }
                                }
                                iv.setImageBitmap(finalBmp)
                                wrap.visibility = View.VISIBLE
                            } else if (collapseOnFail) {
                                iv.setImageDrawable(null)
                                wrap.visibility = View.GONE
                            }
                            activeHoverTileRef?.get()?.let { t -> positionFloatingCard(hoverPreviewCard, t) }
                        }
                    }
                }
            }
        }
    }

    private fun prewarmVisibleWindowThumbnails() {
        val hk = curHostKey
        val ip = curIp
        val port = curPort
        val tok = curToken
        if (hk.isEmpty() || ip.isEmpty() || tok.isEmpty()) return
        var queued = 0
        for (w in curWindows) {
            if (queued >= 10) break
            if (w.minimized) continue
            val tKey = thumbCacheKey(hk, w.id)
            if (thumbCache.get(tKey) != null) continue
            val lastTry = thumbFetchedAtMs[tKey] ?: 0L
            if (lastTry > 0L && (SystemClock.uptimeMillis() - lastTry) < 10_000L) continue
            requestWindowThumbnailAsync(hk, ip, port, tok, w, groupKeyForUi = null, isMulti = false, collapseOnFail = false)
            queued++
        }
    }

    private fun showHoverPreviewForGroup(
        tile: View,
        entry: AppGroupEntry,
        iconBmp: Bitmap?,
        pinOpenByTap: Boolean = false,
    ) {
        if (contextMenuCard.visibility == View.VISIBLE) return
        mainHandler.removeCallbacks(hideTooltipRunnable)
        isHoveringActiveTile = !pinOpenByTap
        if (pinOpenByTap) {
            isPreviewPinnedByTap = true
        }
        if (hoveredGroupKey == entry.groupKey && hoverPreviewCard.visibility == View.VISIBLE && !pinOpenByTap) {
            return
        }
        hoveredGroupKey = entry.groupKey
        hoveredEntry = entry
        hoveredIconBmp = iconBmp
        hoveredEntryWindows.clear()
        hoveredEntryWindows.addAll(entry.windows)
        activeHoverTileRef = WeakReference(tile)

        rebuildHoverPreviewCardContents()
        positionFloatingCard(hoverPreviewCard, tile)
        if (hoverPreviewCard.visibility != View.VISIBLE) {
            hoverPreviewCard.visibility = View.VISIBLE
        }
        syncDismissScrimVisibility()
        floatingDismissScrim.bringToFront()
        hoverPreviewCard.bringToFront()
        onHoverWindowChanged?.invoke(entry.primaryWindow)
    }

    private fun rebuildHoverPreviewCardContents() {
        val entry = hoveredEntry ?: return
        val iconBmp = hoveredIconBmp
        hoverPreviewCard.removeAllViews()
        hoverPreviewRow.removeAllViews()
        thumbImageViewsByWinId.clear()

        fun makeSpatialToggleBtn(targetEntry: AppGroupEntry): FrameLayout {
            val spatialOn = SpatialAudioPrefs.isAppSpatialAudioEnabledForEntry(context, curHostKey, targetEntry)
            val s = AppI18n.s(context)
            val btnBg = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = dp(6).toFloat()
                setColor(Color.TRANSPARENT)
            }
            val iconTint = if (spatialOn) Color.parseColor("#9ECAFF") else Color.parseColor("#F59E0B")
            val iconIv = ImageView(context).apply {
                scaleType = ImageView.ScaleType.FIT_CENTER
                setImageDrawable(buildSpatialAudioIconDrawable(spatialOn, iconTint))
                layoutParams = LayoutParams(dp(15), dp(15), Gravity.CENTER)
            }
            return FrameLayout(context).apply {
                background = btnBg
                isClickable = true
                isFocusable = true
                contentDescription = if (spatialOn) s.appMenuSpatialAudioOn else s.appMenuSpatialAudioOff
                layoutParams = LinearLayout.LayoutParams(dp(24), dp(24))
                addView(iconIv)
                setOnHoverListener { _, ev ->
                    when (ev.actionMasked) {
                        MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                            btnBg.setColor(Color.parseColor("#334155"))
                        }
                        MotionEvent.ACTION_HOVER_EXIT -> {
                            btnBg.setColor(Color.TRANSPARENT)
                        }
                    }
                    false
                }
                setOnClickListener {
                    onToggleAppSpatialAudio?.invoke(targetEntry)
                    rebuildHoverPreviewCardContents()
                    activeHoverTileRef?.get()?.let { t -> positionFloatingCard(hoverPreviewCard, t) }
                }
            }
        }

        if (hoveredEntryWindows.isEmpty()) {
            // Compact pinned inactive app chip or special Lock / UAC chip
            val headerRow = LinearLayout(context).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(dp(10), dp(7), dp(10), dp(7))
            }
            if (entry.isSecureDesktop) {
                val badgeTint = if (curSecureDesktopOpen) curAccentColor else Color.parseColor("#FBBF24")
                headerRow.addView(
                    ImageView(context).apply {
                        scaleType = ImageView.ScaleType.FIT_CENTER
                        setImageDrawable(buildSecureDesktopBadgeDrawable(badgeTint))
                    },
                    LinearLayout.LayoutParams(dp(16), dp(16)).apply { marginEnd = dp(6) }
                )
            } else if (entry.isVrSpace) {
                val badgeTint = if (curVrSpaceOpen) curAccentColor else Color.parseColor("#38BDF8")
                headerRow.addView(
                    ImageView(context).apply {
                        scaleType = ImageView.ScaleType.FIT_CENTER
                        setImageDrawable(buildVrHeadsetBadgeDrawable(badgeTint))
                    },
                    LinearLayout.LayoutParams(dp(16), dp(16)).apply { marginEnd = dp(6) }
                )
            } else if (iconBmp != null) {
                headerRow.addView(
                    ImageView(context).apply {
                        scaleType = ImageView.ScaleType.FIT_CENTER
                        setImageBitmap(iconBmp)
                    },
                    LinearLayout.LayoutParams(dp(16), dp(16)).apply { marginEnd = dp(6) }
                )
            }
            headerRow.addView(
                TextView(context).apply {
                    text = entry.displayLabel
                    textSize = 12.5f
                    setTypeface(null, Typeface.BOLD)
                    setTextColor(Color.parseColor("#F8FAFC"))
                    maxLines = 1
                    isSingleLine = true
                    maxWidth = dp(200)
                    ellipsize = TextUtils.TruncateAt.END
                }
            )
            if (!entry.isSecureDesktop && !entry.isVrSpace) {
                val spBtn = makeSpatialToggleBtn(entry)
                (spBtn.layoutParams as LinearLayout.LayoutParams).marginStart = dp(6)
                headerRow.addView(spBtn)
            }
            hoverPreviewCard.addView(headerRow)
            return
        }

        val isMulti = hoveredEntryWindows.size >= 2
        val rowPad = dp(if (isMulti) 6 else 0)
        hoverPreviewRow.setPadding(rowPad, rowPad, rowPad, rowPad)

        for ((idx, win) in hoveredEntryWindows.withIndex()) {
            val isOpen = win.id in curOpenIds
            val slotBg = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = dp(10).toFloat()
                setColor(Color.parseColor(if (isMulti) "#1F2430" else "#00000000"))
                if (isMulti) {
                    setStroke(max(1, dp(1)), if (isOpen) curAccentColor else Color.parseColor("#323B4D"))
                }
            }
            val slot = LinearLayout(context).apply {
                orientation = LinearLayout.VERTICAL
                background = slotBg
                isClickable = true
                isFocusable = true
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply {
                    if (idx > 0) marginStart = dp(6)
                }
            }

            val hdr = LinearLayout(context).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(dp(8), dp(6), dp(6), dp(5))
            }
            if (iconBmp != null) {
                hdr.addView(
                    ImageView(context).apply {
                        scaleType = ImageView.ScaleType.FIT_CENTER
                        setImageBitmap(iconBmp)
                    },
                    LinearLayout.LayoutParams(dp(15), dp(15)).apply { marginEnd = dp(6) }
                )
            }
            val titleMaxW = dp(if (isMulti) 136 else 166)
            hdr.addView(
                TextView(context).apply {
                    text = if (isMulti) win.title.ifBlank { entry.displayLabel } else entry.displayLabel
                    textSize = 12f
                    setTypeface(null, Typeface.BOLD)
                    setTextColor(Color.parseColor("#F8FAFC"))
                    maxLines = 1
                    isSingleLine = true
                    ellipsize = TextUtils.TruncateAt.END
                    layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
                        marginEnd = dp(4)
                    }
                    maxWidth = titleMaxW
                }
            )

            val closeBg = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = dp(6).toFloat()
                setColor(Color.TRANSPARENT)
            }
            val closeBtn = TextView(context).apply {
                text = "✕"
                textSize = 11.5f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor("#CBD5E1"))
                gravity = Gravity.CENTER
                includeFontPadding = false
                background = closeBg
                isClickable = true
                isFocusable = true
                contentDescription = AppI18n.s(context).appMenuCloseWindow
                layoutParams = LinearLayout.LayoutParams(dp(24), dp(24))
            }
            closeBtn.setOnHoverListener { _, ev ->
                when (ev.actionMasked) {
                    MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                        closeBg.setColor(Color.parseColor("#E11D48"))
                        closeBtn.setTextColor(Color.WHITE)
                    }
                    MotionEvent.ACTION_HOVER_EXIT -> {
                        closeBg.setColor(Color.TRANSPARENT)
                        closeBtn.setTextColor(Color.parseColor("#CBD5E1"))
                    }
                }
                false
            }
            closeBtn.setOnClickListener {
                onCloseWindow?.invoke(win)
                hoveredEntryWindows.removeAll { it.id == win.id }
                if (hoveredEntryWindows.isEmpty()) {
                    hideHoverPreviewImmediate()
                } else {
                    rebuildHoverPreviewCardContents()
                    activeHoverTileRef?.get()?.let { t -> positionFloatingCard(hoverPreviewCard, t) }
                }
            }
            if (!entry.isSecureDesktop && !entry.isVrSpace) {
                val spBtn = makeSpatialToggleBtn(entry)
                (spBtn.layoutParams as LinearLayout.LayoutParams).marginEnd = dp(2)
                hdr.addView(spBtn)
            }
            hdr.addView(closeBtn)
            slot.addView(hdr)

            val thumbIv = ImageView(context).apply {
                scaleType = ImageView.ScaleType.FIT_CENTER
                layoutParams = LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT)
            }
            val tKey = thumbCacheKey(curHostKey, win.id)
            val cachedBmp = thumbCache.get(tKey)
            val (bw, bh) = if (cachedBmp != null) {
                computeThumbBoxPx(cachedBmp.width, cachedBmp.height, isMulti)
            } else {
                computeThumbBoxPx(win.width, win.height, isMulti)
            }
            val thumbWrap = FrameLayout(context).apply {
                outlineProvider = ViewOutlineProvider.BACKGROUND
                clipToOutline = true
                background = GradientDrawable().apply {
                    shape = GradientDrawable.RECTANGLE
                    cornerRadius = dp(8).toFloat()
                    setColor(Color.parseColor("#0E1015"))
                    setStroke(max(1, dp(1)), Color.parseColor("#2D3545"))
                }
                layoutParams = LinearLayout.LayoutParams(bw, bh).apply {
                    leftMargin = dp(7)
                    rightMargin = dp(7)
                    bottomMargin = dp(7)
                }
                addView(thumbIv)
            }
            thumbImageViewsByWinId[win.id] = thumbIv to thumbWrap

            if (cachedBmp != null) {
                thumbIv.setImageBitmap(cachedBmp)
                thumbWrap.visibility = View.VISIBLE
                val ageMs = SystemClock.uptimeMillis() - (thumbFetchedAtMs[tKey] ?: 0L)
                if (ageMs > THUMB_REFRESH_MS && !win.minimized) {
                    requestWindowThumbnailAsync(
                        curHostKey, curIp, curPort, curToken, win, entry.groupKey, isMulti, collapseOnFail = false
                    )
                }
            } else if (!win.minimized) {
                thumbIv.setImageDrawable(null)
                thumbWrap.visibility = View.VISIBLE
                requestWindowThumbnailAsync(
                    curHostKey, curIp, curPort, curToken, win, entry.groupKey, isMulti, collapseOnFail = true
                )
            } else {
                thumbWrap.visibility = View.GONE
                val lastTry = thumbFetchedAtMs[tKey] ?: 0L
                if (lastTry == 0L || (SystemClock.uptimeMillis() - lastTry) > 5000L) {
                    requestWindowThumbnailAsync(
                        curHostKey, curIp, curPort, curToken, win, entry.groupKey, isMulti, collapseOnFail = true
                    )
                }
            }
            slot.addView(thumbWrap)

            slot.setOnHoverListener { _, ev ->
                if (isMulti) {
                    when (ev.actionMasked) {
                        MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                            slotBg.setColor(Color.parseColor("#2A3242"))
                            slotBg.setStroke(max(1, dp(1)), if (isOpen) curAccentColor else Color.parseColor("#94A3B8"))
                        }
                        MotionEvent.ACTION_HOVER_EXIT -> {
                            slotBg.setColor(Color.parseColor("#1F2430"))
                            slotBg.setStroke(max(1, dp(1)), if (isOpen) curAccentColor else Color.parseColor("#323B4D"))
                        }
                    }
                }
                false
            }
            slot.setOnClickListener {
                hideHoverPreviewImmediate()
                onWindowTap?.invoke(win)
            }
            hoverPreviewRow.addView(slot)
        }

        val maxScrollW = (width - dp(24)).coerceAtLeast(dp(180))
        hoverPreviewScroll.layoutParams = LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        )
        (hoverPreviewScroll.parent as? LinearLayout)?.removeView(hoverPreviewScroll)
        hoverPreviewCard.addView(hoverPreviewScroll)
        hoverPreviewScroll.measure(
            MeasureSpec.makeMeasureSpec(maxScrollW, MeasureSpec.AT_MOST),
            MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED)
        )
        if (hoverPreviewScroll.measuredWidth > maxScrollW) {
            hoverPreviewScroll.layoutParams = LinearLayout.LayoutParams(
                maxScrollW,
                LinearLayout.LayoutParams.WRAP_CONTENT
            )
        }
    }

    private fun showContextMenuForGroup(tile: View, entry: AppGroupEntry, iconBmp: Bitmap?) {
        hideHoverPreviewImmediate()
        cancelScheduledContextMenuHide()
        val seq = menuRequestSeq.incrementAndGet()
        activeMenuGroupKey = entry.groupKey
        activeMenuTileRef = WeakReference(tile)
        isHoveringMenuTile = true
        isHoveringMenuCard = false
        contextMenuCard.resetHoverState()

        populateContextMenuRows(entry, iconBmp, menuResult = null)
        positionFloatingCard(contextMenuCard, tile, preferBelowOnTight = false)
        contextMenuCard.visibility = View.VISIBLE
        syncDismissScrimVisibility()
        contextMenuCard.bringToFront()

        val reqIp = curIp
        val reqPort = curPort
        val reqTok = curToken
        if (reqIp.isEmpty() || reqTok.isEmpty()) return

        val reqAppId = entry.appId
        val reqWinId = entry.primaryWindow?.id.orEmpty()
        val reqName = entry.displayLabel
        menuExecutor.execute {
            val res = Desk2XRProtocol.fetchShellTaskbarMenu(reqIp, reqPort, reqTok, reqAppId, reqWinId, reqName)
            if (res != null) {
                mainHandler.post {
                    if (menuRequestSeq.get() == seq &&
                        activeMenuGroupKey == entry.groupKey &&
                        contextMenuCard.visibility == View.VISIBLE
                    ) {
                        populateContextMenuRows(entry, iconBmp, res)
                        positionFloatingCard(contextMenuCard, tile, preferBelowOnTight = false)
                        contextMenuCard.bringToFront()
                    }
                }
            }
        }
    }

    private fun populateContextMenuRows(
        entry: AppGroupEntry,
        iconBmp: Bitmap?,
        menuResult: ShellTaskbarMenuResult?,
    ) {
        val s = AppI18n.s(context)
        contextMenuInner.removeAllViews()

        val maxScrollH = (height - bottomDockInsetPx - dp(36)).coerceAtLeast(dp(160))
        contextMenuScroll.layoutParams = LinearLayout.LayoutParams(
            dp(248),
            LinearLayout.LayoutParams.WRAP_CONTENT
        )

        fun addDivider() {
            contextMenuInner.addView(
                View(context).apply {
                    setBackgroundColor(Color.parseColor("#2B3343"))
                    layoutParams = LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.MATCH_PARENT,
                        max(1, dp(1))
                    ).apply {
                        topMargin = dp(4)
                        bottomMargin = dp(4)
                        leftMargin = dp(6)
                        rightMargin = dp(6)
                    }
                }
            )
        }

        fun addSectionHeader(label: String) {
            contextMenuInner.addView(
                TextView(context).apply {
                    text = label
                    textSize = 10.5f
                    setTypeface(null, Typeface.BOLD)
                    setTextColor(Color.parseColor("#94A3B8"))
                    setPadding(dp(10), dp(6), dp(10), dp(2))
                    maxLines = 1
                    ellipsize = TextUtils.TruncateAt.END
                }
            )
        }

        fun addMenuRow(
            label: String,
            prefixIcon: Bitmap? = null,
            prefixDrawable: Drawable? = null,
            symbol: String = "",
            isBold: Boolean = false,
            textColor: Int = Color.parseColor("#F1F5F9"),
            hoverBgHex: String = "#2B3447",
            onClick: () -> Unit,
        ) {
            val rowBg = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = dp(8).toFloat()
                setColor(Color.TRANSPARENT)
            }
            val row = LinearLayout(context).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                background = rowBg
                isClickable = true
                isFocusable = true
                setPadding(dp(10), dp(8), dp(10), dp(8))
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                )
            }
            if (prefixIcon != null) {
                row.addView(
                    ImageView(context).apply {
                        scaleType = ImageView.ScaleType.FIT_CENTER
                        setImageBitmap(prefixIcon)
                    },
                    LinearLayout.LayoutParams(dp(16), dp(16)).apply { marginEnd = dp(8) }
                )
            } else if (prefixDrawable != null) {
                row.addView(
                    ImageView(context).apply {
                        scaleType = ImageView.ScaleType.FIT_CENTER
                        setImageDrawable(prefixDrawable)
                    },
                    LinearLayout.LayoutParams(dp(16), dp(16)).apply { marginEnd = dp(8) }
                )
            } else if (symbol.isNotEmpty()) {
                row.addView(
                    TextView(context).apply {
                        text = symbol
                        textSize = 12f
                        setTextColor(Color.parseColor("#CBD5E1"))
                        gravity = Gravity.CENTER
                    },
                    LinearLayout.LayoutParams(dp(18), dp(18)).apply { marginEnd = dp(6) }
                )
            }
            row.addView(
                TextView(context).apply {
                    text = label
                    textSize = 12.5f
                    if (isBold) setTypeface(null, Typeface.BOLD)
                    setTextColor(textColor)
                    maxLines = 1
                    isSingleLine = true
                    ellipsize = TextUtils.TruncateAt.END
                    layoutParams = LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f)
                }
            )
            row.setOnHoverListener { _, ev ->
                when (ev.actionMasked) {
                    MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                        rowBg.setColor(Color.parseColor(hoverBgHex))
                    }
                    MotionEvent.ACTION_HOVER_EXIT -> {
                        rowBg.setColor(Color.TRANSPARENT)
                    }
                }
                false
            }
            row.setOnClickListener {
                hideContextMenuImmediate()
                onClick()
            }
            contextMenuInner.addView(row)
        }

        // JumpList sections (Pinned / Recent / Custom / Tasks) above standard footer actions
        val sections = menuResult?.sections.orEmpty()
        for ((sIdx, sec) in sections.withIndex()) {
            if (sIdx > 0) addDivider()
            val secLabel = when (sec.kind) {
                "pinned" -> s.appMenuSecPinned
                "recent" -> s.appMenuSecRecent
                "tasks" -> s.appMenuSecTasks
                else -> sec.title.ifBlank { s.appMenuSecRecent }
            }
            addSectionHeader(secLabel)
            for (item in sec.items.take(8)) {
                val bullet = when (sec.kind) {
                    "tasks" -> "›"
                    "pinned" -> "▪"
                    else -> "•"
                }
                addMenuRow(label = item.title, symbol = bullet) {
                    onContextMenuAction?.invoke(
                        ContextMenuRequest(
                            action = "jumplist_item",
                            entry = entry,
                            itemToken = item.token,
                        )
                    )
                }
            }
        }
        if (sections.isNotEmpty()) {
            addDivider()
        }

        // Standard Windows 11 footer block: App launch/new window, Pin/Unpin, Close window(s)
        addMenuRow(
            label = menuResult?.appName?.takeIf { it.isNotBlank() } ?: entry.displayLabel,
            prefixIcon = iconBmp,
            isBold = true,
        ) {
            onContextMenuAction?.invoke(
                ContextMenuRequest(
                    action = "launch_app",
                    entry = entry,
                    windowId = entry.primaryWindow?.id.orEmpty(),
                )
            )
        }

        val isPinned = menuResult?.pinned ?: entry.isPinned
        val canPin = menuResult?.canPin ?: (entry.taskbarItem != null || entry.primaryWindow != null)
        if (canPin) {
            addMenuRow(
                label = if (isPinned) s.appMenuUnpinFromTaskbar else s.appMenuPinToTaskbar,
                symbol = if (isPinned) "−" else "+",
            ) {
                onContextMenuAction?.invoke(
                    ContextMenuRequest(
                        action = "toggle_pin",
                        entry = entry,
                        windowId = entry.primaryWindow?.id.orEmpty(),
                    )
                )
            }
        }

        if (!entry.isSecureDesktop && !entry.isVrSpace) {
            val spatialOn = SpatialAudioPrefs.isAppSpatialAudioEnabledForEntry(context, curHostKey, entry)
            val tint = if (spatialOn) Color.parseColor("#9ECAFF") else Color.parseColor("#F59E0B")
            addMenuRow(
                label = if (spatialOn) s.appMenuSpatialAudioOn else s.appMenuSpatialAudioOff,
                prefixDrawable = buildSpatialAudioIconDrawable(spatialOn, tint),
                textColor = if (spatialOn) Color.parseColor("#F1F5F9") else Color.parseColor("#FBBF24"),
            ) {
                onContextMenuAction?.invoke(
                    ContextMenuRequest(
                        action = "toggle_spatial_audio",
                        entry = entry,
                    )
                )
            }
        }

        if (entry.windows.isNotEmpty()) {
            val closeLabel = if (entry.windows.size >= 2) s.appMenuCloseAllWindows else s.appMenuCloseWindow
            addMenuRow(
                label = closeLabel,
                symbol = "✕",
                textColor = Color.parseColor("#FDA4AF"),
                hoverBgHex = "#4C1D2A",
            ) {
                onContextMenuAction?.invoke(
                    ContextMenuRequest(
                        action = if (entry.windows.size >= 2) "close_all" else "close_window",
                        entry = entry,
                        windowId = entry.primaryWindow?.id.orEmpty(),
                    )
                )
            }
        }

        contextMenuInner.measure(
            MeasureSpec.makeMeasureSpec(dp(248), MeasureSpec.EXACTLY),
            MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED)
        )
        if (contextMenuInner.measuredHeight > maxScrollH) {
            contextMenuScroll.layoutParams = LinearLayout.LayoutParams(dp(248), maxScrollH)
        }
    }

    private fun computeColumns(availPx: Int): Int {
        val fallbackW = (resources.displayMetrics.widthPixels * 0.7f).toInt().coerceAtLeast(dp(360))
        val wPx = if (availPx > 0) availPx else fallbackW
        val inner = (wPx - dp(GRID_PAD_DP * 2)).coerceAtLeast(dp(TILE_SIZE_DP))
        val unit = dp(TILE_SIZE_DP + TILE_GAP_DP)
        return ((inner + dp(TILE_GAP_DP)) / unit).coerceIn(2, 12)
    }

    private fun rebuildGrid(cols: Int) {
        hideAllFloatingOverlays()
        gridContainer.removeAllViews()
        if (curEntries.isEmpty()) {
            val emptyTv = TextView(context).apply {
                text = AppI18n.s(context).appGridEmptyHint
                textSize = 14f
                setTextColor(Color.parseColor(MonochromeTokens.TEXT_SECONDARY))
                gravity = Gravity.CENTER
                setPadding(dp(20), dp(48), dp(20), dp(48))
                layoutParams = LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT
                )
            }
            gridContainer.addView(emptyTv)
            return
        }

        var row: LinearLayout? = null
        for ((idx, entry) in curEntries.withIndex()) {
            if (idx % cols == 0) {
                row = LinearLayout(context).apply {
                    orientation = LinearLayout.HORIZONTAL
                    gravity = Gravity.START or Gravity.CENTER_VERTICAL
                    layoutParams = LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.WRAP_CONTENT,
                        LinearLayout.LayoutParams.WRAP_CONTENT
                    ).apply {
                        if (idx > 0) topMargin = dp(TILE_GAP_DP)
                    }
                }
                gridContainer.addView(row)
            }
            val tile = buildAppGroupTile(entry)
            val lp = LinearLayout.LayoutParams(dp(TILE_SIZE_DP), dp(TILE_SIZE_DP)).apply {
                if (idx % cols > 0) marginStart = dp(TILE_GAP_DP)
            }
            row?.addView(tile, lp)
        }
    }

    private fun loadIconIntoViewsAsync(
        entry: AppGroupEntry,
        targetImageViews: List<ImageView>,
        fallbackViewsToHide: List<View>,
    ) {
        val primWin = entry.primaryWindow
        val tb = entry.taskbarItem
        val cacheKey = when {
            primWin != null -> windowCacheKey(curHostKey, primWin)
            tb != null -> taskbarCacheKey(curHostKey, tb)
            else -> return
        }
        val cached = getCachedIconForGroup(curHostKey, entry)
        if (cached != null) {
            for (iv in targetImageViews) {
                iv.setImageBitmap(cached)
                iv.visibility = View.VISIBLE
            }
            for (fv in fallbackViewsToHide) {
                fv.visibility = View.GONE
            }
            return
        }
        if (curIp.isEmpty() || curToken.isEmpty()) return

        val reqIp = curIp
        val reqPort = curPort
        val reqTok = curToken
        val reqWinId = primWin?.id.orEmpty()
        val reqTbAppId = tb?.appId.orEmpty()
        val reqTbName = tb?.name.orEmpty()
        for (iv in targetImageViews) {
            iv.tag = cacheKey
        }
        iconExecutor.execute {
            try {
                var bytes: ByteArray? = null
                if (reqWinId.isNotEmpty()) {
                    bytes = Desk2XRProtocol.fetchWindowIcon(reqIp, reqPort, reqTok, reqWinId, 64)
                }
                if ((bytes == null || bytes.isEmpty()) && reqTbAppId.isNotEmpty()) {
                    bytes = Desk2XRProtocol.fetchShellTaskbarIcon(reqIp, reqPort, reqTok, reqTbAppId, reqTbName, 64)
                }
                if (bytes != null && bytes.isNotEmpty()) {
                    val bmp = BitmapFactory.decodeByteArray(bytes, 0, bytes.size)
                    if (bmp != null) {
                        iconCache.put(cacheKey, bmp)
                        loadedCount.incrementAndGet()
                        mainHandler.post {
                            var anyMatch = false
                            for (iv in targetImageViews) {
                                if (iv.tag == cacheKey) {
                                    iv.setImageBitmap(bmp)
                                    iv.visibility = View.VISIBLE
                                    anyMatch = true
                                }
                            }
                            if (anyMatch) {
                                for (fv in fallbackViewsToHide) {
                                    fv.visibility = View.GONE
                                }
                            }
                        }
                    }
                }
            } catch (_: Exception) {
            }
        }
    }

    private fun makeMonogramView(label: String, boxDp: Int, textSp: Float, keyForColor: String): TextView =
        TextView(context).apply {
            text = deriveMonogramFromLabel(label)
            textSize = textSp
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.parseColor("#F8FAFC"))
            gravity = Gravity.CENTER
            includeFontPadding = false
            background = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = dp(if (boxDp >= 42) 12 else 9).toFloat()
                setColor(fallbackFillColorForKey(keyForColor))
                setStroke(max(1, dp(1)), Color.parseColor("#3E4759"))
            }
            layoutParams = LayoutParams(dp(boxDp), dp(boxDp), Gravity.CENTER)
        }

    private fun buildSecureDesktopBadgeDrawable(tintColor: Int): Drawable =
        object : Drawable() {
            private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = tintColor
                style = Paint.Style.STROKE
                strokeCap = Paint.Cap.ROUND
                strokeJoin = Paint.Join.ROUND
            }
            private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = tintColor
                style = Paint.Style.FILL
            }
            private val cutoutPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = Color.parseColor("#1A1E28")
                style = Paint.Style.FILL
            }

            override fun draw(canvas: Canvas) {
                val b = bounds
                val w = b.width().toFloat()
                val h = b.height().toFloat()
                if (w <= 0f || h <= 0f) return
                val u = minOf(w, h) / 48f
                val ox = b.left + (w - 48f * u) * 0.5f
                val oy = b.top + (h - 48f * u) * 0.5f

                // Outer shield outline
                val shield = Path().apply {
                    moveTo(ox + 24f * u, oy + 4f * u)
                    lineTo(ox + 40f * u, oy + 10f * u)
                    lineTo(ox + 40f * u, oy + 23f * u)
                    cubicTo(
                        ox + 40f * u, oy + 33.5f * u,
                        ox + 33.2f * u, oy + 40.8f * u,
                        ox + 24f * u, oy + 44f * u
                    )
                    cubicTo(
                        ox + 14.8f * u, oy + 40.8f * u,
                        ox + 8f * u, oy + 33.5f * u,
                        ox + 8f * u, oy + 23f * u
                    )
                    lineTo(ox + 8f * u, oy + 10f * u)
                    close()
                }
                strokePaint.strokeWidth = max(1.5f, 3.0f * u)
                canvas.drawPath(shield, strokePaint)

                // Padlock shackle
                val shackle = RectF(ox + 18.5f * u, oy + 14.5f * u, ox + 29.5f * u, oy + 25.5f * u)
                strokePaint.strokeWidth = max(1.5f, 2.8f * u)
                canvas.drawArc(shackle, 180f, 180f, false, strokePaint)

                // Padlock body
                val body = RectF(ox + 15.5f * u, oy + 21.5f * u, ox + 32.5f * u, oy + 34.5f * u)
                canvas.drawRoundRect(body, 2.8f * u, 2.8f * u, fillPaint)

                // Keyhole dot + slot
                canvas.drawCircle(ox + 24f * u, oy + 26.8f * u, 1.9f * u, cutoutPaint)
                val slot = RectF(ox + 22.9f * u, oy + 27.5f * u, ox + 25.1f * u, oy + 31.3f * u)
                canvas.drawRoundRect(slot, 1.0f * u, 1.0f * u, cutoutPaint)
            }

            override fun setAlpha(alpha: Int) {
                strokePaint.alpha = alpha
                fillPaint.alpha = alpha
            }

            override fun setColorFilter(colorFilter: ColorFilter?) {
                strokePaint.colorFilter = colorFilter
                fillPaint.colorFilter = colorFilter
            }

            @Deprecated("Deprecated in Java")
            override fun getOpacity(): Int = PixelFormat.TRANSLUCENT
        }

    private fun buildVrHeadsetBadgeDrawable(tintColor: Int): Drawable =
        object : Drawable() {
            private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = tintColor
                style = Paint.Style.FILL
            }
            private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = tintColor
                style = Paint.Style.STROKE
                strokeJoin = Paint.Join.ROUND
                strokeCap = Paint.Cap.ROUND
            }

            override fun draw(canvas: Canvas) {
                val b = bounds
                val w = b.width().toFloat()
                val h = b.height().toFloat()
                if (w <= 0f || h <= 0f) return
                val u = minOf(w, h) / 48f
                val ox = b.left + (w - 48f * u) * 0.5f
                val oy = b.top + (h - 48f * u) * 0.5f

                // Minimalist side strap tabs
                val leftStrap = RectF(ox + 3f * u, oy + 19.5f * u, ox + 6.5f * u, oy + 28.5f * u)
                val rightStrap = RectF(ox + 41.5f * u, oy + 19.5f * u, ox + 45f * u, oy + 28.5f * u)
                canvas.drawRoundRect(leftStrap, 1.6f * u, 1.6f * u, fillPaint)
                canvas.drawRoundRect(rightStrap, 1.6f * u, 1.6f * u, fillPaint)

                // Clean hollow XR visor outline with nose-bridge arch (no inner dots or cutouts)
                val visor = Path().apply {
                    moveTo(ox + 13.5f * u, oy + 14f * u)
                    lineTo(ox + 34.5f * u, oy + 14f * u)
                    quadTo(ox + 40f * u, oy + 14f * u, ox + 40f * u, oy + 19.5f * u)
                    lineTo(ox + 40f * u, oy + 28.5f * u)
                    quadTo(ox + 40f * u, oy + 34f * u, ox + 34.5f * u, oy + 34f * u)
                    lineTo(ox + 29.5f * u, oy + 34f * u)
                    cubicTo(
                        ox + 27.0f * u, oy + 34f * u,
                        ox + 25.8f * u, oy + 28.5f * u,
                        ox + 24f * u, oy + 28.5f * u
                    )
                    cubicTo(
                        ox + 22.2f * u, oy + 28.5f * u,
                        ox + 21.0f * u, oy + 34f * u,
                        ox + 18.5f * u, oy + 34f * u
                    )
                    lineTo(ox + 13.5f * u, oy + 34f * u)
                    quadTo(ox + 8f * u, oy + 34f * u, ox + 8f * u, oy + 28.5f * u)
                    lineTo(ox + 8f * u, oy + 19.5f * u)
                    quadTo(ox + 8f * u, oy + 14f * u, ox + 13.5f * u, oy + 14f * u)
                    close()
                }
                strokePaint.strokeWidth = max(1.6f, 3.2f * u)
                canvas.drawPath(visor, strokePaint)
            }

            override fun setAlpha(alpha: Int) {
                fillPaint.alpha = alpha
                strokePaint.alpha = alpha
            }

            override fun setColorFilter(colorFilter: ColorFilter?) {
                fillPaint.colorFilter = colorFilter
                strokePaint.colorFilter = colorFilter
            }

            @Deprecated("Deprecated in Java")
            override fun getOpacity(): Int = PixelFormat.TRANSLUCENT
        }

    private fun buildSpatialAudioIconDrawable(enabled: Boolean, tintColor: Int): Drawable =
        object : Drawable() {
            private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = tintColor
                style = Paint.Style.FILL
            }
            private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
                color = tintColor
                style = Paint.Style.STROKE
                strokeCap = Paint.Cap.ROUND
                strokeJoin = Paint.Join.ROUND
            }
            private val tmpRect = RectF()

            override fun draw(canvas: Canvas) {
                val b = bounds
                val w = b.width().toFloat()
                val h = b.height().toFloat()
                if (w <= 0f || h <= 0f) return
                val s = minOf(w, h)
                val cx = b.left + w * 0.5f
                val cy = b.top + h * 0.5f

                // Listener silhouette on lower-left + concentric wave arcs on upper-right
                val headX = cx - s * 0.12f
                val headY = cy - s * 0.12f
                canvas.drawCircle(headX, headY, s * 0.14f, fillPaint)
                tmpRect.set(headX - s * 0.26f, cy + s * 0.08f, headX + s * 0.26f, cy + s * 0.52f)
                canvas.drawArc(tmpRect, 180f, 180f, true, fillPaint)

                strokePaint.strokeWidth = max(1.2f, s * 0.075f)
                val wCx = headX + s * 0.20f
                val wCy = headY - s * 0.02f
                val r1 = s * 0.18f
                tmpRect.set(wCx - r1, wCy - r1, wCx + r1, wCy + r1)
                canvas.drawArc(tmpRect, -65f, 95f, false, strokePaint)
                val r2 = s * 0.34f
                tmpRect.set(wCx - r2, wCy - r2, wCx + r2, wCy + r2)
                canvas.drawArc(tmpRect, -65f, 95f, false, strokePaint)

                if (!enabled) {
                    strokePaint.strokeWidth = max(1.4f, s * 0.09f)
                    canvas.drawLine(cx + s * 0.06f, cy - s * 0.36f, cx + s * 0.42f, cy + s * 0.04f, strokePaint)
                }
            }

            override fun setAlpha(alpha: Int) {
                fillPaint.alpha = alpha
                strokePaint.alpha = alpha
            }

            override fun setColorFilter(colorFilter: ColorFilter?) {
                fillPaint.colorFilter = colorFilter
                strokePaint.colorFilter = colorFilter
            }

            @Deprecated("Deprecated in Java")
            override fun getOpacity(): Int = PixelFormat.TRANSLUCENT
        }

    private fun buildAppGroupTile(entry: AppGroupEntry): FrameLayout {
        val isSec = entry.isSecureDesktop
        val isVr = entry.isVrSpace
        val isSpecial = isSec || isVr
        val anyOpen = when {
            isSec -> curSecureDesktopOpen
            isVr -> curVrSpaceOpen
            else -> entry.windows.any { it.id in curOpenIds }
        }
        val allMinimized = !isSpecial && entry.windows.isNotEmpty() && entry.windows.all { it.minimized }
        val isMulti = !isSpecial && entry.windows.size >= 2
        val density = resources.displayMetrics.density
        val baseFill = Color.parseColor(
            when {
                isSec && !anyOpen -> "#2A2116"
                isVr && !anyOpen -> "#132333"
                anyOpen -> "#262D3D"
                else -> "#16181E"
            }
        )
        val hoverFill = Color.parseColor(
            when {
                isSec && !anyOpen -> "#3A2D1C"
                isVr && !anyOpen -> "#1B334B"
                else -> "#2B3242"
            }
        )
        val idleStroke = when {
            anyOpen -> curAccentColor
            isSec -> Color.parseColor("#F59E0B")
            isVr -> Color.parseColor("#38BDF8")
            else -> Color.parseColor("#E6ECF5")
        }
        val hoverStroke = when {
            anyOpen -> curAccentColor
            isSec -> Color.parseColor("#FCD34D")
            isVr -> Color.parseColor("#7DD3FC")
            else -> Color.parseColor("#FFFFFF")
        }
        val closedStrokePx = max(2, (1.25f * density + 0.5f).toInt())
        val openStrokePx = max(dp(2), (2.5f * density + 0.5f).toInt())
        val strokePx = if (anyOpen) openStrokePx else closedStrokePx

        val bg = GradientDrawable().apply {
            shape = GradientDrawable.RECTANGLE
            cornerRadius = dp(18).toFloat()
            setColor(baseFill)
            setStroke(strokePx, idleStroke)
        }

        val tile = FrameLayout(context).apply {
            background = bg
            isClickable = true
            isFocusable = true
            contentDescription = entry.displayLabel
            alpha = if (allMinimized && !anyOpen) 0.65f else 1.0f
        }

        val colorKey = entry.primaryWindow?.process?.ifEmpty { entry.displayLabel }
            ?: entry.appId.ifEmpty { entry.displayLabel }

        if (isSec) {
            val iconTint = if (anyOpen) curAccentColor else Color.parseColor("#FBBF24")
            tile.addView(
                ImageView(context).apply {
                    scaleType = ImageView.ScaleType.FIT_CENTER
                    setImageDrawable(buildSecureDesktopBadgeDrawable(iconTint))
                    layoutParams = LayoutParams(dp(44), dp(44), Gravity.CENTER)
                }
            )
        } else if (isVr) {
            val iconTint = if (anyOpen) curAccentColor else Color.parseColor("#38BDF8")
            tile.addView(
                ImageView(context).apply {
                    scaleType = ImageView.ScaleType.FIT_CENTER
                    setImageDrawable(buildVrHeadsetBadgeDrawable(iconTint))
                    layoutParams = LayoutParams(dp(44), dp(44), Gravity.CENTER)
                }
            )
        } else if (isMulti) {
            val offsetPx = dp(STACK_OFFSET_DP).toFloat()
            val backFallback = makeMonogramView(entry.displayLabel, STACK_ICON_DP, 13f, colorKey).apply {
                alpha = 0.72f
                translationX = -offsetPx
                translationY = -offsetPx
            }
            val backIv = ImageView(context).apply {
                scaleType = ImageView.ScaleType.FIT_CENTER
                visibility = View.GONE
                alpha = 0.72f
                translationX = -offsetPx
                translationY = -offsetPx
                layoutParams = LayoutParams(dp(STACK_ICON_DP), dp(STACK_ICON_DP), Gravity.CENTER)
            }
            val plateBg = GradientDrawable().apply {
                shape = GradientDrawable.RECTANGLE
                cornerRadius = dp(10).toFloat()
                setColor(baseFill)
                setStroke(max(1, dp(1)), Color.parseColor("#3B4558"))
            }
            val separatorPlate = View(context).apply {
                background = plateBg
                translationX = offsetPx
                translationY = offsetPx
                layoutParams = LayoutParams(dp(STACK_PLATE_DP), dp(STACK_PLATE_DP), Gravity.CENTER)
            }
            val frontFallback = makeMonogramView(entry.displayLabel, STACK_ICON_DP, 13.5f, colorKey).apply {
                translationX = offsetPx
                translationY = offsetPx
            }
            val frontIv = ImageView(context).apply {
                scaleType = ImageView.ScaleType.FIT_CENTER
                visibility = View.GONE
                translationX = offsetPx
                translationY = offsetPx
                layoutParams = LayoutParams(dp(STACK_ICON_DP), dp(STACK_ICON_DP), Gravity.CENTER)
            }
            tile.addView(backFallback)
            tile.addView(backIv)
            tile.addView(separatorPlate)
            tile.addView(frontFallback)
            tile.addView(frontIv)
            loadIconIntoViewsAsync(
                entry = entry,
                targetImageViews = listOf(backIv, frontIv),
                fallbackViewsToHide = listOf(backFallback, frontFallback),
            )
            // Keep separator plate matching hover fill
            tile.tag = plateBg
        } else {
            val fallbackTv = makeMonogramView(entry.displayLabel, TILE_FALLBACK_DP, 17f, colorKey)
            val iv = ImageView(context).apply {
                scaleType = ImageView.ScaleType.FIT_CENTER
                visibility = View.GONE
                layoutParams = LayoutParams(dp(TILE_ICON_DP), dp(TILE_ICON_DP), Gravity.CENTER)
            }
            tile.addView(fallbackTv)
            tile.addView(iv)
            loadIconIntoViewsAsync(
                entry = entry,
                targetImageViews = listOf(iv),
                fallbackViewsToHide = listOf(fallbackTv),
            )
        }

        if (!isSpecial && !SpatialAudioPrefs.isAppSpatialAudioEnabledForEntry(context, curHostKey, entry)) {
            val badge = FrameLayout(context).apply {
                background = GradientDrawable().apply {
                    shape = GradientDrawable.RECTANGLE
                    cornerRadius = dp(6).toFloat()
                    setColor(Color.parseColor("#D9141720"))
                    setStroke(max(1, dp(1)), Color.parseColor("#475569"))
                }
                addView(
                    ImageView(context).apply {
                        scaleType = ImageView.ScaleType.FIT_CENTER
                        setImageDrawable(
                            buildSpatialAudioIconDrawable(
                                enabled = false,
                                tintColor = Color.parseColor("#F59E0B"),
                            )
                        )
                        layoutParams = LayoutParams(dp(12), dp(12), Gravity.CENTER)
                    }
                )
            }
            tile.addView(
                badge,
                LayoutParams(dp(18), dp(18), Gravity.TOP or Gravity.START).apply {
                    topMargin = dp(5)
                    marginStart = dp(5)
                }
            )
        }

        if (anyOpen) {
            tile.addView(
                View(context).apply {
                    background = GradientDrawable().apply {
                        shape = GradientDrawable.OVAL
                        setColor(curAccentColor)
                    }
                },
                LayoutParams(dp(8), dp(8), Gravity.TOP or Gravity.END).apply {
                    topMargin = dp(8)
                    marginEnd = dp(8)
                }
            )
        }

        if (isSpecial || entry.isRunning) {
            val mainPillColor = when {
                anyOpen -> curAccentColor
                isSec -> Color.parseColor("#F59E0B")
                isVr -> Color.parseColor("#38BDF8")
                else -> Color.parseColor("#E6ECF5")
            }
            if (isMulti) {
                val pillRow = LinearLayout(context).apply {
                    orientation = LinearLayout.HORIZONTAL
                    gravity = Gravity.CENTER
                    layoutParams = LayoutParams(
                        LayoutParams.WRAP_CONTENT,
                        LayoutParams.WRAP_CONTENT,
                        Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL
                    ).apply {
                        bottomMargin = dp(5)
                    }
                }
                pillRow.addView(
                    View(context).apply {
                        background = GradientDrawable().apply {
                            shape = GradientDrawable.RECTANGLE
                            cornerRadius = dp(2).toFloat()
                            setColor(mainPillColor)
                        }
                    },
                    LinearLayout.LayoutParams(dp(16), dp(3))
                )
                pillRow.addView(
                    View(context).apply {
                        background = GradientDrawable().apply {
                            shape = GradientDrawable.RECTANGLE
                            cornerRadius = dp(2).toFloat()
                            setColor(Color.parseColor("#94A3B8"))
                        }
                    },
                    LinearLayout.LayoutParams(dp(6), dp(3)).apply {
                        marginStart = dp(3)
                    }
                )
                tile.addView(pillRow)
            } else {
                tile.addView(
                    View(context).apply {
                        background = GradientDrawable().apply {
                            shape = GradientDrawable.RECTANGLE
                            cornerRadius = dp(2).toFloat()
                            setColor(mainPillColor)
                        }
                    },
                    LayoutParams(
                        dp(if (anyOpen) 20 else if (isSpecial) 16 else 14),
                        dp(3),
                        Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL
                    ).apply {
                        bottomMargin = dp(5)
                    }
                )
            }
        }

        val plateBgRef = tile.tag as? GradientDrawable
        tile.setOnHoverListener { _, ev ->
            when (ev.actionMasked) {
                MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_MOVE -> {
                    lastPointerHoveredTileRef = WeakReference(tile)
                    lastPointerHoveredEntry = entry
                    bg.setStroke(max(dp(2), openStrokePx), hoverStroke)
                    bg.setColor(hoverFill)
                    plateBgRef?.setColor(hoverFill)
                    if (contextMenuCard.visibility != View.VISIBLE) {
                        showHoverPreviewForGroup(tile, entry, getCachedIconForGroup(curHostKey, entry))
                    } else if (activeMenuGroupKey == entry.groupKey) {
                        isHoveringMenuTile = true
                        cancelScheduledContextMenuHide()
                    }
                }
                MotionEvent.ACTION_HOVER_EXIT -> {
                    if (lastPointerHoveredEntry?.groupKey == entry.groupKey) {
                        lastPointerHoveredTileRef = null
                        lastPointerHoveredEntry = null
                    }
                    bg.setStroke(strokePx, idleStroke)
                    bg.setColor(baseFill)
                    plateBgRef?.setColor(baseFill)
                    isHoveringActiveTile = false
                    if (!isHoveringPreviewCard && !isPreviewPinnedByTap) {
                        mainHandler.removeCallbacks(hideTooltipRunnable)
                        mainHandler.postDelayed(hideTooltipRunnable, HOVER_EXIT_GRACE_MS)
                    }
                    if (activeMenuGroupKey == entry.groupKey) {
                        isHoveringMenuTile = false
                        if (!isHoveringMenuCard) {
                            scheduleContextMenuHide(HOVER_EXIT_GRACE_MS)
                        }
                    }
                }
            }
            false
        }
        tile.setOnClickListener {
            hideContextMenuImmediate()
            when {
                isSec -> {
                    hideHoverPreviewImmediate()
                    onSecureDesktopTap?.invoke()
                }
                isVr -> {
                    hideHoverPreviewImmediate()
                    onVrSpaceTap?.invoke()
                }
                entry.windows.isEmpty() -> {
                    hideHoverPreviewImmediate()
                    entry.taskbarItem?.let { onPinnedTaskbarAppTap?.invoke(it) }
                }
                entry.windows.size == 1 -> {
                    hideHoverPreviewImmediate()
                    onWindowTap?.invoke(entry.windows[0])
                }
                else -> {
                    if (isPreviewPinnedByTap && hoveredGroupKey == entry.groupKey) {
                        hideHoverPreviewImmediate()
                    } else {
                        showHoverPreviewForGroup(
                            tile,
                            entry,
                            getCachedIconForGroup(curHostKey, entry),
                            pinOpenByTap = true,
                        )
                    }
                }
            }
        }
        tile.setOnLongClickListener {
            if (isSpecial) return@setOnLongClickListener true
            showContextMenuForGroup(tile, entry, getCachedIconForGroup(curHostKey, entry))
            true
        }
        tile.setOnTouchListener { _, ev ->
            if (ev.actionMasked == MotionEvent.ACTION_DOWN &&
                (ev.buttonState and MotionEvent.BUTTON_SECONDARY) != 0
            ) {
                if (!isSpecial) {
                    showContextMenuForGroup(tile, entry, getCachedIconForGroup(curHostKey, entry))
                }
                return@setOnTouchListener true
            }
            false
        }
        return tile
    }

    private fun deriveMonogramFromLabel(rawBase: String): String {
        val raw = rawBase.dropWhile { !it.isLetterOrDigit() }
        if (raw.isEmpty()) return "?"
        val first = raw[0]
        if (first.code > 0x7F) {
            return first.toString()
        }
        for (i in 1 until raw.length) {
            val prev = raw[i - 1]
            val cur = raw[i]
            if ((prev == '-' || prev == '_' || prev == ' ') && cur.isLetterOrDigit()) {
                return "${first.uppercaseChar()}${cur.uppercaseChar()}"
            }
            if (prev.isLowerCase() && cur.isUpperCase()) {
                return "${first.uppercaseChar()}${cur.uppercaseChar()}"
            }
        }
        return if (raw.length >= 2 && raw[1].isLetterOrDigit()) {
            "${first.uppercaseChar()}${raw[1].lowercaseChar()}"
        } else {
            first.uppercaseChar().toString()
        }
    }

    private fun fallbackFillColorForKey(keyRaw: String): Int {
        val key = keyRaw.lowercase(Locale.ROOT)
        val h = key.hashCode() and Int.MAX_VALUE
        return FALLBACK_TILE_PALETTE[h % FALLBACK_TILE_PALETTE.size]
    }

    private fun dp(v: Int): Int = (v * resources.displayMetrics.density + 0.5f).toInt()
}
