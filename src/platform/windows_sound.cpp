// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Records the sound with WASAPI, a part of Windows Vista and later.
#include "windows.h"
// The headers of the sound functions must come after windows.h.
#include <audioclient.h>
#include <mmdeviceapi.h>

#include <chrono>
#include <cstdio>

#include "com_pointer.h"

namespace solidvnc::server {
namespace {

using Clock = std::chrono::steady_clock;

// The headers of some compilers have no library for these identifiers.
constexpr GUID kEnumeratorClass = {0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}};
constexpr GUID kEnumerator = {0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}};
constexpr GUID kAudioClient = {0x1cb9ad4c, 0xdbfa, 0x4c32, {0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2}};
constexpr GUID kCaptureClient = {0xc8adbd64, 0xe71e, 0x48a0, {0xa4, 0xde, 0x18, 0x5c, 0x39, 0x5c, 0xd3, 0x17}};

// Windows changes the format of the device to our format. Old headers do not have these values.
constexpr DWORD kConvert = 0x80000000 | 0x08000000;
constexpr REFERENCE_TIME kBufferTime = 2000000;  ///< 200 ms.

/**
 * Change an error of a sound function to an exception.
 * @param result  The result of the function.
 * @param action  The function.
 */
void check(HRESULT result, const char* action) {
    if (SUCCEEDED(result)) return;
    char text[120];
    std::snprintf(text, sizeof text, "The server cannot record the sound: %s gives the error 0x%08lX.", action,
                  static_cast<unsigned long>(result));
    throw NotAvailable(text);
}

/** Lets this thread use COM until the end of the object. */
class ComThread {
public:
    ComThread() {
        // The first version of Windows 95 does not have this function.
        const auto start = findFunction<decltype(CoInitializeEx)>("ole32.dll", "CoInitializeEx");
        started_ = start && SUCCEEDED(start(nullptr, COINIT_MULTITHREADED));
    }
    ~ComThread() {
        if (started_) CoUninitialize();
    }
    ComThread(const ComThread&) = delete;
    ComThread& operator=(const ComThread&) = delete;

private:
    bool started_ = false;
};

/** Records what the usual output device plays. */
class LoopbackSound : public SoundCapture {
public:
    LoopbackSound() {
        check(CoCreateInstance(kEnumeratorClass, nullptr, CLSCTX_ALL, kEnumerator, devices_.putVoid()), "MMDeviceEnumerator");
        ComPointer<IMMDevice> device;
        check(devices_->GetDefaultAudioEndpoint(eRender, eConsole, device.put()), "GetDefaultAudioEndpoint");
        device_ = nameOf(*device.get());
        check(device->Activate(kAudioClient, CLSCTX_ALL, nullptr, client_.putVoid()), "IAudioClient");
        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_PCM;
        format.nChannels = kChannels;
        format.nSamplesPerSec = kRate;
        format.wBitsPerSample = 16;
        format.nBlockAlign = kChannels * 2;
        format.nAvgBytesPerSec = kRate * format.nBlockAlign;
        check(client_->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | kConvert, kBufferTime, 0, &format,
                                  nullptr), "Initialize");
        check(client_->GetService(kCaptureClient, capture_.putVoid()), "IAudioCaptureClient");
        check(client_->Start(), "Start");
    }

    SoundSamples read() override {
        SoundSamples samples;
        // Windows sends no event for this type of recording.
        Sleep(10);
        findNewDevice();
        UINT32 waiting = 0;
        for (;;) {
            check(capture_->GetNextPacketSize(&waiting), "GetNextPacketSize");
            if (waiting == 0) return samples;
            BYTE* data = nullptr;
            UINT32 count = 0;
            DWORD flags = 0;
            check(capture_->GetBuffer(&data, &count, &flags, nullptr, nullptr), "GetBuffer");
            if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
                const auto* first = reinterpret_cast<const std::int16_t*>(data);
                samples.insert(samples.end(), first, first + std::size_t{count} * kChannels);
            }
            check(capture_->ReleaseBuffer(count), "ReleaseBuffer");
        }
    }

private:
    /**
     * Get the identifier of a device.
     * @param device  The device.
     */
    static std::wstring nameOf(IMMDevice& device) {
        LPWSTR text = nullptr;
        check(device.GetId(&text), "GetId");
        const std::wstring result = text;
        CoTaskMemFree(text);
        return result;
    }

    /** Examine one time in each second if the person selected a different output device. */
    void findNewDevice() {
        if (Clock::now() < nextExamination_) return;
        nextExamination_ = Clock::now() + std::chrono::seconds(1);
        ComPointer<IMMDevice> device;
        check(devices_->GetDefaultAudioEndpoint(eRender, eConsole, device.put()), "GetDefaultAudioEndpoint");
        if (nameOf(*device.get()) == device_) return;
        LoopbackSound next;
        devices_.swap(next.devices_);
        client_.swap(next.client_);
        capture_.swap(next.capture_);
        device_.swap(next.device_);
    }

    const ComThread com_;
    ComPointer<IMMDeviceEnumerator> devices_;
    ComPointer<IAudioClient> client_;
    ComPointer<IAudioCaptureClient> capture_;
    std::wstring device_;
    Clock::time_point nextExamination_ = Clock::now() + std::chrono::seconds(1);
};

}  // namespace

std::unique_ptr<SoundCapture> makeWindowsSound() { return std::make_unique<LoopbackSound>(); }

}  // namespace solidvnc::server
