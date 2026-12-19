#include "gamepad_uinput.hpp"
#include "config.hpp"
#include <linux/input.h>
#include <linux/uinput.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <unordered_map>

namespace d2x {

namespace {
// XUSB button bitmasks matching Android XR Protocol.kt
constexpr uint16_t XUSB_DPAD_UP        = 0x0001;
constexpr uint16_t XUSB_DPAD_DOWN      = 0x0002;
constexpr uint16_t XUSB_DPAD_LEFT      = 0x0004;
constexpr uint16_t XUSB_DPAD_RIGHT     = 0x0008;
constexpr uint16_t XUSB_START          = 0x0010;
constexpr uint16_t XUSB_BACK           = 0x0020;
constexpr uint16_t XUSB_LEFT_THUMB     = 0x0040;
constexpr uint16_t XUSB_RIGHT_THUMB    = 0x0080;
constexpr uint16_t XUSB_LEFT_SHOULDER  = 0x0100;
constexpr uint16_t XUSB_RIGHT_SHOULDER = 0x0200;
constexpr uint16_t XUSB_GUIDE          = 0x0400;
constexpr uint16_t XUSB_A              = 0x1000;
constexpr uint16_t XUSB_B              = 0x2000;
constexpr uint16_t XUSB_X              = 0x4000;
constexpr uint16_t XUSB_Y              = 0x8000;

void sendEv(int fd, uint16_t type, uint16_t code, int32_t value) {
    struct input_event ev{};
    ev.type = type;
    ev.code = code;
    ev.value = value;
    ssize_t n = ::write(fd, &ev, sizeof(ev));
    (void)n;
}

void setupAbs(int fd, uint16_t code, int32_t minV, int32_t maxV, int32_t fuzz, int32_t flat) {
    ioctl(fd, UI_SET_ABSBIT, code);
    struct uinput_abs_setup abs{};
    abs.code = code;
    abs.absinfo.minimum = minV;
    abs.absinfo.maximum = maxV;
    abs.absinfo.fuzz = fuzz;
    abs.absinfo.flat = flat;
    ioctl(fd, UI_ABS_SETUP, &abs);
}
} // namespace

LinuxGamepadController& LinuxGamepadController::shared() {
    static LinuxGamepadController inst;
    return inst;
}

bool LinuxGamepadController::testUinputAvailable() {
    int fd = ::open("/dev/uinput", O_RDWR | O_NONBLOCK);
    if (fd < 0) return false;
    ::close(fd);
    return true;
}

void LinuxGamepadController::pushFeedback(const D2xGamepadFeedbackPayload& fb) {
    std::lock_guard<std::mutex> lk(fbMu_);
    ++fbSeq_;
    fbQueue_.push_back({fbSeq_, fb});
    while (fbQueue_.size() > 64) fbQueue_.pop_front();
}

uint64_t LinuxGamepadController::currentFeedbackSeq() const {
    std::lock_guard<std::mutex> lk(fbMu_);
    return fbSeq_;
}

bool LinuxGamepadController::pollFeedback(uint64_t& lastSeenSeq, D2xGamepadFeedbackPayload& outFb) {
    std::lock_guard<std::mutex> lk(fbMu_);
    for (const auto& item : fbQueue_) {
        if (item.first > lastSeenSeq) {
            lastSeenSeq = item.first;
            outFb = item.second;
            return true;
        }
    }
    return false;
}

bool LinuxGamepadController::plugSlotLocked(uint8_t slotIdx) {
    if (slotIdx >= 4) return false;
    if (slots_[slotIdx].active && slots_[slotIdx].fd >= 0) return true;

    int fd = ::open("/dev/uinput", O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        auto now = std::chrono::steady_clock::now();
        if (!hasMissingCooldown_ || (now - lastMissingReport_) >= std::chrono::seconds(5)) {
            hasMissingCooldown_ = true;
            lastMissingReport_ = now;
            HostLogger::shared().warn("[gamepad] Cannot open /dev/uinput (errno=" + std::to_string(errno) + ")");
            D2xGamepadFeedbackPayload fb;
            fb.slot = slotIdx;
            fb.status = ProtoV2::GAMEPAD_STATUS_MISSING;
            pushFeedback(fb);
        }
        return false;
    }

    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_ABS);
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    ioctl(fd, UI_SET_EVBIT, EV_FF);
    ioctl(fd, UI_SET_FFBIT, FF_RUMBLE);

    const int keys[] = {
        BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST,
        BTN_TL, BTN_TR, BTN_SELECT, BTN_START, BTN_MODE,
        BTN_THUMBL, BTN_THUMBR
    };
    for (int k : keys) ioctl(fd, UI_SET_KEYBIT, k);

    setupAbs(fd, ABS_X,  -32768, 32767, 16, 128);
    setupAbs(fd, ABS_Y,  -32768, 32767, 16, 128);
    setupAbs(fd, ABS_RX, -32768, 32767, 16, 128);
    setupAbs(fd, ABS_RY, -32768, 32767, 16, 128);
    setupAbs(fd, ABS_Z,  0, 255, 0, 0);
    setupAbs(fd, ABS_RZ, 0, 255, 0, 0);
    setupAbs(fd, ABS_HAT0X, -1, 1, 0, 0);
    setupAbs(fd, ABS_HAT0Y, -1, 1, 0, 0);

    struct uinput_setup usetup{};
    usetup.id.bustype = BUS_USB;
    usetup.id.vendor = 0x045e;
    usetup.id.product = 0x028e;
    usetup.id.version = 0x0110;
    usetup.ff_effects_max = 16;
    std::snprintf(usetup.name, UINPUT_MAX_NAME_SIZE, "Microsoft X-Box 360 pad");

    if (ioctl(fd, UI_DEV_SETUP, &usetup) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
        HostLogger::shared().warn("[gamepad] UI_DEV_CREATE failed errno=" + std::to_string(errno));
        ::close(fd);
        return false;
    }

    auto& sl = slots_[slotIdx];
    sl.fd = fd;
    sl.active = true;
    sl.neutralSent = false;
    sl.lastUpdate = std::chrono::steady_clock::now();
    sl.stopReader.store(false);
    sl.reader = std::thread([this, slotIdx, fd, stopPtr = &sl.stopReader]() {
        ffReaderLoop(slotIdx, fd, stopPtr);
    });

    hasMissingCooldown_ = false;
    HostLogger::shared().info("[gamepad] Virtual Xbox 360 controller plugged on slot=" + std::to_string(slotIdx));
    D2xGamepadFeedbackPayload fb;
    fb.slot = slotIdx;
    fb.status = ProtoV2::GAMEPAD_STATUS_OK;
    fb.ledNumber = slotIdx;
    pushFeedback(fb);
    return true;
}

void LinuxGamepadController::unplugSlotLocked(uint8_t slotIdx) {
    if (slotIdx >= 4) return;
    auto& sl = slots_[slotIdx];
    if (!sl.active && sl.fd < 0) return;

    sl.stopReader.store(true);
    if (sl.reader.joinable()) sl.reader.join();
    if (sl.fd >= 0) {
        D2xGamepadPayload neutral{};
        neutral.slot = slotIdx;
        emitState(sl.fd, neutral);
        ioctl(sl.fd, UI_DEV_DESTROY);
        ::close(sl.fd);
        sl.fd = -1;
    }
    sl.active = false;
    sl.neutralSent = true;
    HostLogger::shared().info("[gamepad] Virtual Xbox 360 controller unplugged on slot=" + std::to_string(slotIdx));
}

void LinuxGamepadController::emitState(int fd, const D2xGamepadPayload& gp) {
    if (fd < 0) return;
    uint16_t b = gp.buttons;
    sendEv(fd, EV_KEY, BTN_SOUTH,  (b & XUSB_A) ? 1 : 0);
    sendEv(fd, EV_KEY, BTN_EAST,   (b & XUSB_B) ? 1 : 0);
    sendEv(fd, EV_KEY, BTN_WEST,   (b & XUSB_X) ? 1 : 0);
    sendEv(fd, EV_KEY, BTN_NORTH,  (b & XUSB_Y) ? 1 : 0);
    sendEv(fd, EV_KEY, BTN_TL,     (b & XUSB_LEFT_SHOULDER) ? 1 : 0);
    sendEv(fd, EV_KEY, BTN_TR,     (b & XUSB_RIGHT_SHOULDER) ? 1 : 0);
    sendEv(fd, EV_KEY, BTN_SELECT, (b & XUSB_BACK) ? 1 : 0);
    sendEv(fd, EV_KEY, BTN_START,  (b & XUSB_START) ? 1 : 0);
    sendEv(fd, EV_KEY, BTN_MODE,   (b & XUSB_GUIDE) ? 1 : 0);
    sendEv(fd, EV_KEY, BTN_THUMBL, (b & XUSB_LEFT_THUMB) ? 1 : 0);
    sendEv(fd, EV_KEY, BTN_THUMBR, (b & XUSB_RIGHT_THUMB) ? 1 : 0);

    int hatX = ((b & XUSB_DPAD_RIGHT) ? 1 : 0) - ((b & XUSB_DPAD_LEFT) ? 1 : 0);
    int hatY = ((b & XUSB_DPAD_DOWN) ? 1 : 0) - ((b & XUSB_DPAD_UP) ? 1 : 0);
    sendEv(fd, EV_ABS, ABS_HAT0X, hatX);
    sendEv(fd, EV_ABS, ABS_HAT0Y, hatY);

    // Invert Y axis (XInput +up -> Linux evdev +down), clamped safely against -32768 negation overflow
    int lyInv = std::clamp(-static_cast<int>(gp.thumbLy), -32768, 32767);
    int ryInv = std::clamp(-static_cast<int>(gp.thumbRy), -32768, 32767);
    sendEv(fd, EV_ABS, ABS_X,  gp.thumbLx);
    sendEv(fd, EV_ABS, ABS_Y,  lyInv);
    sendEv(fd, EV_ABS, ABS_RX, gp.thumbRx);
    sendEv(fd, EV_ABS, ABS_RY, ryInv);
    sendEv(fd, EV_ABS, ABS_Z,  gp.leftTrigger);
    sendEv(fd, EV_ABS, ABS_RZ, gp.rightTrigger);
    sendEv(fd, EV_SYN, SYN_REPORT, 0);
}

void LinuxGamepadController::ffReaderLoop(uint8_t slotIdx, int fd, std::atomic<bool>* stopFlag) {
    std::unordered_map<int, std::pair<uint8_t, uint8_t>> effects;
    while (!stopFlag->load(std::memory_order_acquire)) {
        struct pollfd pfd{};
        pfd.fd = fd;
        pfd.events = POLLIN;
        int prc = ::poll(&pfd, 1, 100);
        if (prc <= 0) continue;
        if (!(pfd.revents & POLLIN)) continue;

        struct input_event ev{};
        ssize_t n = ::read(fd, &ev, sizeof(ev));
        if (n != sizeof(ev)) continue;

        if (ev.type == EV_UINPUT) {
            if (ev.code == UI_FF_UPLOAD) {
                struct uinput_ff_upload up{};
                up.request_id = ev.value;
                if (ioctl(fd, UI_BEGIN_FF_UPLOAD, &up) == 0) {
                    if (up.effect.type == FF_RUMBLE) {
                        uint8_t large = static_cast<uint8_t>(std::min<uint32_t>(255, up.effect.u.rumble.strong_magnitude >> 8));
                        uint8_t small = static_cast<uint8_t>(std::min<uint32_t>(255, up.effect.u.rumble.weak_magnitude >> 8));
                        effects[up.effect.id] = {large, small};
                    }
                    up.retval = 0;
                    ioctl(fd, UI_END_FF_UPLOAD, &up);
                }
            } else if (ev.code == UI_FF_ERASE) {
                struct uinput_ff_erase er{};
                er.request_id = ev.value;
                if (ioctl(fd, UI_BEGIN_FF_ERASE, &er) == 0) {
                    effects.erase(er.effect_id);
                    er.retval = 0;
                    ioctl(fd, UI_END_FF_ERASE, &er);
                }
            }
        } else if (ev.type == EV_FF) {
            D2xGamepadFeedbackPayload fb;
            fb.slot = slotIdx;
            fb.status = ProtoV2::GAMEPAD_STATUS_OK;
            fb.ledNumber = slotIdx;
            if (ev.value > 0) {
                if (auto it = effects.find(ev.code); it != effects.end()) {
                    fb.largeMotor = it->second.first;
                    fb.smallMotor = it->second.second;
                }
            }
            pushFeedback(fb);
        }
    }
}

void LinuxGamepadController::applySnapshot(const D2xGamepadPayload& gp) {
    uint8_t slotIdx = gp.slot & 3;
    std::lock_guard<std::mutex> lk(mu_);
    if (!gp.active) {
        unplugSlotLocked(slotIdx);
        return;
    }
    if (!plugSlotLocked(slotIdx)) return;
    auto& sl = slots_[slotIdx];
    sl.lastState = gp;
    sl.lastUpdate = std::chrono::steady_clock::now();
    sl.neutralSent = (gp.buttons == 0 && gp.leftTrigger == 0 && gp.rightTrigger == 0 &&
                      gp.thumbLx == 0 && gp.thumbLy == 0 && gp.thumbRx == 0 && gp.thumbRy == 0);
    emitState(sl.fd, gp);
}

void LinuxGamepadController::tickWatchdog() {
    auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lk(mu_);
    for (uint8_t i = 0; i < 4; ++i) {
        auto& sl = slots_[i];
        if (!sl.active || sl.fd < 0 || sl.neutralSent) continue;
        if ((now - sl.lastUpdate) >= std::chrono::milliseconds(200)) {
            D2xGamepadPayload neutral{};
            neutral.slot = i;
            emitState(sl.fd, neutral);
            sl.neutralSent = true;
        }
    }
}

void LinuxGamepadController::unplugAll() {
    std::lock_guard<std::mutex> lk(mu_);
    for (uint8_t i = 0; i < 4; ++i) {
        unplugSlotLocked(i);
    }
}

} // namespace d2x
