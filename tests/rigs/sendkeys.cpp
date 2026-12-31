// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A test client that presses keys, for example Ctrl+Alt+Delete and a password.
// It can also move the pointer, and show the shape of the pointer as text.
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "solidvnc/base/tcp_stream.h"
#include "solidvnc/rfb/client_session.h"

using namespace solidvnc;

namespace {

/** Signs in, and waits for the first picture. */
class Listener final : public SessionListener {
public:
    bool onSecurity(const SecurityInfo&) override { return true; }
    bool onIdentity(const ServerIdentity&) override { return true; }

    std::optional<Credentials> onCredentials(const CredentialRequest&) override {
        const char* user = std::getenv("VNC_USER");
        const char* password = std::getenv("VNC_PASSWORD");
        if (!user || !password) return std::nullopt;
        return Credentials{user, password};
    }

    void onUpdate(const Framebuffer&, const std::vector<Rect>&) override { set(ready_); }

    void onCursor(const CursorImage& cursor) override {
        const std::scoped_lock lock(mutex_);
        cursor_ = cursor;
    }

    /** Write the shape of the pointer, with one character for each pixel. */
    void showPointer() {
        const std::scoped_lock lock(mutex_);
        if (!cursor_) {
            std::puts("pointer: the server did not tell the shape");
            return;
        }
        std::printf("pointer: %d x %d, selects at %d, %d\n", cursor_->size.width, cursor_->size.height,
                    cursor_->hotspot.x, cursor_->hotspot.y);
        for (int y = 0; y < cursor_->size.height; ++y) {
            std::string row;
            for (int x = 0; x < cursor_->size.width; ++x) {
                const Pixel pixel = cursor_->pixels[static_cast<std::size_t>(y * cursor_->size.width + x)];
                row += pixel >> 24 == 0 ? '.' : (pixel >> 8 & 255) < 128 ? '#' : 'o';
            }
            if (row.find_first_not_of('.') != row.npos) std::puts(row.c_str());
        }
    }

    void onStateChanged(SessionState state) override {
        if (state == SessionState::Ended) set(ended_);
    }

    /**
     * Wait for the first picture.
     * @return False if the session ended.
     */
    bool waitReady() {
        std::unique_lock lock(mutex_);
        changed_.wait_for(lock, std::chrono::seconds(30), [&] { return ready_ || ended_; });
        return ready_ && !ended_;
    }

private:
    /**
     * Set a value, and tell the thread that waits.
     * @param value  The value.
     */
    void set(bool& value) {
        const std::scoped_lock lock(mutex_);
        value = true;
        changed_.notify_all();
    }

    std::mutex mutex_;
    std::condition_variable changed_;
    bool ready_ = false;
    bool ended_ = false;
    std::optional<CursorImage> cursor_;
};

/**
 * Press keys together, then release them.
 * @param session  The session.
 * @param keys     The X11 key symbols.
 */
void press(rfb::ClientSession& session, const std::vector<std::uint32_t>& keys) {
    for (const std::uint32_t key : keys) session.sendKey(key, true);
    for (auto key = keys.rbegin(); key != keys.rend(); ++key) session.sendKey(*key, false);
}

/**
 * Do one argument of the command line.
 * @param session   The session.
 * @param listener  The listener of the session.
 * @param step      "wait=MILLISECONDS", "text=TEXT", "move=X,Y", "click=X,Y", "pointer" to show its shape, or
 *                  hexadecimal key symbols with "+" between them.
 */
void perform(rfb::ClientSession& session, Listener& listener, std::string_view step) {
    if (step == "pointer") return listener.showPointer();
    const bool click = step.starts_with("click=");
    if (click || step.starts_with("move=")) {
        step.remove_prefix(step.find('=') + 1);
        const auto comma = step.find(',');
        if (comma == step.npos) throw std::invalid_argument("A position has two numbers.");
        const Point place{std::stoi(std::string(step.substr(0, comma))), std::stoi(std::string(step.substr(comma + 1)))};
        session.sendPointer(place, 0);
        if (click) {
            session.sendPointer(place, 1);
            session.sendPointer(place, 0);
        }
        return;
    }
    if (step.starts_with("wait=")) {
        std::this_thread::sleep_for(std::chrono::milliseconds(std::stoi(std::string(step.substr(5)))));
        return;
    }
    if (step.starts_with("text=")) {
        for (const char character : step.substr(5)) press(session, {static_cast<std::uint8_t>(character)});
        return;
    }
    std::vector<std::uint32_t> keys;
    while (!step.empty()) {
        const auto end = std::min(step.find('+'), step.size());
        keys.push_back(static_cast<std::uint32_t>(std::stoul(std::string(step.substr(0, end)), nullptr, 16)));
        step.remove_prefix(std::min(end + 1, step.size()));
    }
    press(session, keys);
}

}  // namespace

/**
 * Start the program.
 * @param count      The number of arguments.
 * @param arguments  The address of the server, and then the steps.
 * @return 0 if the server got all keys.
 */
int main(int count, char** arguments) {
    if (count < 3) {
        std::fputs("Usage: sendkeys HOST[:DISPLAY] STEP...\n", stderr);
        return 2;
    }
    try {
        Listener listener;
        rfb::ClientSession session(TcpStream::connect(parseEndpoint(arguments[1])), listener, {});
        SessionResult result;
        std::thread thread([&] { result = session.run(); });
        const bool ready = listener.waitReady();
        for (int i = 2; ready && i < count; ++i) perform(session, listener, arguments[i]);
        // Give the last keys the time to arrive.
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        session.stop();
        thread.join();
        if (ready) return 0;
        std::fprintf(stderr, "sendkeys: %s\n", result.message.c_str());
    } catch (const std::exception& error) {
        std::fprintf(stderr, "sendkeys: %s\n", error.what());
    }
    return 1;
}
