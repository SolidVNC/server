// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Presses keys in a rig, as a person does who answers a permission prompt.
// Use it only in tests/rigs/wayland.sh.
//
// Usage: press WAIT PICTURE KEYSYM...
//   WAIT     The time before the first key, in seconds.
//   PICTURE  The start of the file names for a picture before each key, or "-".
//   KEYSYM   An X11 key symbol, for example 0xff0d for Return.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#ifdef HAVE_FAKE_INPUT
#include <wayland-client.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <cstring>

#include "fake-input-client-protocol.h"
#endif

#include "platform/desktop_session.h"

using namespace solidvnc::server;

namespace {

/** Presses keys, and shows the screen if the desktop permits it. */
class Person {
public:
    virtual ~Person() = default;

    /**
     * Press and release a key.
     * @param keysym  The key.
     */
    virtual void press(std::uint32_t keysym) = 0;

    /**
     * Write the screen to a file.
     * @param path  The path of the file.
     */
    virtual void look(const std::string& path) { static_cast<void>(path); }
};

/** Uses the private interface of GNOME. */
class GnomePerson : public Person {
public:
    GnomePerson() {
        capture_->open();
        // The first key makes the virtual keyboard, and GNOME loses it.
        press(0xFFE1);
    }

    void press(std::uint32_t keysym) override {
        session_->key(keysym, true);
        session_->key(keysym, false);
    }

    void look(const std::string& path) override {
        capture_->grab(image_, std::chrono::milliseconds(500));
        std::FILE* file = std::fopen(path.c_str(), "wb");
        if (!file) return;
        std::fprintf(file, "P6\n%d %d\n255\n", image_.width(), image_.height());
        for (int i = 0; i < image_.width() * image_.height(); ++i) {
            const std::uint32_t pixel = image_.row(0)[i];
            for (int shift = 16; shift >= 0; shift -= 8) std::fputc(static_cast<int>(pixel >> shift & 255), file);
        }
        std::fclose(file);
    }

private:
    std::shared_ptr<DesktopSession> session_ = makeMutterSession();
    std::unique_ptr<ScreenCapture> capture_ = makeStreamCapture("person", session_, std::make_shared<PointerStore>());
    Image image_;
};

#ifdef HAVE_FAKE_INPUT
/** Uses the test interface of KDE. The rig must set RIG_FULL_ACCESS=1. */
class KdePerson : public Person {
public:
    KdePerson() : display_(wl_display_connect(nullptr)) {
        static const wl_registry_listener listener = {
            [](void* self, wl_registry* registry, std::uint32_t name, const char* interface, std::uint32_t) {
                if (std::strcmp(interface, org_kde_kwin_fake_input_interface.name) != 0) return;
                static_cast<KdePerson*>(self)->input_ = static_cast<org_kde_kwin_fake_input*>(
                    wl_registry_bind(registry, name, &org_kde_kwin_fake_input_interface, 4));
            },
            [](void*, wl_registry*, std::uint32_t) {}};
        wl_registry_add_listener(wl_display_get_registry(display_), &listener, this);
        wl_display_roundtrip(display_);
        if (!input_) throw NotPermitted("KDE does not permit fake input.");
        org_kde_kwin_fake_input_authenticate(input_, "press", "test");
        wl_display_roundtrip(display_);
    }

    void press(std::uint32_t keysym) override {
        // The numbers of the keys are those of the Linux input system.
        const std::uint32_t key = keysym == XKB_KEY_Return ? 28 : keysym == XKB_KEY_Tab ? 15 : keysym == XKB_KEY_space ? 57
                                : keysym == XKB_KEY_Down ? 108 : 0;
        for (const std::uint32_t down : {1u, 0u}) org_kde_kwin_fake_input_keyboard_key(input_, key, down);
        wl_display_roundtrip(display_);
    }

private:
    wl_display* display_;
    org_kde_kwin_fake_input* input_ = nullptr;
};
#endif

/** Make the person for the desktop of the rig. */
std::unique_ptr<Person> makePerson() {
#ifdef HAVE_FAKE_INPUT
    if (std::string(std::getenv("XDG_CURRENT_DESKTOP")) == "KDE") return std::make_unique<KdePerson>();
#endif
    return std::make_unique<GnomePerson>();
}

}  // namespace

/**
 * Press the keys.
 * @param argc  The number of arguments.
 * @param argv  The arguments.
 */
int main(int argc, char** argv) {
    if (argc < 4) return 2;
    try {
        const std::unique_ptr<Person> person = makePerson();
        std::this_thread::sleep_for(std::chrono::seconds(std::atoi(argv[1])));
        for (int i = 3; i < argc; ++i) {
            if (argv[2][0] != '-') person->look(argv[2] + std::to_string(i - 3) + ".ppm");
            person->press(static_cast<std::uint32_t>(std::strtoul(argv[i], nullptr, 0)));
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "press: %s\n", error.what());
        return 1;
    }
}
