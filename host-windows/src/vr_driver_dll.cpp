// Desk2XR OpenVR Direct Mode Virtual HMD Driver (driver_desk2xr.dll).
// Communicates with desk2xr-host.exe via Local\Desk2XRVrStateShm_v1 (SeqLock)
// and \\.\pipe\Desk2XRVrIpc (named pipe). Remains completely dormant until the
// host explicitly publishes hmdConnected == 1.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000006
#endif

#define VR_API_EXPORT
#include "openvr_driver.h"
#include "vr_shared_win.hpp"

#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

using Microsoft::WRL::ComPtr;
using namespace desk2xr;

constexpr const char* kHmdSerial = "DESK2XR-HMD-001";
constexpr const char* kCtrlLeftSerial = "DESK2XR-CTRL-L";
constexpr const char* kCtrlRightSerial = "DESK2XR-CTRL-R";
constexpr uint32_t    kSwapTextureCount = 3u;
constexpr uint32_t    kDefaultKeyedMutexTimeoutMs = 50u;
constexpr float       kDefaultIpdMeters = kVrDefaultIpdMeters;

inline uint32_t round_even(uint32_t v) noexcept {
    if (v < 2u) return 2u;
    return (v + 1u) & ~1u;
}

inline vr::HmdQuaternion_t shm_quat_to_openvr(const float q[4]) noexcept {
    // SHM stores {x, y, z, w}; OpenVR vr::HmdQuaternion_t stores {w, x, y, z}.
    const VrQuat n = vr_quat_normalize({ q[0], q[1], q[2], q[3] });
    return { static_cast<double>(n.w), static_cast<double>(n.x),
             static_cast<double>(n.y), static_cast<double>(n.z) };
}

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

class VrDriverIpcClient {
public:
    ~VrDriverIpcClient() { disconnect(); }

    void disconnect() {
        std::thread toJoin;
        {
            std::lock_guard<std::mutex> lk(m_qMtx);
            m_stop = true;
            if (m_worker.joinable()) {
                toJoin = std::move(m_worker);
            }
        }
        {
            std::lock_guard<std::mutex> plk(m_pipeMtx);
            if (m_pipe != INVALID_HANDLE_VALUE) {
                CancelIoEx(m_pipe, nullptr);
            }
        }
        m_qCv.notify_all();
        if (toJoin.joinable()) {
            toJoin.join();
        }
        {
            std::lock_guard<std::mutex> plk(m_pipeMtx);
            if (m_pipe != INVALID_HANDLE_VALUE) {
                CloseHandle(m_pipe);
                m_pipe = INVALID_HANDLE_VALUE;
            }
        }
        std::lock_guard<std::mutex> lk(m_qMtx);
        m_queue.clear();
    }

    bool ensure_connected() {
        std::lock_guard<std::mutex> lk(m_qMtx);
        ensure_worker_started_locked();
        std::lock_guard<std::mutex> plk(m_pipeMtx);
        return m_pipe != INVALID_HANDLE_VALUE;
    }

    bool send(VrIpcMsgType type, const void* payload, uint32_t len) {
        if (len > 65536u) return false;
        QueuedMsg msg{};
        msg.type = type;
        if (len > 0 && payload != nullptr) {
            const uint8_t* p = static_cast<const uint8_t*>(payload);
            msg.payload.assign(p, p + len);
        }
        {
            std::lock_guard<std::mutex> lk(m_qMtx);
            ensure_worker_started_locked();
            // Coalesce consecutive PresentFrame messages without reordering past SwapSet events.
            if (type == VrIpcMsgType::PresentFrame &&
                !m_queue.empty() &&
                m_queue.back().type == VrIpcMsgType::PresentFrame) {
                m_queue.back().payload = std::move(msg.payload);
            } else {
                if (m_queue.size() >= kMaxQueueDepth) {
                    // Drop the oldest queued PresentFrame to preserve SwapSet/control messages.
                    auto it = std::find_if(m_queue.begin(), m_queue.end(), [](const QueuedMsg& q) {
                        return q.type == VrIpcMsgType::PresentFrame;
                    });
                    if (it != m_queue.end()) {
                        m_queue.erase(it);
                    } else {
                        m_queue.pop_front();
                    }
                }
                m_queue.push_back(std::move(msg));
            }
        }
        m_qCv.notify_one();
        return true;
    }

private:
    static constexpr size_t kMaxQueueDepth = 256u;

    struct QueuedMsg {
        VrIpcMsgType type = VrIpcMsgType::Hello;
        std::vector<uint8_t> payload;
    };

    void ensure_worker_started_locked() {
        if (m_worker.joinable()) return;
        m_stop = false;
        m_worker = std::thread(&VrDriverIpcClient::worker_loop, this);
    }

    bool write_all_pipe(HANDLE h, const void* data, DWORD len) {
        const uint8_t* p = static_cast<const uint8_t*>(data);
        DWORD total = 0;
        while (total < len) {
            DWORD written = 0;
            if (!WriteFile(h, p + total, len - total, &written, nullptr) || written == 0) {
                return false;
            }
            total += written;
        }
        return true;
    }

    bool send_raw_pipe(HANDLE h, VrIpcMsgType type, const void* payload, uint32_t len) {
        VrIpcHeader hdr{};
        hdr.magic = kVrIpcMagic;
        hdr.version = kVrIpcVersion;
        hdr.type = static_cast<uint16_t>(type);
        hdr.payloadLen = len;
        hdr.seq = ++m_seq;
        if (!write_all_pipe(h, &hdr, sizeof(hdr))) return false;
        if (len > 0 && payload != nullptr) {
            if (!write_all_pipe(h, payload, len)) return false;
        }
        return true;
    }

    void close_pipe_worker() {
        std::lock_guard<std::mutex> plk(m_pipeMtx);
        if (m_pipe != INVALID_HANDLE_VALUE) {
            CloseHandle(m_pipe);
            m_pipe = INVALID_HANDLE_VALUE;
        }
    }

    HANDLE connect_pipe_if_due() {
        {
            std::lock_guard<std::mutex> plk(m_pipeMtx);
            if (m_pipe != INVALID_HANDLE_VALUE) return m_pipe;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now < m_nextRetryAt) return INVALID_HANDLE_VALUE;
        m_nextRetryAt = now + std::chrono::milliseconds(500);

        HANDLE h = CreateFileW(
            kVrIpcPipeName,
            GENERIC_READ | GENERIC_WRITE,
            0,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            return INVALID_HANDLE_VALUE;
        }
        DWORD mode = PIPE_READMODE_BYTE;
        SetNamedPipeHandleState(h, &mode, nullptr, nullptr);

        VrIpcHelloPayload hello{};
        hello.driverPid = GetCurrentProcessId();
        hello.protocolVersion = kVrIpcVersion;
        if (!send_raw_pipe(h, VrIpcMsgType::Hello, &hello, sizeof(hello))) {
            CloseHandle(h);
            return INVALID_HANDLE_VALUE;
        }
        {
            std::lock_guard<std::mutex> plk(m_pipeMtx);
            m_pipe = h;
        }
        return h;
    }

    void worker_loop() {
        while (true) {
            QueuedMsg msg{};
            bool hasMsg = false;
            {
                std::unique_lock<std::mutex> lk(m_qMtx);
                m_qCv.wait_for(lk, std::chrono::milliseconds(100), [&]() {
                    return m_stop || !m_queue.empty();
                });
                if (m_stop) break;
                if (!m_queue.empty()) {
                    msg = std::move(m_queue.front());
                    m_queue.pop_front();
                    hasMsg = true;
                }
            }
            HANDLE h = connect_pipe_if_due();
            if (!hasMsg) {
                continue;
            }
            if (h == INVALID_HANDLE_VALUE) {
                // Retry backoff active; keep SwapSet/control messages queued while dropping stale PresentFrame.
                if (msg.type != VrIpcMsgType::PresentFrame) {
                    std::lock_guard<std::mutex> lk(m_qMtx);
                    if (!m_stop && m_queue.size() < kMaxQueueDepth) {
                        m_queue.push_front(std::move(msg));
                    }
                }
                continue;
            }
            const void* data = msg.payload.empty() ? nullptr : msg.payload.data();
            if (!send_raw_pipe(h, msg.type, data, static_cast<uint32_t>(msg.payload.size()))) {
                close_pipe_worker();
                m_nextRetryAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
            }
        }
    }

    std::mutex m_qMtx;
    std::condition_variable m_qCv;
    std::deque<QueuedMsg> m_queue;
    std::thread m_worker;
    bool m_stop = false;

    std::mutex m_pipeMtx;
    HANDLE m_pipe = INVALID_HANDLE_VALUE;
    uint32_t m_seq = 0;
    std::chrono::steady_clock::time_point m_nextRetryAt{};
};

class Desk2XRHmdDriver final
    : public vr::ITrackedDeviceServerDriver,
      public vr::IVRDisplayComponent,
      public vr::IVRDriverDirectModeComponent {
public:
    Desk2XRHmdDriver(VrDriverIpcClient* ipc)
        : m_ipc(ipc) {}

    ~Desk2XRHmdDriver() {
        Deactivate();
    }

    bool is_activated() const noexcept {
        return m_activated.load(std::memory_order_acquire);
    }

    uint32_t object_id() const noexcept {
        return m_objectId;
    }

    VrQualityTierSpec current_tier_spec() const noexcept {
        return vr_quality_tier_spec(vr_quality_tier_from_u32(m_tierId.load(std::memory_order_acquire)));
    }

    void current_eye_dims(uint32_t& outW, uint32_t& outH) const noexcept {
        const VrQualityTierSpec spec = current_tier_spec();
        uint32_t w = spec.eyeWidth;
        uint32_t h = spec.eyeHeight;
        {
            std::lock_guard<std::mutex> lk(m_opticsMtx);
            if (m_eyeWidth >= 640u && m_eyeWidth <= 1920u &&
                m_eyeHeight >= 480u && m_eyeHeight <= 1920u) {
                w = m_eyeWidth;
                h = m_eyeHeight;
            }
        }
        outW = round_even(w);
        outH = round_even(h);
    }

    void compute_current_projection(float outLeft[4], float outRight[4], float& outIpd) const noexcept {
        VrShmOpticsSnapshot snap{};
        {
            std::lock_guard<std::mutex> lk(m_opticsMtx);
            snap = m_opticsSnap;
        }
        if (snap.opticsGen > 0u &&
            std::isfinite(snap.projTanHalfH) && snap.projTanHalfH > 0.10f &&
            std::isfinite(snap.projTanUp) && snap.projTanUp > 0.10f &&
            std::isfinite(snap.projTanDown) && snap.projTanDown > 0.10f) {
            const float ipd = std::isfinite(snap.ipdMeters) ? std::clamp(snap.ipdMeters, 0.045f, 0.085f) : kDefaultIpdMeters;
            const float ipdShift = (ipd * 0.5f) / kVrQuadDistanceMeters;
            // OpenVR ComposeProjection convention: pfTop = -tanDown, pfBottom = +tanUp.
            outLeft[0] = -snap.projTanHalfH + ipdShift;
            outLeft[1] =  snap.projTanHalfH + ipdShift;
            outLeft[2] = -snap.projTanDown;
            outLeft[3] =  snap.projTanUp;
            outRight[0] = -snap.projTanHalfH - ipdShift;
            outRight[1] =  snap.projTanHalfH - ipdShift;
            outRight[2] = -snap.projTanDown;
            outRight[3] =  snap.projTanUp;
            outIpd = ipd;
            return;
        }
        const VrProjectionResult fallback = vr_compute_projection_from_optics(VrOpticsParams{}, current_tier_spec().tier);
        std::memcpy(outLeft, fallback.leftEye, sizeof(fallback.leftEye));
        std::memcpy(outRight, fallback.rightEye, sizeof(fallback.rightEye));
        outIpd = fallback.ipdMeters;
    }

    void apply_tier_from_shm(const VrStateSlot& slot, const VrShmOpticsSnapshot& optics = VrShmOpticsSnapshot{}) noexcept {
        const VrQualityTierSpec spec = vr_quality_tier_spec(vr_quality_tier_from_u32(slot.sessionFlags.qualityTier));
        m_tierId.store(static_cast<uint32_t>(spec.tier), std::memory_order_release);
        m_targetFps.store(
            (slot.sessionFlags.targetFps >= 60u && slot.sessionFlags.targetFps <= 120u)
                ? slot.sessionFlags.targetFps
                : spec.fps,
            std::memory_order_release);
        std::lock_guard<std::mutex> lk(m_opticsMtx);
        if (slot.sessionFlags.eyeWidth >= 640u && slot.sessionFlags.eyeWidth <= 1920u &&
            slot.sessionFlags.eyeHeight >= 480u && slot.sessionFlags.eyeHeight <= 1920u) {
            m_eyeWidth = round_even(slot.sessionFlags.eyeWidth);
            m_eyeHeight = round_even(slot.sessionFlags.eyeHeight);
        } else {
            m_eyeWidth = round_even(spec.eyeWidth);
            m_eyeHeight = round_even(spec.eyeHeight);
        }
        if (optics.opticsGen > 0u) {
            m_opticsSnap = optics;
        }
    }

    void update_from_shm(const VrStateSlot& slot, const VrShmOpticsSnapshot& optics = VrShmOpticsSnapshot{}) {
        apply_tier_from_shm(slot, optics);
        m_lastPoseSeq.store(slot.poseSeq, std::memory_order_release);

        if (!m_activated.load(std::memory_order_acquire) || m_objectId == vr::k_unTrackedDeviceIndexInvalid) {
            return;
        }

        // Push updated per-device projection, IPD, and render size live to SteamVR.
        uint32_t curEyeW = 0u, curEyeH = 0u;
        current_eye_dims(curEyeW, curEyeH);
        uint32_t curOptGen = 0u;
        {
            std::lock_guard<std::mutex> lk(m_opticsMtx);
            curOptGen = m_opticsSnap.opticsGen;
        }
        const bool optGenChanged = (curOptGen > 0u && curOptGen != m_appliedOpticsGen);
        const bool dimsChanged = (curEyeW != m_appliedEyeW || curEyeH != m_appliedEyeH);
        if (optGenChanged || dimsChanged) {
            float projL[4]{}, projR[4]{}, ipd = kDefaultIpdMeters;
            compute_current_projection(projL, projR, ipd);
            vr::HmdRect2_t rectL{};
            rectL.vTopLeft.v[0] = projL[0];
            rectL.vTopLeft.v[1] = projL[2];
            rectL.vBottomRight.v[0] = projL[1];
            rectL.vBottomRight.v[1] = projL[3];
            vr::HmdRect2_t rectR{};
            rectR.vTopLeft.v[0] = projR[0];
            rectR.vTopLeft.v[1] = projR[2];
            rectR.vBottomRight.v[0] = projR[1];
            rectR.vBottomRight.v[1] = projR[3];
            vr::HmdMatrix34_t eyeL{};
            eyeL.m[0][0] = 1.0f; eyeL.m[1][1] = 1.0f; eyeL.m[2][2] = 1.0f;
            eyeL.m[0][3] = -ipd * 0.5f;
            vr::HmdMatrix34_t eyeR{};
            eyeR.m[0][0] = 1.0f; eyeR.m[1][1] = 1.0f; eyeR.m[2][2] = 1.0f;
            eyeR.m[0][3] =  ipd * 0.5f;
            if (auto* props = vr::VRProperties()) {
                props->SetFloatProperty(m_propContainer, vr::Prop_UserIpdMeters_Float, ipd);
            }
            if (auto* host = vr::VRServerDriverHost()) {
                host->SetDisplayEyeToHead(m_objectId, eyeL, eyeR);
                host->SetDisplayProjectionRaw(m_objectId, rectL, rectR);
                if (dimsChanged) {
                    host->SetRecommendedRenderTargetSize(m_objectId, curEyeW, curEyeH);
                }
            }
            if (vr::VRDriverLog()) {
                constexpr double kRadToDeg = 57.2957795130823208768;
                const float hDeg = static_cast<float>((std::atan(projL[1] - ((ipd * 0.5f) / kVrQuadDistanceMeters)) +
                                                       std::atan(-projL[0] + ((ipd * 0.5f) / kVrQuadDistanceMeters))) * kRadToDeg);
                const float vDeg = static_cast<float>((std::atan(projL[3]) + std::atan(-projL[2])) * kRadToDeg);
                char msg[192]{};
                std::snprintf(msg, sizeof(msg),
                              "[desk2xr] optics updated gen=%u fov=%.1fx%.1fdeg ipd=%.1fmm eye=%ux%u\n",
                              curOptGen, hDeg, vDeg, ipd * 1000.0f, curEyeW, curEyeH);
                vr::VRDriverLog()->Log(msg);
            }
            m_appliedOpticsGen = curOptGen;
            m_appliedEyeW = curEyeW;
            m_appliedEyeH = curEyeH;
        }

        const bool connected = (slot.sessionFlags.hmdConnected != 0u);
        const uint64_t nowNs = vr_monotonic_now_ns();
        const bool seqChanged = (slot.poseSeq != m_lastSubmittedPoseSeq);
        const bool connChanged = (connected != m_lastConnectedState);
        const bool keepaliveDue = (m_lastPoseSubmitNs == 0ULL) || ((nowNs - m_lastPoseSubmitNs) >= 20000000ULL);
        if (!seqChanged && !connChanged && !keepaliveDue) {
            return;
        }
        m_lastSubmittedPoseSeq = slot.poseSeq;
        m_lastConnectedState = connected;
        m_lastPoseSubmitNs = nowNs;

        vr::DriverPose_t pose{};
        pose.poseTimeOffset = 0.0;
        pose.qWorldFromDriverRotation = { 1.0, 0.0, 0.0, 0.0 };
        pose.qDriverFromHeadRotation = { 1.0, 0.0, 0.0, 0.0 };
        pose.vecPosition[0] = static_cast<double>(slot.hmdPose[0]);
        pose.vecPosition[1] = static_cast<double>(slot.hmdPose[1]);
        pose.vecPosition[2] = static_cast<double>(slot.hmdPose[2]);
        pose.qRotation = shm_quat_to_openvr(&slot.hmdPose[3]);
        // Rely on exact sampled pose + client-side display reprojection instead of noisy extrapolation.
        pose.vecAngularVelocity[0] = 0.0;
        pose.vecAngularVelocity[1] = 0.0;
        pose.vecAngularVelocity[2] = 0.0;
        pose.vecVelocity[0] = 0.0;
        pose.vecVelocity[1] = 0.0;
        pose.vecVelocity[2] = 0.0;
        pose.result = vr::TrackingResult_Running_OK;
        pose.poseIsValid = true;
        pose.willDriftInYaw = false;
        pose.shouldApplyHeadModel = false;
        pose.deviceIsConnected = connected;

        vr::VRServerDriverHost()->TrackedDevicePoseUpdated(m_objectId, pose, sizeof(pose));
    }

    // ---------------- ITrackedDeviceServerDriver ----------------

    vr::EVRInitError Activate(uint32_t unObjectId) override {
        m_objectId = unObjectId;
        m_propContainer = vr::VRProperties()->TrackedDeviceToPropertyContainer(m_objectId);

        if (!ensure_d3d_device()) {
            m_objectId = vr::k_unTrackedDeviceIndexInvalid;
            return vr::VRInitError_Driver_Failed;
        }

        uint64_t adapterLuid = 0ULL;
        {
            std::lock_guard<std::mutex> lk(m_d3dMtx);
            if (m_d3dDevice) {
                ComPtr<IDXGIDevice> dxgiDev;
                if (SUCCEEDED(m_d3dDevice.As(&dxgiDev)) && dxgiDev) {
                    ComPtr<IDXGIAdapter> adapter;
                    if (SUCCEEDED(dxgiDev->GetAdapter(adapter.GetAddressOf())) && adapter) {
                        DXGI_ADAPTER_DESC adDesc{};
                        if (SUCCEEDED(adapter->GetDesc(&adDesc))) {
                            std::memcpy(&adapterLuid, &adDesc.AdapterLuid, sizeof(adapterLuid));
                        }
                    }
                }
            }
        }

        float initProjL[4]{}, initProjR[4]{}, initIpd = kDefaultIpdMeters;
        compute_current_projection(initProjL, initProjR, initIpd);
        uint32_t initEyeW = 0u, initEyeH = 0u;
        current_eye_dims(initEyeW, initEyeH);
        const float fps = static_cast<float>(m_targetFps.load(std::memory_order_acquire));
        auto* props = vr::VRProperties();
        props->SetStringProperty(m_propContainer, vr::Prop_ModelNumber_String, "Desk2XR Virtual HMD");
        props->SetStringProperty(m_propContainer, vr::Prop_SerialNumber_String, kHmdSerial);
        props->SetStringProperty(m_propContainer, vr::Prop_ManufacturerName_String, "Desk2XR");
        props->SetStringProperty(m_propContainer, vr::Prop_RenderModelName_String, "{desk2xr}desk2xr_hand");
        props->SetFloatProperty(m_propContainer, vr::Prop_DisplayFrequency_Float, fps);
        props->SetFloatProperty(m_propContainer, vr::Prop_SecondsFromVsyncToPhotons_Float, 0.0f);
        props->SetFloatProperty(m_propContainer, vr::Prop_UserIpdMeters_Float, initIpd);
        props->SetBoolProperty(m_propContainer, vr::Prop_IsOnDesktop_Bool, false);
        props->SetUint64Property(m_propContainer, vr::Prop_CurrentUniverseId_Uint64, 2);
        props->SetBoolProperty(m_propContainer, vr::Prop_DriverDirectModeSendsVsyncEvents_Bool, true);
        props->SetBoolProperty(m_propContainer, vr::Prop_HasDriverDirectModeComponent_Bool, true);
        if (adapterLuid != 0ULL) {
            props->SetUint64Property(m_propContainer, vr::Prop_GraphicsAdapterLuid_Uint64, adapterLuid);
        }
        {
            std::lock_guard<std::mutex> lk(m_opticsMtx);
            m_appliedOpticsGen = m_opticsSnap.opticsGen;
        }
        m_appliedEyeW = initEyeW;
        m_appliedEyeH = initEyeH;

        m_activated.store(true, std::memory_order_release);
        start_vsync_thread();
        return vr::VRInitError_None;
    }

    void Deactivate() override {
        if (!m_activated.exchange(false, std::memory_order_acq_rel)) {
            return;
        }
        stop_vsync_thread();
        destroy_all_swap_sets_locked_wrapper();
        {
            std::lock_guard<std::mutex> lk(m_d3dMtx);
            m_openedSyncMutexes.clear();
            m_d3dCtx.Reset();
            m_d3dDevice.Reset();
        }
        m_objectId = vr::k_unTrackedDeviceIndexInvalid;
        m_propContainer = vr::k_ulInvalidPropertyContainer;
    }

    void EnterStandby() override {}

    void* GetComponent(const char* pchComponentNameAndVersion) override {
        if (!pchComponentNameAndVersion) return nullptr;
        if (std::strcmp(pchComponentNameAndVersion, vr::IVRDisplayComponent_Version) == 0) {
            return static_cast<vr::IVRDisplayComponent*>(this);
        }
        if (std::strcmp(pchComponentNameAndVersion, vr::IVRDriverDirectModeComponent_Version) == 0) {
            return static_cast<vr::IVRDriverDirectModeComponent*>(this);
        }
        return nullptr;
    }

    void DebugRequest(const char* pchRequest, char* pchResponseBuffer, uint32_t unResponseBufferSize) override {
        (void)pchRequest;
        if (pchResponseBuffer && unResponseBufferSize > 0) {
            pchResponseBuffer[0] = '\0';
        }
    }

    vr::DriverPose_t GetPose() override {
        vr::DriverPose_t pose{};
        pose.qWorldFromDriverRotation = { 1.0, 0.0, 0.0, 0.0 };
        pose.qDriverFromHeadRotation = { 1.0, 0.0, 0.0, 0.0 };
        pose.qRotation = { 1.0, 0.0, 0.0, 0.0 };
        pose.result = vr::TrackingResult_Running_OK;
        pose.poseIsValid = true;
        pose.deviceIsConnected = m_activated.load(std::memory_order_acquire);
        return pose;
    }

    // ---------------- IVRDisplayComponent ----------------

    void GetWindowBounds(int32_t* pnX, int32_t* pnY, uint32_t* pnWidth, uint32_t* pnHeight) override {
        uint32_t ew = 0u, eh = 0u;
        current_eye_dims(ew, eh);
        if (pnX) *pnX = 0;
        if (pnY) *pnY = 0;
        if (pnWidth) *pnWidth = ew * 2u;
        if (pnHeight) *pnHeight = eh;
    }

    bool IsDisplayOnDesktop() override { return false; }
    bool IsDisplayRealDisplay() override { return false; }

    void GetRecommendedRenderTargetSize(uint32_t* pnWidth, uint32_t* pnHeight) override {
        uint32_t ew = 0u, eh = 0u;
        current_eye_dims(ew, eh);
        // Advertise the base per-eye encode resolution (1.0x) instead of pre-multiplying
        // by overscanScale. SteamVR Auto resolution scales this baseline for GPU headroom,
        // while GetProjectionRaw() retains overscanScale for ATW black-edge protection.
        if (pnWidth) *pnWidth = ew;
        if (pnHeight) *pnHeight = eh;
    }

    void GetEyeOutputViewport(vr::EVREye eEye, uint32_t* pnX, uint32_t* pnY, uint32_t* pnWidth, uint32_t* pnHeight) override {
        uint32_t ew = 0u, eh = 0u;
        current_eye_dims(ew, eh);
        if (pnY) *pnY = 0;
        if (pnWidth) *pnWidth = ew;
        if (pnHeight) *pnHeight = eh;
        if (pnX) *pnX = (eEye == vr::Eye_Left) ? 0u : ew;
    }

    void GetProjectionRaw(vr::EVREye eEye, float* pfLeft, float* pfRight, float* pfTop, float* pfBottom) override {
        float projL[4]{}, projR[4]{}, ipd = kDefaultIpdMeters;
        compute_current_projection(projL, projR, ipd);
        (void)ipd;
        const float* p = (eEye == vr::Eye_Left) ? projL : projR;
        if (pfLeft) *pfLeft = p[0];
        if (pfRight) *pfRight = p[1];
        if (pfTop) *pfTop = p[2];
        if (pfBottom) *pfBottom = p[3];
    }

    vr::DistortionCoordinates_t ComputeDistortion(vr::EVREye eEye, float fU, float fV) override {
        (void)eEye;
        vr::DistortionCoordinates_t out{};
        out.rfRed[0] = out.rfGreen[0] = out.rfBlue[0] = fU;
        out.rfRed[1] = out.rfGreen[1] = out.rfBlue[1] = fV;
        return out;
    }

    bool ComputeInverseDistortion(vr::HmdVector2_t* pResult, vr::EVREye eEye, uint32_t unChannel, float fU, float fV) override {
        (void)eEye;
        (void)unChannel;
        if (!pResult) return false;
        pResult->v[0] = fU;
        pResult->v[1] = fV;
        return true;
    }

    // ---------------- IVRDriverDirectModeComponent ----------------

    void CreateSwapTextureSet(
        uint32_t unPid,
        const SwapTextureSetDesc_t* pSwapTextureSetDesc,
        SwapTextureSet_t* pOutSwapTextureSet) override {
        if (!pOutSwapTextureSet) return;
        std::memset(pOutSwapTextureSet, 0, sizeof(*pOutSwapTextureSet));
        if (!pSwapTextureSetDesc || !ensure_d3d_device()) return;

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = pSwapTextureSetDesc->nWidth;
        desc.Height = pSwapTextureSetDesc->nHeight;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = static_cast<DXGI_FORMAT>(pSwapTextureSetDesc->nFormat);
        desc.SampleDesc.Count = std::max<uint32_t>(1u, pSwapTextureSetDesc->nSampleCount);
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;

        SwapTextureSetRecord rec{};
        rec.ownerPid = unPid;
        rec.width = pSwapTextureSetDesc->nWidth;
        rec.height = pSwapTextureSetDesc->nHeight;
        rec.format = pSwapTextureSetDesc->nFormat;
        rec.sampleCount = desc.SampleDesc.Count;
        rec.nextIndex = 0u;

        {
            std::lock_guard<std::mutex> lk(m_d3dMtx);
            if (!m_d3dDevice) return;
            for (uint32_t i = 0; i < kSwapTextureCount; ++i) {
                HRESULT hr = m_d3dDevice->CreateTexture2D(&desc, nullptr, rec.textures[i].GetAddressOf());
                if (FAILED(hr) || !rec.textures[i]) return;
                ComPtr<IDXGIResource> dxgiRes;
                hr = rec.textures[i].As(&dxgiRes);
                if (FAILED(hr) || !dxgiRes) return;
                HANDLE sharedHandle = nullptr;
                hr = dxgiRes->GetSharedHandle(&sharedHandle);
                if (FAILED(hr) || !sharedHandle) return;
                rec.handles[i] = static_cast<vr::SharedTextureHandle_t>(reinterpret_cast<uintptr_t>(sharedHandle));
                pOutSwapTextureSet->rSharedTextureHandles[i] = rec.handles[i];
            }
        }
        pOutSwapTextureSet->unTextureFlags = 0u;

        const vr::SharedTextureHandle_t primaryKey = rec.handles[0];
        VrIpcSwapSetPayload ipcMsg{};
        ipcMsg.ownerPid = rec.ownerPid;
        ipcMsg.width = rec.width;
        ipcMsg.height = rec.height;
        ipcMsg.format = rec.format;
        ipcMsg.sampleCount = rec.sampleCount;
        ipcMsg.textureFlags = 0u;
        for (uint32_t i = 0; i < kSwapTextureCount; ++i) {
            ipcMsg.handles[i] = static_cast<uint64_t>(rec.handles[i]);
        }

        {
            std::lock_guard<std::mutex> lk(m_swapMtx);
            m_swapSets[primaryKey] = std::move(rec);
        }
        if (m_ipc) {
            m_ipc->ensure_connected();
            m_ipc->send(VrIpcMsgType::SwapSetCreated, &ipcMsg, sizeof(ipcMsg));
        }
    }

    void DestroySwapTextureSet(vr::SharedTextureHandle_t sharedTextureHandle) override {
        if (!sharedTextureHandle) return;
        uint32_t ownerPid = 0;
        bool found = false;
        {
            std::lock_guard<std::mutex> lk(m_swapMtx);
            for (auto it = m_swapSets.begin(); it != m_swapSets.end(); ++it) {
                for (uint32_t i = 0; i < kSwapTextureCount; ++i) {
                    if (it->second.handles[i] == sharedTextureHandle) {
                        ownerPid = it->second.ownerPid;
                        m_swapSets.erase(it);
                        found = true;
                        break;
                    }
                }
                if (found) break;
            }
        }
        if (found && m_ipc) {
            VrIpcSwapSetDestroyedPayload msg{};
            msg.handle = static_cast<uint64_t>(sharedTextureHandle);
            msg.ownerPid = ownerPid;
            msg.allForPid = 0u;
            m_ipc->send(VrIpcMsgType::SwapSetDestroyed, &msg, sizeof(msg));
        }
    }

    void DestroyAllSwapTextureSets(uint32_t unPid) override {
        {
            std::lock_guard<std::mutex> lk(m_swapMtx);
            for (auto it = m_swapSets.begin(); it != m_swapSets.end();) {
                if (it->second.ownerPid == unPid) {
                    it = m_swapSets.erase(it);
                } else {
                    ++it;
                }
            }
        }
        if (m_ipc) {
            VrIpcSwapSetDestroyedPayload msg{};
            msg.handle = 0ULL;
            msg.ownerPid = unPid;
            msg.allForPid = 1u;
            m_ipc->send(VrIpcMsgType::SwapSetDestroyed, &msg, sizeof(msg));
        }
    }

    void GetNextSwapTextureSetIndex(vr::SharedTextureHandle_t sharedTextureHandles[2], uint32_t (*pIndices)[2]) override {
        if (!pIndices) return;
        std::lock_guard<std::mutex> lk(m_swapMtx);
        for (int eye = 0; eye < 2; ++eye) {
            if (eye == 1 && sharedTextureHandles && sharedTextureHandles[1] == sharedTextureHandles[0]) {
                (*pIndices)[1] = (*pIndices)[0];
                continue;
            }
            const vr::SharedTextureHandle_t h = sharedTextureHandles ? sharedTextureHandles[eye] : 0;
            uint32_t nextIdx = 0u;
            if (h != 0) {
                auto it = m_swapSets.find(h);
                if (it != m_swapSets.end()) {
                    nextIdx = (it->second.nextIndex + 1u) % kSwapTextureCount;
                    it->second.nextIndex = nextIdx;
                } else {
                    for (auto& kv : m_swapSets) {
                        bool match = false;
                        for (uint32_t j = 0; j < kSwapTextureCount; ++j) {
                            if (kv.second.handles[j] == h) {
                                match = true;
                                break;
                            }
                        }
                        if (match) {
                            nextIdx = (kv.second.nextIndex + 1u) % kSwapTextureCount;
                            kv.second.nextIndex = nextIdx;
                            break;
                        }
                    }
                }
            }
            (*pIndices)[eye] = nextIdx;
        }
    }

    void SubmitLayer(const SubmitLayerPerEye_t (&perEye)[2]) override {
        std::lock_guard<std::mutex> lk(m_layerMtx);
        if (m_layerCount < kVrMaxSubmitLayers) {
            m_layers[m_layerCount][0] = perEye[0];
            m_layers[m_layerCount][1] = perEye[1];
            ++m_layerCount;
        }
    }

    void Present(vr::SharedTextureHandle_t syncTexture) override {
        // Release SteamVR's keyed mutex and flush immediately so the GPU release fence
        // reaches vrcompositor before the next frame begins (prevents WAIT_TIMEOUT / 0x887a0001).
        ComPtr<IDXGIKeyedMutex> km = acquire_cached_sync_mutex(syncTexture);
        if (km) {
            const HRESULT acqHr = km->AcquireSync(0, kDefaultKeyedMutexTimeoutMs);
            if (acqHr == S_OK || acqHr == WAIT_ABANDONED) {
                km->ReleaseSync(0);
                std::lock_guard<std::mutex> lk(m_d3dMtx);
                if (m_d3dCtx) {
                    m_d3dCtx->Flush();
                }
            }
        }

        {
            std::lock_guard<std::mutex> tlk(m_timingMtx);
            m_timingTracker.on_present(vr_monotonic_now_ns(), m_targetFps.load(std::memory_order_acquire));
        }

        VrIpcPresentPayload msg{};
        msg.syncHandle = static_cast<uint64_t>(syncTexture);
        msg.poseSeq = m_lastPoseSeq.load(std::memory_order_acquire);
        msg.frameIndex = ++m_frameIndex;
        {
            std::lock_guard<std::mutex> lk(m_layerMtx);
            const uint32_t count = std::min<uint32_t>(m_layerCount, kVrMaxSubmitLayers);
            msg.layerCount = count;
            for (uint32_t i = 0; i < count; ++i) {
                const auto& l = m_layers[i][0];
                const auto& r = m_layers[i][1];
                msg.layers[i].leftHandle = static_cast<uint64_t>(l.hTexture);
                msg.layers[i].rightHandle = static_cast<uint64_t>(r.hTexture);
                msg.layers[i].leftBounds[0] = l.bounds.uMin;
                msg.layers[i].leftBounds[1] = l.bounds.uMax;
                msg.layers[i].leftBounds[2] = l.bounds.vMin;
                msg.layers[i].leftBounds[3] = l.bounds.vMax;
                msg.layers[i].rightBounds[0] = r.bounds.uMin;
                msg.layers[i].rightBounds[1] = r.bounds.uMax;
                msg.layers[i].rightBounds[2] = r.bounds.vMin;
                msg.layers[i].rightBounds[3] = r.bounds.vMax;
            }
            if (count > 0) {
                msg.leftHandle = static_cast<uint64_t>(m_layers[0][0].hTexture);
                msg.rightHandle = static_cast<uint64_t>(m_layers[0][1].hTexture);
                msg.predictionSec = m_layers[0][0].flHmdPosePredictionTimeInSecondsFromNow;
                for (int r = 0; r < 3; ++r) {
                    for (int c = 0; c < 4; ++c) {
                        msg.hmdPoseMat34[r * 4 + c] = m_layers[0][0].mHmdPose.m[r][c];
                    }
                }
            }
            m_layerCount = 0u;
        }
        if (m_ipc) {
            m_ipc->ensure_connected();
            m_ipc->send(VrIpcMsgType::PresentFrame, &msg, sizeof(msg));
        }

        m_lastPresentTime = std::chrono::steady_clock::now();
    }

    void PostPresent(const Throttling_t* pThrottling) override {
        (void)pThrottling;
        // m_vsyncThread already drives exact target-Hz VsyncEvent pacing.
    }

    void GetFrameTiming(vr::DriverDirectMode_FrameTiming* pFrameTiming) override {
        if (!pFrameTiming) return;
        const uint32_t sz = pFrameTiming->m_nSize;
        pFrameTiming->m_nReprojectionFlags = 0u;
        if (sz >= sizeof(vr::DriverDirectMode_FrameTiming)) {
            std::lock_guard<std::mutex> tlk(m_timingMtx);
            pFrameTiming->m_nNumFramePresents = m_timingTracker.num_frame_presents();
            pFrameTiming->m_nNumMisPresented = 0u;
            pFrameTiming->m_nNumDroppedFrames = m_timingTracker.num_dropped_frames();
        }
    }

private:
    struct SwapTextureSetRecord {
        uint32_t ownerPid = 0;
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t format = 0;
        uint32_t sampleCount = 1;
        uint32_t nextIndex = 0;
        vr::SharedTextureHandle_t handles[kSwapTextureCount]{};
        ComPtr<ID3D11Texture2D> textures[kSwapTextureCount];
    };

    bool ensure_d3d_device() {
        std::lock_guard<std::mutex> lk(m_d3dMtx);
        if (m_d3dDevice) return true;
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
        D3D_FEATURE_LEVEL obtained = D3D_FEATURE_LEVEL_11_0;
        HRESULT hr = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            flags,
            levels,
            ARRAYSIZE(levels),
            D3D11_SDK_VERSION,
            m_d3dDevice.GetAddressOf(),
            &obtained,
            m_d3dCtx.GetAddressOf());
        if (SUCCEEDED(hr) && m_d3dDevice) {
            ComPtr<IDXGIDevice> dxgiDev;
            if (SUCCEEDED(m_d3dDevice.As(&dxgiDev)) && dxgiDev) {
                // Best-effort high GPU priority so Flush() is not starved behind heavy game uploads.
                dxgiDev->SetGPUThreadPriority(7);
            }
            return true;
        }
        return false;
    }

    ComPtr<IDXGIKeyedMutex> acquire_cached_sync_mutex(vr::SharedTextureHandle_t syncTexture) {
        if (!syncTexture) return nullptr;
        std::lock_guard<std::mutex> lk(m_d3dMtx);
        auto it = m_openedSyncMutexes.find(syncTexture);
        if (it != m_openedSyncMutexes.end()) {
            return it->second;
        }
        if (!m_d3dDevice) return nullptr;
        ComPtr<IDXGIKeyedMutex> km;
        HANDLE rawHandle = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(syncTexture));
        HRESULT hr = m_d3dDevice->OpenSharedResource(rawHandle, __uuidof(IDXGIKeyedMutex), reinterpret_cast<void**>(km.GetAddressOf()));
        if (SUCCEEDED(hr) && km) {
            if (m_openedSyncMutexes.size() >= 16u) {
                m_openedSyncMutexes.clear();
            }
            m_openedSyncMutexes[syncTexture] = km;
            return km;
        }
        return nullptr;
    }

    void destroy_all_swap_sets_locked_wrapper() {
        std::lock_guard<std::mutex> lk(m_swapMtx);
        m_swapSets.clear();
    }

    void start_vsync_thread() {
        stop_vsync_thread();
        {
            std::lock_guard<std::mutex> tlk(m_timingMtx);
            m_timingTracker.reset();
        }
        m_vsyncStopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        m_vsyncStop.store(false, std::memory_order_release);
        m_vsyncThread = std::thread([this]() {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
            HANDLE hTimer = CreateWaitableTimerExW(
                nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
            uint64_t nextTickNs = vr_monotonic_now_ns();
            while (!m_vsyncStop.load(std::memory_order_acquire)) {
                const uint32_t fps = std::clamp<uint32_t>(m_targetFps.load(std::memory_order_acquire), 30u, 120u);
                const uint64_t periodNs = 1000000000ULL / fps;
                nextTickNs += periodNs;
                if (m_activated.load(std::memory_order_acquire) && vr::VRServerDriverHost()) {
                    vr::VRServerDriverHost()->VsyncEvent(0.0);
                }
                const uint64_t nowNs = vr_monotonic_now_ns();
                if (nextTickNs > nowNs) {
                    const uint64_t waitNs = nextTickNs - nowNs;
                    if (hTimer && m_vsyncStopEvent) {
                        LARGE_INTEGER due{};
                        due.QuadPart = -static_cast<LONGLONG>(std::max<uint64_t>(1ULL, waitNs / 100ULL));
                        if (SetWaitableTimer(hTimer, &due, 0, nullptr, nullptr, FALSE)) {
                            HANDLE waits[2] = { m_vsyncStopEvent, hTimer };
                            WaitForMultipleObjects(2, waits, FALSE, 50u);
                        }
                    } else if (m_vsyncStopEvent) {
                        const DWORD waitMs = static_cast<DWORD>(std::min<uint64_t>(50ULL, waitNs / 1000000ULL));
                        WaitForSingleObject(m_vsyncStopEvent, waitMs);
                    } else {
                        std::this_thread::sleep_for(std::chrono::nanoseconds(waitNs));
                    }
                } else {
                    nextTickNs = nowNs;
                }
            }
            if (hTimer) {
                CloseHandle(hTimer);
            }
        });
    }

    void stop_vsync_thread() {
        m_vsyncStop.store(true, std::memory_order_release);
        if (m_vsyncStopEvent) {
            SetEvent(m_vsyncStopEvent);
        }
        if (m_vsyncThread.joinable()) {
            m_vsyncThread.join();
        }
        if (m_vsyncStopEvent) {
            CloseHandle(m_vsyncStopEvent);
            m_vsyncStopEvent = nullptr;
        }
    }

    VrDriverIpcClient* m_ipc = nullptr;
    std::atomic<uint32_t> m_tierId{ static_cast<uint32_t>(VrQualityTier::Standard) };
    std::atomic<uint32_t> m_targetFps{ 72u };
    mutable std::mutex m_opticsMtx;
    VrShmOpticsSnapshot m_opticsSnap{};
    uint32_t m_eyeWidth = 1600u;
    uint32_t m_eyeHeight = 1000u;
    uint32_t m_appliedOpticsGen = 0u;
    uint32_t m_appliedEyeW = 0u;
    uint32_t m_appliedEyeH = 0u;
    std::atomic<uint32_t> m_lastPoseSeq{ 0u };
    uint32_t m_lastSubmittedPoseSeq = 0u;
    uint64_t m_lastPoseSubmitNs = 0ULL;
    bool m_lastConnectedState = false;
    std::atomic<bool> m_activated{ false };
    uint32_t m_objectId = vr::k_unTrackedDeviceIndexInvalid;
    vr::PropertyContainerHandle_t m_propContainer = vr::k_ulInvalidPropertyContainer;

    std::mutex m_d3dMtx;
    ComPtr<ID3D11Device> m_d3dDevice;
    ComPtr<ID3D11DeviceContext> m_d3dCtx;
    std::unordered_map<vr::SharedTextureHandle_t, ComPtr<IDXGIKeyedMutex>> m_openedSyncMutexes;

    std::mutex m_swapMtx;
    std::unordered_map<vr::SharedTextureHandle_t, SwapTextureSetRecord> m_swapSets;

    std::mutex m_layerMtx;
    SubmitLayerPerEye_t m_layers[kVrMaxSubmitLayers][2]{};
    uint32_t m_layerCount = 0;

    uint32_t m_frameIndex = 0;
    std::chrono::steady_clock::time_point m_lastPresentTime{};

    std::mutex m_timingMtx;
    VrDirectModeTimingTracker m_timingTracker;

    std::atomic<bool> m_vsyncStop{ false };
    HANDLE m_vsyncStopEvent = nullptr;
    std::thread m_vsyncThread;
};

class Desk2XRControllerDriver final : public vr::ITrackedDeviceServerDriver {
public:
    explicit Desk2XRControllerDriver(bool isRight)
        : m_isRight(isRight),
          m_serial(isRight ? kCtrlRightSerial : kCtrlLeftSerial) {}

    ~Desk2XRControllerDriver() {
        Deactivate();
    }

    bool is_activated() const noexcept {
        return m_activated.load(std::memory_order_acquire);
    }

    uint32_t object_id() const noexcept {
        return m_objectId;
    }

    bool has_active_throw_assist() const noexcept {
        return m_velEstimator.has_active_assist();
    }

    void set_role_hint(bool optOut) {
        if (!m_activated.load(std::memory_order_acquire) || m_propContainer == vr::k_ulInvalidPropertyContainer) {
            return;
        }
        const int32_t target = optOut
            ? static_cast<int32_t>(vr::TrackedControllerRole_OptOut)
            : static_cast<int32_t>(m_isRight ? vr::TrackedControllerRole_RightHand : vr::TrackedControllerRole_LeftHand);
        if (target == m_lastRoleHint) return;
        m_lastRoleHint = target;
        vr::VRProperties()->SetInt32Property(m_propContainer, vr::Prop_ControllerRoleHint_Int32, target);
    }

    vr::EVRInitError Activate(uint32_t unObjectId) override {
        m_objectId = unObjectId;
        m_propContainer = vr::VRProperties()->TrackedDeviceToPropertyContainer(m_objectId);

        auto* props = vr::VRProperties();
        props->SetStringProperty(
            m_propContainer, vr::Prop_ModelNumber_String,
            m_isRight ? "Desk2XR Virtual Controller Right" : "Desk2XR Virtual Controller Left");
        props->SetStringProperty(m_propContainer, vr::Prop_SerialNumber_String, m_serial);
        props->SetStringProperty(m_propContainer, vr::Prop_ManufacturerName_String, "Desk2XR");
        props->SetStringProperty(m_propContainer, vr::Prop_RenderModelName_String, "{desk2xr}desk2xr_hand");
        props->SetStringProperty(m_propContainer, vr::Prop_ControllerType_String, "knuckles");
        props->SetStringProperty(
            m_propContainer, vr::Prop_InputProfilePath_String,
            "{indexcontroller}/input/index_controller_profile.json");
        props->SetInt32Property(
            m_propContainer, vr::Prop_ControllerRoleHint_Int32,
            m_isRight ? vr::TrackedControllerRole_RightHand : vr::TrackedControllerRole_LeftHand);

        auto* inp = vr::VRDriverInput();
        inp->CreateScalarComponent(m_propContainer, "/input/thumbstick/x", &m_thumbX, vr::VRScalarType_Absolute, vr::VRScalarUnits_NormalizedTwoSided);
        inp->CreateScalarComponent(m_propContainer, "/input/thumbstick/y", &m_thumbY, vr::VRScalarType_Absolute, vr::VRScalarUnits_NormalizedTwoSided);
        inp->CreateBooleanComponent(m_propContainer, "/input/thumbstick/click", &m_thumbClick);
        inp->CreateBooleanComponent(m_propContainer, "/input/thumbstick/touch", &m_thumbTouch);
        inp->CreateScalarComponent(m_propContainer, "/input/trigger/value", &m_triggerValue, vr::VRScalarType_Absolute, vr::VRScalarUnits_NormalizedOneSided);
        inp->CreateBooleanComponent(m_propContainer, "/input/trigger/click", &m_triggerClick);
        inp->CreateBooleanComponent(m_propContainer, "/input/trigger/touch", &m_triggerTouch);
        inp->CreateScalarComponent(m_propContainer, "/input/grip/value", &m_gripValue, vr::VRScalarType_Absolute, vr::VRScalarUnits_NormalizedOneSided);
        inp->CreateScalarComponent(m_propContainer, "/input/grip/force", &m_gripForce, vr::VRScalarType_Absolute, vr::VRScalarUnits_NormalizedOneSided);
        inp->CreateBooleanComponent(m_propContainer, "/input/grip/touch", &m_gripTouch);
        inp->CreateBooleanComponent(m_propContainer, "/input/a/click", &m_btnAClick);
        inp->CreateBooleanComponent(m_propContainer, "/input/a/touch", &m_btnATouch);
        inp->CreateBooleanComponent(m_propContainer, "/input/b/click", &m_btnBClick);
        inp->CreateBooleanComponent(m_propContainer, "/input/b/touch", &m_btnBTouch);
        inp->CreateBooleanComponent(m_propContainer, "/input/system/click", &m_btnSysClick);
        inp->CreateBooleanComponent(m_propContainer, "/input/system/touch", &m_btnSysTouch);
        inp->CreateScalarComponent(m_propContainer, "/input/trackpad/x", &m_trackpadX, vr::VRScalarType_Absolute, vr::VRScalarUnits_NormalizedTwoSided);
        inp->CreateScalarComponent(m_propContainer, "/input/trackpad/y", &m_trackpadY, vr::VRScalarType_Absolute, vr::VRScalarUnits_NormalizedTwoSided);
        inp->CreateBooleanComponent(m_propContainer, "/input/trackpad/touch", &m_trackpadTouch);
        inp->CreateScalarComponent(m_propContainer, "/input/trackpad/force", &m_trackpadForce, vr::VRScalarType_Absolute, vr::VRScalarUnits_NormalizedOneSided);
        inp->CreateScalarComponent(m_propContainer, "/input/finger/index", &m_fingerIndex, vr::VRScalarType_Absolute, vr::VRScalarUnits_NormalizedOneSided);
        inp->CreateScalarComponent(m_propContainer, "/input/finger/middle", &m_fingerMiddle, vr::VRScalarType_Absolute, vr::VRScalarUnits_NormalizedOneSided);
        inp->CreateScalarComponent(m_propContainer, "/input/finger/ring", &m_fingerRing, vr::VRScalarType_Absolute, vr::VRScalarUnits_NormalizedOneSided);
        inp->CreateScalarComponent(m_propContainer, "/input/finger/pinky", &m_fingerPinky, vr::VRScalarType_Absolute, vr::VRScalarUnits_NormalizedOneSided);
        inp->CreateHapticComponent(m_propContainer, "/output/haptic", &m_hapticHandle);

        VrBonePose gripPose31[kVrOpenVrBoneCount]{};
        vr_build_31_skeleton_from_angles(vr_make_neutral_finger_angles(), m_isRight, gripPose31);
        vr::VRBoneTransform_t gripBones[kVrOpenVrBoneCount]{};
        for (uint32_t i = 0u; i < kVrOpenVrBoneCount; ++i) {
            gripBones[i].position = { gripPose31[i].pos[0], gripPose31[i].pos[1], gripPose31[i].pos[2], 1.0f };
            gripBones[i].orientation = { gripPose31[i].quat[3], gripPose31[i].quat[0], gripPose31[i].quat[1], gripPose31[i].quat[2] };
        }
        // Use VRSkeletalTracking_Partial so VRChat streams live finger curl/splay without
        // hijacking controller UI interactions into native hand-tracking gestures.
        inp->CreateSkeletonComponent(
            m_propContainer,
            m_isRight ? "/input/skeleton/right" : "/input/skeleton/left",
            m_isRight ? "/skeleton/hand/right" : "/skeleton/hand/left",
            "/pose/raw",
            vr::VRSkeletalTracking_Partial,
            gripBones,
            kVrOpenVrBoneCount,
            &m_skeletonHandle);

        m_lastLoggedBtnMask = 0u;
        m_hasLastInput = false;
        m_lastInputSubmitNs = 0ULL;
        m_hasLastSkel = false;
        m_lastSkelSubmitNs = 0ULL;
        m_lastRoleHint = static_cast<int32_t>(m_isRight ? vr::TrackedControllerRole_RightHand : vr::TrackedControllerRole_LeftHand);
        m_lastConnected.store(true, std::memory_order_release);
        m_activated.store(true, std::memory_order_release);
        return vr::VRInitError_None;
    }

    void Deactivate() override {
        m_activated.store(false, std::memory_order_release);
        m_lastConnected.store(false, std::memory_order_release);
        m_lastRoleHint = static_cast<int32_t>(vr::TrackedControllerRole_Invalid);
        m_objectId = vr::k_unTrackedDeviceIndexInvalid;
        m_propContainer = vr::k_ulInvalidPropertyContainer;
        m_triggerValue = vr::k_ulInvalidInputComponentHandle;
        m_triggerClick = vr::k_ulInvalidInputComponentHandle;
        m_triggerTouch = vr::k_ulInvalidInputComponentHandle;
        m_gripValue = vr::k_ulInvalidInputComponentHandle;
        m_gripForce = vr::k_ulInvalidInputComponentHandle;
        m_gripTouch = vr::k_ulInvalidInputComponentHandle;
        m_thumbX = vr::k_ulInvalidInputComponentHandle;
        m_thumbY = vr::k_ulInvalidInputComponentHandle;
        m_thumbClick = vr::k_ulInvalidInputComponentHandle;
        m_thumbTouch = vr::k_ulInvalidInputComponentHandle;
        m_trackpadX = vr::k_ulInvalidInputComponentHandle;
        m_trackpadY = vr::k_ulInvalidInputComponentHandle;
        m_trackpadTouch = vr::k_ulInvalidInputComponentHandle;
        m_trackpadForce = vr::k_ulInvalidInputComponentHandle;
        m_fingerIndex = vr::k_ulInvalidInputComponentHandle;
        m_fingerMiddle = vr::k_ulInvalidInputComponentHandle;
        m_fingerRing = vr::k_ulInvalidInputComponentHandle;
        m_fingerPinky = vr::k_ulInvalidInputComponentHandle;
        m_btnAClick = vr::k_ulInvalidInputComponentHandle;
        m_btnATouch = vr::k_ulInvalidInputComponentHandle;
        m_btnBClick = vr::k_ulInvalidInputComponentHandle;
        m_btnBTouch = vr::k_ulInvalidInputComponentHandle;
        m_btnSysClick = vr::k_ulInvalidInputComponentHandle;
        m_btnSysTouch = vr::k_ulInvalidInputComponentHandle;
        m_hapticHandle = vr::k_ulInvalidInputComponentHandle;
        m_skeletonHandle = vr::k_ulInvalidInputComponentHandle;
        m_lastLoggedBtnMask = 0u;
        m_hasLastInput = false;
        m_lastInputSubmitNs = 0ULL;
        m_hasLastSkel = false;
        m_lastSkelSubmitNs = 0ULL;
    }

    void EnterStandby() override {}

    void* GetComponent(const char* pchComponentNameAndVersion) override {
        (void)pchComponentNameAndVersion;
        return nullptr;
    }

    void DebugRequest(const char* pchRequest, char* pchResponseBuffer, uint32_t unResponseBufferSize) override {
        (void)pchRequest;
        if (pchResponseBuffer && unResponseBufferSize > 0) {
            pchResponseBuffer[0] = '\0';
        }
    }

    vr::DriverPose_t GetPose() override {
        vr::DriverPose_t pose{};
        pose.qWorldFromDriverRotation = { 1.0, 0.0, 0.0, 0.0 };
        pose.qDriverFromHeadRotation = { 1.0, 0.0, 0.0, 0.0 };
        pose.qRotation = { 1.0, 0.0, 0.0, 0.0 };
        const bool conn = m_activated.load(std::memory_order_acquire) && m_lastConnected.load(std::memory_order_acquire);
        pose.result = conn ? vr::TrackingResult_Running_OK : vr::TrackingResult_Uninitialized;
        pose.poseIsValid = conn;
        pose.deviceIsConnected = conn;
        return pose;
    }

    void update_from_shm(const VrControllerState& st, bool ctrlConnected, bool danceLock, uint64_t sampleTsNs = 0ULL) {
        if (!m_activated.load(std::memory_order_acquire) || m_objectId == vr::k_unTrackedDeviceIndexInvalid) {
            return;
        }
        m_lastConnected.store(ctrlConnected, std::memory_order_release);
        const bool effectiveLock = danceLock || !ctrlConnected;
        const bool isRawPose = (st.bonesValid & kVrBoneFlagRawPose) != 0u;
        const VrQuat inQuat = vr_quat_normalize({
            st.aimPose[3], st.aimPose[4], st.aimPose[5], st.aimPose[6]
        });
        const float ax = std::isfinite(st.aimPose[0]) ? st.aimPose[0] : 0.0f;
        const float ay = std::isfinite(st.aimPose[1]) ? st.aimPose[1] : 0.0f;
        const float az = std::isfinite(st.aimPose[2]) ? st.aimPose[2] : 0.0f;
        VrQuat rawQuat{};
        float rawPos[3]{};
        if (isRawPose) {
            rawQuat = inQuat;
            rawPos[0] = ax;
            rawPos[1] = ay;
            rawPos[2] = az;
        } else {
            const VrQuat qTip = vr_knuckles_tip_offset(m_isRight);
            rawQuat = vr_quat_normalize(vr_quat_mul(inQuat, vr_quat_conj(qTip)));
            const VrVec3 tipOff = vr_quat_rotate(rawQuat, vr_knuckles_tip_origin(m_isRight));
            rawPos[0] = ax - tipOff.x;
            rawPos[1] = ay - tipOff.y;
            rawPos[2] = az - tipOff.z;
        }
        const float rawQuatArr[4]{ rawQuat.x, rawQuat.y, rawQuat.z, rawQuat.w };

        vr::DriverPose_t pose{};
        pose.poseTimeOffset = 0.0;
        pose.qWorldFromDriverRotation = { 1.0, 0.0, 0.0, 0.0 };
        pose.qDriverFromHeadRotation = { 1.0, 0.0, 0.0, 0.0 };
        pose.qRotation = shm_quat_to_openvr(rawQuatArr);
        const bool rawGripHeld =
            ((st.buttonsMask & kVrBtnGripClick) != 0u) ||
            (st.gripVal >= 0.65f);
        VrControllerVelocityEstimator::ThrowAssistOutput throwOut{};
        throwOut.outPos[0] = rawPos[0];
        throwOut.outPos[1] = rawPos[1];
        throwOut.outPos[2] = rawPos[2];
        if (ctrlConnected && st.valid != 0u && !effectiveLock) {
            const uint64_t clockNs = vr_monotonic_now_ns();
            const uint64_t tsNs = (sampleTsNs != 0ULL) ? sampleTsNs : clockNs;
            m_velEstimator.step_with_throw_assist(tsNs, clockNs, rawPos, rawQuat, rawGripHeld, throwOut);
            pose.vecPosition[0] = static_cast<double>(throwOut.outPos[0]);
            pose.vecPosition[1] = static_cast<double>(throwOut.outPos[1]);
            pose.vecPosition[2] = static_cast<double>(throwOut.outPos[2]);
            pose.vecVelocity[0] = static_cast<double>(throwOut.outLinVel[0]);
            pose.vecVelocity[1] = static_cast<double>(throwOut.outLinVel[1]);
            pose.vecVelocity[2] = static_cast<double>(throwOut.outLinVel[2]);
            pose.vecAngularVelocity[0] = static_cast<double>(throwOut.outAngVel[0]);
            pose.vecAngularVelocity[1] = static_cast<double>(throwOut.outAngVel[1]);
            pose.vecAngularVelocity[2] = static_cast<double>(throwOut.outAngVel[2]);
            if (throwOut.justTriggeredRelease && vr::VRDriverLog()) {
                char msg[192]{};
                std::snprintf(
                    msg, sizeof(msg),
                    "[desk2xr] ctrl %s throw-release cur=%.2f peak=%.2f peakAge=%ums out=%.2f follow=%ums\n",
                    m_isRight ? "R" : "L",
                    throwOut.diagCurSpeed,
                    throwOut.diagPeakSpeed,
                    throwOut.diagPeakAgeMs,
                    throwOut.diagOutSpeed,
                    throwOut.diagFollowMs);
                vr::VRDriverLog()->Log(msg);
            }
        } else {
            m_velEstimator.reset();
            pose.vecPosition[0] = static_cast<double>(rawPos[0]);
            pose.vecPosition[1] = static_cast<double>(rawPos[1]);
            pose.vecPosition[2] = static_cast<double>(rawPos[2]);
        }
        pose.result = !ctrlConnected
            ? vr::TrackingResult_Uninitialized
            : ((st.valid != 0u) ? vr::TrackingResult_Running_OK : vr::TrackingResult_Running_OutOfRange);
        pose.poseIsValid = ctrlConnected && (st.valid != 0u);
        pose.deviceIsConnected = ctrlConnected;
        vr::VRServerDriverHost()->TrackedDevicePoseUpdated(m_objectId, pose, sizeof(pose));

        auto* inp = vr::VRDriverInput();
        const bool hasFingerAngles = (st.bonesValid & kVrBoneFlagFingerAngles) != 0u;
        const bool liveFingers = (ctrlConnected && st.valid != 0u && hasFingerAngles);
        const bool keepNeutralThumbTouch = (danceLock && ctrlConnected && st.valid != 0u);
        const VrHandFingerAngles neutralAngles = vr_make_neutral_finger_angles();
        const auto fingerCurlNorm = [&](int f) noexcept -> float {
            if (!hasFingerAngles) return 0.0f;
            const float sum = st.fingerAngles.curlDeg[f][0] + st.fingerAngles.curlDeg[f][1] + st.fingerAngles.curlDeg[f][2];
            return std::clamp(sum / 240.0f, 0.0f, 1.0f);
        };

        float trig = 0.0f, grip = 0.0f, gripForce = 0.0f, tx = 0.0f, ty = 0.0f;
        bool trigClick = false, trigTouch = false, gripTouch = false;
        bool thumbClick = false, thumbTouch = keepNeutralThumbTouch, trackpadTouch = keepNeutralThumbTouch;
        bool btnAClick = false, btnATouch = false, btnBClick = false, btnBTouch = false;
        bool btnSysClick = false, btnSysTouch = false;
        const float fIdx = liveFingers ? fingerCurlNorm(0) : 0.0f;
        const float fMid = liveFingers ? fingerCurlNorm(1) : 0.0f;
        const float fRng = liveFingers ? fingerCurlNorm(2) : 0.0f;
        const float fPnk = liveFingers ? fingerCurlNorm(3) : 0.0f;

        if (effectiveLock) {
            m_lastLoggedBtnMask = 0u;
        } else {
            const uint32_t bm = st.buttonsMask;
            const bool rawTrigClick = (bm & kVrBtnTriggerClick) != 0u;
            trig = std::clamp(rawTrigClick ? std::max(st.triggerVal, 1.0f) : st.triggerVal, 0.0f, 1.0f);
            bool gripClick = (bm & kVrBtnGripClick) != 0u;
            grip = std::clamp(gripClick ? std::max(st.gripVal, 1.0f) : st.gripVal, 0.0f, 1.0f);
            gripForce = gripClick ? 1.0f : std::clamp((grip - 0.6f) * 2.5f, 0.0f, 1.0f);
            tx = std::clamp(st.thumbstick[0], -1.0f, 1.0f);
            ty = std::clamp(st.thumbstick[1], -1.0f, 1.0f);
            const bool stickActive = (std::fabs(tx) > 0.02f || std::fabs(ty) > 0.02f || (bm & kVrBtnThumbstickClick) != 0u);
            const bool hasExplicitTouch = (bm & kVrBtnTouchValid) != 0u;
            trigClick = rawTrigClick || trig > 0.85f;
            trigTouch = hasExplicitTouch
                ? (((bm & kVrBtnTriggerTouch) != 0u) || trig > 0.50f)
                : (trig > 0.05f || rawTrigClick);
            gripTouch = hasExplicitTouch
                ? (((bm & kVrBtnGripTouch) != 0u) || grip > 0.50f)
                : (grip > 0.05f || gripClick);
            if (throwOut.holdGripDuringFollowThrough) {
                gripClick = true;
                grip = 1.0f;
                gripForce = 1.0f;
                gripTouch = true;
            } else if (throwOut.assistActive && !rawGripHeld) {
                gripClick = false;
                grip = 0.0f;
                gripForce = 0.0f;
                gripTouch = false;
            }
            thumbClick = (bm & kVrBtnThumbstickClick) != 0u;
            thumbTouch = hasExplicitTouch
                ? (((bm & kVrBtnThumbTouch) != 0u) || stickActive)
                : stickActive;
            trackpadTouch = thumbTouch;
            btnAClick = (bm & kVrBtnA) != 0u;
            btnATouch = btnAClick;
            btnBClick = (bm & kVrBtnB) != 0u;
            btnBTouch = btnBClick;
            btnSysClick = (bm & kVrBtnSystem) != 0u;
            btnSysTouch = btnSysClick;
            const uint32_t logBits = bm & (kVrBtnA | kVrBtnB | kVrBtnThumbstickClick);
            if (logBits != m_lastLoggedBtnMask) {
                m_lastLoggedBtnMask = logBits;
                if (vr::VRDriverLog()) {
                    char msg[128]{};
                    std::snprintf(
                        msg, sizeof(msg),
                        "[desk2xr] ctrl %s btn=0x%X (A=%d B=%d stick=%d)\n",
                        m_isRight ? "R" : "L",
                        logBits,
                        (logBits & kVrBtnA) ? 1 : 0,
                        (logBits & kVrBtnB) ? 1 : 0,
                        (logBits & kVrBtnThumbstickClick) ? 1 : 0);
                    vr::VRDriverLog()->Log(msg);
                }
            }
        }

        const uint64_t nowInputNs = vr_monotonic_now_ns();
        constexpr uint64_t kInputKeepaliveNs = 250000000ULL;
        const bool forceInput = !m_hasLastInput || ((nowInputNs - m_lastInputSubmitNs) >= kInputKeepaliveNs);
        const auto scalarChanged = [](float a, float b) noexcept { return std::fabs(a - b) > 0.001f; };
        const uint32_t boolBits =
            (trigClick ? (1u << 0) : 0u) |
            (trigTouch ? (1u << 1) : 0u) |
            (gripTouch ? (1u << 2) : 0u) |
            (thumbClick ? (1u << 3) : 0u) |
            (thumbTouch ? (1u << 4) : 0u) |
            (trackpadTouch ? (1u << 5) : 0u) |
            (btnAClick ? (1u << 6) : 0u) |
            (btnATouch ? (1u << 7) : 0u) |
            (btnBClick ? (1u << 8) : 0u) |
            (btnBTouch ? (1u << 9) : 0u) |
            (btnSysClick ? (1u << 10) : 0u) |
            (btnSysTouch ? (1u << 11) : 0u);
        const uint32_t changedBools = forceInput ? 0xFFFFFFFFu : (boolBits ^ m_lastBoolBits);
        if (forceInput || scalarChanged(trig, m_lastTrigVal)) inp->UpdateScalarComponent(m_triggerValue, trig, 0.0);
        if (changedBools & (1u << 0)) inp->UpdateBooleanComponent(m_triggerClick, trigClick, 0.0);
        if (changedBools & (1u << 1)) inp->UpdateBooleanComponent(m_triggerTouch, trigTouch, 0.0);
        if (forceInput || scalarChanged(grip, m_lastGripVal)) inp->UpdateScalarComponent(m_gripValue, grip, 0.0);
        if (forceInput || scalarChanged(gripForce, m_lastGripForce)) inp->UpdateScalarComponent(m_gripForce, gripForce, 0.0);
        if (changedBools & (1u << 2)) inp->UpdateBooleanComponent(m_gripTouch, gripTouch, 0.0);
        if (forceInput || scalarChanged(tx, m_lastThumbX)) inp->UpdateScalarComponent(m_thumbX, tx, 0.0);
        if (forceInput || scalarChanged(ty, m_lastThumbY)) inp->UpdateScalarComponent(m_thumbY, ty, 0.0);
        if (changedBools & (1u << 3)) inp->UpdateBooleanComponent(m_thumbClick, thumbClick, 0.0);
        if (changedBools & (1u << 4)) inp->UpdateBooleanComponent(m_thumbTouch, thumbTouch, 0.0);
        if (forceInput) {
            inp->UpdateScalarComponent(m_trackpadX, 0.0f, 0.0);
            inp->UpdateScalarComponent(m_trackpadY, 0.0f, 0.0);
            inp->UpdateScalarComponent(m_trackpadForce, 0.0f, 0.0);
        }
        if (changedBools & (1u << 5)) inp->UpdateBooleanComponent(m_trackpadTouch, trackpadTouch, 0.0);
        if (forceInput || scalarChanged(fIdx, m_lastFinger[0])) inp->UpdateScalarComponent(m_fingerIndex, fIdx, 0.0);
        if (forceInput || scalarChanged(fMid, m_lastFinger[1])) inp->UpdateScalarComponent(m_fingerMiddle, fMid, 0.0);
        if (forceInput || scalarChanged(fRng, m_lastFinger[2])) inp->UpdateScalarComponent(m_fingerRing, fRng, 0.0);
        if (forceInput || scalarChanged(fPnk, m_lastFinger[3])) inp->UpdateScalarComponent(m_fingerPinky, fPnk, 0.0);
        if (changedBools & (1u << 6)) inp->UpdateBooleanComponent(m_btnAClick, btnAClick, 0.0);
        if (changedBools & (1u << 7)) inp->UpdateBooleanComponent(m_btnATouch, btnATouch, 0.0);
        if (changedBools & (1u << 8)) inp->UpdateBooleanComponent(m_btnBClick, btnBClick, 0.0);
        if (changedBools & (1u << 9)) inp->UpdateBooleanComponent(m_btnBTouch, btnBTouch, 0.0);
        if (changedBools & (1u << 10)) inp->UpdateBooleanComponent(m_btnSysClick, btnSysClick, 0.0);
        if (changedBools & (1u << 11)) inp->UpdateBooleanComponent(m_btnSysTouch, btnSysTouch, 0.0);
        m_lastTrigVal = trig;
        m_lastGripVal = grip;
        m_lastGripForce = gripForce;
        m_lastThumbX = tx;
        m_lastThumbY = ty;
        m_lastFinger[0] = fIdx;
        m_lastFinger[1] = fMid;
        m_lastFinger[2] = fRng;
        m_lastFinger[3] = fPnk;
        m_lastBoolBits = boolBits;
        m_hasLastInput = true;
        m_lastInputSubmitNs = nowInputNs;

        if (m_skeletonHandle != vr::k_ulInvalidInputComponentHandle) {
            const VrHandFingerAngles& useAngles = liveFingers ? st.fingerAngles : neutralAngles;
            auto anglesChanged = [](const VrHandFingerAngles& a, const VrHandFingerAngles& b) noexcept {
                if (std::fabs(a.thumbTuckDeg - b.thumbTuckDeg) > 0.05f ||
                    std::fabs(a.thumbOpposeDeg - b.thumbOpposeDeg) > 0.05f ||
                    std::fabs(a.thumbCurl1Deg - b.thumbCurl1Deg) > 0.05f ||
                    std::fabs(a.thumbCurl2Deg - b.thumbCurl2Deg) > 0.05f) {
                    return true;
                }
                for (int f = 0; f < 4; ++f) {
                    if (std::fabs(a.splayDeg[f] - b.splayDeg[f]) > 0.05f) return true;
                    for (int j = 0; j < 3; ++j) {
                        if (std::fabs(a.curlDeg[f][j] - b.curlDeg[f][j]) > 0.05f) return true;
                    }
                }
                return false;
            };
            const bool needSkel = !m_hasLastSkel ||
                                  m_lastSkelLive != liveFingers ||
                                  m_lastSkelLock != effectiveLock ||
                                  ((nowInputNs - m_lastSkelSubmitNs) >= kInputKeepaliveNs) ||
                                  anglesChanged(useAngles, m_lastSkelAngles);
            if (needSkel) {
                VrBonePose pose31[kVrOpenVrBoneCount]{};
                vr_build_31_skeleton_from_angles(useAngles, m_isRight, pose31);
                vr::VRBoneTransform_t ovrBones[kVrOpenVrBoneCount]{};
                for (uint32_t i = 0u; i < kVrOpenVrBoneCount; ++i) {
                    ovrBones[i].position = { pose31[i].pos[0], pose31[i].pos[1], pose31[i].pos[2], 1.0f };
                    ovrBones[i].orientation = { pose31[i].quat[3], pose31[i].quat[0], pose31[i].quat[1], pose31[i].quat[2] };
                }
                inp->UpdateSkeletonComponent(m_skeletonHandle, vr::VRSkeletalMotionRange_WithoutController, ovrBones, kVrOpenVrBoneCount);
                inp->UpdateSkeletonComponent(m_skeletonHandle, vr::VRSkeletalMotionRange_WithController, ovrBones, kVrOpenVrBoneCount);
                m_lastSkelAngles = useAngles;
                m_lastSkelLive = liveFingers;
                m_lastSkelLock = effectiveLock;
                m_hasLastSkel = true;
                m_lastSkelSubmitNs = nowInputNs;
            }
        }
    }

private:
    bool m_isRight = false;
    const char* m_serial = nullptr;
    std::atomic<bool> m_activated{ false };
    std::atomic<bool> m_lastConnected{ false };
    int32_t m_lastRoleHint = static_cast<int32_t>(vr::TrackedControllerRole_Invalid);
    uint32_t m_objectId = vr::k_unTrackedDeviceIndexInvalid;
    vr::PropertyContainerHandle_t m_propContainer = vr::k_ulInvalidPropertyContainer;

    vr::VRInputComponentHandle_t m_triggerValue = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_triggerClick = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_triggerTouch = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_gripValue = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_gripForce = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_gripTouch = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_thumbX = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_thumbY = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_thumbClick = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_thumbTouch = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_trackpadX = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_trackpadY = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_trackpadTouch = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_trackpadForce = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_fingerIndex = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_fingerMiddle = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_fingerRing = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_fingerPinky = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_btnAClick = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_btnATouch = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_btnBClick = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_btnBTouch = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_btnSysClick = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_btnSysTouch = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_hapticHandle = vr::k_ulInvalidInputComponentHandle;
    vr::VRInputComponentHandle_t m_skeletonHandle = vr::k_ulInvalidInputComponentHandle;
    uint32_t m_lastLoggedBtnMask = 0u;
    bool m_hasLastInput = false;
    uint64_t m_lastInputSubmitNs = 0ULL;
    float m_lastTrigVal = 0.0f;
    float m_lastGripVal = 0.0f;
    float m_lastGripForce = 0.0f;
    float m_lastThumbX = 0.0f;
    float m_lastThumbY = 0.0f;
    float m_lastFinger[4]{};
    uint32_t m_lastBoolBits = 0u;
    bool m_hasLastSkel = false;
    uint64_t m_lastSkelSubmitNs = 0ULL;
    bool m_lastSkelLive = false;
    bool m_lastSkelLock = false;
    VrHandFingerAngles m_lastSkelAngles{};
    VrControllerVelocityEstimator m_velEstimator;
};

class Desk2XRServerProvider final : public vr::IServerTrackedDeviceProvider {
public:
    vr::EVRInitError Init(vr::IVRDriverContext* pDriverContext) override {
        VR_INIT_SERVER_DRIVER_CONTEXT(pDriverContext);
        m_hmdAdded.store(false, std::memory_order_release);
        m_ctrlsAdded.store(false, std::memory_order_release);
        m_virtualCtrlsActive.store(false, std::memory_order_release);
        m_initialExtScanDone = false;
        m_forceExtCtrlScan = true;
        m_lastExtScanNs = 0ULL;
        m_lastExternalCtrlSeenNs = 0ULL;
        m_lastExternalCtrlCount = 0u;
        m_lastReportedExtCount = 0xFFFFFFFFu;
        m_lastReportedVirtualActive = 0xFFFFFFFFu;
        m_ipc = std::make_unique<VrDriverIpcClient>();
        m_hmd = std::make_unique<Desk2XRHmdDriver>(m_ipc.get());
        m_ctrlLeft = std::make_unique<Desk2XRControllerDriver>(false);
        m_ctrlRight = std::make_unique<Desk2XRControllerDriver>(true);
        // Stay dormant when SHM is absent or hmdConnected == 0; if the host already
        // published hmdConnected == 1 before SteamVR started, register immediately
        // during Init() so vrserver does not report Error 108 before the first RunFrame.
        // External controller scan is deferred to RunFrame().
        sync_from_shm(false);
        return vr::VRInitError_None;
    }

    void Cleanup() override {
        stop_shm_watch_thread();
        std::lock_guard<std::mutex> lk(m_syncMtx);
        if (m_ctrlLeft) {
            m_ctrlLeft->Deactivate();
            m_ctrlLeft.reset();
        }
        if (m_ctrlRight) {
            m_ctrlRight->Deactivate();
            m_ctrlRight.reset();
        }
        if (m_hmd) {
            m_hmd->Deactivate();
            m_hmd.reset();
        }
        if (m_ipc) {
            m_ipc->disconnect();
            m_ipc.reset();
        }
        m_shmReader.close();
        m_hmdAdded.store(false, std::memory_order_release);
        m_ctrlsAdded.store(false, std::memory_order_release);
        m_virtualCtrlsActive.store(false, std::memory_order_release);
        m_initialExtScanDone = false;
        m_forceExtCtrlScan = true;
        m_lastExtScanNs = 0ULL;
        m_lastExternalCtrlSeenNs = 0ULL;
        m_lastExternalCtrlCount = 0u;
        m_lastReportedExtCount = 0xFFFFFFFFu;
        m_lastReportedVirtualActive = 0xFFFFFFFFu;
        VR_CLEANUP_SERVER_DRIVER_CONTEXT();
    }

    const char* const* GetInterfaceVersions() override {
        return vr::k_InterfaceVersions;
    }

    void RunFrame() override {
        poll_openvr_events();
        sync_from_shm(true);
        if (m_hmdAdded.load(std::memory_order_acquire) && !m_shmWatchRunning.load(std::memory_order_acquire)) {
            start_shm_watch_thread();
        }
    }

    bool ShouldBlockStandbyMode() override { return false; }
    void EnterStandby() override {}
    void LeaveStandby() override {}

private:
    void poll_openvr_events() {
        auto* host = vr::VRServerDriverHost();
        if (!host) return;
        vr::VREvent_t ev{};
        while (host->PollNextEvent(&ev, sizeof(ev))) {
            if (ev.eventType == vr::VREvent_SceneApplicationChanged) {
                const uint32_t pid = ev.data.process.pid;
                if (pid != m_lastScenePid) {
                    m_lastScenePid = pid;
                    if (m_ipc) {
                        VrIpcSceneAppPayload p{ m_lastScenePid, 0u };
                        m_ipc->send(VrIpcMsgType::SceneAppChanged, &p, sizeof(p));
                    }
                }
            } else if ((ev.eventType == vr::VREvent_ProcessQuit ||
                        ev.eventType == vr::VREvent_ProcessDisconnected) &&
                       m_lastScenePid != 0u &&
                       ev.data.process.pid == m_lastScenePid) {
                m_lastScenePid = 0u;
                if (m_ipc) {
                    VrIpcSceneAppPayload p{ 0u, 0u };
                    m_ipc->send(VrIpcMsgType::SceneAppChanged, &p, sizeof(p));
                }
            } else if (ev.eventType == vr::VREvent_TrackedDeviceActivated ||
                       ev.eventType == vr::VREvent_TrackedDeviceDeactivated ||
                       ev.eventType == vr::VREvent_TrackedDeviceRoleChanged) {
                m_forceExtCtrlScan = true;
            }
        }
    }

    uint32_t count_external_connected_controllers() const {
        auto* host = vr::VRServerDriverHost();
        auto* props = vr::VRProperties();
        if (!host || !props) return 0u;
        vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount]{};
        host->GetRawTrackedDevicePoses(0.0f, poses, vr::k_unMaxTrackedDeviceCount);
        const uint32_t ownLeftId = m_ctrlLeft ? m_ctrlLeft->object_id() : vr::k_unTrackedDeviceIndexInvalid;
        const uint32_t ownRightId = m_ctrlRight ? m_ctrlRight->object_id() : vr::k_unTrackedDeviceIndexInvalid;
        uint32_t count = 0u;
        for (uint32_t i = 0u; i < vr::k_unMaxTrackedDeviceCount; ++i) {
            if (i == ownLeftId || i == ownRightId) continue;
            if (!poses[i].bDeviceIsConnected) continue;
            const vr::PropertyContainerHandle_t pc = props->TrackedDeviceToPropertyContainer(i);
            if (pc == vr::k_ulInvalidPropertyContainer) continue;
            vr::ETrackedPropertyError err = vr::TrackedProp_Success;
            const int32_t devClass = props->GetInt32Property(pc, vr::Prop_DeviceClass_Int32, &err);
            if (err != vr::TrackedProp_Success || devClass != static_cast<int32_t>(vr::TrackedDeviceClass_Controller)) {
                continue;
            }
            vr::ETrackedPropertyError serErr = vr::TrackedProp_Success;
            const std::string serial = props->GetStringProperty(pc, vr::Prop_SerialNumber_String, &serErr);
            if (serErr == vr::TrackedProp_Success &&
                (serial == kCtrlLeftSerial || serial == kCtrlRightSerial)) {
                continue;
            }
            vr::ETrackedPropertyError roleErr = vr::TrackedProp_Success;
            const int32_t roleHint = props->GetInt32Property(pc, vr::Prop_ControllerRoleHint_Int32, &roleErr);
            if (roleErr == vr::TrackedProp_Success && roleHint == static_cast<int32_t>(vr::TrackedControllerRole_OptOut)) {
                continue;
            }
            ++count;
        }
        return count;
    }
    void start_shm_watch_thread() {
        bool expected = false;
        if (!m_shmWatchRunning.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
            return;
        }
        m_shmWatchStop.store(false, std::memory_order_release);
        m_shmWatchThread = std::thread([this]() {
            VrShmReader watchReader;
            uint32_t lastShmSeq = 0u;
            uint64_t lastAssistTickNs = 0ULL;
            while (!m_shmWatchStop.load(std::memory_order_acquire)) {
                VrStateSlot slot{};
                VrShmOpticsSnapshot optics{};
                uint32_t shmSeq = 0u;
                bool readOk = false;
                if (m_hmdAdded.load(std::memory_order_acquire) &&
                    watchReader.read_latest(slot, &shmSeq, kVrStateShmLocalName, &optics)) {
                    const bool connected = (slot.sessionFlags.hmdConnected != 0u);
                    const bool danceLock = (slot.sessionFlags.danceLockActive != 0u);
                    const bool ctrlActive = connected && m_virtualCtrlsActive.load(std::memory_order_acquire);
                    const bool ctrlsAdded = m_ctrlsAdded.load(std::memory_order_acquire);
                    if (shmSeq != lastShmSeq) {
                        lastShmSeq = shmSeq;
                        readOk = true;
                        if (m_hmd && m_hmd->is_activated()) {
                            m_hmd->update_from_shm(slot, optics);
                        }
                        if (ctrlsAdded) {
                            if (m_ctrlLeft) m_ctrlLeft->update_from_shm(slot.controllers[0], ctrlActive, danceLock || !ctrlActive, slot.hostMonotonicNs);
                            if (m_ctrlRight) m_ctrlRight->update_from_shm(slot.controllers[1], ctrlActive, danceLock || !ctrlActive, slot.hostMonotonicNs);
                            lastAssistTickNs = vr_monotonic_now_ns();
                        }
                    } else if (ctrlsAdded && ctrlActive && !danceLock) {
                        const bool lAssist = m_ctrlLeft && m_ctrlLeft->has_active_throw_assist();
                        const bool rAssist = m_ctrlRight && m_ctrlRight->has_active_throw_assist();
                        if (lAssist || rAssist) {
                            const uint64_t nowNs = vr_monotonic_now_ns();
                            if ((nowNs - lastAssistTickNs) >= 4000000ULL) {
                                readOk = true;
                                lastAssistTickNs = nowNs;
                                if (lAssist) m_ctrlLeft->update_from_shm(slot.controllers[0], ctrlActive, false, slot.hostMonotonicNs);
                                if (rAssist) m_ctrlRight->update_from_shm(slot.controllers[1], ctrlActive, false, slot.hostMonotonicNs);
                            }
                        }
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(readOk ? 1 : 2));
            }
            watchReader.close();
            m_shmWatchRunning.store(false, std::memory_order_release);
        });
    }

    void stop_shm_watch_thread() {
        m_shmWatchStop.store(true, std::memory_order_release);
        if (m_shmWatchThread.joinable()) {
            m_shmWatchThread.join();
        }
        m_shmWatchRunning.store(false, std::memory_order_release);
    }

    void sync_from_shm(bool allowExternalScan) {
        std::lock_guard<std::mutex> lk(m_syncMtx);
        VrStateSlot slot{};
        VrShmOpticsSnapshot optics{};
        if (!m_shmReader.read_latest(slot, nullptr, kVrStateShmLocalName, &optics)) {
            return;
        }
        const uint64_t nowNs = vr_monotonic_now_ns();
        if (allowExternalScan && (m_forceExtCtrlScan || !m_initialExtScanDone || (nowNs - m_lastExtScanNs) >= 250000000ULL)) {
            m_lastExternalCtrlCount = count_external_connected_controllers();
            m_lastExtScanNs = nowNs;
            m_initialExtScanDone = true;
            m_forceExtCtrlScan = false;
            if (m_lastExternalCtrlCount > 0u) {
                m_lastExternalCtrlSeenNs = nowNs;
            }
        }
        const bool connected = (slot.sessionFlags.hmdConnected != 0u);
        const bool danceLock = (slot.sessionFlags.danceLockActive != 0u);
        const VrVirtualCtrlMode ctrlMode = vr_virtual_ctrl_mode_from_slot(slot);
        const bool wantVirtualCtrls = vr_should_enable_virtual_controllers(
            ctrlMode, connected, m_lastExternalCtrlCount, m_initialExtScanDone, nowNs, m_lastExternalCtrlSeenNs);
        const bool prevVirtualCtrls = m_virtualCtrlsActive.exchange(wantVirtualCtrls, std::memory_order_acq_rel);

        const bool watchRunning = m_shmWatchRunning.load(std::memory_order_acquire);
        bool hmdAdded = m_hmdAdded.load(std::memory_order_acquire);
        bool ctrlsAdded = m_ctrlsAdded.load(std::memory_order_acquire);
        if (connected) {
            if (!hmdAdded && m_hmd && vr::VRServerDriverHost()) {
                m_hmd->apply_tier_from_shm(slot, optics);
                if (vr::VRServerDriverHost()->TrackedDeviceAdded(
                        kHmdSerial, vr::TrackedDeviceClass_HMD, m_hmd.get())) {
                    hmdAdded = true;
                    m_hmdAdded.store(true, std::memory_order_release);
                    if (m_ipc && m_ipc->ensure_connected()) {
                        if (m_lastScenePid != 0u) {
                            VrIpcSceneAppPayload p{ m_lastScenePid, 0u };
                            m_ipc->send(VrIpcMsgType::SceneAppChanged, &p, sizeof(p));
                        }
                        m_lastReportedExtCount = 0xFFFFFFFFu;
                        m_lastReportedVirtualActive = 0xFFFFFFFFu;
                    }
                }
            }
            if (hmdAdded && !ctrlsAdded && wantVirtualCtrls && vr::VRServerDriverHost()) {
                const bool lOk = m_ctrlLeft && vr::VRServerDriverHost()->TrackedDeviceAdded(
                    kCtrlLeftSerial, vr::TrackedDeviceClass_Controller, m_ctrlLeft.get());
                const bool rOk = m_ctrlRight && vr::VRServerDriverHost()->TrackedDeviceAdded(
                    kCtrlRightSerial, vr::TrackedDeviceClass_Controller, m_ctrlRight.get());
                ctrlsAdded = (lOk || rOk);
                m_ctrlsAdded.store(ctrlsAdded, std::memory_order_release);
            }
            if (!watchRunning && hmdAdded && m_hmd) {
                m_hmd->update_from_shm(slot, optics);
            }
            if (ctrlsAdded) {
                if (m_ctrlLeft) {
                    m_ctrlLeft->set_role_hint(!wantVirtualCtrls);
                    if (!watchRunning) {
                        m_ctrlLeft->update_from_shm(slot.controllers[0], wantVirtualCtrls, danceLock || !wantVirtualCtrls, slot.hostMonotonicNs);
                    }
                }
                if (m_ctrlRight) {
                    m_ctrlRight->set_role_hint(!wantVirtualCtrls);
                    if (!watchRunning) {
                        m_ctrlRight->update_from_shm(slot.controllers[1], wantVirtualCtrls, danceLock || !wantVirtualCtrls, slot.hostMonotonicNs);
                    }
                }
            }
        } else if (hmdAdded && m_hmd && m_hmd->is_activated()) {
            if (!watchRunning) {
                m_hmd->update_from_shm(slot, optics);
            }
            if (ctrlsAdded) {
                if (m_ctrlLeft) {
                    m_ctrlLeft->set_role_hint(true);
                    if (!watchRunning) {
                        m_ctrlLeft->update_from_shm(slot.controllers[0], false, true, slot.hostMonotonicNs);
                    }
                }
                if (m_ctrlRight) {
                    m_ctrlRight->set_role_hint(true);
                    if (!watchRunning) {
                        m_ctrlRight->update_from_shm(slot.controllers[1], false, true, slot.hostMonotonicNs);
                    }
                }
            }
        }

        const uint32_t virtActiveU32 = wantVirtualCtrls ? 1u : 0u;
        if (m_initialExtScanDone &&
            (prevVirtualCtrls != wantVirtualCtrls ||
             m_lastReportedExtCount != m_lastExternalCtrlCount ||
             m_lastReportedVirtualActive != virtActiveU32)) {
            if (vr::VRDriverLog() && (prevVirtualCtrls != wantVirtualCtrls || m_lastReportedExtCount != m_lastExternalCtrlCount)) {
                char msg[160]{};
                std::snprintf(
                    msg, sizeof(msg),
                    "[desk2xr] ctrl fallback mode=%u extCount=%u virtualActive=%u ctrlsAdded=%u\n",
                    static_cast<unsigned>(ctrlMode),
                    m_lastExternalCtrlCount,
                    virtActiveU32,
                    ctrlsAdded ? 1u : 0u);
                vr::VRDriverLog()->Log(msg);
            }
            if (m_ipc && m_ipc->ensure_connected()) {
                VrIpcControllerStatusPayload cs{ m_lastExternalCtrlCount, virtActiveU32 };
                if (m_ipc->send(VrIpcMsgType::ControllerStatus, &cs, sizeof(cs))) {
                    m_lastReportedExtCount = m_lastExternalCtrlCount;
                    m_lastReportedVirtualActive = virtActiveU32;
                }
            }
        }
    }

    std::mutex m_syncMtx;
    std::atomic<bool> m_shmWatchStop{ false };
    std::atomic<bool> m_shmWatchRunning{ false };
    std::thread m_shmWatchThread;
    VrShmReader m_shmReader;
    std::unique_ptr<VrDriverIpcClient> m_ipc;
    std::unique_ptr<Desk2XRHmdDriver> m_hmd;
    std::unique_ptr<Desk2XRControllerDriver> m_ctrlLeft;
    std::unique_ptr<Desk2XRControllerDriver> m_ctrlRight;
    std::atomic<bool> m_hmdAdded{ false };
    std::atomic<bool> m_ctrlsAdded{ false };
    std::atomic<bool> m_virtualCtrlsActive{ false };
    bool m_initialExtScanDone = false;
    bool m_forceExtCtrlScan = true;
    uint64_t m_lastExtScanNs = 0ULL;
    uint64_t m_lastExternalCtrlSeenNs = 0ULL;
    uint32_t m_lastExternalCtrlCount = 0u;
    uint32_t m_lastReportedExtCount = 0xFFFFFFFFu;
    uint32_t m_lastReportedVirtualActive = 0xFFFFFFFFu;
    uint32_t m_lastScenePid = 0u;
};

Desk2XRServerProvider g_serverProvider;

} // namespace

VR_INTERFACE void* HmdDriverFactory(const char* pInterfaceName, int* pReturnCode) {
    if (pInterfaceName && std::strcmp(vr::IServerTrackedDeviceProvider_Version, pInterfaceName) == 0) {
        if (pReturnCode) *pReturnCode = vr::VRInitError_None;
        return static_cast<vr::IServerTrackedDeviceProvider*>(&g_serverProvider);
    }
    if (pReturnCode) *pReturnCode = vr::VRInitError_Init_InterfaceNotFound;
    return nullptr;
}
