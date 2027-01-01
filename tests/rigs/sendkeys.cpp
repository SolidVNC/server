// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A test client that presses keys, for example Ctrl+Alt+Delete and a password.
// It can also move the pointer, show the shape of the pointer as text, chat, send
// and receive files, get print jobs, and measure the sound.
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

#include "solidvnc/base/disk_stream.h"
#include "solidvnc/base/tcp_stream.h"
#include "solidvnc/files/file_exchange.h"
#include "solidvnc/base/files.h"
#include "solidvnc/files/local_files.h"
#include "solidvnc/p2p/gateway.h"
#include "solidvnc/print/page_images.h"
#include "solidvnc/rfb/client_session.h"
#include "solidvnc/sso/kerberos.h"

using namespace solidvnc;

namespace {

/** Signs in, and waits for the first picture. */
class Listener final : public FileExchangeEvents<SessionListener>, private FileExchangeListener {
public:
    /**
     * Connect the session with the disk.
     * @param session  The session, before its start.
     */
    void useFiles(rfb::ClientSession& session) { joinFiles(files_, *session.files(), "server", true); }
    using FileExchangeEvents::leaveFiles;

    /**
     * Send a file or a folder.
     * @param path  The path.
     */
    void sendFiles(const std::string& path) {
        for (FileToSend& file : filesToSend(path)) files_.send(filePeer(), std::move(file));
    }

    /**
     * Wait until some transfers ended, and write them.
     * @param count  The number of transfers.
     */
    void showFiles(std::size_t count) {
        const auto ended = [](const FileTransfer& transfer) { return transfer.step == TransferStep::Done || transfer.step == TransferStep::Stopped; };
        std::vector<FileTransfer> transfers;
        std::unique_lock lock(mutex_);
        changed_.wait_for(lock, std::chrono::seconds(100), [&] {
            transfers = files_.transfers();
            return transfers.size() >= count && std::ranges::all_of(transfers, ended);
        });
        for (const FileTransfer& transfer : transfers) {
            std::printf("file %s %s: %s\n", transfer.outgoing ? "sent" : "received", transfer.name.c_str(),
                        transfer.step == TransferStep::Done ? "done" : "not complete");
        }
        std::fflush(stdout);
    }

    bool onSecurity(const SecurityInfo&) override { return true; }
    bool onIdentity(const ServerIdentity&) override { return true; }

    std::optional<Credentials> onCredentials(const CredentialRequest& request) override {
        if (const char* host = std::getenv("PROBE_KERBEROS")) {
            Credentials credentials;
            if (std::ranges::any_of(request.tokens, [](const TokenMethod& method) { return method.type == TokenType::Kerberos; })) {
                credentials.token = sso::makeKerberosTokens(host, request.binding);
            }
            if (!credentials.token) return std::nullopt;
            return credentials;
        }
        const char* user = std::getenv("PROBE_USER");
        const char* password = std::getenv("PROBE_PASSWORD");
        if (!user || !password) return std::nullopt;
        return Credentials{user, password};
    }

    /** Answer with the code from the environment. */
    std::optional<std::vector<std::string>> onQuestions(const SignInQuestions& request) override {
        const char* code = std::getenv("PROBE_CODE");
        for (const SignInQuestion& question : request.questions) std::printf("question: %s\n", question.text.c_str());
        if (!code) return std::nullopt;
        return std::vector<std::string>(request.questions.size(), code);
    }

    void onUpdate(const Framebuffer&, const std::vector<Rect>&) override { set(ready_); }

    void onCursor(const CursorImage& cursor) override {
        const std::scoped_lock lock(mutex_);
        cursor_ = cursor;
    }

    /** Write a message that came. */
    void onChat(const std::string& text, const std::string& sender) override {
        std::printf("chat %s: %s\n", sender.c_str(), text.c_str());
        std::fflush(stdout);
    }

    void onSound(const SoundFormat& format, std::span<const std::int16_t> samples) override {
        const std::scoped_lock lock(mutex_);
        for (std::size_t i = 0; i < samples.size(); i += static_cast<std::size_t>(format.channels)) {
            // Count the changes from below zero to above it. Small values are noise.
            if (samples[i] > kNoise && below_) ++waves_;
            if (std::abs(samples[i]) > kNoise) below_ = samples[i] < 0;
            soundTime_ += 1.0 / format.rate;
        }
    }

    /** Write the length and the frequency of the sound that came. */
    void showSound() {
        const std::scoped_lock lock(mutex_);
        std::printf("sound: %.1f seconds, %.0f Hz\n", soundTime_, soundTime_ > 0 ? waves_ / soundTime_ : 0);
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
     * Write the sizes of the pages of a print job, and how many pixels are not white.
     * @param path  The file with the page images.
     */
    static void showPages(const std::string& path) {
        const auto file = openDiskStream(path);
        print::PageImageReader reader(*file);
        while (const auto page = reader.nextPage()) {
            std::vector<std::uint8_t> row(page->rowBytes());
            std::ptrdiff_t dark = 0;
            while (reader.readRow(row)) dark += std::ranges::count_if(row, [](std::uint8_t value) { return value < 128; });
            std::printf("page %d x %d, %d dpi, %s\n", page->width, page->height, page->dpi, dark > 1000 ? "not empty" : "empty");
        }
    }

    /** Write the settings of a print job. */
    void onPrintJob(const FileTransfer& job) override {
        const PrintJob& print = *job.print;
        std::printf("print %s: %s, %d copies, sides %d, %s, %s\n", print.title.c_str(), print.format == PrintFormat::Pdf ? "pdf" : "images",
                    print.copies, static_cast<int>(print.sides), print.color ? "color" : "gray", job.path.c_str());
        if (print.format == PrintFormat::PageImages) showPages(job.path);
        std::fflush(stdout);
    }

    void onTransfersChanged() override {
        const std::scoped_lock lock(mutex_);
        changed_.notify_all();
    }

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
    static constexpr int kNoise = 1000;
    double soundTime_ = 0;  ///< In seconds.
    int waves_ = 0;
    bool below_ = false;
    bool ready_ = false;
    bool ended_ = false;
    std::optional<CursorImage> cursor_;
    FileExchange files_{std::make_unique<LocalFiles>(downloadsDirectory()), *this};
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
 * @param step      "wait=MILLISECONDS", "text=TEXT", "chat=TEXT", "send=PATH" to send a file, "files=COUNT" to wait
 *                  for the end of the transfers, "move=X,Y", "pointer" to show its shape, "sound" to show its frequency,
 *                  "printer=pdf" or "printer=images" for a printer with this format,
 *                  or hexadecimal key symbols with "+" between them.
 */
void perform(rfb::ClientSession& session, Listener& listener, std::string_view step) {
    if (step == "pointer") return listener.showPointer();
    if (step == "sound") return listener.showSound();
    if (step.starts_with("printer=")) {
        Printer printer{.name = "Test Printer", .pdf = step.ends_with("pdf"), .twoSides = true};
        return session.setPrinter(printer);
    }
    if (step.starts_with("send=")) return listener.sendFiles(std::string(step.substr(5)));
    if (step.starts_with("files=")) return listener.showFiles(std::stoul(std::string(step.substr(6))));
    if (step.starts_with("move=")) {
        const auto comma = step.find(',');
        if (comma == step.npos) throw std::invalid_argument("A position has two numbers.");
        session.sendPointer({std::stoi(std::string(step.substr(5, comma - 5))), std::stoi(std::string(step.substr(comma + 1)))}, 0);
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
    if (step.starts_with("chat=")) {
        if (!session.sendChat(std::string(step.substr(5)))) throw std::runtime_error("The server does not permit chat.");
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

/**
 * Connect to the server. The variable PROBE_GATEWAY gives the address of a gateway.
 * @param server  The address of the server, or its code at the gateway.
 */
std::unique_ptr<Stream> connect(const std::string& server) {
    const char* gateway = std::getenv("PROBE_GATEWAY");
    if (!gateway) return TcpStream::connect(parseEndpoint(server));
    p2p::GatewayOptions options;
    options.gateway = parseEndpoint(gateway, p2p::kGatewayPort);
    if (const char* key = std::getenv("PROBE_GATEWAY_KEY")) options.accessKey = key;
    options.trust = [](const ServerIdentity&) { return true; };  // This is only a test.
    return p2p::GatewayClient(std::move(options)).connect(server);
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
        rfb::ClientOptions options;
        options.features = Feature::Chat | Feature::Sound | Feature::FilesToServer | Feature::FilesToClient | Feature::Printing;
        rfb::ClientSession session(connect(arguments[1]), listener, options);
        listener.useFiles(session);
        SessionResult result;
        std::thread thread([&] { result = session.run(); });
        const bool ready = listener.waitReady();
        for (int i = 2; ready && i < count; ++i) perform(session, listener, arguments[i]);
        // Give the last keys the time to arrive.
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        session.stop();
        thread.join();
        listener.leaveFiles();
        if (ready) return 0;
        std::fprintf(stderr, "sendkeys: %s\n", result.message.c_str());
    } catch (const std::exception& error) {
        std::fprintf(stderr, "sendkeys: %s\n", error.what());
    }
    return 1;
}
