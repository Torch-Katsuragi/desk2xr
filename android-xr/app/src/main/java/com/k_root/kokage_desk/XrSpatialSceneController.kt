package com.k_root.kokage_desk

import android.app.Activity
import android.content.Intent
import android.graphics.Rect
import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.util.Log
import java.lang.ref.WeakReference
import java.lang.reflect.Method
import java.lang.reflect.Proxy
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executor
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt

object XrSpatialSceneController {

    private const val TAG = "KokageDesk"
    private const val PASSTHROUGH_MODE_MAX = 1
    private const val ALLOW_MOVE = 1
    private const val ALLOW_RESIZE = 2
    private const val FLAG_ALLOW_SYSTEM_MOVEMENT = 2
    private const val FLAG_POSE_RELATIVE_TO_PARENT = 4
    private const val REFORM_TYPE_MOVE = 1
    private const val REFORM_TYPE_RESIZE = 2
    private const val REFORM_STATE_END = 3
    private const val CAP_SPATIAL_UI = 0
    private const val CAP_SPATIAL_3D = 1
    private const val CAP_ACTIVITY_EMBEDDING = 5

    private data class PanelRecord(
        val uriStr: String,
        val srcType: String,
        val srcId: String,
        val srcW: Int,
        val srcH: Int,
        val panel: Any,
        val node: Any,
        val reformOptions: Any,
        var panelWidthM: Float,
        var panelHeightM: Float,
        var baseWidthM: Float,
        var baseHeightM: Float,
        var posX: Float,
        var posY: Float,
        var posZ: Float,
        var quatX: Float,
        var quatY: Float,
        var quatZ: Float,
        var quatW: Float,
        var lastMovedAtMs: Long = 0L,
    )

    private data class PoseSpec(
        val posX: Float,
        val posY: Float,
        val posZ: Float,
        val quatX: Float,
        val quatY: Float,
        val quatZ: Float,
        val quatW: Float,
        val widthM: Float,
        val heightM: Float,
        val anchorId: String?,
    )

    private class ReflectionApi {
        val extObj: Any
        val pkgPrefix: String
        val consumerClass: Class<*>

        val mGetConfig: Method
        val mDefaultPpm: Method
        val mCreateNode: Method
        val mCreateNodeTx: Method
        val mAttachSpatialScene: Method
        val mDetachSpatialScene: Method
        val mRequestFullSpace: Method
        val mSetSpatialStateCb: Method
        val mClearSpatialStateCb: Method
        val mGetSpatialState: Method
        val mSetMainWindowSize: Method
        val mCreateActivityPanel: Method
        val mCreateReformOptions: Method

        val mTxSetParent: Method
        val mTxSetPosition: Method
        val mTxSetOrientation: Method
        val mTxSetScale: Method
        val mTxSetPassthroughState: Method
        val mTxEnableReform: Method
        val mTxSetCornerRadius: Method
        val mTxApply: Method
        val mTxClose: Method

        val cVec3: Class<*>
        val fVec3X: java.lang.reflect.Field
        val fVec3Y: java.lang.reflect.Field
        val fVec3Z: java.lang.reflect.Field

        val fQuatX: java.lang.reflect.Field
        val fQuatY: java.lang.reflect.Field
        val fQuatZ: java.lang.reflect.Field
        val fQuatW: java.lang.reflect.Field

        val mRefSetEnabled: Method
        val mRefSetFlags: Method
        val mRefSetCurrentSize: Method
        val mRefSetMinSize: Method
        val mRefSetMaxSize: Method
        val mRefSetFixedAspect: Method

        val mEvGetType: Method
        val mEvGetState: Method
        val mEvGetPos: Method
        val mEvGetOri: Method
        val mEvGetSize: Method

        val cLaunchParams: Class<*>
        val mPanelGetNode: Method
        val mPanelLaunch: Method
        val mPanelSetBounds: Method
        val mPanelDelete: Method

        val mStateGetCaps: Method
        val mCapsGet: Method

        init {
            val extClass = try {
                Class.forName("com.android.extensions.xr.XrExtensions")
            } catch (_: Throwable) {
                Class.forName("android.extensions.xr.XrExtensions")
            }
            pkgPrefix = if (extClass.name.startsWith("com.")) "com.android.extensions.xr" else "android.extensions.xr"
            extObj = extClass.getDeclaredConstructor().newInstance()
            consumerClass = Class.forName("$pkgPrefix.function.Consumer")

            mGetConfig = extClass.getMethod("getConfig")
            val cfgClass = Class.forName("$pkgPrefix.Config")
            mDefaultPpm = try {
                cfgClass.getMethod("defaultPixelsPerMeter", Float::class.javaPrimitiveType)
            } catch (_: NoSuchMethodException) {
                cfgClass.getMethod("defaultPixelsPerMeter")
            }

            val nodeClass = Class.forName("$pkgPrefix.node.Node")
            val txClass = Class.forName("$pkgPrefix.node.NodeTransaction")
            val paramsClass = Class.forName("$pkgPrefix.space.ActivityPanelLaunchParameters")
            val panelClass = Class.forName("$pkgPrefix.space.ActivityPanel")
            val refOptsClass = Class.forName("$pkgPrefix.node.ReformOptions")
            val refEvClass = Class.forName("$pkgPrefix.node.ReformEvent")
            val stateClass = Class.forName("$pkgPrefix.space.SpatialState")
            val capsClass = Class.forName("$pkgPrefix.space.SpatialCapabilities")

            mCreateNode = extClass.getMethod("createNode")
            mCreateNodeTx = extClass.getMethod("createNodeTransaction")
            mAttachSpatialScene = extClass.getMethod(
                "attachSpatialScene",
                Activity::class.java,
                nodeClass,
                nodeClass,
                Executor::class.java,
                consumerClass
            )
            mDetachSpatialScene = extClass.getMethod(
                "detachSpatialScene",
                Activity::class.java,
                Executor::class.java,
                consumerClass
            )
            mRequestFullSpace = extClass.getMethod(
                "requestFullSpaceMode",
                Activity::class.java,
                Boolean::class.javaPrimitiveType,
                Executor::class.java,
                consumerClass
            )
            mSetSpatialStateCb = extClass.getMethod(
                "setSpatialStateCallback",
                Activity::class.java,
                Executor::class.java,
                consumerClass
            )
            mClearSpatialStateCb = extClass.getMethod("clearSpatialStateCallback", Activity::class.java)
            mGetSpatialState = extClass.getMethod("getSpatialState", Activity::class.java)
            mSetMainWindowSize = extClass.getMethod(
                "setMainWindowSize",
                Activity::class.java,
                Int::class.javaPrimitiveType,
                Int::class.javaPrimitiveType,
                Executor::class.java,
                consumerClass
            )
            mCreateActivityPanel = extClass.getMethod("createActivityPanel", Activity::class.java, paramsClass)
            mCreateReformOptions = extClass.getMethod("createReformOptions", Executor::class.java, consumerClass)

            mTxSetParent = txClass.getMethod("setParent", nodeClass, nodeClass)
            mTxSetPosition = txClass.getMethod(
                "setPosition",
                nodeClass,
                Float::class.javaPrimitiveType,
                Float::class.javaPrimitiveType,
                Float::class.javaPrimitiveType
            )
            mTxSetOrientation = txClass.getMethod(
                "setOrientation",
                nodeClass,
                Float::class.javaPrimitiveType,
                Float::class.javaPrimitiveType,
                Float::class.javaPrimitiveType,
                Float::class.javaPrimitiveType
            )
            mTxSetScale = txClass.getMethod(
                "setScale",
                nodeClass,
                Float::class.javaPrimitiveType,
                Float::class.javaPrimitiveType,
                Float::class.javaPrimitiveType
            )
            mTxSetPassthroughState = txClass.getMethod(
                "setPassthroughState",
                nodeClass,
                Float::class.javaPrimitiveType,
                Int::class.javaPrimitiveType
            )
            mTxEnableReform = txClass.getMethod("enableReform", nodeClass, refOptsClass)
            mTxSetCornerRadius = txClass.getMethod("setCornerRadius", nodeClass, Float::class.javaPrimitiveType)
            mTxApply = txClass.getMethod("apply")
            mTxClose = txClass.getMethod("close")

            cVec3 = Class.forName("$pkgPrefix.node.Vec3")
            fVec3X = cVec3.getField("x")
            fVec3Y = cVec3.getField("y")
            fVec3Z = cVec3.getField("z")

            val cQuat = Class.forName("$pkgPrefix.node.Quatf")
            fQuatX = cQuat.getField("x")
            fQuatY = cQuat.getField("y")
            fQuatZ = cQuat.getField("z")
            fQuatW = cQuat.getField("w")

            mRefSetEnabled = refOptsClass.getMethod("setEnabledReform", Int::class.javaPrimitiveType)
            mRefSetFlags = refOptsClass.getMethod("setFlags", Int::class.javaPrimitiveType)
            mRefSetCurrentSize = refOptsClass.getMethod("setCurrentSize", cVec3)
            mRefSetMinSize = refOptsClass.getMethod("setMinimumSize", cVec3)
            mRefSetMaxSize = refOptsClass.getMethod("setMaximumSize", cVec3)
            mRefSetFixedAspect = refOptsClass.getMethod("setFixedAspectRatio", Float::class.javaPrimitiveType)

            mEvGetType = refEvClass.getMethod("getType")
            mEvGetState = refEvClass.getMethod("getState")
            mEvGetPos = refEvClass.getMethod("getProposedPosition")
            mEvGetOri = refEvClass.getMethod("getProposedOrientation")
            mEvGetSize = refEvClass.getMethod("getProposedSize")

            cLaunchParams = paramsClass
            mPanelGetNode = panelClass.getMethod("getNode")
            mPanelLaunch = panelClass.getMethod("launchActivity", Intent::class.java, android.os.Bundle::class.java)
            mPanelSetBounds = panelClass.getMethod("setWindowBounds", Rect::class.java)
            mPanelDelete = panelClass.getMethod("delete")

            mStateGetCaps = stateClass.getMethod("getSpatialCapabilities")
            mCapsGet = capsClass.getMethod("get", Int::class.javaPrimitiveType)
        }

        fun makeConsumer(onAccept: (Any?) -> Unit): Any {
            return Proxy.newProxyInstance(
                consumerClass.classLoader,
                arrayOf(consumerClass)
            ) { proxy, method, args ->
                when (method.name) {
                    "accept" -> {
                        onAccept(args?.firstOrNull())
                        null
                    }
                    "equals" -> proxy === args?.getOrNull(0)
                    "hashCode" -> System.identityHashCode(proxy)
                    "toString" -> "XrConsumerProxy"
                    else -> null
                }
            }
        }

        fun newVec3(x: Float, y: Float, z: Float): Any {
            return cVec3.getConstructor(
                Float::class.javaPrimitiveType,
                Float::class.javaPrimitiveType,
                Float::class.javaPrimitiveType
            ).newInstance(x, y, z)
        }
    }

    private val mainHandler = Handler(Looper.getMainLooper())
    private val api: ReflectionApi? by lazy {
        try {
            ReflectionApi().also {
                Log.i(TAG, "XrSpatialSceneController initialized (${it.pkgPrefix})")
            }
        } catch (t: Throwable) {
            Log.w(TAG, "XR Extensions unavailable, falling back to 2D tasks: ${t.message}")
            null
        }
    }

    private var hostRef: WeakReference<LauncherActivity>? = null
    @Volatile
    private var spatialModeActive = false
    @Volatile
    private var sceneAttached = false
    private var sceneNode: Any? = null
    private var windowLeashNode: Any? = null
    private var passthroughNode: Any? = null
    private var launcherReformOpts: Any? = null
    private val panels = ConcurrentHashMap<String, PanelRecord>()
    private val pendingActions = ArrayList<() -> Unit>()

    fun isAvailable(): Boolean = api != null

    fun isSpatialModeActive(): Boolean = api != null && spatialModeActive

    fun hasPanel(uriStr: String): Boolean = panels.containsKey(uriStr)

    fun defaultPixelsPerMeter(): Float = 1331.25f

    fun enableSpatialMode(activity: LauncherActivity, onReady: (() -> Unit)? = null) {
        if (api == null) return
        spatialModeActive = true
        if (onReady != null) {
            if (sceneAttached) {
                mainHandler.post(onReady)
            } else {
                synchronized(pendingActions) {
                    pendingActions.add(onReady)
                }
            }
        }
        attachToLauncher(activity)
    }

    fun disableSpatialMode(activity: LauncherActivity) {
        val a = api ?: return
        spatialModeActive = false
        synchronized(pendingActions) {
            pendingActions.clear()
        }
        detachFromLauncher(activity)
        try {
            a.mRequestFullSpace.invoke(a.extObj, activity, false, activity.mainExecutor, a.makeConsumer { res ->
                Log.i(TAG, "requestFullSpaceMode(false) -> $res")
            })
        } catch (t: Throwable) {
            Log.w(TAG, "requestFullSpaceMode(false) failed: ${t.message}")
        }
    }

    fun attachToLauncher(activity: LauncherActivity) {
        val a = api ?: return
        hostRef = WeakReference(activity)
        try {
            val stateCb = a.makeConsumer { stateObj ->
                handleSpatialState(activity, stateObj)
            }
            a.mSetSpatialStateCb.invoke(a.extObj, activity, activity.mainExecutor, stateCb)

            val fsmCb = a.makeConsumer { res ->
                Log.i(TAG, "requestFullSpaceMode(true) -> $res")
            }
            a.mRequestFullSpace.invoke(a.extObj, activity, true, activity.mainExecutor, fsmCb)

            val curState = a.mGetSpatialState.invoke(a.extObj, activity)
            if (curState != null) {
                handleSpatialState(activity, curState)
            }
        } catch (t: Throwable) {
            Log.e(TAG, "attachToLauncher failed: ${t.message}", t)
        }
    }

    fun detachFromLauncher(activity: LauncherActivity) {
        val a = api ?: return
        if (hostRef?.get() !== activity) return
        closeAllPanels()
        try {
            a.mClearSpatialStateCb.invoke(a.extObj, activity)
        } catch (_: Throwable) {}
        try {
            if (sceneAttached) {
                a.mDetachSpatialScene.invoke(a.extObj, activity, activity.mainExecutor, a.makeConsumer {})
            }
        } catch (_: Throwable) {}
        sceneAttached = false
        sceneNode = null
        windowLeashNode = null
        passthroughNode = null
        launcherReformOpts = null
        hostRef = null
    }

    private fun handleSpatialState(activity: LauncherActivity, stateObj: Any?) {
        val a = api ?: return
        if (stateObj == null) return
        try {
            val caps = a.mStateGetCaps.invoke(stateObj) ?: return
            val hasUi = (a.mCapsGet.invoke(caps, CAP_SPATIAL_UI) as? Boolean) == true
            val hasEmbed = (a.mCapsGet.invoke(caps, CAP_ACTIVITY_EMBEDDING) as? Boolean) == true
            if (spatialModeActive && (hasUi || hasEmbed) && !sceneAttached) {
                attachSceneNow(activity)
            }
        } catch (t: Throwable) {
            Log.w(TAG, "handleSpatialState error: ${t.message}")
        }
    }

    private fun attachSceneNow(activity: LauncherActivity) {
        val a = api ?: return
        if (sceneAttached) return
        try {
            val sNode = a.mCreateNode.invoke(a.extObj)
            val leash = a.mCreateNode.invoke(a.extObj)
            val ptNode = a.mCreateNode.invoke(a.extObj)
            sceneNode = sNode
            windowLeashNode = leash
            passthroughNode = ptNode

            val attachCb = a.makeConsumer { res ->
                Log.i(TAG, "attachSpatialScene -> $res")
            }
            a.mAttachSpatialScene.invoke(a.extObj, activity, sNode, leash, activity.mainExecutor, attachCb)

            val winW = 1160
            val winH = 720
            a.mSetMainWindowSize.invoke(a.extObj, activity, winW, winH, activity.mainExecutor, a.makeConsumer {})

            val ppm = defaultPixelsPerMeter()
            val refCb = a.makeConsumer { ev ->
                if (ev == null) return@makeConsumer
                try {
                    val evState = a.mEvGetState.invoke(ev) as Int
                    val evType = a.mEvGetType.invoke(ev) as Int
                    if (evType == REFORM_TYPE_MOVE) {
                        val p = a.mEvGetPos.invoke(ev)
                        val o = a.mEvGetOri.invoke(ev)
                        val tx = a.mCreateNodeTx.invoke(a.extObj)
                        a.mTxSetPosition.invoke(
                            tx, leash,
                            a.fVec3X.getFloat(p), a.fVec3Y.getFloat(p), a.fVec3Z.getFloat(p)
                        )
                        a.mTxSetOrientation.invoke(
                            tx, leash,
                            a.fQuatX.getFloat(o), a.fQuatY.getFloat(o), a.fQuatZ.getFloat(o), a.fQuatW.getFloat(o)
                        )
                        a.mTxApply.invoke(tx)
                        a.mTxClose.invoke(tx)
                    } else if (evType == REFORM_TYPE_RESIZE) {
                        val sz = a.mEvGetSize.invoke(ev)
                        val nw = a.fVec3X.getFloat(sz).coerceIn(0.45f, 2.20f)
                        val nh = a.fVec3Y.getFloat(sz).coerceIn(0.30f, 1.40f)
                        val opts = launcherReformOpts
                        if (opts != null) {
                            a.mRefSetCurrentSize.invoke(opts, a.newVec3(nw, nh, 0.01f))
                            val tx = a.mCreateNodeTx.invoke(a.extObj)
                            a.mTxEnableReform.invoke(tx, leash, opts)
                            a.mTxApply.invoke(tx)
                            a.mTxClose.invoke(tx)
                        }
                        if (evState == REFORM_STATE_END) {
                            val pxW = (nw * ppm).roundToInt().coerceIn(640, 2600)
                            val pxH = (nh * ppm).roundToInt().coerceIn(400, 1800)
                            a.mSetMainWindowSize.invoke(a.extObj, activity, pxW, pxH, activity.mainExecutor, a.makeConsumer {})
                        }
                    }
                } catch (_: Throwable) {}
            }
            val refOpts = a.mCreateReformOptions.invoke(a.extObj, activity.mainExecutor, refCb)!!
            a.mRefSetEnabled.invoke(refOpts, ALLOW_MOVE or ALLOW_RESIZE)
            a.mRefSetFlags.invoke(refOpts, FLAG_POSE_RELATIVE_TO_PARENT)
            a.mRefSetCurrentSize.invoke(refOpts, a.newVec3(winW / ppm, winH / ppm, 0.01f))
            launcherReformOpts = refOpts

            val tx = a.mCreateNodeTx.invoke(a.extObj)
            a.mTxSetParent.invoke(tx, ptNode, sNode)
            a.mTxSetParent.invoke(tx, leash, sNode)
            a.mTxSetPassthroughState.invoke(tx, ptNode, 1.0f, PASSTHROUGH_MODE_MAX)
            a.mTxSetPassthroughState.invoke(tx, sNode, 1.0f, PASSTHROUGH_MODE_MAX)
            a.mTxSetPosition.invoke(tx, leash, 0.0f, -0.62f, -1.20f)
            a.mTxSetOrientation.invoke(tx, leash, -0.1564f, 0.0f, 0.0f, 0.9877f)
            a.mTxSetCornerRadius.invoke(tx, leash, 0.024f)
            a.mTxEnableReform.invoke(tx, leash, refOpts)
            a.mTxApply.invoke(tx)
            a.mTxClose.invoke(tx)

            sceneAttached = true
            val queued = synchronized(pendingActions) {
                val copy = pendingActions.toList()
                pendingActions.clear()
                copy
            }
            for (fn in queued) {
                mainHandler.post(fn)
            }
        } catch (t: Throwable) {
            Log.e(TAG, "attachSceneNow failed: ${t.message}", t)
        }
    }

    fun openStreamPanel(
        activity: LauncherActivity,
        uri: Uri,
        configureIntent: (Intent) -> Unit,
        srcType: String,
        srcId: String,
        srcW: Int,
        srcH: Int,
        targetMon: MonitorItem?,
        allMonitors: List<MonitorItem>,
    ): Boolean {
        val a = api ?: return false
        val uriStr = uri.toString()
        if (panels.containsKey(uriStr)) return true

        if (!sceneAttached) {
            synchronized(pendingActions) {
                pendingActions.add {
                    openStreamPanel(activity, uri, configureIntent, srcType, srcId, srcW, srcH, targetMon, allMonitors)
                }
            }
            attachToLauncher(activity)
            return true
        }

        val sNode = sceneNode ?: return false
        val ppm = defaultPixelsPerMeter()
        val pose = computeMonitorPose(targetMon, srcW, srcH, allMonitors, ppm)
        val boundPxW = (pose.widthM * ppm).roundToInt().coerceIn(640, 3408)
        val boundPxH = (pose.heightM * ppm).roundToInt().coerceIn(360, 2396)

        try {
            val launchParams = a.cLaunchParams.getConstructor(Rect::class.java)
                .newInstance(Rect(0, 0, boundPxW, boundPxH))
            val panel = a.mCreateActivityPanel.invoke(a.extObj, activity, launchParams) ?: return false
            val panelNode = a.mPanelGetNode.invoke(panel) ?: return false

            val rec = PanelRecord(
                uriStr = uriStr,
                srcType = srcType,
                srcId = srcId,
                srcW = srcW.coerceAtLeast(1),
                srcH = srcH.coerceAtLeast(1),
                panel = panel,
                node = panelNode,
                reformOptions = Any(),
                panelWidthM = pose.widthM,
                panelHeightM = pose.heightM,
                baseWidthM = pose.widthM,
                baseHeightM = pose.heightM,
                posX = pose.posX,
                posY = pose.posY,
                posZ = pose.posZ,
                quatX = pose.quatX,
                quatY = pose.quatY,
                quatZ = pose.quatZ,
                quatW = pose.quatW,
            )

            val aspect = rec.srcW.toFloat() / rec.srcH.toFloat()
            val refCb = a.makeConsumer { ev ->
                if (ev == null) return@makeConsumer
                handlePanelReformEvent(rec, ev, ppm)
            }
            val refOpts = a.mCreateReformOptions.invoke(a.extObj, activity.mainExecutor, refCb)!!
            a.mRefSetEnabled.invoke(refOpts, ALLOW_MOVE or ALLOW_RESIZE)
            a.mRefSetFlags.invoke(refOpts, FLAG_POSE_RELATIVE_TO_PARENT)
            a.mRefSetFixedAspect.invoke(refOpts, aspect)
            a.mRefSetCurrentSize.invoke(refOpts, a.newVec3(pose.widthM, pose.heightM, 0.01f))
            a.mRefSetMinSize.invoke(refOpts, a.newVec3(0.40f, 0.24f, 0.01f))
            a.mRefSetMaxSize.invoke(refOpts, a.newVec3(3.40f, 2.20f, 0.01f))

            val finalRec = rec.copy(reformOptions = refOpts)
            panels[uriStr] = finalRec

            val tx = a.mCreateNodeTx.invoke(a.extObj)
            a.mTxSetParent.invoke(tx, panelNode, sNode)
            a.mTxSetPosition.invoke(tx, panelNode, pose.posX, pose.posY, pose.posZ)
            a.mTxSetOrientation.invoke(tx, panelNode, pose.quatX, pose.quatY, pose.quatZ, pose.quatW)
            a.mTxSetCornerRadius.invoke(tx, panelNode, 0.018f)
            a.mTxEnableReform.invoke(tx, panelNode, refOpts)
            a.mTxApply.invoke(tx)
            a.mTxClose.invoke(tx)

            Log.i(
                TAG,
                String.format(
                    "[SpatialLayout] Placed %s at pos=(%.2f, %.2f, %.2f) size=(%.2fm x %.2fm) anchor=%s",
                    srcId, pose.posX, pose.posY, pose.posZ, pose.widthM, pose.heightM,
                    pose.anchorId ?: "PRIMARY_CENTER"
                )
            )

            val intent = Intent(activity, SpatialStreamActivity::class.java).apply {
                data = uri
                configureIntent(this)
                flags = flags and Intent.FLAG_ACTIVITY_NEW_TASK.inv()
                putExtra("embedded_panel", true)
            }
            a.mPanelLaunch.invoke(panel, intent, null)
            StreamWindowRegistry.triggerChanged()
            return true
        } catch (t: Throwable) {
            panels.remove(uriStr)
            Log.e(TAG, "openStreamPanel($srcId) failed: ${t.message}", t)
            return false
        }
    }

    private fun handlePanelReformEvent(rec: PanelRecord, ev: Any, ppm: Float) {
        val a = api ?: return
        val live = panels[rec.uriStr] ?: return
        try {
            val evType = a.mEvGetType.invoke(ev) as Int
            val evState = a.mEvGetState.invoke(ev) as Int
            if (evType == REFORM_TYPE_MOVE) {
                val p = a.mEvGetPos.invoke(ev)
                val o = a.mEvGetOri.invoke(ev)
                live.posX = a.fVec3X.getFloat(p)
                live.posY = a.fVec3Y.getFloat(p)
                live.posZ = a.fVec3Z.getFloat(p)
                live.quatX = a.fQuatX.getFloat(o)
                live.quatY = a.fQuatY.getFloat(o)
                live.quatZ = a.fQuatZ.getFloat(o)
                live.quatW = a.fQuatW.getFloat(o)
                live.lastMovedAtMs = System.currentTimeMillis()
                val tx = a.mCreateNodeTx.invoke(a.extObj)
                a.mTxSetPosition.invoke(tx, live.node, live.posX, live.posY, live.posZ)
                a.mTxSetOrientation.invoke(tx, live.node, live.quatX, live.quatY, live.quatZ, live.quatW)
                a.mTxApply.invoke(tx)
                a.mTxClose.invoke(tx)
            } else if (evType == REFORM_TYPE_RESIZE) {
                val sz = a.mEvGetSize.invoke(ev)
                val aspect = live.srcW.toFloat() / live.srcH.toFloat()
                val newW = a.fVec3X.getFloat(sz).coerceIn(0.40f, 3.40f)
                val newH = (newW / aspect).coerceIn(0.24f, 2.20f)
                live.panelWidthM = newW
                live.panelHeightM = newH
                a.mRefSetCurrentSize.invoke(live.reformOptions, a.newVec3(newW, newH, 0.01f))
                val tx = a.mCreateNodeTx.invoke(a.extObj)
                if (evState == REFORM_STATE_END) {
                    live.baseWidthM = newW
                    live.baseHeightM = newH
                    a.mTxSetScale.invoke(tx, live.node, 1.0f, 1.0f, 1.0f)
                } else {
                    val sx = (newW / live.baseWidthM.coerceAtLeast(0.1f)).coerceIn(0.25f, 4.0f)
                    val sy = (newH / live.baseHeightM.coerceAtLeast(0.1f)).coerceIn(0.25f, 4.0f)
                    a.mTxSetScale.invoke(tx, live.node, sx, sy, 1.0f)
                }
                a.mTxEnableReform.invoke(tx, live.node, live.reformOptions)
                a.mTxApply.invoke(tx)
                a.mTxClose.invoke(tx)
                if (evState == REFORM_STATE_END) {
                    val pxW = (newW * ppm).roundToInt().coerceIn(640, 3408)
                    val pxH = (newH * ppm).roundToInt().coerceIn(360, 2396)
                    a.mPanelSetBounds.invoke(live.panel, Rect(0, 0, pxW, pxH))
                }
            }
        } catch (t: Throwable) {
            Log.w(TAG, "handlePanelReformEvent error: ${t.message}")
        }
    }

    fun resizePanelToPixels(uriStr: String, rawW: Int, rawH: Int) {
        val a = api ?: return
        val rec = panels[uriStr] ?: return
        val ppm = defaultPixelsPerMeter()
        val pxW = rawW.coerceIn(640, 3408)
        val pxH = rawH.coerceIn(360, 2396)
        rec.panelWidthM = (pxW / ppm).coerceIn(0.40f, 3.40f)
        rec.panelHeightM = (pxH / ppm).coerceIn(0.24f, 2.20f)
        rec.baseWidthM = rec.panelWidthM
        rec.baseHeightM = rec.panelHeightM
        try {
            a.mRefSetCurrentSize.invoke(rec.reformOptions, a.newVec3(rec.panelWidthM, rec.panelHeightM, 0.01f))
            val tx = a.mCreateNodeTx.invoke(a.extObj)
            a.mTxSetScale.invoke(tx, rec.node, 1.0f, 1.0f, 1.0f)
            a.mTxEnableReform.invoke(tx, rec.node, rec.reformOptions)
            a.mTxApply.invoke(tx)
            a.mTxClose.invoke(tx)
            a.mPanelSetBounds.invoke(rec.panel, Rect(0, 0, pxW, pxH))
        } catch (_: Throwable) {}
    }

    fun realignOpenMonitors(allMonitors: List<MonitorItem>) {
        val a = api ?: return
        if (allMonitors.isEmpty()) return
        val openPairs = panels.values
            .filter { it.srcType == "monitor" }
            .mapNotNull { rec -> allMonitors.firstOrNull { it.id == rec.srcId }?.let { rec to it } }
        if (openPairs.size <= 1) return

        val rootPair = openPairs.maxWithOrNull(
            compareBy<Pair<PanelRecord, MonitorItem>> { it.first.lastMovedAtMs }
                .thenBy { if (it.second.isPrimary) 1 else 0 }
        ) ?: return

        val ppm = defaultPixelsPerMeter()
        val aligned = mutableListOf(rootPair)
        val remaining = openPairs.filter { it.first.uriStr != rootPair.first.uriStr }.toMutableList()

        while (remaining.isNotEmpty()) {
            var bestIdx = 0
            var bestAnchor = aligned[0]
            var bestScore = Float.MAX_VALUE
            for (i in remaining.indices) {
                val candMon = remaining[i].second
                for (anch in aligned) {
                    val s = rectDistanceScore(candMon, anch.second)
                    if (s < bestScore) {
                        bestScore = s
                        bestIdx = i
                        bestAnchor = anch
                    }
                }
            }
            val (rec, mon) = remaining.removeAt(bestIdx)
            val pose = computeRelativePose(mon, bestAnchor.first, bestAnchor.second)
            rec.posX = pose.posX
            rec.posY = pose.posY
            rec.posZ = pose.posZ
            rec.quatX = pose.quatX
            rec.quatY = pose.quatY
            rec.quatZ = pose.quatZ
            rec.quatW = pose.quatW
            rec.panelWidthM = pose.widthM
            rec.panelHeightM = pose.heightM
            rec.baseWidthM = pose.widthM
            rec.baseHeightM = pose.heightM
            try {
                a.mRefSetCurrentSize.invoke(rec.reformOptions, a.newVec3(pose.widthM, pose.heightM, 0.01f))
                val tx = a.mCreateNodeTx.invoke(a.extObj)
                a.mTxSetPosition.invoke(tx, rec.node, pose.posX, pose.posY, pose.posZ)
                a.mTxSetOrientation.invoke(tx, rec.node, pose.quatX, pose.quatY, pose.quatZ, pose.quatW)
                a.mTxSetScale.invoke(tx, rec.node, 1.0f, 1.0f, 1.0f)
                a.mTxEnableReform.invoke(tx, rec.node, rec.reformOptions)
                a.mTxApply.invoke(tx)
                a.mTxClose.invoke(tx)
                val pxW = (pose.widthM * ppm).roundToInt().coerceIn(640, 3408)
                val pxH = (pose.heightM * ppm).roundToInt().coerceIn(360, 2396)
                a.mPanelSetBounds.invoke(rec.panel, Rect(0, 0, pxW, pxH))
            } catch (_: Throwable) {}
            aligned.add(rec to mon)
        }
    }

    fun closePanel(uriStr: String): Boolean {
        val a = api ?: return false
        val rec = panels.remove(uriStr) ?: return false
        try {
            a.mPanelDelete.invoke(rec.panel)
        } catch (_: Throwable) {}
        StreamWindowRegistry.triggerChanged()
        return true
    }

    fun closeAllPanels() {
        val a = api ?: return
        val keys = panels.keys.toList()
        for (k in keys) {
            val rec = panels.remove(k) ?: continue
            try {
                a.mPanelDelete.invoke(rec.panel)
            } catch (_: Throwable) {}
        }
        StreamWindowRegistry.triggerChanged()
    }

    private fun computeMonitorPose(
        targetMon: MonitorItem?,
        srcW: Int,
        srcH: Int,
        allMonitors: List<MonitorItem>,
        ppm: Float,
    ): PoseSpec {
        if (targetMon != null) {
            val candidates = panels.values
                .filter { it.srcType == "monitor" && it.srcId != targetMon.id }
                .mapNotNull { rec -> allMonitors.firstOrNull { it.id == rec.srcId }?.let { rec to it } }
            if (candidates.isNotEmpty()) {
                val (anchorRec, anchorMon) = candidates.minBy { (_, mon) -> rectDistanceScore(targetMon, mon) }
                return computeRelativePose(targetMon, anchorRec, anchorMon)
            }
        }
        val offsetIdx = panels.size
        val wM = (srcW.coerceAtLeast(800) / ppm).coerceIn(0.6f, 2.6f)
        val hM = (srcH.coerceAtLeast(480) / ppm).coerceIn(0.36f, 1.8f)
        return PoseSpec(
            posX = if (offsetIdx == 0) 0.0f else (offsetIdx * 0.14f),
            posY = 0.05f,
            posZ = -1.55f + (offsetIdx * 0.03f),
            quatX = 0f,
            quatY = 0f,
            quatZ = 0f,
            quatW = 1f,
            widthM = wM,
            heightM = hM,
            anchorId = null,
        )
    }

    private fun computeRelativePose(
        targetMon: MonitorItem,
        anchorRec: PanelRecord,
        anchorMon: MonitorItem,
    ): PoseSpec {
        val metersPerWinPx = anchorRec.panelWidthM / anchorMon.width.coerceAtLeast(1).toFloat()
        val wM = (targetMon.width * metersPerWinPx).coerceIn(0.45f, 3.2f)
        val hM = (targetMon.height * metersPerWinPx).coerceIn(0.28f, 2.2f)

        val dxPx = (targetMon.x + targetMon.width * 0.5f) - (anchorMon.x + anchorMon.width * 0.5f)
        val dyPx = (targetMon.y + targetMon.height * 0.5f) - (anchorMon.y + anchorMon.height * 0.5f)
        var localDx = dxPx * metersPerWinPx
        var localDy = -dyPx * metersPerWinPx

        val gapM = 0.03f
        val minHalfW = (anchorRec.panelWidthM + wM) * 0.45f
        val minHalfH = (anchorRec.panelHeightM + hM) * 0.45f
        if (localDx >= minHalfW) localDx += gapM else if (localDx <= -minHalfW) localDx -= gapM
        if (localDy >= minHalfH) localDy += gapM else if (localDy <= -minHalfH) localDy -= gapM

        val centerLocal: FloatArray
        val relQuat: FloatArray
        if (abs(localDx) >= minHalfW && abs(localDx) >= abs(localDy)) {
            if (localDx > 0f) {
                val seamX = localDx - wM * 0.5f
                val yaw = Math.toRadians(-10.0)
                centerLocal = floatArrayOf(
                    seamX + (wM * 0.5f * cos(yaw)).toFloat(),
                    localDy,
                    (wM * 0.5f * sin(-yaw)).toFloat()
                )
                relQuat = quatFromAxisAngle(0f, 1f, 0f, yaw.toFloat())
            } else {
                val seamX = localDx + wM * 0.5f
                val yaw = Math.toRadians(10.0)
                centerLocal = floatArrayOf(
                    seamX - (wM * 0.5f * cos(yaw)).toFloat(),
                    localDy,
                    (wM * 0.5f * sin(yaw)).toFloat()
                )
                relQuat = quatFromAxisAngle(0f, 1f, 0f, yaw.toFloat())
            }
        } else if (abs(localDy) >= minHalfH && abs(localDy) > abs(localDx)) {
            if (localDy > 0f) {
                val seamY = localDy - hM * 0.5f
                val pitch = Math.toRadians(6.0)
                centerLocal = floatArrayOf(
                    localDx,
                    seamY + (hM * 0.5f * cos(pitch)).toFloat(),
                    (hM * 0.5f * sin(pitch)).toFloat()
                )
                relQuat = quatFromAxisAngle(1f, 0f, 0f, pitch.toFloat())
            } else {
                val seamY = localDy + hM * 0.5f
                val pitch = Math.toRadians(-6.0)
                centerLocal = floatArrayOf(
                    localDx,
                    seamY - (hM * 0.5f * cos(pitch)).toFloat(),
                    (hM * 0.5f * sin(-pitch)).toFloat()
                )
                relQuat = quatFromAxisAngle(1f, 0f, 0f, pitch.toFloat())
            }
        } else {
            centerLocal = floatArrayOf(localDx, localDy, 0f)
            relQuat = floatArrayOf(0f, 0f, 0f, 1f)
        }

        val anchorQuat = floatArrayOf(anchorRec.quatX, anchorRec.quatY, anchorRec.quatZ, anchorRec.quatW)
        val worldDelta = quatRotate(anchorQuat, centerLocal)
        val targetQuat = quatNormalize(quatMul(anchorQuat, relQuat))

        return PoseSpec(
            posX = anchorRec.posX + worldDelta[0],
            posY = anchorRec.posY + worldDelta[1],
            posZ = anchorRec.posZ + worldDelta[2],
            quatX = targetQuat[0],
            quatY = targetQuat[1],
            quatZ = targetQuat[2],
            quatW = targetQuat[3],
            widthM = wM,
            heightM = hM,
            anchorId = anchorMon.id,
        )
    }

    private fun rectDistanceScore(a: MonitorItem, b: MonitorItem): Float {
        val gapX = maxOf(0, maxOf(a.x - (b.x + b.width), b.x - (a.x + a.width))).toFloat()
        val gapY = maxOf(0, maxOf(a.y - (b.y + b.height), b.y - (a.y + a.height))).toFloat()
        val cDx = ((a.x + a.width * 0.5f) - (b.x + b.width * 0.5f))
        val cDy = ((a.y + a.height * 0.5f) - (b.y + b.height * 0.5f))
        return hypot(gapX, gapY) + 0.001f * hypot(cDx, cDy)
    }

    private fun quatFromAxisAngle(ax: Float, ay: Float, az: Float, rad: Float): FloatArray {
        val half = rad * 0.5f
        val s = sin(half)
        return floatArrayOf(ax * s, ay * s, az * s, cos(half))
    }

    private fun quatMul(a: FloatArray, b: FloatArray): FloatArray {
        val ax = a[0]; val ay = a[1]; val az = a[2]; val aw = a[3]
        val bx = b[0]; val by = b[1]; val bz = b[2]; val bw = b[3]
        return floatArrayOf(
            aw * bx + ax * bw + ay * bz - az * by,
            aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw,
            aw * bw - ax * bx - ay * by - az * bz
        )
    }

    private fun quatNormalize(q: FloatArray): FloatArray {
        val len = sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3])
        if (len < 1e-6f) return floatArrayOf(0f, 0f, 0f, 1f)
        return floatArrayOf(q[0] / len, q[1] / len, q[2] / len, q[3] / len)
    }

    private fun quatRotate(q: FloatArray, v: FloatArray): FloatArray {
        val qx = q[0]; val qy = q[1]; val qz = q[2]; val qw = q[3]
        val vx = v[0]; val vy = v[1]; val vz = v[2]
        val tx = 2f * (qy * vz - qz * vy)
        val ty = 2f * (qz * vx - qx * vz)
        val tz = 2f * (qx * vy - qy * vx)
        return floatArrayOf(
            vx + qw * tx + (qy * tz - qz * ty),
            vy + qw * ty + (qz * tx - qx * tz),
            vz + qw * tz + (qx * ty - qy * tx)
        )
    }
}
