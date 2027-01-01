// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Records the sound with PulseAudio. PipeWire supplies the same functions.
#include <dlfcn.h>

#include <algorithm>
#include <cstdint>

#include "linux.h"

namespace solidvnc::server {
namespace {

// The program finds the library when it operates, thus it also starts on a
// computer without PulseAudio. These declarations agree with pulse/simple.h.
struct Connection;
struct SampleFormat {
    int format;
    std::uint32_t rate;
    std::uint8_t channels;
};
struct BufferSizes {
    std::uint32_t maxLength, targetLength, before, minRequest, fragment;
};
constexpr int kRecord = 2;
constexpr int kSigned16 = 3;     ///< Little-endian.
constexpr std::uint32_t kAutomatic = 0xFFFFFFFF;

using New = Connection*(const char* server, const char* name, int direction, const char* device, const char* stream,
                        const SampleFormat* format, const void* channels, const BufferSizes* sizes, int* error);
using Read = int(Connection* connection, void* data, std::size_t size, int* error);
using Free = void(Connection* connection);
using ErrorText = const char*(int error);

/**
 * Find a function of the library.
 * @param name  The name.
 */
template <typename Function>
Function* pulseFunction(const char* name) {
    static void* const library = dlopen("libpulse-simple.so.0", RTLD_NOW);
    void* const function = library ? dlsym(library, name) : nullptr;
    if (!function) throw NotAvailable("The server needs the library libpulse-simple to record the sound.");
    return reinterpret_cast<Function*>(function);
}

/** Records the sound of the usual output device. */
class PulseSound : public SoundCapture {
public:
    PulseSound() {
        const SampleFormat format{kSigned16, kRate, kChannels};
        // A small fragment gives a small delay.
        const BufferSizes sizes{kAutomatic, kAutomatic, kAutomatic, kAutomatic, kBlock * sizeof(std::int16_t)};
        int error = 0;
        connection_ = pulseFunction<New>("pa_simple_new")(nullptr, "SolidVNC Server", kRecord, "@DEFAULT_MONITOR@",
                                                          "Sound for the connected users", &format, nullptr, &sizes, &error);
        if (!connection_) fail(error);
    }
    ~PulseSound() override { pulseFunction<Free>("pa_simple_free")(connection_); }

    SoundSamples read() override {
        SoundSamples samples(kBlock);
        int error = 0;
        if (read_(connection_, samples.data(), samples.size() * sizeof samples[0], &error) < 0) fail(error);
        // The device also gives samples when no program plays sound.
        if (std::ranges::all_of(samples, [](std::int16_t sample) { return sample == 0; })) samples.clear();
        return samples;
    }

private:
    /**
     * Throw an exception with the text of the library.
     * @param error  The number of the error.
     */
    [[noreturn]] static void fail(int error) {
        throw NotAvailable(std::string("The server cannot record the sound: ") + pulseFunction<ErrorText>("pa_strerror")(error) + ".");
    }

    Read* const read_ = pulseFunction<Read>("pa_simple_read");
    Connection* connection_ = nullptr;
};

}  // namespace

std::unique_ptr<SoundCapture> LinuxPlatform::soundCapture() { return std::make_unique<PulseSound>(); }

}  // namespace solidvnc::server
