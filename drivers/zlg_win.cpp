// SPDX-License-Identifier: MIT
// Uses original pinned ZLG declarations; see third_party/zlg/200u-x64/zlgcan License.txt.
// This TU is compiled only for the explicitly enabled Windows x64 CAN boundary.
#ifdef RADARDESK_HAVE_ZLG_RX
#ifndef _WIN32
#error RADARDESK_HAVE_ZLG_RX requires Windows x64
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0602
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <zlgcan.h>
#include "drivers/zlg_rx_policy.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QDir>
#include <array>
#include <chrono>
#include <cstring>
#include <cstddef>

#if !defined(_M_X64) && !defined(__x86_64__)
#error RADARDESK_HAVE_ZLG_RX requires an x86-64 target, not ARM64
#endif
static_assert(sizeof(void *) == 8, "ZLG RX build requires x64 SDK");
static_assert(ZCAN_USBCANFD_200U == 41, "unexpected 200U model code in header");
static_assert(TYPE_CANFD == 1 && TYPE_CAN == 0, "unexpected CAN type codes");
// Verified sizes/offsets from this pinned official Win64 SDK header.
// Fail the build if packing or another SDK changes the actual ABI.
static_assert(sizeof(ZCAN_CHANNEL_INIT_CONFIG) == 32, "official Win64 channel config layout changed");
static_assert(offsetof(ZCAN_CHANNEL_INIT_CONFIG, canfd.mode) == 25,
              "official FD listen-only field offset changed");
static_assert(sizeof(ZCAN_Transmit_Data) == 20 && offsetof(ZCAN_Transmit_Data, transmit_type) == 16,
              "official Win64 CAN transmit layout changed");
static_assert(sizeof(ZCAN_TransmitFD_Data) == 76 && offsetof(ZCAN_TransmitFD_Data, transmit_type) == 72,
              "official Win64 FD transmit layout changed");
static_assert(sizeof(ZCAN_Receive_Data) == 24 && offsetof(ZCAN_Receive_Data, timestamp) == 16,
              "official Win64 CAN receive layout changed");
static_assert(sizeof(ZCAN_ReceiveFD_Data) == 80 && offsetof(ZCAN_ReceiveFD_Data, timestamp) == 72,
              "official Win64 FD receive layout changed");

namespace rd::drivers::zlg {
namespace {
bool fail(QString *error, const QString &message) {
    if (error)
        *error = message;
    return false;
}
QString winError(const QString &stage) {
    return stage + QStringLiteral(" (Windows error %1)").arg(GetLastError());
}
QString statusError(const QString &stage, UINT value) {
    return stage + QStringLiteral(" (SDK status %1)").arg(value);
}
bool samePath(const QString &a, const QString &b) {
    return QString::compare(QDir::cleanPath(a), QDir::cleanPath(b), Qt::CaseInsensitive) == 0;
}
bool runtimeFromSystem32(HMODULE module, const QString &name) {
    wchar_t sys[MAX_PATH+1]={}, resolved[32768]={};
    const UINT s=GetSystemDirectoryW(sys,MAX_PATH+1);
    const DWORD n=GetModuleFileNameW(module,resolved,32768);
    if(!s || s>MAX_PATH || !n || n>=32768) return false;
    const QFileInfo expected(QDir(QString::fromWCharArray(sys,int(s))).filePath(name));
    const QFileInfo loaded(QString::fromWCharArray(resolved,int(n)));
    return !expected.canonicalFilePath().isEmpty() && samePath(expected.canonicalFilePath(),loaded.canonicalFilePath());
}
qint64 captureNow() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
template <typename T> bool resolve(HMODULE module, const char *name, T &out, QString *error) {
    out = reinterpret_cast<T>(GetProcAddress(module, name));
    return out ? true
               : fail(error, QStringLiteral("Missing required SDK export: ") + QString::fromLatin1(name));
}
class WindowsCalls final : public Calls {
  public:
    ~WindowsCalls() override {
        // Policy normally owns/reset channels first. Defensive cleanup only; never sends.
        for (int i = 1; i >= 0; --i)
            if (channels_[i])
                reset(i, nullptr);
        if (device_)
            closeDevice(nullptr);
        // On any failed release, vendor-owned execution may still be in the
        // module. Deliberately retain module and its runtime references until
        // process exit rather than FreeLibrary on uncertain vendor threads.
        if (!releaseUncertain_)
            unload();
    }
    bool load(const QString &path, QString *description, QString *error) override {
        if (releaseUncertain_)
            return fail(error,
                        QStringLiteral("Prior vendor release failed; SDK quarantined until process exit"));
        QString verified;
        if (!inspectZlgDeployment(path, &verified, error))
            return false;
        const QFileInfo explicitFile(path);
        const QString appDir = QDir(QCoreApplication::applicationDirPath()).canonicalPath();
        if (appDir.isEmpty() || !samePath(explicitFile.canonicalPath(), appDir))
            return fail(error, QStringLiteral("For 200U vendor deployment, official zlgcan.dll and "
                                              "kerneldlls must be in the executable directory"));
        // Vendor manual colocates kernel files with executable; do not expose its
        // internals to an unrelated working directory if it uses relative paths.
        if (!samePath(QDir(QDir::currentPath()).canonicalPath(), appDir))
            return fail(
                error,
                QStringLiteral(
                    "Launch from the verified executable/SDK directory; no working-directory fallback"));
        if (module_) {
            if (!samePath(path, loadedPath_))
                return fail(error, QStringLiteral("SDK path changed; create a fresh adapter"));
            if (description)
                *description = verified;
            return true;
        }
        // Restrict ordinary DLL search (including vendor's dynamic calls) for this
        // process. Never use PATH or current directory as alternate SDK locations.
        // Windows 8+ / updated Windows 7 export is required; fail closed otherwise.
        const auto kernel = GetModuleHandleW(L"kernel32.dll");
        const auto secure =
            kernel
                ? reinterpret_cast<BOOL(WINAPI *)(DWORD)>(GetProcAddress(kernel, "SetDefaultDllDirectories"))
                : nullptr;
        if (!secure || !secure(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32))
            return fail(error, QStringLiteral("Secure process DLL search policy unavailable"));
        // Official PE import audit: zlgcan.dll and USBCANFD.dll depend on VC++ 2013 x64 runtime.
        // Resolve installed Microsoft runtime from System32 only; no app-directory substitute.
        runtimeC_ = LoadLibraryExW(L"msvcr120.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!runtimeC_ || !runtimeFromSystem32(runtimeC_, QStringLiteral("msvcr120.dll"))) {
            unload();
            return fail(error, QStringLiteral("Microsoft VC++ 2013 x64 runtime (System32) unavailable"));
        }
        runtimeCpp_ = LoadLibraryExW(L"msvcp120.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!runtimeCpp_ || !runtimeFromSystem32(runtimeCpp_, QStringLiteral("msvcp120.dll"))) {
            unload();
            return fail(error, QStringLiteral("Microsoft VC++ 2013 x64 C++ runtime (System32) unavailable"));
        }
        const auto absolute = QDir::toNativeSeparators(explicitFile.canonicalFilePath()).toStdWString();
        module_ = LoadLibraryExW(absolute.c_str(), nullptr,
                                 LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module_) {
            const auto message = winError(QStringLiteral("Load verified absolute zlgcan.dll"));
            unload();
            return fail(error, message);
        }
        // The official header is the sole ABI source. TX exports are resolved only on explicit active init.
        const bool ok = resolve(module_, "ZCAN_OpenDevice", open_, error) &&
                        resolve(module_, "ZCAN_CloseDevice", close_, error) &&
                        resolve(module_, "ZCAN_GetDeviceInf", info_, error) &&
                        resolve(module_, "ZCAN_IsDeviceOnLine", online_, error) &&
                        resolve(module_, "ZCAN_SetValue", set_, error) &&
                        resolve(module_, "ZCAN_GetValue", get_, error) &&
                        resolve(module_, "ZCAN_InitCAN", init_, error) &&
                        resolve(module_, "ZCAN_StartCAN", start_, error) &&
                        resolve(module_, "ZCAN_ResetCAN", reset_, error) &&
                        resolve(module_, "ZCAN_GetReceiveNum", count_, error) &&
                        resolve(module_, "ZCAN_Receive", receive_, error) &&
                        resolve(module_, "ZCAN_ReceiveFD", receiveFd_, error);
        if (!ok) {
            unload();
            return false;
        }
        loadedPath_ = explicitFile.canonicalFilePath();
        if (description)
            *description = verified;
        return true;
    }
    bool openDevice(unsigned model, unsigned index, unsigned reserved, QString *error) override {
        if (releaseUncertain_ || !module_ || device_ || model != ZCAN_USBCANFD_200U || reserved != 0)
            return fail(error, QStringLiteral("Invalid 200U open request"));
        device_ = open_(ZCAN_USBCANFD_200U, index, 0);
        return device_ != INVALID_DEVICE_HANDLE
                   ? true
                   : fail(error, QStringLiteral("ZCAN_OpenDevice returned invalid handle"));
    }
    bool deviceInfo(unsigned *channels, QString *description, QString *error) override {
        if (!device_)
            return fail(error, QStringLiteral("Device not open"));
        ZCAN_DEVICE_INFO info{};
        const UINT ret = info_(device_, &info);
        if (ret != STATUS_OK)
            return fail(error, statusError(QStringLiteral("ZCAN_GetDeviceInf"), ret));
        if (channels)
            *channels = info.can_Num;
        if (description)
            *description = QStringLiteral("USBCANFD-200U | CAN channels %1 | FW 0x%2 / driver 0x%3")
                               .arg(info.can_Num)
                               .arg(info.fw_Version, 0, 16)
                               .arg(info.dr_Version, 0, 16);
        return true;
    }
    bool online(QString *error) override {
        if (!device_)
            return fail(error, QStringLiteral("Device not open"));
        const UINT ret = online_(device_);
        return ret == STATUS_ONLINE
                   ? true
                   : fail(error,
                          statusError(QStringLiteral("ZLG USB device offline or status unsupported"), ret));
    }
    bool setProperty(const QByteArray &path, const QByteArray &value, QString *error) override {
        if (!device_)
            return fail(error, QStringLiteral("Device not open"));
        const UINT ret = set_(device_, path.constData(), value.constData());
        return ret == STATUS_OK
                   ? true
                   : fail(error,
                          statusError(QStringLiteral("ZCAN_SetValue ") + QString::fromLatin1(path), ret));
    }
    bool mergeDisabled(const QByteArray &path, QString *error) override {
        if (!device_)
            return fail(error, QStringLiteral("Device not open"));
        const void *p = get_(device_, path.constData());
        if (!p)
            return fail(error, QStringLiteral("ZLG device merge state unavailable"));
        // Manual describes returned pointer to int; copy without assuming alignment.
        int state = -1;
        std::memcpy(&state, p, sizeof(state));
        return state == 0 ? true : fail(error, QStringLiteral("Separate-channel receive not confirmed"));
    }
    bool init(int index, unsigned type, unsigned mode, QString *error) override {
        if (!device_ || index < 0 || index > 1 || channels_[index] || type != TYPE_CANFD || mode > 1)
            return fail(error, QStringLiteral("Invalid channel or CAN FD mode"));
        if (mode == 0 && (!resolve(module_, "ZCAN_Transmit", transmit_, error) ||
                          !resolve(module_, "ZCAN_TransmitFD", transmitFd_, error)))
            return false;
        ZCAN_CHANNEL_INIT_CONFIG config{};
        config.can_type = TYPE_CANFD;
        // Select the CAN FD member of the official union, not config.can.mode.
        config.canfd.mode = BYTE(mode);
        channels_[index] = init_(device_, UINT(index), &config);
        active_[index] = channels_[index] != INVALID_CHANNEL_HANDLE && mode == 0;
        return channels_[index] != INVALID_CHANNEL_HANDLE
                   ? true
                   : fail(error, QStringLiteral("ZCAN_InitCAN invalid channel handle"));
    }
    bool start(int index, QString *error) override {
        if (!valid(index))
            return fail(error, QStringLiteral("Channel not initialized"));
        const UINT ret = start_(channels_[index]);
        started_[index] = ret == STATUS_OK;
        return ret == STATUS_OK ? true : fail(error, statusError(QStringLiteral("ZCAN_StartCAN"), ret));
    }
    bool available(int index, bool fd, quint64 *out, QString *error) override {
        if (!valid(index) || !out)
            return fail(error, QStringLiteral("Invalid receive count request"));
        *out = count_(channels_[index], fd ? TYPE_CANFD : TYPE_CAN);
        return true;
    }
    bool receive(int index, bool fd, int maxCount, int waitMs, ReceiveResult *out, QString *error) override {
        if (!valid(index) || !out || maxCount < 1 || maxCount > 32 || waitMs != 0)
            return fail(error, QStringLiteral("Only bounded nonblocking receive permitted"));
        *out = ReceiveResult{};
        if (fd) {
            std::array<ZCAN_ReceiveFD_Data, 32> buffer{};
            const UINT n = receiveFd_(channels_[index], buffer.data(), UINT(maxCount), 0);
            out->captureSteadyNs = captureNow();
            out->returned = n;
            if (n > UINT(maxCount))
                return true; // policy sees malformed count, no buffer traversal
            for (UINT i = 0; i < n; ++i) {
                const auto &record = buffer[i];
                const auto &frame = record.frame;
                auto r = address(frame.can_id);
                r.echo = IS_TX_ECHO(frame.flags);
                r.unknown = (frame.flags & ~(CANFD_BRS | CANFD_ESI | TX_ECHO_FLAG)) != 0;
                r.brs = (frame.flags & CANFD_BRS) != 0;
                r.esi = (frame.flags & CANFD_ESI) != 0;
                r.length = frame.len;
                r.timestampUs = record.timestamp;
                if (r.length <= sizeof(frame.data))
                    r.bytes = QByteArray(reinterpret_cast<const char *>(frame.data), int(r.length));
                out->records.append(std::move(r));
            }
        } else {
            std::array<ZCAN_Receive_Data, 32> buffer{};
            const UINT n = receive_(channels_[index], buffer.data(), UINT(maxCount), 0);
            out->captureSteadyNs = captureNow();
            out->returned = n;
            if (n > UINT(maxCount))
                return true;
            for (UINT i = 0; i < n; ++i) {
                const auto &record = buffer[i];
                const auto &frame = record.frame;
                auto r = address(frame.can_id);
                r.echo = IS_TX_ECHO(frame.__pad);
                r.unknown = (frame.__pad & ~TX_ECHO_FLAG) != 0;
                r.length = frame.can_dlc;
                r.timestampUs = record.timestamp;
                if (r.length <= sizeof(frame.data))
                    r.bytes = QByteArray(reinterpret_cast<const char *>(frame.data), int(r.length));
                out->records.append(std::move(r));
            }
        }
        return true;
    }
    bool transmitOne(int index, const CanPacket &packet, TransmitResult *out, QString *error) override {
        if (!valid(index) || !active_[index] || !started_[index] || !out || !transmit_ || !transmitFd_)
            return fail(error, QStringLiteral("Active CAN channel not initialized and started"));
        if (packet.esi || !validateCan(packet, error))
            return fail(error, QStringLiteral("Invalid transmit packet or RX-only ESI metadata"));
        *out = {};
        const canid_t id = packet.id | (packet.extended ? CAN_EFF_FLAG : 0u);
        // Official manual §3.1: transmit_type 1 = single-shot, no automatic retry on arbitration/error.
        // No delay/self-receive/echo flags. FD len is actual bytes, not DLC code.
        if (packet.fd) {
            ZCAN_TransmitFD_Data value{};
            value.transmit_type = 1;
            value.frame.can_id = id;
            value.frame.len = BYTE(packet.data.size());
            value.frame.flags = packet.brs ? CANFD_BRS : 0;
            if (!packet.data.isEmpty())
                std::memcpy(value.frame.data, packet.data.constData(), size_t(packet.data.size()));
            out->returned = transmitFd_(channels_[index], &value, 1);
        } else {
            ZCAN_Transmit_Data value{};
            value.transmit_type = 1;
            value.frame.can_id = id;
            value.frame.can_dlc = BYTE(packet.data.size());
            if (!packet.data.isEmpty())
                std::memcpy(value.frame.data, packet.data.constData(), size_t(packet.data.size()));
            out->returned = transmit_(channels_[index], &value, 1);
        }
        out->captureSteadyNs = captureNow();
        if (out->returned != 1) {
            // Capture the controller error before the policy resets the channel.
            // A missing or empty error report does not prove a particular wiring fault.
            QString reason = QStringLiteral("CAN%1 %2 TX: SDK count %3/1, no retry")
                                 .arg(index)
                                 .arg(packet.fd ? QStringLiteral("FD") : QStringLiteral("classic"))
                                 .arg(out->returned);
            decltype(&ZCAN_ReadChannelErrInfo) readError = nullptr;
            if (resolve(module_, "ZCAN_ReadChannelErrInfo", readError, nullptr)) {
                ZCAN_CHANNEL_ERR_INFO info{};
                const UINT status = readError(channels_[index], &info);
                if (status == STATUS_OK)
                    reason += QStringLiteral(", error_code=0x%1").arg(info.error_code, 4, 16, QChar('0'));
                else
                    reason += statusError(QStringLiteral(", ZCAN_ReadChannelErrInfo"), status);
            }
            return fail(error, reason);
        }
        return true;
    }
    bool reset(int index, QString *error) override {
        if (!valid(index))
            return true;
        const auto h = channels_[index];
        channels_[index] = INVALID_CHANNEL_HANDLE;
        active_[index] = started_[index] = false;
        const UINT ret = reset_(h);
        if (ret != STATUS_OK)
            releaseUncertain_ = true;
        return ret == STATUS_OK ? true : fail(error, statusError(QStringLiteral("ZCAN_ResetCAN"), ret));
    }
    bool closeDevice(QString *error) override {
        if (!device_)
            return true;
        const auto h = device_;
        device_ = INVALID_DEVICE_HANDLE;
        const UINT ret = close_(h);
        if (ret != STATUS_OK)
            releaseUncertain_ = true;
        return ret == STATUS_OK ? true : fail(error, statusError(QStringLiteral("ZCAN_CloseDevice"), ret));
    }

  private:
    bool valid(int i) const {
        return i >= 0 && i < 2 && channels_[i] != INVALID_CHANNEL_HANDLE;
    }
    // Include the full 29-bit identifier bits even for purported standard frames;
    // policy must reject inconsistent standard IDs, not silently mask them to 11 bits.
    static ReceivedRecord address(canid_t id) {
        ReceivedRecord r;
        r.id = id & CAN_EFF_MASK;
        r.extended = IS_EFF(id);
        r.rtr = IS_RTR(id);
        r.error = IS_ERR(id);
        return r;
    }
    void unload() {
        if (module_) {
            FreeLibrary(module_);
            module_ = nullptr;
        }
        if (runtimeCpp_) {
            FreeLibrary(runtimeCpp_);
            runtimeCpp_ = nullptr;
        }
        if (runtimeC_) {
            FreeLibrary(runtimeC_);
            runtimeC_ = nullptr;
        }
        loadedPath_.clear();
    }
    HMODULE module_ = nullptr, runtimeC_ = nullptr, runtimeCpp_ = nullptr;
    QString loadedPath_;
    bool releaseUncertain_ = false;
    DEVICE_HANDLE device_ = INVALID_DEVICE_HANDLE;
    CHANNEL_HANDLE channels_[2] = {INVALID_CHANNEL_HANDLE, INVALID_CHANNEL_HANDLE};
    bool active_[2]{}, started_[2]{};
    decltype(&ZCAN_Transmit) transmit_ = nullptr;
    decltype(&ZCAN_TransmitFD) transmitFd_ = nullptr;
    decltype(&ZCAN_OpenDevice) open_ = nullptr;
    decltype(&ZCAN_CloseDevice) close_ = nullptr;
    decltype(&ZCAN_GetDeviceInf) info_ = nullptr;
    decltype(&ZCAN_IsDeviceOnLine) online_ = nullptr;
    decltype(&ZCAN_SetValue) set_ = nullptr;
    decltype(&ZCAN_GetValue) get_ = nullptr;
    decltype(&ZCAN_InitCAN) init_ = nullptr;
    decltype(&ZCAN_StartCAN) start_ = nullptr;
    decltype(&ZCAN_ResetCAN) reset_ = nullptr;
    decltype(&ZCAN_GetReceiveNum) count_ = nullptr;
    decltype(&ZCAN_Receive) receive_ = nullptr;
    decltype(&ZCAN_ReceiveFD) receiveFd_ = nullptr;
};
} // namespace
std::unique_ptr<Calls> makeWindowsCalls() {
    return std::make_unique<WindowsCalls>();
}
} // namespace rd::drivers::zlg
#endif
