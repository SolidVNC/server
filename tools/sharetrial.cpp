// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// sharetrial: finds out if this computer can share its screen, accept input
// and make the changes of the session settings. Refer to docs/sharetrial.md.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <thread>

#include "solidvnc/server/platform.h"

using namespace solidvnc::server;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {

// Each area changes its color between the two patterns.
constexpr std::uint32_t kPatternA[4] = {0xE02020, 0x20C020, 0x2040E0, 0xE0E020};
constexpr std::uint32_t kPatternB[4] = {0x2040E0, 0xE0E020, 0xE02020, 0x20C020};
constexpr std::uint32_t kShift = 0xFFE1;
constexpr Point kAreaCenters[4] = {{25, 25}, {75, 25}, {25, 75}, {75, 75}};

/** The options of the command line. */
struct Options {
    std::string only;                ///< Do only the checks that have this text in the name.
    std::string save;                ///< The start of the file names for the pictures.
    std::chrono::seconds hold{0};    ///< The time to keep each effect, so that a person can see it.
    bool lock = false;               ///< Lock the computer at the end.
    bool secureDesktop = false;      ///< Examine only the desktop that has the keyboard.
};

/** Writes the results, and counts them. */
class Report {
public:
    /**
     * Write one result.
     * @param result  "works", "partial", "blocked", "absent" or "fails".
     * @param check   The name of the check.
     * @param detail  More data.
     */
    void add(const char* result, const std::string& check, const std::string& detail) {
        std::printf("%-8s %-34s %s\n", result, check.c_str(), detail.c_str());
        std::fflush(stdout);
        if (std::string(result) == "works") ++works_;
    }

    /**
     * Do one check, and change an exception to a result.
     * @param check  The name of the check.
     * @param work   The check. It writes its own result if there is no exception.
     */
    void run(const std::string& check, const std::function<void()>& work) {
        try {
            work();
        } catch (const NotAvailable& error) {
            add("absent", check, error.what());
        } catch (const NotPermitted& error) {
            add("blocked", check, error.what());
        } catch (const std::exception& error) {
            add("fails", check, error.what());
        }
    }

    int works() const { return works_; }

private:
    int works_ = 0;
};

/**
 * Get the largest difference between the channels of two colors.
 * @param a  The first color.
 * @param b  The second color.
 */
int colorDistance(std::uint32_t a, std::uint32_t b) {
    int distance = 0;
    for (int shift = 0; shift < 24; shift += 8) {
        distance = std::max(distance, std::abs(static_cast<int>(a >> shift & 255) -
                                               static_cast<int>(b >> shift & 255)));
    }
    return distance;
}

/**
 * Write a picture to a PPM file.
 * @param image  The picture.
 * @param path   The path of the file.
 */
void savePicture(const Image& image, const std::string& path) {
    std::FILE* file = std::fopen(path.c_str(), "wb");
    if (!file) return;
    std::fprintf(file, "P6\n%d %d\n255\n", image.width(), image.height());
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const std::uint32_t pixel = image.row(y)[x];
            const unsigned char bytes[3] = {static_cast<unsigned char>(pixel >> 16),
                                            static_cast<unsigned char>(pixel >> 8),
                                            static_cast<unsigned char>(pixel)};
            std::fwrite(bytes, 1, 3, file);
        }
    }
    std::fclose(file);
}

/** Does the checks on one computer. */
class Trial {
public:
    /**
     * @param platform  The system to examine.
     * @param options   The options of the command line.
     */
    Trial(Platform& platform, const Options& options) : platform_(platform), options_(options) {}

    /**
     * Do all of the checks.
     * @return The number of checks that work.
     */
    int run() {
        for (const std::string& line : platform_.describe()) std::printf("# %s\n", line.c_str());
        if (options_.secureDesktop) {
            checkSecureDesktop();
            return report_.works();
        }
        report_.run("test window", [this] {
            window_ = platform_.testWindow();
            window_->draw(kPatternA);
            window_->pump(500ms);
        });
        if (!window_) return 0;
        for (auto& capture : platform_.captures()) checkCapture(*capture);
        for (auto& sender : platform_.senders()) checkInput(*sender);
        for (EffectEntry& entry : platform_.effects()) checkEffect(entry);
        if (options_.lock) checkLock();
        return report_.works();
    }

private:
    /**
     * Tell if the user asked for a check.
     * @param check  The name of the check.
     */
    bool wanted(const std::string& check) const {
        return check.find(options_.only) != std::string::npos;
    }

    /**
     * Read the screen until it shows a pattern, or the time ends.
     * @param capture  The method.
     * @param colors   The pattern.
     * @param limit    The maximum time.
     * @return True if the picture has the pattern at the position of the window.
     */
    bool waitForPattern(ScreenCapture& capture, const std::uint32_t (&colors)[4],
                        std::chrono::milliseconds limit) {
        const auto end = Clock::now() + limit;
        do {
            window_->pump(5ms);
            capture.grab(image_, 50ms);
            int distance = 0;
            const Rect area = window_->area();
            for (int i = 0; i < 4; ++i) {
                const Point center = area.at(kAreaCenters[i].x, kAreaCenters[i].y);
                distance = std::max(distance, colorDistance(image_.at(center), colors[i]));
            }
            distance_ = distance;
            // A color profile changes the colors by a small quantity.
            if (distance <= 70) return true;
        } while (Clock::now() < end);
        return false;
    }

    /**
     * Examine one capture method with the two patterns, and measure its speed.
     * @param capture  The method.
     */
    void checkCapture(ScreenCapture& capture) {
        const std::string check = "capture " + capture.name();
        if (!wanted(check)) return;
        report_.run(check, [&] {
            window_->draw(kPatternA);
            window_->pump(200ms);
            capture.open();
            const bool first = waitForPattern(capture, kPatternA, 3s);
            if (!options_.save.empty()) savePicture(image_, options_.save + capture.name() + ".ppm");
            if (!first) {
                report_.add("fails", check, image_.width() == 0 ? "no picture arrived"
                                    : image_.isUniform() ? "the picture has one color"
                                                                : "the picture is not correct");
                return;
            }
            window_->draw(kPatternB);
            const auto start = Clock::now();
            const bool second = waitForPattern(capture, kPatternB, 3s);
            const auto delay = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
            char text[200];
            std::snprintf(text, sizeof text, "%dx%d, new picture after %d ms, %.1f ms for each picture%s, color error %d",
                          image_.width(), image_.height(), static_cast<int>(delay.count()),
                          measure(capture), capture.reportsChanges() ? ", reports changes" : "",
                          distance_);
            const std::string detail = capture.detail();
            report_.add(second ? "works" : "partial", check,
                        second ? text + (detail.empty() ? "" : ", " + detail)
                               : "the picture does not change");
        });
    }

    /**
     * Measure the time to read a screen that changes.
     * @param capture  The method.
     * @return The mean time in milliseconds.
     */
    double measure(ScreenCapture& capture) {
        Clock::duration total{};
        int count = 0;
        for (const auto end = Clock::now() + 1s; Clock::now() < end && count < 100;) {
            window_->draw(count % 2 ? kPatternB : kPatternA);
            window_->pump(1ms);
            const auto start = Clock::now();
            if (capture.grab(image_, 100ms)) {
                total += Clock::now() - start;
                ++count;
            }
        }
        return count ? std::chrono::duration<double, std::milli>(total).count() / count : 0;
    }

    /**
     * Send input, and compare it with the input that the window received.
     * @param sender  The method.
     */
    void checkInput(InputSender& sender) {
        const std::string check = "input " + sender.name();
        if (!wanted(check)) return;
        report_.run(check, [&] {
            sender.open();
            report(check, exercise(sender));
        });
    }

    /**
     * Write the result of an input check.
     * @param check   The name of the check.
     * @param missing  The parts that did not work, from exercise().
     */
    void report(const std::string& check, const std::string& missing) {
        report_.add(missing.empty() ? "works" : missing == " pointer buttons wheel keyboard" ? "fails" : "partial",
                    check, missing.empty() ? "pointer, buttons, wheel and keyboard" : "no result for:" + missing);
    }

    /**
     * Process the window events until a condition is true, for a maximum of one second.
     * @param condition  The condition.
     * @return True if the condition is true.
     */
    bool waitFor(const std::function<bool()>& condition) {
        for (const auto end = Clock::now() + 1s; Clock::now() < end && !condition();) window_->pump(10ms);
        return condition();
    }

    /**
     * Use the pointer, the buttons, the wheel and the keyboard.
     * @param sender  The method.
     * @return The names of the parts that did not work.
     */
    std::string exercise(InputSender& sender) {
        const Rect area = window_->area();
        // A computer without a mouse and a keyboard loses the first events. GNOME is an example.
        sender.move(area.at(50, 50));
        sender.key(kShift, true);
        sender.key(kShift, false);
        window_->pump(300ms);
        window_->received = {};
        bool pointer = true;
        for (const Point center : kAreaCenters) {
            const Point target = area.at(center.x, center.y);
            sender.move(target);
            pointer = waitFor([&] {
                const Point seen = window_->received.pointer;
                return std::abs(seen.x - target.x) <= 1 && std::abs(seen.y - target.y) <= 1;
            }) && pointer;
        }
        // The left button also gives the keyboard to the window.
        for (const Button button : {kLeft, kMiddle, kWheelUp, kWheelDown}) {
            sender.button(button, true);
            window_->pump(30ms);
            sender.button(button, false);
            window_->pump(70ms);
        }
        const auto type = [&](std::uint32_t keysym) {
            sender.key(keysym, true);
            window_->pump(30ms);
            sender.key(keysym, false);
            window_->pump(30ms);
        };
        type('v');
        sender.key(kShift, true);
        window_->pump(30ms);
        type('N');
        sender.key(kShift, false);
        type('c');
        waitFor([&] { return window_->received.text.size() >= 3; });

        const ReceivedInput& received = window_->received;
        std::string missing;
        if (!pointer) missing += " pointer";
        if ((received.buttons & (kLeft | kMiddle)) != (kLeft | kMiddle)) missing += " buttons";
        if ((received.buttons & (kWheelUp | kWheelDown)) != (kWheelUp | kWheelDown)) missing += " wheel";
        if (received.text != "vNc") missing += " keyboard";
        return missing;
    }

    /**
     * Make a change, and find if the screen sharing continues to work.
     * @param entry  The change.
     */
    void checkEffect(EffectEntry& entry) {
        using Kind = EffectEntry::Kind;
        SessionEffect& effect = *entry.effect;
        const char* group = entry.kind == Kind::Blank        ? "blank "
                            : entry.kind == Kind::BlockInput ? "block-input "
                            : entry.kind == Kind::Background ? "background "
                                                             : "visual-effects ";
        const std::string check = group + effect.name();
        if (!wanted(check)) return;
        report_.run(check, [&] {
            effect.apply();
            window_->pump(500ms);
            std::string detail;
            bool good = true;
            if (entry.kind == Kind::Blank) good = captureDuringBlank(detail);
            if (entry.kind == Kind::BlockInput) good = inputDuringBlock(detail);
            window_->pump(options_.hold);
            const std::string evidence = effect.evidence();
            good = good && !evidence.empty();
            detail = (evidence.empty() ? "the system did not make the change" : evidence) + detail;
            effect.restore();
            const bool restored = waitFor([&] { return effect.evidence().empty(); });
            if (!restored) detail += "; NOT RESTORED";
            report_.add(good && restored ? "works" : evidence.empty() ? "fails" : "partial", check, detail);
        });
    }

    /**
     * Find the capture methods that show the desktop while the screen is blank.
     * @param detail  Gets the names of the methods.
     * @return True if one or more of the methods show the desktop.
     */
    bool captureDuringBlank(std::string& detail) {
        std::string good, bad;
        for (auto& capture : platform_.captures()) {
            try {
                window_->draw(kPatternA);
                capture->open();
                (waitForPattern(*capture, kPatternA, 1s) ? good : bad) += " " + capture->name();
            } catch (const std::exception&) {
                // checkCapture() reports the methods that do not operate.
            }
        }
        detail += "; remote user sees the desktop with:" + (good.empty() ? " none" : good);
        if (!bad.empty()) detail += "; sees no desktop with:" + bad;
        return !good.empty();
    }

    /**
     * Find the input methods that work while the local input is blocked.
     * @param detail  Gets the names of the methods.
     * @return True if one or more of the methods work fully.
     */
    bool inputDuringBlock(std::string& detail) {
        std::string good;
        for (auto& sender : platform_.senders()) {
            try {
                sender->open();
                if (exercise(*sender).empty()) good += " " + sender->name();
            } catch (const std::exception&) {
                // checkInput() reports the methods that do not operate.
            }
        }
        detail += "; remote input works with:" + (good.empty() ? " none" : good);
        return !good.empty();
    }

    /** Lock the computer, and find what the capture methods then give. */
    void checkLock() {
        report_.run("lock", [this] {
            platform_.lock();
            window_->pump(4s);
            report_.add("works", "lock", "the request was accepted");
        });
        for (auto& capture : platform_.captures()) {
            const std::string check = "after lock " + capture->name();
            report_.run(check, [&] {
                capture->open();
                const bool desktop = waitForPattern(*capture, kPatternA, 1s);
                describePicture(check, desktop ? "the picture shows the desktop, not the lock screen" : nullptr);
                if (!options_.save.empty()) {
                    savePicture(image_, options_.save + "locked-" + capture->name() + ".ppm");
                }
            });
        }
    }

    /**
     * Write a result for a picture that has no test window.
     * @param check  The name of the check.
     * @param other  A description that replaces the usual text, or null.
     */
    void describePicture(const std::string& check, const char* other) {
        const bool empty = image_.width() == 0 || image_.isUniform();
        report_.add(other || empty ? "partial" : "works", check,
                    other ? other : empty ? "the picture is empty" : "the picture has contents");
    }

    /** Examine the desktop of the logon screen. */
    void checkSecureDesktop() {
        report_.run("input desktop", [this] {
            report_.add("works", "input desktop", platform_.followInputDesktop());
        });
        for (auto& capture : platform_.captures()) {
            const std::string check = "secure " + capture->name();
            report_.run(check, [&] {
                capture->open();
                for (int i = 0; i < 5; ++i) capture->grab(image_, 200ms);
                describePicture(check, nullptr);
                if (!options_.save.empty()) {
                    savePicture(image_, options_.save + "secure-" + capture->name() + ".ppm");
                }
            });
        }
        checkSecureChange("secure ctrl-alt-del", [this] { platform_.pressSecureAttention(); });
        // The letters show as dots in the password field.
        for (auto& sender : platform_.senders()) {
            checkSecureChange("secure input " + sender->name(), [&] {
                sender->open();
                for (const char keysym : {'a', 'b', 'c'}) {
                    sender->key(static_cast<std::uint32_t>(keysym), true);
                    sender->key(static_cast<std::uint32_t>(keysym), false);
                }
            });
        }
    }

    /**
     * Do an action on the logon screen. A different picture shows that it works.
     * @param check   The name of the check.
     * @param action  The action.
     */
    void checkSecureChange(const std::string& check, const std::function<void()>& action) {
        report_.run(check, [&] {
            // The first method also operates with old versions.
            const std::unique_ptr<ScreenCapture> capture = std::move(platform_.captures().front());
            capture->open();
            capture->grab(image_, 200ms);
            const Image before = image_;
            action();
            std::this_thread::sleep_for(3s);
            capture->grab(image_, 200ms);
            if (!options_.save.empty()) savePicture(image_, options_.save + check + ".ppm");
            int changed = 0;
            for (int y = 0; y < image_.height() && y < before.height(); ++y) {
                changed += !std::equal(image_.row(y), image_.row(y) + image_.width(), before.row(y));
            }
            report_.add(changed > 5 ? "works" : "partial", check, std::to_string(changed) + " rows of the picture changed");
        });
    }

    Platform& platform_;
    const Options& options_;
    Report report_;
    std::unique_ptr<TestWindow> window_;
    Image image_;
    int distance_ = 0;
};

/**
 * Read the command line.
 * @param argc     The number of arguments.
 * @param argv     The arguments.
 * @param options  Gets the options.
 * @return False if the program must show its help.
 */
bool readOptions(int argc, char** argv, Options& options) {
    for (int i = 1; i < argc; ++i) {
        const std::string name = argv[i];
        const bool hasValue = i + 1 < argc;
        if (name == "--lock") options.lock = true;
        else if (name == "--secure-desktop") options.secureDesktop = true;
        else if (name == "--only" && hasValue) options.only = argv[++i];
        else if (name == "--save" && hasValue) options.save = argv[++i];
        else if (name == "--hold" && hasValue) options.hold = std::chrono::seconds(std::atoi(argv[++i]));
        else return false;
    }
    return true;
}

}  // namespace

/**
 * Start the trial.
 * @param argc  The number of arguments.
 * @param argv  The arguments.
 * @return 0 if one or more checks work, 1 if none works, 2 for a wrong option.
 */
int main(int argc, char** argv) {
    Options options;
    if (!readOptions(argc, argv, options)) {
        std::puts("Usage: sharetrial [options]\n"
                  "  --only TEXT       Do only the checks that have TEXT in the name\n"
                  "  --save PREFIX     Write the pictures to PREFIX<name>.ppm\n"
                  "  --hold SECONDS    Keep each change for this time, so that you can see it\n"
                  "  --lock            Lock the computer at the end\n"
                  "  --secure-desktop  Examine the logon screen (Windows, as SYSTEM)");
        return 2;
    }
    try {
        const std::unique_ptr<Platform> platform = makePlatform();
        return Trial(*platform, options).run() > 0 ? 0 : 1;
    } catch (const std::exception& error) {
        std::printf("fails    start  %s\n", error.what());
        return 1;
    }
}
