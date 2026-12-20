// Desk2XR Windows 11 Media Foundation Virtual Camera COM MediaSource DLL.
// Loaded by Windows Camera Frame Server (svchost.exe / LOCAL SERVICE) and reads
// double-buffered 1920x1080 NV12 frames from Global\Desk2XRVcamShm_v1 (lock-free).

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
#define NTDDI_VERSION 0x0A00000B
#endif

#include <windows.h>
#include <objbase.h>
#include <unknwn.h>
#include <ks.h>
#include <ksmedia.h>
#include <ksproxy.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mfvirtualcamera.h>
#include <winrt/base.h>

#include "vcam_shared_win.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace {

std::atomic<LONG> g_moduleObjects{ 0 };

using MFCreateSensorProfileCollectionFn = HRESULT(STDAPICALLTYPE*)(IMFSensorProfileCollection**);
using MFCreateSensorProfileFn = HRESULT(STDAPICALLTYPE*)(REFGUID, UINT32, LPCWSTR, IMFSensorProfile**);

HRESULT create_sensor_profiles(IMFAttributes* targetAttrs) {
    if (!targetAttrs) return E_INVALIDARG;
    HMODULE hMod = LoadLibraryW(L"mfsensorgroup.dll");
    if (!hMod) return S_OK; // Graceful on older OS builds
    auto pCreateCol = reinterpret_cast<MFCreateSensorProfileCollectionFn>(
        GetProcAddress(hMod, "MFCreateSensorProfileCollection"));
    auto pCreateProf = reinterpret_cast<MFCreateSensorProfileFn>(
        GetProcAddress(hMod, "MFCreateSensorProfile"));
    if (!pCreateCol || !pCreateProf) return S_OK;

    winrt::com_ptr<IMFSensorProfileCollection> col;
    if (FAILED(pCreateCol(col.put())) || !col) return S_OK;

    winrt::com_ptr<IMFSensorProfile> legacyProf;
    if (SUCCEEDED(pCreateProf(KSCAMERAPROFILE_Legacy, 0, nullptr, legacyProf.put())) && legacyProf) {
        legacyProf->AddProfileFilter(0, L"((RES==;FRT<=30,1;SUT==))");
        col->AddProfile(legacyProf.get());
    }
    winrt::com_ptr<IMFSensorProfile> hfrProf;
    if (SUCCEEDED(pCreateProf(KSCAMERAPROFILE_HighFrameRate, 0, nullptr, hfrProf.put())) && hfrProf) {
        hfrProf->AddProfileFilter(0, L"((RES==;FRT>=60,1;SUT==))");
        col->AddProfile(hfrProf.get());
    }
    targetAttrs->SetUnknown(MF_DEVICEMFT_SENSORPROFILE_COLLECTION, col.get());
    return S_OK;
}

struct VcamModeDef {
    uint32_t width;
    uint32_t height;
    uint32_t fps;
    bool isRgb32;
};

static constexpr VcamModeDef kVcamModes[] = {
    { 1920u, 1080u, 30u, false },
    { 1920u, 1080u, 60u, false },
    { 1280u,  720u, 30u, false },
    { 1280u,  720u, 60u, false },
    { 1920u, 1080u, 30u, true  },
};

HRESULT make_video_media_type(const VcamModeDef& m, IMFMediaType** outMt) {
    if (!outMt) return E_POINTER;
    *outMt = nullptr;
    winrt::com_ptr<IMFMediaType> mt;
    HRESULT hr = MFCreateMediaType(mt.put());
    if (FAILED(hr)) return hr;

    mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    mt->SetGUID(MF_MT_SUBTYPE, m.isRgb32 ? MFVideoFormat_RGB32 : MFVideoFormat_NV12);
    mt->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    mt->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
    MFSetAttributeSize(mt.get(), MF_MT_FRAME_SIZE, m.width, m.height);
    MFSetAttributeRatio(mt.get(), MF_MT_FRAME_RATE, m.fps, 1u);
    MFSetAttributeRatio(mt.get(), MF_MT_PIXEL_ASPECT_RATIO, 1u, 1u);
    const UINT32 stride = m.isRgb32 ? (m.width * 4u) : m.width;
    mt->SetUINT32(MF_MT_DEFAULT_STRIDE, stride);
    const UINT32 sampleSz = m.isRgb32
        ? (m.width * m.height * 4u)
        : (m.width * m.height * 3u / 2u);
    mt->SetUINT32(MF_MT_SAMPLE_SIZE, sampleSz);
    mt->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE);
    mt->SetUINT32(MF_MT_AVG_BITRATE, sampleSz * 8u * m.fps);
    if (!m.isRgb32) {
        mt->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
        mt->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
        mt->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
    }
    *outMt = mt.detach();
    return S_OK;
}

struct Desk2XRCameraMediaSource;

struct Desk2XRCameraMediaStream : public IMFMediaStream2 {
    Desk2XRCameraMediaStream() { g_moduleObjects.fetch_add(1); }
    virtual ~Desk2XRCameraMediaStream() {
        Shutdown();
        g_moduleObjects.fetch_sub(1);
    }

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (riid == __uuidof(IUnknown) ||
            riid == __uuidof(IMFMediaEventGenerator) ||
            riid == __uuidof(IMFMediaStream) ||
            riid == __uuidof(IMFMediaStream2)) {
            *ppv = static_cast<IMFMediaStream2*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(m_ref.fetch_add(1) + 1);
    }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG c = static_cast<ULONG>(m_ref.fetch_sub(1) - 1);
        if (c == 0) delete this;
        return c;
    }

    HRESULT Initialize(IMFMediaSource* parent, DWORD streamId, MFSampleAllocatorUsage usage) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_parent.copy_from(parent);
        m_streamId = streamId;
        m_allocatorUsage = usage;

        HRESULT hr = MFCreateEventQueue(m_eventQueue.put());
        if (FAILED(hr)) return hr;
        hr = MFCreateAttributes(m_attrs.put(), 6);
        if (FAILED(hr)) return hr;
        m_attrs->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, PINNAME_VIDEO_CAPTURE);
        m_attrs->SetUINT32(MF_DEVICESTREAM_STREAM_ID, m_streamId);
        m_attrs->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1);
        m_attrs->SetUINT32(MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES, MFFrameSourceTypes_Color);

        constexpr size_t kCnt = sizeof(kVcamModes) / sizeof(kVcamModes[0]);
        IMFMediaType* types[kCnt]{};
        for (size_t i = 0; i < kCnt; ++i) {
            hr = make_video_media_type(kVcamModes[i], &types[i]);
            if (FAILED(hr)) {
                for (size_t j = 0; j < i; ++j) types[j]->Release();
                return hr;
            }
        }
        hr = MFCreateStreamDescriptor(m_streamId, static_cast<DWORD>(kCnt), types, m_streamDesc.put());
        for (size_t i = 0; i < kCnt; ++i) types[i]->Release();
        if (FAILED(hr)) return hr;

        winrt::com_ptr<IMFMediaTypeHandler> mth;
        hr = m_streamDesc->GetMediaTypeHandler(mth.put());
        if (SUCCEEDED(hr) && mth) {
            winrt::com_ptr<IMFMediaType> defMt;
            if (SUCCEEDED(mth->GetMediaTypeByIndex(0, defMt.put())) && defMt) {
                mth->SetCurrentMediaType(defMt.get());
                m_curMediaType = defMt;
            }
        }
        m_streamDesc->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, PINNAME_VIDEO_CAPTURE);
        m_streamDesc->SetUINT32(MF_DEVICESTREAM_STREAM_ID, m_streamId);
        m_streamDesc->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1);
        m_streamDesc->SetUINT32(MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES, MFFrameSourceTypes_Color);

        m_standby1080.resize(desk2xr::kVcamSlotBytes);
        desk2xr::VcamShmReader::render_standby_1080p_nv12(m_standby1080.data());
        return S_OK;
    }

    // IMFMediaEventGenerator
    HRESULT STDMETHODCALLTYPE BeginGetEvent(IMFAsyncCallback* pCallback, IUnknown* punkState) override {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        return m_eventQueue->BeginGetEvent(pCallback, punkState);
    }
    HRESULT STDMETHODCALLTYPE EndGetEvent(IMFAsyncResult* pResult, IMFMediaEvent** ppEvent) override {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        return m_eventQueue->EndGetEvent(pResult, ppEvent);
    }
    HRESULT STDMETHODCALLTYPE GetEvent(DWORD dwFlags, IMFMediaEvent** ppEvent) override {
        winrt::com_ptr<IMFMediaEventQueue> q;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (m_shutdown) return MF_E_SHUTDOWN;
            q = m_eventQueue;
        }
        return q->GetEvent(dwFlags, ppEvent);
    }
    HRESULT STDMETHODCALLTYPE QueueEvent(MediaEventType met, REFGUID guidExt, HRESULT hrStatus, const PROPVARIANT* pvVal) override {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        return m_eventQueue->QueueEventParamVar(met, guidExt, hrStatus, pvVal);
    }

    // IMFMediaStream
    HRESULT STDMETHODCALLTYPE GetMediaSource(IMFMediaSource** ppMediaSource) override {
        if (!ppMediaSource) return E_POINTER;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        m_parent.copy_to(ppMediaSource);
        return *ppMediaSource ? S_OK : E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE GetStreamDescriptor(IMFStreamDescriptor** ppStreamDescriptor) override {
        if (!ppStreamDescriptor) return E_POINTER;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        m_streamDesc.copy_to(ppStreamDescriptor);
        return *ppStreamDescriptor ? S_OK : E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE RequestSample(IUnknown* pToken) override {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        if (m_state != MF_STREAM_STATE_RUNNING) return MF_E_INVALIDREQUEST;
        winrt::com_ptr<IUnknown> tok;
        if (pToken) tok.copy_from(pToken);
        m_reqTokens.push_back(std::move(tok));
        m_workerCv.notify_one();
        return S_OK;
    }

    // IMFMediaStream2
    HRESULT STDMETHODCALLTYPE SetStreamState(MF_STREAM_STATE state) override {
        if (state == MF_STREAM_STATE_RUNNING) {
            return Start(nullptr, false);
        }
        if (state == MF_STREAM_STATE_STOPPED) {
            return Stop(false);
        }
        if (state == MF_STREAM_STATE_PAUSED) {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (m_shutdown) return MF_E_SHUTDOWN;
            if (m_state != MF_STREAM_STATE_RUNNING) return MF_E_INVALID_STATE_TRANSITION;
            m_state = MF_STREAM_STATE_PAUSED;
            return S_OK;
        }
        return MF_E_INVALID_STATE_TRANSITION;
    }
    HRESULT STDMETHODCALLTYPE GetStreamState(MF_STREAM_STATE* pState) override {
        if (!pState) return E_POINTER;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        *pState = m_state;
        return S_OK;
    }

    HRESULT SetSampleAllocator(IMFVideoSampleAllocator* alloc) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        if (m_state == MF_STREAM_STATE_RUNNING) return MF_E_INVALIDREQUEST;
        m_allocator.copy_from(alloc);
        return S_OK;
    }

    HRESULT Start(IMFMediaType* newMt, bool sendEvent) {
        stop_worker();
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        if (newMt) {
            m_curMediaType.copy_from(newMt);
        }
        if (!m_curMediaType) return E_UNEXPECTED;

        GUID sub{};
        UINT32 w = 1920u, h = 1080u, fpsNum = 30u, fpsDen = 1u;
        m_curMediaType->GetGUID(MF_MT_SUBTYPE, &sub);
        MFGetAttributeSize(m_curMediaType.get(), MF_MT_FRAME_SIZE, &w, &h);
        MFGetAttributeRatio(m_curMediaType.get(), MF_MT_FRAME_RATE, &fpsNum, &fpsDen);
        m_isRgb32 = (sub == MFVideoFormat_RGB32);
        m_width = (w > 0) ? w : 1920u;
        m_height = (h > 0) ? h : 1080u;
        m_fps = (fpsDen > 0 && fpsNum > 0) ? (fpsNum / fpsDen) : 30u;
        if (m_fps < 15u || m_fps > 60u) m_fps = 30u;

        if (!m_allocator) {
            MFCreateVideoSampleAllocatorEx(IID_PPV_ARGS(m_allocator.put()));
        }
        if (m_allocator) {
            m_allocator->InitializeSampleAllocator(6, m_curMediaType.get());
        }

        m_state = MF_STREAM_STATE_RUNNING;
        m_workerStop = false;
        m_worker = std::thread([this]() { sample_worker_loop(); });

        if (sendEvent && m_eventQueue) {
            m_eventQueue->QueueEventParamVar(MEStreamStarted, GUID_NULL, S_OK, nullptr);
        }
        return S_OK;
    }

    HRESULT Stop(bool sendEvent) {
        stop_worker();
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        m_state = MF_STREAM_STATE_STOPPED;
        m_reqTokens.clear();
        if (sendEvent && m_eventQueue) {
            m_eventQueue->QueueEventParamVar(MEStreamStopped, GUID_NULL, S_OK, nullptr);
        }
        return S_OK;
    }

    void Shutdown() {
        stop_worker();
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return;
        m_shutdown = true;
        m_state = MF_STREAM_STATE_STOPPED;
        m_reqTokens.clear();
        if (m_eventQueue) {
            m_eventQueue->Shutdown();
            m_eventQueue = nullptr;
        }
        m_allocator = nullptr;
        m_curMediaType = nullptr;
        m_streamDesc = nullptr;
        m_attrs = nullptr;
        m_parent = nullptr;
        m_shmReader.close();
    }

    DWORD Id() const { return m_streamId; }
    MFSampleAllocatorUsage AllocatorUsage() const { return m_allocatorUsage; }
    winrt::com_ptr<IMFAttributes> StreamAttrs() {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_attrs;
    }

private:
    void stop_worker() {
        std::thread toJoin;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_workerStop = true;
            m_workerCv.notify_all();
            if (m_worker.joinable()) {
                toJoin = std::move(m_worker);
            }
        }
        if (toJoin.joinable()) toJoin.join();
    }

    void sample_worker_loop() {
        auto nextTick = std::chrono::steady_clock::now();
        std::vector<uint8_t> liveNv12;

        for (;;) {
            winrt::com_ptr<IUnknown> tok;
            winrt::com_ptr<IMFVideoSampleAllocator> alloc;
            winrt::com_ptr<IMFMediaEventQueue> eq;
            uint32_t w = 1920u, h = 1080u, fps = 30u;
            bool isRgb = false;
            {
                std::unique_lock<std::mutex> lk(m_mtx);
                m_workerCv.wait(lk, [&]() {
                    return m_workerStop || m_shutdown || !m_reqTokens.empty();
                });
                if (m_workerStop || m_shutdown) break;
                tok = std::move(m_reqTokens.front());
                m_reqTokens.pop_front();
                alloc = m_allocator;
                eq = m_eventQueue;
                w = m_width;
                h = m_height;
                fps = m_fps;
                isRgb = m_isRgb32;
            }

            const auto period = std::chrono::microseconds(1000000ULL / fps);
            const auto now = std::chrono::steady_clock::now();
            if (nextTick > now) {
                std::this_thread::sleep_until(nextTick);
            } else {
                nextTick = now;
            }
            nextTick += period;

            const bool gotLive = m_shmReader.read_latest_1080p_nv12(liveNv12);
            const uint8_t* srcNv12 = gotLive ? liveNv12.data() : m_standby1080.data();

            winrt::com_ptr<IMFSample> sample;
            if (alloc && SUCCEEDED(alloc->AllocateSample(sample.put())) && sample) {
                // Allocated from FrameServer / provided allocator
            } else {
                MFCreateSample(sample.put());
                const DWORD cb = isRgb ? (w * h * 4u) : (w * h * 3u / 2u);
                winrt::com_ptr<IMFMediaBuffer> buf;
                if (SUCCEEDED(MFCreateMemoryBuffer(cb, buf.put())) && buf) {
                    sample->AddBuffer(buf.get());
                }
            }
            if (!sample) continue;

            winrt::com_ptr<IMFMediaBuffer> outBuf;
            if (SUCCEEDED(sample->GetBufferByIndex(0, outBuf.put())) && outBuf) {
                winrt::com_ptr<IMF2DBuffer2> b2d;
                if (SUCCEEDED(outBuf->QueryInterface(IID_PPV_ARGS(b2d.put()))) && b2d) {
                    BYTE* pScan = nullptr;
                    BYTE* pStart = nullptr;
                    LONG pitch = 0;
                    DWORD cbLen = 0;
                    if (SUCCEEDED(b2d->Lock2DSize(MF2DBuffer_LockFlags_Write, &pScan, &pitch, &pStart, &cbLen)) && pScan) {
                        if (isRgb) {
                            desk2xr::VcamShmReader::write_rgb32_bt709_scaled(srcNv12, pScan, pitch, cbLen, w, h);
                        } else {
                            desk2xr::VcamShmReader::write_nv12_scaled(srcNv12, pScan, pitch, cbLen, w, h);
                        }
                        b2d->Unlock2D();
                    }
                } else {
                    BYTE* pRaw = nullptr;
                    DWORD maxLen = 0, curLen = 0;
                    if (SUCCEEDED(outBuf->Lock(&pRaw, &maxLen, &curLen)) && pRaw) {
                        if (isRgb) {
                            desk2xr::VcamShmReader::write_rgb32_bt709_scaled(srcNv12, pRaw, static_cast<LONG>(w * 4u), maxLen, w, h);
                            outBuf->SetCurrentLength(w * h * 4u);
                        } else {
                            desk2xr::VcamShmReader::write_nv12_scaled(srcNv12, pRaw, static_cast<LONG>(w), maxLen, w, h);
                            outBuf->SetCurrentLength(w * h * 3u / 2u);
                        }
                        outBuf->Unlock();
                    }
                }
            }

            sample->SetSampleTime(MFGetSystemTime());
            sample->SetSampleDuration(static_cast<LONGLONG>(10000000ULL / fps));
            if (tok) {
                sample->SetUnknown(MFSampleExtension_Token, tok.get());
            }
            if (eq) {
                eq->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample.get());
            }
        }
    }

    std::atomic<LONG> m_ref{ 1 };
    std::mutex m_mtx;
    std::condition_variable m_workerCv;
    std::thread m_worker;
    bool m_workerStop = false;
    std::deque<winrt::com_ptr<IUnknown>> m_reqTokens;

    winrt::com_ptr<IMFMediaSource> m_parent;
    winrt::com_ptr<IMFMediaEventQueue> m_eventQueue;
    winrt::com_ptr<IMFAttributes> m_attrs;
    winrt::com_ptr<IMFStreamDescriptor> m_streamDesc;
    winrt::com_ptr<IMFVideoSampleAllocator> m_allocator;
    winrt::com_ptr<IMFMediaType> m_curMediaType;

    DWORD m_streamId = 0;
    MFSampleAllocatorUsage m_allocatorUsage = MFSampleAllocatorUsage_UsesProvidedAllocator;
    MF_STREAM_STATE m_state = MF_STREAM_STATE_STOPPED;
    bool m_shutdown = false;
    bool m_isRgb32 = false;
    uint32_t m_width = 1920u;
    uint32_t m_height = 1080u;
    uint32_t m_fps = 30u;

    desk2xr::VcamShmReader m_shmReader;
    std::vector<uint8_t> m_standby1080;
};

struct Desk2XRCameraMediaSource
    : public IMFMediaSourceEx,
      public IMFGetService,
      public IKsControl,
      public IMFSampleAllocatorControl {
    Desk2XRCameraMediaSource() { g_moduleObjects.fetch_add(1); }
    virtual ~Desk2XRCameraMediaSource() {
        Shutdown();
        g_moduleObjects.fetch_sub(1);
    }

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (riid == __uuidof(IUnknown) ||
            riid == __uuidof(IMFMediaEventGenerator) ||
            riid == __uuidof(IMFMediaSource) ||
            riid == __uuidof(IMFMediaSourceEx)) {
            *ppv = static_cast<IMFMediaSourceEx*>(this);
        } else if (riid == __uuidof(IMFGetService)) {
            *ppv = static_cast<IMFGetService*>(this);
        } else if (riid == __uuidof(IKsControl)) {
            *ppv = static_cast<IKsControl*>(this);
        } else if (riid == __uuidof(IMFSampleAllocatorControl)) {
            *ppv = static_cast<IMFSampleAllocatorControl*>(this);
        } else {
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(m_ref.fetch_add(1) + 1);
    }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG c = static_cast<ULONG>(m_ref.fetch_sub(1) - 1);
        if (c == 0) delete this;
        return c;
    }

    HRESULT Initialize(IMFAttributes* activateAttrs) {
        std::lock_guard<std::mutex> lk(m_mtx);
        HRESULT hr = MFCreateAttributes(m_attrs.put(), 4);
        if (FAILED(hr)) return hr;
        if (activateAttrs) activateAttrs->CopyAllItems(m_attrs.get());
        create_sensor_profiles(m_attrs.get());

        hr = MFCreateEventQueue(m_eventQueue.put());
        if (FAILED(hr)) return hr;

        m_stream.attach(new Desk2XRCameraMediaStream());
        hr = m_stream->Initialize(this, 0, MFSampleAllocatorUsage_UsesProvidedAllocator);
        if (FAILED(hr)) return hr;

        winrt::com_ptr<IMFStreamDescriptor> sd;
        hr = m_stream->GetStreamDescriptor(sd.put());
        if (FAILED(hr)) return hr;
        IMFStreamDescriptor* sdArr[1] = { sd.get() };
        hr = MFCreatePresentationDescriptor(1, sdArr, m_presDesc.put());
        if (FAILED(hr)) return hr;
        m_presDesc->SelectStream(0);
        m_started = false;
        m_shutdown = false;
        return S_OK;
    }

    // IMFMediaEventGenerator
    HRESULT STDMETHODCALLTYPE BeginGetEvent(IMFAsyncCallback* pCallback, IUnknown* punkState) override {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        return m_eventQueue->BeginGetEvent(pCallback, punkState);
    }
    HRESULT STDMETHODCALLTYPE EndGetEvent(IMFAsyncResult* pResult, IMFMediaEvent** ppEvent) override {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        return m_eventQueue->EndGetEvent(pResult, ppEvent);
    }
    HRESULT STDMETHODCALLTYPE GetEvent(DWORD dwFlags, IMFMediaEvent** ppEvent) override {
        winrt::com_ptr<IMFMediaEventQueue> q;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (m_shutdown) return MF_E_SHUTDOWN;
            q = m_eventQueue;
        }
        return q->GetEvent(dwFlags, ppEvent);
    }
    HRESULT STDMETHODCALLTYPE QueueEvent(MediaEventType met, REFGUID guidExt, HRESULT hrStatus, const PROPVARIANT* pvVal) override {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        return m_eventQueue->QueueEventParamVar(met, guidExt, hrStatus, pvVal);
    }

    // IMFMediaSource
    HRESULT STDMETHODCALLTYPE CreatePresentationDescriptor(IMFPresentationDescriptor** ppPD) override {
        if (!ppPD) return E_POINTER;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        return m_presDesc->Clone(ppPD);
    }
    HRESULT STDMETHODCALLTYPE GetCharacteristics(DWORD* pdwCharacteristics) override {
        if (!pdwCharacteristics) return E_POINTER;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        *pdwCharacteristics = MFMEDIASOURCE_IS_LIVE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Pause() override {
        return MF_E_INVALID_STATE_TRANSITION;
    }
    HRESULT STDMETHODCALLTYPE Shutdown() override {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return S_OK;
        m_shutdown = true;
        if (m_stream) {
            m_stream->Shutdown();
            m_stream = nullptr;
        }
        if (m_eventQueue) {
            m_eventQueue->Shutdown();
            m_eventQueue = nullptr;
        }
        m_presDesc = nullptr;
        m_attrs = nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Start(IMFPresentationDescriptor* pPD, const GUID* pguidTimeFormat, const PROPVARIANT* pvarStartPos) override {
        if (!pPD || !pvarStartPos) return E_INVALIDARG;
        if (pguidTimeFormat && *pguidTimeFormat != GUID_NULL) return MF_E_UNSUPPORTED_TIME_FORMAT;

        winrt::com_ptr<Desk2XRCameraMediaStream> st;
        winrt::com_ptr<IMFMediaEventQueue> eq;
        winrt::com_ptr<IMFMediaType> chosenMt;
        BOOL selected = FALSE;
        bool wasSelected = false;
        bool sendNewStream = false;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (m_shutdown) return MF_E_SHUTDOWN;
            DWORD cnt = 0;
            if (FAILED(pPD->GetStreamDescriptorCount(&cnt)) || cnt != 1) return E_INVALIDARG;

            winrt::com_ptr<IMFStreamDescriptor> sd;
            HRESULT hr = pPD->GetStreamDescriptorByIndex(0, &selected, sd.put());
            if (FAILED(hr)) return hr;

            BOOL prevSel = FALSE;
            winrt::com_ptr<IMFStreamDescriptor> localSd;
            if (SUCCEEDED(m_presDesc->GetStreamDescriptorByIndex(0, &prevSel, localSd.put()))) {
                wasSelected = (prevSel != FALSE);
            }
            sendNewStream = !m_streamEverStarted;

            if (selected) {
                m_presDesc->SelectStream(0);
                m_streamEverStarted = true;
                winrt::com_ptr<IMFMediaTypeHandler> mth;
                if (SUCCEEDED(sd->GetMediaTypeHandler(mth.put())) && mth) {
                    mth->GetCurrentMediaType(chosenMt.put());
                }
            } else if (wasSelected) {
                m_presDesc->DeselectStream(0);
            }
            st = m_stream;
            eq = m_eventQueue;
            m_started = (selected != FALSE);
        }

        if (selected && st) {
            winrt::com_ptr<IUnknown> unk;
            st->QueryInterface(IID_PPV_ARGS(unk.put()));
            eq->QueueEventParamUnk(sendNewStream ? MENewStream : MEUpdatedStream, GUID_NULL, S_OK, unk.get());
            HRESULT hr = st->Start(chosenMt.get(), true);
            if (FAILED(hr)) return hr;
        } else if (wasSelected && st) {
            st->Stop(false);
        }

        PROPVARIANT vt{};
        vt.vt = VT_I8;
        vt.hVal.QuadPart = MFGetSystemTime();
        eq->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, &vt);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Stop() override {
        winrt::com_ptr<Desk2XRCameraMediaStream> st;
        winrt::com_ptr<IMFMediaEventQueue> eq;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (m_shutdown) return MF_E_SHUTDOWN;
            if (!m_started) return MF_E_INVALID_STATE_TRANSITION;
            m_started = false;
            m_presDesc->DeselectStream(0);
            st = m_stream;
            eq = m_eventQueue;
        }
        if (st) st->Stop(true);
        PROPVARIANT vt{};
        vt.vt = VT_I8;
        vt.hVal.QuadPart = MFGetSystemTime();
        eq->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, &vt);
        return S_OK;
    }

    // IMFMediaSourceEx
    HRESULT STDMETHODCALLTYPE GetSourceAttributes(IMFAttributes** ppAttributes) override {
        if (!ppAttributes) return E_POINTER;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        m_attrs.copy_to(ppAttributes);
        return *ppAttributes ? S_OK : E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE GetStreamAttributes(DWORD dwStreamId, IMFAttributes** ppAttributes) override {
        if (!ppAttributes) return E_POINTER;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        if (!m_stream || m_stream->Id() != dwStreamId) return MF_E_NOT_FOUND;
        auto attrs = m_stream->StreamAttrs();
        attrs.copy_to(ppAttributes);
        return *ppAttributes ? S_OK : E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE SetD3DManager(IUnknown*) override {
        return E_NOTIMPL;
    }

    // IMFGetService
    HRESULT STDMETHODCALLTYPE GetService(REFGUID, REFIID, LPVOID* ppvObject) override {
        if (ppvObject) *ppvObject = nullptr;
        return MF_E_UNSUPPORTED_SERVICE;
    }

    // IKsControl
    HRESULT STDMETHODCALLTYPE KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG* pBytesReturned) override {
        if (pBytesReturned) *pBytesReturned = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }
    HRESULT STDMETHODCALLTYPE KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG* pBytesReturned) override {
        if (pBytesReturned) *pBytesReturned = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }
    HRESULT STDMETHODCALLTYPE KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG* pBytesReturned) override {
        if (pBytesReturned) *pBytesReturned = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }

    // IMFSampleAllocatorControl
    HRESULT STDMETHODCALLTYPE SetDefaultAllocator(DWORD dwOutputStreamID, IUnknown* pAllocator) override {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        if (!m_stream || m_stream->Id() != dwOutputStreamID || !pAllocator) return E_INVALIDARG;
        winrt::com_ptr<IMFVideoSampleAllocator> alloc;
        HRESULT hr = pAllocator->QueryInterface(IID_PPV_ARGS(alloc.put()));
        if (FAILED(hr)) return hr;
        return m_stream->SetSampleAllocator(alloc.get());
    }
    HRESULT STDMETHODCALLTYPE GetAllocatorUsage(DWORD dwOutputStreamID, DWORD* pdwInputStreamID, MFSampleAllocatorUsage* peUsage) override {
        if (!pdwInputStreamID || !peUsage) return E_POINTER;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_shutdown) return MF_E_SHUTDOWN;
        if (!m_stream || m_stream->Id() != dwOutputStreamID) return MF_E_NOT_FOUND;
        *pdwInputStreamID = dwOutputStreamID;
        *peUsage = m_stream->AllocatorUsage();
        return S_OK;
    }

private:
    std::atomic<LONG> m_ref{ 1 };
    std::mutex m_mtx;
    winrt::com_ptr<IMFAttributes> m_attrs;
    winrt::com_ptr<IMFMediaEventQueue> m_eventQueue;
    winrt::com_ptr<IMFPresentationDescriptor> m_presDesc;
    winrt::com_ptr<Desk2XRCameraMediaStream> m_stream;
    bool m_started = false;
    bool m_streamEverStarted = false;
    bool m_shutdown = false;
};

struct Desk2XRCameraActivate : public IMFActivate {
    Desk2XRCameraActivate() { g_moduleObjects.fetch_add(1); }
    virtual ~Desk2XRCameraActivate() { g_moduleObjects.fetch_sub(1); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (riid == __uuidof(IUnknown) ||
            riid == __uuidof(IMFAttributes) ||
            riid == __uuidof(IMFActivate)) {
            *ppv = static_cast<IMFActivate*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(m_ref.fetch_add(1) + 1);
    }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG c = static_cast<ULONG>(m_ref.fetch_sub(1) - 1);
        if (c == 0) delete this;
        return c;
    }

    HRESULT Initialize() {
        return MFCreateAttributes(m_attrs.put(), 4);
    }

    // IMFActivate
    HRESULT STDMETHODCALLTYPE ActivateObject(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (!m_source) {
            winrt::com_ptr<Desk2XRCameraMediaSource> src;
            src.attach(new Desk2XRCameraMediaSource());
            HRESULT hr = src->Initialize(m_attrs.get());
            if (FAILED(hr)) return hr;
            m_source = src;
        }
        return m_source->QueryInterface(riid, ppv);
    }
    HRESULT STDMETHODCALLTYPE ShutdownObject() override {
        if (m_source) {
            m_source->Shutdown();
            m_source = nullptr;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DetachObject() override {
        m_source = nullptr;
        return S_OK;
    }

    // IMFAttributes forwarding
    HRESULT STDMETHODCALLTYPE GetItem(REFGUID k, PROPVARIANT* v) override { return m_attrs->GetItem(k, v); }
    HRESULT STDMETHODCALLTYPE GetItemType(REFGUID k, MF_ATTRIBUTE_TYPE* t) override { return m_attrs->GetItemType(k, t); }
    HRESULT STDMETHODCALLTYPE CompareItem(REFGUID k, REFPROPVARIANT v, BOOL* r) override { return m_attrs->CompareItem(k, v, r); }
    HRESULT STDMETHODCALLTYPE Compare(IMFAttributes* o, MF_ATTRIBUTES_MATCH_TYPE t, BOOL* r) override { return m_attrs->Compare(o, t, r); }
    HRESULT STDMETHODCALLTYPE GetUINT32(REFGUID k, UINT32* v) override { return m_attrs->GetUINT32(k, v); }
    HRESULT STDMETHODCALLTYPE GetUINT64(REFGUID k, UINT64* v) override { return m_attrs->GetUINT64(k, v); }
    HRESULT STDMETHODCALLTYPE GetDouble(REFGUID k, double* v) override { return m_attrs->GetDouble(k, v); }
    HRESULT STDMETHODCALLTYPE GetGUID(REFGUID k, GUID* v) override { return m_attrs->GetGUID(k, v); }
    HRESULT STDMETHODCALLTYPE GetStringLength(REFGUID k, UINT32* l) override { return m_attrs->GetStringLength(k, l); }
    HRESULT STDMETHODCALLTYPE GetString(REFGUID k, LPWSTR s, UINT32 c, UINT32* l) override { return m_attrs->GetString(k, s, c, l); }
    HRESULT STDMETHODCALLTYPE GetAllocatedString(REFGUID k, LPWSTR* s, UINT32* l) override { return m_attrs->GetAllocatedString(k, s, l); }
    HRESULT STDMETHODCALLTYPE GetBlobSize(REFGUID k, UINT32* l) override { return m_attrs->GetBlobSize(k, l); }
    HRESULT STDMETHODCALLTYPE GetBlob(REFGUID k, UINT8* b, UINT32 c, UINT32* l) override { return m_attrs->GetBlob(k, b, c, l); }
    HRESULT STDMETHODCALLTYPE GetAllocatedBlob(REFGUID k, UINT8** b, UINT32* l) override { return m_attrs->GetAllocatedBlob(k, b, l); }
    HRESULT STDMETHODCALLTYPE GetUnknown(REFGUID k, REFIID r, LPVOID* p) override { return m_attrs->GetUnknown(k, r, p); }
    HRESULT STDMETHODCALLTYPE SetItem(REFGUID k, REFPROPVARIANT v) override { return m_attrs->SetItem(k, v); }
    HRESULT STDMETHODCALLTYPE DeleteItem(REFGUID k) override { return m_attrs->DeleteItem(k); }
    HRESULT STDMETHODCALLTYPE DeleteAllItems() override { return m_attrs->DeleteAllItems(); }
    HRESULT STDMETHODCALLTYPE SetUINT32(REFGUID k, UINT32 v) override { return m_attrs->SetUINT32(k, v); }
    HRESULT STDMETHODCALLTYPE SetUINT64(REFGUID k, UINT64 v) override { return m_attrs->SetUINT64(k, v); }
    HRESULT STDMETHODCALLTYPE SetDouble(REFGUID k, double v) override { return m_attrs->SetDouble(k, v); }
    HRESULT STDMETHODCALLTYPE SetGUID(REFGUID k, REFGUID v) override { return m_attrs->SetGUID(k, v); }
    HRESULT STDMETHODCALLTYPE SetString(REFGUID k, LPCWSTR v) override { return m_attrs->SetString(k, v); }
    HRESULT STDMETHODCALLTYPE SetBlob(REFGUID k, const UINT8* b, UINT32 c) override { return m_attrs->SetBlob(k, b, c); }
    HRESULT STDMETHODCALLTYPE SetUnknown(REFGUID k, IUnknown* p) override { return m_attrs->SetUnknown(k, p); }
    HRESULT STDMETHODCALLTYPE LockStore() override { return m_attrs->LockStore(); }
    HRESULT STDMETHODCALLTYPE UnlockStore() override { return m_attrs->UnlockStore(); }
    HRESULT STDMETHODCALLTYPE GetCount(UINT32* c) override { return m_attrs->GetCount(c); }
    HRESULT STDMETHODCALLTYPE GetItemByIndex(UINT32 i, GUID* k, PROPVARIANT* v) override { return m_attrs->GetItemByIndex(i, k, v); }
    HRESULT STDMETHODCALLTYPE CopyAllItems(IMFAttributes* d) override { return m_attrs->CopyAllItems(d); }

private:
    std::atomic<LONG> m_ref{ 1 };
    winrt::com_ptr<IMFAttributes> m_attrs;
    winrt::com_ptr<Desk2XRCameraMediaSource> m_source;
};

struct Desk2XRCameraActivateFactory : public IClassFactory {
    Desk2XRCameraActivateFactory() { g_moduleObjects.fetch_add(1); }
    virtual ~Desk2XRCameraActivateFactory() { g_moduleObjects.fetch_sub(1); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IClassFactory)) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(m_ref.fetch_add(1) + 1);
    }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG c = static_cast<ULONG>(m_ref.fetch_sub(1) - 1);
        if (c == 0) delete this;
        return c;
    }

    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* pUnkOuter, REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (pUnkOuter) return CLASS_E_NOAGGREGATION;
        winrt::com_ptr<Desk2XRCameraActivate> obj;
        obj.attach(new Desk2XRCameraActivate());
        HRESULT hr = obj->Initialize();
        if (FAILED(hr)) return hr;
        return obj->QueryInterface(riid, ppv);
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) override { return S_OK; }

private:
    std::atomic<LONG> m_ref{ 1 };
};

} // namespace

BOOL APIENTRY DllMain(HMODULE, DWORD, LPVOID) {
    return TRUE;
}

extern "C" HRESULT __stdcall DllCanUnloadNow(void) {
    return (g_moduleObjects.load() == 0) ? S_OK : S_FALSE;
}

extern "C" HRESULT __stdcall DllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (clsid == desk2xr::kDesk2XRVcamClsid) {
        winrt::com_ptr<Desk2XRCameraActivateFactory> factory;
        factory.attach(new Desk2XRCameraActivateFactory());
        return factory->QueryInterface(riid, ppv);
    }
    return CLASS_E_CLASSNOTAVAILABLE;
}
