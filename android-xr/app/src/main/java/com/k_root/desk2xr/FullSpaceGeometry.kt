package com.k_root.desk2xr

import android.app.ActivityManager
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Color
import android.media.AudioTrack
import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import android.view.InputDevice
import android.view.MotionEvent
import android.view.PointerIcon
import android.view.View
import android.widget.Toast
import androidx.core.app.ActivityCompat
import androidx.core.content.ContextCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.LifecycleRegistry
import androidx.lifecycle.lifecycleScope
import androidx.xr.arcore.ArDevice
import androidx.xr.runtime.DeviceTrackingMode
import androidx.xr.runtime.Session
import androidx.xr.runtime.SessionCreateSuccess
import androidx.xr.runtime.math.FloatSize2d
import androidx.xr.runtime.math.FloatSize3d
import androidx.xr.runtime.math.IntSize2d
import androidx.xr.runtime.math.Pose
import androidx.xr.runtime.math.Quaternion
import androidx.xr.runtime.math.Ray
import androidx.xr.runtime.math.Vector3
import androidx.xr.scenecore.Entity
import androidx.xr.scenecore.EntityMoveListener
import androidx.xr.scenecore.InputEvent
import androidx.xr.scenecore.InteractableComponent
import androidx.xr.scenecore.MovableComponent
import androidx.xr.scenecore.PanelClippingConfig
import androidx.xr.scenecore.PanelEntity
import androidx.xr.scenecore.PointSourceParams
import androidx.xr.scenecore.ResizableComponent
import androidx.xr.scenecore.ResizeEvent
import androidx.xr.scenecore.Space
import androidx.xr.scenecore.SpatialAudioTrackBuilder
import androidx.xr.scenecore.SpatialCapability
import androidx.xr.scenecore.scene
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import org.json.JSONArray
import org.json.JSONObject
import java.lang.ref.WeakReference
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.CopyOnWriteArraySet
import java.util.function.Consumer
import kotlin.math.abs
import kotlin.math.acos
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt

internal data class OccupiedBox(
        val pose: Pose,
        val halfW: Float,
        val halfH: Float,
    )

internal data class OverlapPanelSnap(
        val key: String,
        val entity: PanelEntity,
        val pose: Pose,
        val scale: Float,
        val halfW: Float,
        val halfH: Float,
        val dist: Float,
        val isGroupMember: Boolean,
    )


internal object FullSpaceGeometry {
    fun computePanelNearestEdgeAngleDeg(
        headPos: Vector3,
        headFwd: Vector3,
        panelPose: Pose,
        widthM: Float,
        heightM: Float,
        scale: Float,
    ): Float {
        val fwd = normalizeVec(headFwd) ?: return 0f
        val hw = widthM * 0.5f * scale
        val hh = heightM * 0.5f * scale
        val invRot = panelPose.rotation.inverse
        val relOrigin = invRot * (headPos - panelPose.translation)
        val relDir = invRot * fwd
        val lx: Float
        val ly: Float
        if (abs(relDir.z) > 1e-4f) {
            val t = -relOrigin.z / relDir.z
            if (t > 0.05f) {
                lx = (relOrigin.x + relDir.x * t).coerceIn(-hw, hw)
                ly = (relOrigin.y + relDir.y * t).coerceIn(-hh, hh)
            } else {
                lx = relOrigin.x.coerceIn(-hw, hw)
                ly = relOrigin.y.coerceIn(-hh, hh)
            }
        } else {
            lx = relOrigin.x.coerceIn(-hw, hw)
            ly = relOrigin.y.coerceIn(-hh, hh)
        }
        val closestWorld = panelPose.translation + (panelPose.rotation * Vector3(lx, ly, 0f))
        val toPanel = normalizeVec(closestWorld - headPos) ?: return 0f
        val dot = dotVec(fwd, toPanel).coerceIn(-1f, 1f)
        return Math.toDegrees(acos(dot.toDouble())).toFloat()
    }

    fun encodeMonitorsTopologyJson(monitors: List<MonitorItem>): String {
        val arr = JSONArray()
        for (m in monitors) {
            arr.put(JSONObject().apply {
                put("id", m.id)
                put("name", m.name)
                put("device", m.device)
                put("x", m.x)
                put("y", m.y)
                put("w", m.width)
                put("h", m.height)
                put("hz", m.refreshHz)
                put("dpi", m.dpiPercent)
                put("primary", m.isPrimary)
                put("virtual", m.isVirtual)
            })
        }
        return arr.toString()
    }

    fun decodeMonitorsTopologyJson(raw: String?): List<MonitorItem> {
        if (raw.isNullOrBlank()) return emptyList()
        return try {
            val arr = JSONArray(raw)
            val out = ArrayList<MonitorItem>(arr.length())
            for (i in 0 until arr.length()) {
                val o = arr.optJSONObject(i) ?: continue
                val id = o.optString("id", "")
                val w = if (o.has("w")) o.optInt("w", 0) else o.optInt("width", 0)
                val h = if (o.has("h")) o.optInt("h", 0) else o.optInt("height", 0)
                if (id.isEmpty() || w <= 0 || h <= 0) continue
                out.add(
                    MonitorItem(
                        id = id,
                        name = o.optString("name", id),
                        device = o.optString("device", id),
                        x = o.optInt("x", 0),
                        y = o.optInt("y", 0),
                        width = w,
                        height = h,
                        refreshHz = o.optInt("hz", 60),
                        dpiPercent = o.optInt("dpi", 100),
                        isPrimary = if (o.has("primary")) o.optBoolean("primary", false) else o.optBoolean("is_primary", false),
                        isVirtual = if (o.has("virtual")) o.optBoolean("virtual", false) else o.optBoolean("is_virtual", false),
                    )
                )
            }
            out
        } catch (_: Throwable) {
            emptyList()
        }
    }

    fun isFinitePose(pose: Pose): Boolean {
        val t = pose.translation
        val r = pose.rotation
        return t.x.isFinite() && t.y.isFinite() && t.z.isFinite() &&
            r.x.isFinite() && r.y.isFinite() && r.z.isFinite() && r.w.isFinite()
    }

    fun normalizeVec(v: Vector3): Vector3? {
        val len = v.length
        if (!len.isFinite() || len < 1e-5f) return null
        return Vector3(v.x / len, v.y / len, v.z / len)
    }

    fun dotVec(a: Vector3, b: Vector3): Float = a.x * b.x + a.y * b.y + a.z * b.z

    fun crossVec(a: Vector3, b: Vector3): Vector3 = Vector3(
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    )

    fun yawFacingPoint(panelPos: Vector3, viewerPos: Vector3, fallback: Quaternion): Quaternion {
        val dx = viewerPos.x - panelPos.x
        val dz = viewerPos.z - panelPos.z
        if (!dx.isFinite() || !dz.isFinite() || (dx * dx + dz * dz) < 1e-4f) return fallback
        val yawDeg = Math.toDegrees(atan2(dx.toDouble(), dz.toDouble())).toFloat()
        return Quaternion.fromEulerAngles(0f, yawDeg, 0f)
    }

    fun panelsOverlapAngularly(viewerEye: Vector3, a: OverlapPanelSnap, b: OverlapPanelSnap): Boolean {
        val dirB = normalizeVec(b.pose.translation - viewerEye) ?: return false
        val upRef = Vector3(0f, 1f, 0f)
        val rightRaw = crossVec(dirB, upRef)
        val right = normalizeVec(rightRaw) ?: Vector3(1f, 0f, 0f)
        val up = crossVec(right, dirB)

        fun projBounds(s: OverlapPanelSnap): FloatArray? {
            val pRight = s.pose.rotation * Vector3(1f, 0f, 0f)
            val pUp = s.pose.rotation * Vector3(0f, 1f, 0f)
            var minU = Float.POSITIVE_INFINITY
            var maxU = Float.NEGATIVE_INFINITY
            var minV = Float.POSITIVE_INFINITY
            var maxV = Float.NEGATIVE_INFINITY
            for (sx in floatArrayOf(-1f, 1f)) {
                for (sy in floatArrayOf(-1f, 1f)) {
                    val corner = s.pose.translation + (pRight * (sx * s.halfW)) + (pUp * (sy * s.halfH))
                    val rel = corner - viewerEye
                    val depth = dotVec(rel, dirB)
                    if (depth <= 0.15f) return null
                    val u = dotVec(rel, right) / depth
                    val v = dotVec(rel, up) / depth
                    if (u < minU) minU = u
                    if (u > maxU) maxU = u
                    if (v < minV) minV = v
                    if (v > maxV) maxV = v
                }
            }
            return floatArrayOf(minU, maxU, minV, maxV)
        }

        val ba = projBounds(a) ?: return false
        val bb = projBounds(b) ?: return false
        return ba[0] < bb[1] && ba[1] > bb[0] && ba[2] < bb[3] && ba[3] > bb[2]
    }

    fun rayDepthAtDir(viewerEye: Vector3, rayDir: Vector3, s: OverlapPanelSnap): Float {
        val n = s.pose.rotation * Vector3(0f, 0f, 1f)
        val denom = dotVec(n, rayDir)
        if (abs(denom) < 1e-4f) return s.dist
        val d = dotVec(s.pose.translation - viewerEye, n) / denom
        return if (d.isFinite() && d > 0.10f) d else s.dist
    }

    fun denormalizeFromAnchor(normRel: Pose, anchor: Pose, scale: Float): Pose = anchor.compose(
        Pose(
            Vector3(normRel.translation.x * scale, normRel.translation.y * scale, normRel.translation.z * scale),
            normRel.rotation,
        )
    )

    fun overlapsAnyBox(
        candPose: Pose,
        candHalfW: Float,
        candHalfH: Float,
        gap: Float,
        occupied: List<OccupiedBox>,
    ): Boolean {
        val candYaw = extractHorizontalYaw(candPose.rotation)
        val invYaw = candYaw.inverse
        val candRight = candYaw * Vector3(1f, 0f, 0f)
        for (o in occupied) {
            val local = invYaw * (o.pose.translation - candPose.translation)
            if (abs(local.z) > 0.55f) continue
            val otherRight = extractHorizontalYaw(o.pose.rotation) * Vector3(1f, 0f, 0f)
            val cosAlign = abs(candRight.x * otherRight.x + candRight.z * otherRight.z).coerceAtLeast(0.25f)
            val effOtherHW = o.halfW * cosAlign
            if (abs(local.x) < (candHalfW + effOtherHW + gap) &&
                abs(local.y) < (candHalfH + o.halfH + gap)
            ) {
                return true
            }
        }
        return false
    }

    fun stepAlongForwardArc(
        refPose: Pose,
        radius: Float,
        dx: Float,
        dy: Float,
    ): Pose {
        val refYaw = extractHorizontalYaw(refPose.rotation)
        val r = radius.coerceAtLeast(1.55f)
        val arcCenter = refPose.translation + (refYaw * Vector3(0f, 0f, r))
        val maxCurveRad = 0.95f // ~54 deg
        val rawTheta = dx / r
        if (abs(rawTheta) <= maxCurveRad) {
            val localPos = Vector3(
                (r * sin(rawTheta.toDouble())).toFloat(),
                dy,
                -(r * cos(rawTheta.toDouble())).toFloat(),
            )
            val relYawDeg = -Math.toDegrees(rawTheta.toDouble()).toFloat()
            return Pose(arcCenter + (refYaw * localPos), refYaw * Quaternion.fromEulerAngles(0f, relYawDeg, 0f))
        }
        val sign = if (rawTheta >= 0f) 1f else -1f
        val edgeTheta = maxCurveRad * sign
        val edgeRot = refYaw * Quaternion.fromEulerAngles(0f, -Math.toDegrees(edgeTheta.toDouble()).toFloat(), 0f)
        val edgePos = arcCenter + (refYaw * Vector3(
            (r * sin(edgeTheta.toDouble())).toFloat(),
            dy,
            -(r * cos(edgeTheta.toDouble())).toFloat(),
        ))
        val overflow = abs(dx) - (r * maxCurveRad)
        val tangentShift = edgeRot * Vector3(sign * overflow, 0f, 0f)
        return Pose(edgePos + tangentShift, edgeRot)
    }

    fun nudgePoseClearOfExistingPanels(
        candidate: Pose,
        refPose: Pose,
        radius: Float,
        candHalfW: Float,
        candHalfH: Float,
        gap: Float,
        occupied: List<OccupiedBox>,
    ): Pose {
        if (!overlapsAnyBox(candidate, candHalfW, candHalfH, gap, occupied)) {
            return candidate
        }
        val candYaw = extractHorizontalYaw(candidate.rotation)
        val stepX = (candHalfW * 1.15f + gap).coerceAtLeast(0.22f)
        val stepY = (candHalfH * 1.15f + gap).coerceAtLeast(0.18f)
        val refYaw = extractHorizontalYaw(refPose.rotation)
        val relFromRef = refYaw.inverse * (candidate.translation - refPose.translation)
        for (ring in 1..8) {
            val offsets = listOf(
                0f to -(ring * stepY),
                -(ring * stepX) to -(ring * stepY),
                (ring * stepX) to -(ring * stepY),
                -(ring * stepX) to 0f,
                (ring * stepX) to 0f,
                0f to (ring * stepY),
                -(ring * stepX) to (ring * stepY),
                (ring * stepX) to (ring * stepY),
            )
            for ((ox, oy) in offsets) {
                val p = stepAlongForwardArc(refPose, radius, relFromRef.x + ox, relFromRef.y + oy)
                if (!overlapsAnyBox(p, candHalfW, candHalfH, gap, occupied)) {
                    return p
                }
            }
        }
        val fallbackRight = candYaw * Vector3(candHalfW * 2f + gap, 0f, 0f)
        return Pose(candidate.translation + fallbackRight, candidate.rotation)
    }

    fun rectEdgeGapScore(a: MonitorItem, b: MonitorItem): Float {
        val aR = a.x + a.width
        val aB = a.y + a.height
        val bR = b.x + b.width
        val bB = b.y + b.height
        val gapX = maxOf(0, maxOf(a.x, b.x) - minOf(aR, bR)).toFloat()
        val gapY = maxOf(0, maxOf(a.y, b.y) - minOf(aB, bB)).toFloat()
        val edgeGapSq = gapX * gapX + gapY * gapY
        val sharedX = maxOf(0, minOf(aR, bR) - maxOf(a.x, b.x)).toFloat()
        val sharedY = maxOf(0, minOf(aB, bB) - maxOf(a.y, b.y)).toFloat()
        return edgeGapSq * 1000f - maxOf(sharedX, sharedY)
    }

    fun poseToJson(p: Pose?): JSONObject? {
        if (p == null) return null
        return JSONObject().apply {
            put("x", p.translation.x.toDouble())
            put("y", p.translation.y.toDouble())
            put("z", p.translation.z.toDouble())
            put("qx", p.rotation.x.toDouble())
            put("qy", p.rotation.y.toDouble())
            put("qz", p.rotation.z.toDouble())
            put("qw", p.rotation.w.toDouble())
        }
    }

    fun extractHeadYawPitch(q: Quaternion): Quaternion {
        val fwd = normalizeVec(q * Vector3(0f, 0f, -1f)) ?: return Quaternion.Identity
        val horiz = sqrt((fwd.x * fwd.x + fwd.z * fwd.z).toDouble()).toFloat()
        if (horiz < 1e-4f) return Quaternion.Identity
        val yawDeg = Math.toDegrees(atan2(-fwd.x.toDouble(), -fwd.z.toDouble())).toFloat()
        val pitchDeg = Math.toDegrees(atan2(fwd.y.toDouble(), horiz.toDouble())).toFloat().coerceIn(-65f, 65f)
        return Quaternion.fromEulerAngles(0f, yawDeg, 0f) * Quaternion.fromEulerAngles(pitchDeg, 0f, 0f)
    }

    fun levelPose(p: Pose): Pose = Pose(p.translation, extractHorizontalYaw(p.rotation))

    fun extractHorizontalYaw(q: Quaternion): Quaternion {
        val fwd = q * Vector3(0f, 0f, -1f)
        val fx = fwd.x
        val fz = fwd.z
        if (fx * fx + fz * fz < 1e-5f) {
            return Quaternion.Identity
        }
        val yawRad = atan2(-fx.toDouble(), -fz.toDouble())
        val yawDeg = Math.toDegrees(yawRad).toFloat()
        return Quaternion.fromEulerAngles(0f, yawDeg, 0f)
    }

    fun lerpVec(a: Vector3, b: Vector3, t: Float): Vector3 = Vector3(
        a.x + (b.x - a.x) * t,
        a.y + (b.y - a.y) * t,
        a.z + (b.z - a.z) * t,
    )

    fun slerpQuat(a: Quaternion, b: Quaternion, t: Float): Quaternion {
        var bx = b.x
        var by = b.y
        var bz = b.z
        var bw = b.w
        var dot = a.x * bx + a.y * by + a.z * bz + a.w * bw
        if (dot < 0f) {
            dot = -dot
            bx = -bx
            by = -by
            bz = -bz
            bw = -bw
        }
        val x = a.x + (bx - a.x) * t
        val y = a.y + (by - a.y) * t
        val z = a.z + (bz - a.z) * t
        val w = a.w + (bw - a.w) * t
        val len = sqrt((x * x + y * y + z * z + w * w).toDouble()).toFloat().coerceAtLeast(1e-6f)
        return Quaternion(x / len, y / len, z / len, w / len)
    }

    fun clampPanelPixels(rawW: Int, rawH: Int): Pair<Int, Int> {
        var w = rawW.coerceAtLeast(FullSpaceSessionController.MIN_PIXEL_DIM)
        var h = rawH.coerceAtLeast(FullSpaceSessionController.MIN_PIXEL_DIM)
        val maxW = if (w >= h * 2) FullSpaceSessionController.MAX_PIXEL_W else 3408
        if (w > maxW || h > FullSpaceSessionController.MAX_PIXEL_H) {
            val scale = minOf(maxW.toFloat() / w.toFloat(), FullSpaceSessionController.MAX_PIXEL_H.toFloat() / h.toFloat())
            w = (w * scale).roundToInt().coerceAtLeast(FullSpaceSessionController.MIN_PIXEL_DIM)
            h = (h * scale).roundToInt().coerceAtLeast(FullSpaceSessionController.MIN_PIXEL_DIM)
        }
        return w to h
    }

    fun quatAngularDistanceDeg(a: Quaternion, b: Quaternion): Float {
        val dot = abs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w).coerceIn(0f, 1f)
        return Math.toDegrees(2.0 * acos(dot.toDouble())).toFloat()
    }

    fun quatShortestStepAxis(prev: Quaternion, cur: Quaternion): Vector3? {
        val dq = prev.inverse * cur
        val sign = if (dq.w < 0f) -1f else 1f
        return normalizeVec(Vector3(dq.x * sign, dq.y * sign, dq.z * sign))
    }

    fun normalizeQuat(q: Quaternion): Quaternion {
        if (!q.x.isFinite() || !q.y.isFinite() || !q.z.isFinite() || !q.w.isFinite()) {
            return Quaternion.Identity
        }
        val len = sqrt((q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w).toDouble()).toFloat()
        if (!len.isFinite() || len < 1e-5f) {
            return Quaternion.Identity
        }
        val inv = 1f / len
        return Quaternion(q.x * inv, q.y * inv, q.z * inv, q.w * inv)
    }

    fun computeGroupCenteredViewerRef(
        viewerEyePos: Vector3,
        panelPositions: List<Vector3>,
        fallbackYaw: Quaternion,
    ): Pose {
        var sumX = 0.0
        var sumZ = 0.0
        var count = 0
        for (pos in panelPositions) {
            val dx = (pos.x - viewerEyePos.x).toDouble()
            val dz = (pos.z - viewerEyePos.z).toDouble()
            val len = sqrt(dx * dx + dz * dz)
            if (!len.isFinite() || len < 0.05) continue
            sumX += dx / len
            sumZ += dz / len
            count++
        }
        val meanLen = sqrt(sumX * sumX + sumZ * sumZ)
        return if (count > 0 && meanLen.isFinite() && meanLen > 1e-4) {
            val yawDeg = Math.toDegrees(atan2(-sumX, -sumZ)).toFloat()
            Pose(viewerEyePos, Quaternion.fromEulerAngles(0f, yawDeg, 0f))
        } else {
            Pose(viewerEyePos, extractHorizontalYaw(fallbackYaw))
        }
    }

    fun isLikelyMisflaggedViewerRelativeV1(layout: SpatialLayoutPreset): Boolean =
        layout.poseVersion < HostDisplayProfileStore.SPATIAL_POSE_VERSION_V2 &&
            !layout.viewerRelative &&
            layout.panels.isNotEmpty() &&
            layout.panels.map { it.relZ }.average() < -0.45

    fun encodeSpatialPoseFromActivitySpace(
        monitorId: String,
        panelPose: Pose,
        panelSizeMeters: FloatSize2d,
        panelScale: Float,
        refPose: Pose,
        metersPerUnit: Float,
    ): SavedSpatialPanelPose {
        val mpu = metersPerUnit.takeIf { it.isFinite() && it in 0.15f..3.0f } ?: 1f
        val rel = refPose.inverse.compose(panelPose)
        val q = normalizeQuat(rel.rotation)
        return SavedSpatialPanelPose(
            monitorId = monitorId,
            relX = rel.translation.x * mpu,
            relY = rel.translation.y * mpu,
            relZ = rel.translation.z * mpu,
            qx = q.x,
            qy = q.y,
            qz = q.z,
            qw = q.w,
            widthMeters = panelSizeMeters.width,
            heightMeters = panelSizeMeters.height,
            scaleRatio = panelScale.coerceIn(0.35f, 5.5f),
        )
    }

    fun resolveSpatialPoseInActivitySpace(
        sp: SavedSpatialPanelPose,
        poseVersion: Int,
        refPose: Pose,
        metersPerUnit: Float,
        legacyRefScale: Float,
    ): Pair<Pose, Float> {
        val mpu = metersPerUnit.takeIf { it.isFinite() && it in 0.15f..3.0f } ?: 1f
        val q = normalizeQuat(Quaternion(sp.qx, sp.qy, sp.qz, sp.qw))
        val localRel: Pose
        val targetScale: Float
        if (poseVersion >= HostDisplayProfileStore.SPATIAL_POSE_VERSION_V2) {
            localRel = Pose(Vector3(sp.relX / mpu, sp.relY / mpu, sp.relZ / mpu), q)
            targetScale = sp.scaleRatio.coerceIn(0.35f, 5.5f)
        } else {
            val s = legacyRefScale.coerceIn(0.35f, 5.5f)
            localRel = Pose(Vector3((sp.relX * s) / mpu, (sp.relY * s) / mpu, (sp.relZ * s) / mpu), q)
            targetScale = (sp.scaleRatio * s).coerceIn(0.35f, 5.5f)
        }
        return refPose.compose(localRel) to targetScale
    }

    fun matchPanelEntriesToSavedPoses(
        panelIds: List<String>,
        savedPoses: List<SavedSpatialPanelPose>,
    ): Map<String, SavedSpatialPanelPose> {
        val result = LinkedHashMap<String, SavedSpatialPanelPose>()
        val byId = savedPoses.associateBy { it.monitorId }
        val usedSavedIds = HashSet<String>()

        // Pass 1: exact monitorId matches
        for (pid in panelIds) {
            val sp = byId[pid]
            if (sp != null && usedSavedIds.add(sp.monitorId)) {
                result[pid] = sp
            }
        }

        // Pass 2: 1-to-1 fallback within VIRTUAL* and PHYSICAL* groups when Windows shifts indices
        for (prefix in listOf("VIRTUAL", "PHYSICAL")) {
            val unmatchedPanels = panelIds
                .filter { it !in result && it.startsWith(prefix) }
                .sorted()
            val unmatchedSaved = savedPoses
                .filter { it.monitorId !in usedSavedIds && it.monitorId.startsWith(prefix) }
                .sortedBy { it.monitorId }
            val pairs = minOf(unmatchedPanels.size, unmatchedSaved.size)
            for (i in 0 until pairs) {
                val pid = unmatchedPanels[i]
                val sp = unmatchedSaved[i]
                if (usedSavedIds.add(sp.monitorId)) {
                    result[pid] = sp
                }
            }
        }
        return result
    }

    fun computeLauncherAvoidancePose(
        anchor: Pose,
        launcherHalfW: Float,
        launcherHalfH: Float,
        gapM: Float,
        deskRadiusM: Float,
        occupied: List<OccupiedBox>,
    ): Pose {
        val anchorYaw = extractHorizontalYaw(anchor.rotation)
        val invYaw = anchorYaw.inverse
        val tiltUp = Quaternion.fromEulerAngles(-12f, 0f, 0f)
        val r = deskRadiusM.coerceAtLeast(1.10f)

        var lowestCenterBottomY = Float.POSITIVE_INFINITY
        var highestCenterTopY = Float.NEGATIVE_INFINITY
        var minMonLeftEdge = Float.POSITIVE_INFINITY
        var maxMonRightEdge = Float.NEGATIVE_INFINITY

        for (o in occupied) {
            val local = invYaw * (o.pose.translation - anchor.translation)
            val otherRight = extractHorizontalYaw(o.pose.rotation) * Vector3(1f, 0f, 0f)
            val anchorRight = anchorYaw * Vector3(1f, 0f, 0f)
            val cosAlign = abs(anchorRight.x * otherRight.x + anchorRight.z * otherRight.z).coerceAtLeast(0.25f)
            val effHW = o.halfW * cosAlign
            val leftEdge = local.x - effHW
            val rightEdge = local.x + effHW
            val bottomEdge = local.y - o.halfH
            val topEdge = local.y + o.halfH

            if (leftEdge < minMonLeftEdge) minMonLeftEdge = leftEdge
            if (rightEdge > maxMonRightEdge) maxMonRightEdge = rightEdge
            if (abs(local.x) < (launcherHalfW + effHW + gapM)) {
                if (bottomEdge < lowestCenterBottomY) lowestCenterBottomY = bottomEdge
                if (topEdge > highestCenterTopY) highestCenterTopY = topEdge
            }
        }

        fun tryCandidate(dx: Float, dy: Float, radius: Float = r): Pose? {
            val base = stepAlongForwardArc(anchor, radius, dx, dy)
            val tilted = Pose(base.translation, base.rotation * tiltUp)
            return if (!overlapsAnyBox(tilted, launcherHalfW, launcherHalfH, gapM, occupied)) {
                tilted
            } else {
                null
            }
        }

        // 1. Center directly below primary monitors
        if (lowestCenterBottomY.isFinite()) {
            val belowY = lowestCenterBottomY - launcherHalfH - gapM - 0.015f
            if (belowY >= -0.95f) {
                for (dx in floatArrayOf(0f, -0.32f, 0.32f)) {
                    tryCandidate(dx, belowY, r)?.let { return it }
                }
            }
        }

        // 2. Tightly hug the nearer horizontal side of the monitor bounding box
        if (minMonLeftEdge.isFinite() && maxMonRightEdge.isFinite()) {
            val leftEdgeDx = minMonLeftEdge - launcherHalfW - gapM - 0.015f
            val rightEdgeDx = maxMonRightEdge + launcherHalfW + gapM + 0.015f
            val sides = if (abs(leftEdgeDx) <= abs(rightEdgeDx)) {
                floatArrayOf(leftEdgeDx, rightEdgeDx)
            } else {
                floatArrayOf(rightEdgeDx, leftEdgeDx)
            }
            for (dy in floatArrayOf(-0.18f, 0f)) {
                for (dx in sides) {
                    tryCandidate(dx, dy, r)?.let { return it }
                }
            }
        }

        // 3. Above center if there is comfortable vertical clearance
        if (highestCenterTopY.isFinite()) {
            val aboveY = highestCenterTopY + launcherHalfH + gapM + 0.015f
            if (aboveY <= 0.85f) {
                tryCandidate(0f, aboveY, r)?.let { return it }
            }
        }

        // 4. Fallback: closer center-below console directly in front (never flung far left)
        val fallbackPos = anchor.translation + (anchorYaw * Vector3(0f, -0.56f, 0.30f))
        return Pose(fallbackPos, anchorYaw * Quaternion.fromEulerAngles(-14f, 0f, 0f))
    }

    fun runCoordinateSelfTest(): String {
        fun angleDeg(a: Quaternion, b: Quaternion): Float = quatAngularDistanceDeg(a, b)

        // Case 1: v2 3-monitor save/restore across different recommendedScale & viewer rotations
        run {
            val viewerSave = Pose(Vector3(0.3f, 0.1f, 0.8f), Quaternion.fromEulerAngles(0f, 0f, 0f))
            val p1 = Pose(Vector3(-0.7f, 0.1f, -0.7f), Quaternion.fromEulerAngles(0f, 22f, 0f))
            val p2 = Pose(Vector3(0.3f, 0.1f, -0.95f), Quaternion.fromEulerAngles(0f, 0f, 0f))
            val p3 = Pose(Vector3(1.3f, 0.15f, -0.7f), Quaternion.fromEulerAngles(0f, -22f, 0f))
            val sz = FloatSize2d(0.75f, 0.42f)
            val originals = listOf("VIRTUAL1" to p1, "VIRTUAL2" to p2, "VIRTUAL3" to p3)
            val savedScales = listOf(1.75f, 2.1165f, 2.44f)
            val encoded = originals.mapIndexed { idx, (id, pose) ->
                encodeSpatialPoseFromActivitySpace(id, pose, sz, savedScales[idx], viewerSave, 1f)
            }

            val origDists = listOf(
                (p1.translation - p2.translation).length,
                (p2.translation - p3.translation).length,
                (p1.translation - p3.translation).length,
            )
            val origRelRot01 = angleDeg(p1.rotation.inverse * p2.rotation, Quaternion.Identity)
            val origRelRot12 = angleDeg(p2.rotation.inverse * p3.rotation, Quaternion.Identity)

            for ((rotYaw, loadRecScale) in listOf(55f to 2.1165f, -130f to 2.44f, 0f to 1.75f)) {
                val viewerLoad = Pose(Vector3(-1.2f, -0.3f, 2.1f), Quaternion.fromEulerAngles(0f, rotYaw, 0f))
                val restored = encoded.map { sp ->
                    resolveSpatialPoseInActivitySpace(sp, HostDisplayProfileStore.SPATIAL_POSE_VERSION_V2, viewerLoad, 1f, loadRecScale)
                }
                val rP = restored.map { it.first }
                val rS = restored.map { it.second }
                val rDists = listOf(
                    (rP[0].translation - rP[1].translation).length,
                    (rP[1].translation - rP[2].translation).length,
                    (rP[0].translation - rP[2].translation).length,
                )
                for (i in origDists.indices) {
                    if (abs(rDists[i] - origDists[i]) >= 1e-4f) {
                        return "FAIL: case1 dist[$i] yaw=$rotYaw scale=$loadRecScale got=${rDists[i]} want=${origDists[i]}"
                    }
                }
                val rRel01 = angleDeg(rP[0].rotation.inverse * rP[1].rotation, Quaternion.Identity)
                val rRel12 = angleDeg(rP[1].rotation.inverse * rP[2].rotation, Quaternion.Identity)
                if (abs(rRel01 - origRelRot01) >= 0.01f || abs(rRel12 - origRelRot12) >= 0.01f) {
                    return "FAIL: case1 relRot yaw=$rotYaw got=$rRel01/$rRel12 want=$origRelRot01/$origRelRot12"
                }
                for (i in savedScales.indices) {
                    if (abs(rS[i] - savedScales[i]) >= 1e-4f) {
                        return "FAIL: case1 scale[$i] got=${rS[i]} want=${savedScales[i]}"
                    }
                }
            }
        }

        // Case 2: Group-centered save under -50 deg head turn restores centered at -80 deg wall
        run {
            val eye = Vector3(0f, 0f, 0f)
            val leftP = Pose(Vector3(-0.6f, 0f, -1.6f), Quaternion.fromEulerAngles(0f, 18f, 0f))
            val rightP = Pose(Vector3(0.6f, 0f, -1.6f), Quaternion.fromEulerAngles(0f, -18f, 0f))
            // Simulate user turning head -50 deg toward Launcher (not used by group-centered ref)
            val groupRef = computeGroupCenteredViewerRef(
                viewerEyePos = eye,
                panelPositions = listOf(leftP.translation, rightP.translation),
                fallbackYaw = Quaternion.fromEulerAngles(0f, -50f, 0f),
            )
            val sz = FloatSize2d(0.75f, 0.42f)
            val eL = encodeSpatialPoseFromActivitySpace("P1", leftP, sz, 1.85f, groupRef, 1f)
            val eR = encodeSpatialPoseFromActivitySpace("P2", rightP, sz, 1.85f, groupRef, 1f)
            val targetWall = Pose(Vector3(0.5f, 0.2f, -0.4f), Quaternion.fromEulerAngles(0f, -80f, 0f))
            val (rL, _) = resolveSpatialPoseInActivitySpace(eL, HostDisplayProfileStore.SPATIAL_POSE_VERSION_V2, targetWall, 1f, 1.85f)
            val (rR, _) = resolveSpatialPoseInActivitySpace(eR, HostDisplayProfileStore.SPATIAL_POSE_VERSION_V2, targetWall, 1f, 1.85f)
            val origPair = (leftP.translation - rightP.translation).length
            val restPair = (rL.translation - rR.translation).length
            if (abs(restPair - origPair) >= 1e-4f) {
                return "FAIL: case2 pairDist got=$restPair want=$origPair"
            }
            val midLocal = targetWall.inverse.compose(Pose((rL.translation + rR.translation) * 0.5f)).translation
            if (abs(midLocal.x) >= 0.01f) {
                return "FAIL: case2 midLocal.x=${midLocal.x} not centered"
            }
        }

        // Case 3: Misflagged v1 viewerRelative=false detection
        run {
            val misflagged = SpatialLayoutPreset(
                layoutId = "spl_1",
                name = "old",
                isAutosave = false,
                panels = listOf(
                    SavedSpatialPanelPose("VIRTUAL1", -0.3f, 0f, -0.9f, 0f, 0f, 0f, 1f, 0.75f, 0.42f, 1f),
                    SavedSpatialPanelPose("VIRTUAL2", 0.3f, 0f, -0.88f, 0f, 0f, 0f, 1f, 0.75f, 0.42f, 1f),
                ),
                updatedAtMs = 1L,
                viewerRelative = false,
                poseVersion = 1,
            )
            val trueAnchorRel = misflagged.copy(
                panels = misflagged.panels.map { it.copy(relZ = 0f) },
            )
            val v2NotFlagged = misflagged.copy(poseVersion = HostDisplayProfileStore.SPATIAL_POSE_VERSION_V2)
            if (!isLikelyMisflaggedViewerRelativeV1(misflagged)) {
                return "FAIL: case3 misflagged v1 not detected"
            }
            if (isLikelyMisflaggedViewerRelativeV1(trueAnchorRel)) {
                return "FAIL: case3 true anchor-relative falsely flagged"
            }
            if (isLikelyMisflaggedViewerRelativeV1(v2NotFlagged)) {
                return "FAIL: case3 v2 layout falsely flagged"
            }
        }

        // Case 4: Launcher avoidance places center-below for 1/2/3 monitors and hugs side for tall portrait
        run {
            val anchor = Pose(Vector3(0f, 0f, -1.75f), Quaternion.Identity)
            val lHW = 0.535f * 1.35f * 0.5f // ~0.361m
            val lHH = 0.334f * 1.35f * 0.5f // ~0.225m
            val gap = 0.085f
            val monConfigs = listOf(
                // 1 monitor (2560x1440 scaled)
                listOf(OccupiedBox(anchor, 0.74f, 0.42f)),
                // 2 monitors side by side
                listOf(
                    OccupiedBox(Pose(Vector3(-0.78f, 0f, -1.75f), Quaternion.Identity), 0.74f, 0.42f),
                    OccupiedBox(Pose(Vector3(0.78f, 0f, -1.75f), Quaternion.Identity), 0.74f, 0.42f),
                ),
                // 3 monitors
                listOf(
                    OccupiedBox(Pose(Vector3(-1.45f, 0f, -1.4f), Quaternion.fromEulerAngles(0f, 25f, 0f)), 0.70f, 0.40f),
                    OccupiedBox(anchor, 0.74f, 0.42f),
                    OccupiedBox(Pose(Vector3(1.45f, 0f, -1.4f), Quaternion.fromEulerAngles(0f, -25f, 0f)), 0.70f, 0.40f),
                ),
            )
            for ((idx, occ) in monConfigs.withIndex()) {
                val p = computeLauncherAvoidancePose(anchor, lHW, lHH, gap, 1.50f, occ)
                val localX = p.translation.x - anchor.translation.x
                if (abs(localX) >= 0.05f) {
                    return "FAIL: case4 config[$idx] not centered x=$localX"
                }
                if (overlapsAnyBox(p, lHW, lHH, gap, occ)) {
                    return "FAIL: case4 config[$idx] overlaps monitor"
                }
            }
            // Tall portrait monitor leaves no room below (-0.95m limit) -> hugs nearer side without overlap
            val tallOcc = listOf(OccupiedBox(Pose(Vector3(0f, 0f, -1.75f), Quaternion.Identity), 0.42f, 0.90f))
            val sideP = computeLauncherAvoidancePose(anchor, lHW, lHH, gap, 1.50f, tallOcc)
            if (overlapsAnyBox(sideP, lHW, lHH, gap, tallOcc)) {
                return "FAIL: case4 tall portrait overlaps monitor"
            }
            if (abs(sideP.translation.x - anchor.translation.x) < 0.6f) {
                return "FAIL: case4 tall portrait did not hug side x=${sideP.translation.x}"
            }
        }

        // Case 5: matchPanelEntriesToSavedPoses exact + shifted virtual indices
        run {
            val dummy = { id: String ->
                SavedSpatialPanelPose(id, 0f, 0f, -1.5f, 0f, 0f, 0f, 1f, 0.75f, 0.42f, 1.85f)
            }
            val matched = matchPanelEntriesToSavedPoses(
                panelIds = listOf("VIRTUAL1", "VIRTUAL2", "PHYSICAL1"),
                savedPoses = listOf(dummy("VIRTUAL1"), dummy("VIRTUAL3"), dummy("PHYSICAL1")),
            )
            if (matched["VIRTUAL1"]?.monitorId != "VIRTUAL1" ||
                matched["VIRTUAL2"]?.monitorId != "VIRTUAL3" ||
                matched["PHYSICAL1"]?.monitorId != "PHYSICAL1"
            ) {
                return "FAIL: case5 matched=$matched"
            }
        }

        // Case 6: computeGroupCenteredViewerRef across all 4 quadrants
        run {
            val eye = Vector3(1f, 0.5f, -2f)
            for (deg in listOf(-170f, -45f, 35f, 160f)) {
                val rot = Quaternion.fromEulerAngles(0f, deg, 0f)
                val pA = eye + (rot * Vector3(-0.3f, 0f, -1.5f))
                val pB = eye + (rot * Vector3(0.3f, 0f, -1.5f))
                val ref = computeGroupCenteredViewerRef(eye, listOf(pA, pB), Quaternion.Identity)
                val err = angleDeg(ref.rotation, rot)
                if (err > 0.5f) {
                    return "FAIL: case6 deg=$deg err=$err"
                }
            }
        }

        // Case 7: Pitch sign verification (-12 deg tilts front +Z normal UP toward eyes)
        run {
            val n = Quaternion.fromEulerAngles(-12f, 0f, 0f) * Vector3(0f, 0f, 1f)
            if (n.y <= 0.15f) {
                return "FAIL: case7 normal.y=${n.y} expected > 0.15"
            }
        }

        // Case 8: Non-unit / zero quaternion normalization
        run {
            val n1 = normalizeQuat(Quaternion(0f, 2f, 0f, 2f))
            val len1 = sqrt((n1.x * n1.x + n1.y * n1.y + n1.z * n1.z + n1.w * n1.w).toDouble()).toFloat()
            val n0 = normalizeQuat(Quaternion(0f, 0f, 0f, 0f))
            val nNaN = normalizeQuat(Quaternion(Float.NaN, 0f, 0f, 1f))
            if (abs(len1 - 1f) > 1e-4f || abs(n0.w - 1f) > 1e-4f || abs(nNaN.w - 1f) > 1e-4f) {
                return "FAIL: case8 len1=$len1 n0=$n0 nNaN=$nNaN"
            }
        }

        return "PASS [full_space_coord] 8/8"
    }

}

internal class HeadTurnMotionAlphaTracker(
    val startDegPerSec: Float = 55f,
    val continueDegPerSec: Float = 32f,
    val minAlpha: Float = 0.875f,
    val omegaSmoothTauMs: Float = 85f,
    val onsetDelayMs: Long = 140L,
    val minStartAngleDeg: Float = 10f,
    val fadeInDurationMs: Long = 550L,
    val fadeOutDurationMs: Long = 950L,
    val stopConfirmMs: Long = 1000L,
) {
    var lastOmegaDegPerSec: Float = 0f
        private set
    var smoothedOmegaDegPerSec: Float = 0f
        private set
    var isTurningActive: Boolean = false
        private set
    var fadeProgress: Float = 0f
        private set
    var currentAlpha: Float = 1.0f
        private set

    private var prevRot: Quaternion? = null
    private var restAnchorRot: Quaternion? = null
    private var prevAtMs: Long = 0L
    private var onsetAboveMs: Long = 0L
    private var belowContinueAccumMs: Long = 0L

    fun reset() {
        lastOmegaDegPerSec = 0f
        smoothedOmegaDegPerSec = 0f
        isTurningActive = false
        fadeProgress = 0f
        currentAlpha = 1.0f
        prevRot = null
        restAnchorRot = null
        prevAtMs = 0L
        onsetAboveMs = 0L
        belowContinueAccumMs = 0L
    }

    private fun computeEasedAlpha(progress: Float): Float {
        if (progress <= 0f) return 1.0f
        val p = progress.coerceIn(0f, 1f)
        return (1.0f - p * (1.0f - minAlpha)).coerceIn(minAlpha, 1.0f)
    }

    fun onHeadRotationSample(headRot: Quaternion, nowMs: Long): Float {
        val pRot = prevRot
        if (pRot == null) {
            prevRot = headRot
            restAnchorRot = headRot
            prevAtMs = nowMs
            lastOmegaDegPerSec = 0f
            smoothedOmegaDegPerSec = 0f
            isTurningActive = false
            onsetAboveMs = 0L
            belowContinueAccumMs = 0L
            fadeProgress = 0f
            currentAlpha = 1.0f
            return currentAlpha
        }
        val rawDtMs = nowMs - prevAtMs
        if (rawDtMs < 10L) {
            return currentAlpha
        }
        prevRot = headRot
        prevAtMs = nowMs
        if (rawDtMs > 500L) {
            restAnchorRot = headRot
            lastOmegaDegPerSec = 0f
            smoothedOmegaDegPerSec = 0f
            isTurningActive = false
            onsetAboveMs = 0L
            belowContinueAccumMs = 0L
            fadeProgress = 0f
            currentAlpha = 1.0f
            return currentAlpha
        }

        val dtMs = rawDtMs.coerceAtMost(120L)
        val stepDeg = FullSpaceGeometry.quatAngularDistanceDeg(pRot, headRot)
        val instOmega = stepDeg / (rawDtMs.toFloat() / 1000f)
        lastOmegaDegPerSec = instOmega
        val emaAlpha = (rawDtMs.toFloat() / (omegaSmoothTauMs.coerceAtLeast(10f) + rawDtMs.toFloat())).coerceIn(0.05f, 1.0f)
        smoothedOmegaDegPerSec += emaAlpha * (instOmega - smoothedOmegaDegPerSec)

        if (isTurningActive) {
            if (smoothedOmegaDegPerSec >= continueDegPerSec) {
                belowContinueAccumMs = 0L
                val dp = dtMs.toFloat() / fadeInDurationMs.coerceAtLeast(50L).toFloat()
                fadeProgress = (fadeProgress + dp).coerceIn(0f, 1f)
            } else {
                belowContinueAccumMs += dtMs
                if (belowContinueAccumMs >= stopConfirmMs) {
                    isTurningActive = false
                    onsetAboveMs = 0L
                    val dp = dtMs.toFloat() / fadeOutDurationMs.coerceAtLeast(50L).toFloat()
                    fadeProgress = (fadeProgress - dp).coerceIn(0f, 1f)
                    if (fadeProgress <= 1e-4f) {
                        fadeProgress = 0f
                        restAnchorRot = headRot
                    }
                }
            }
        } else if (fadeProgress > 0f) {
            if (smoothedOmegaDegPerSec >= startDegPerSec) {
                isTurningActive = true
                belowContinueAccumMs = 0L
                val dp = dtMs.toFloat() / fadeInDurationMs.coerceAtLeast(50L).toFloat()
                fadeProgress = (fadeProgress + dp).coerceIn(0f, 1f)
            } else {
                val dp = dtMs.toFloat() / fadeOutDurationMs.coerceAtLeast(50L).toFloat()
                fadeProgress = (fadeProgress - dp).coerceIn(0f, 1f)
                if (fadeProgress <= 1e-4f) {
                    fadeProgress = 0f
                    onsetAboveMs = 0L
                    restAnchorRot = headRot
                }
            }
        } else {
            val anchor = restAnchorRot ?: headRot
            if (smoothedOmegaDegPerSec >= startDegPerSec) {
                onsetAboveMs += dtMs
                val dispDeg = FullSpaceGeometry.quatAngularDistanceDeg(anchor, headRot)
                if (onsetAboveMs >= onsetDelayMs && dispDeg >= minStartAngleDeg) {
                    isTurningActive = true
                    belowContinueAccumMs = 0L
                    val dp = dtMs.toFloat() / fadeInDurationMs.coerceAtLeast(50L).toFloat()
                    fadeProgress = (fadeProgress + dp).coerceIn(0f, 1f)
                }
            } else {
                onsetAboveMs = 0L
                if (smoothedOmegaDegPerSec < continueDegPerSec) {
                    restAnchorRot = headRot
                }
            }
        }

        currentAlpha = computeEasedAlpha(fadeProgress)
        return currentAlpha
    }

    fun stepNoHeadSample(nowMs: Long): Float {
        if (prevAtMs == 0L) return 1.0f
        val rawDtMs = (nowMs - prevAtMs).coerceIn(0L, 120L)
        prevAtMs = nowMs
        onsetAboveMs = 0L
        if (isTurningActive) {
            belowContinueAccumMs += rawDtMs
            if (belowContinueAccumMs < stopConfirmMs) {
                currentAlpha = computeEasedAlpha(fadeProgress)
                return currentAlpha
            }
            isTurningActive = false
        }
        if (fadeProgress > 0f && rawDtMs > 0L) {
            val dp = rawDtMs.toFloat() / fadeOutDurationMs.coerceAtLeast(50L).toFloat()
            fadeProgress = (fadeProgress - dp).coerceIn(0f, 1f)
            if (fadeProgress <= 1e-4f) {
                fadeProgress = 0f
            }
        }
        currentAlpha = computeEasedAlpha(fadeProgress)
        return currentAlpha
    }
}
