// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "control/control_server.h"

#include <charconv>
#include <chrono>
#include <deque>
#include <stdexcept>

namespace solidvnc::server {

/**
 * One window or command. One thread reads the requests, and one thread sends.
 * Thus a window that does not read cannot stop the server.
 */
class ControlServer::Connection {
public:
    /**
     * Start to answer.
     * @param local   The connection.
     * @param target  The server.
     */
    Connection(LocalConnection local, ControlTarget& target)
        : stream_(std::move(local.stream)),
          administrator_(local.administrator),
          login_(local.login),
          target_(target),
          reader_([this] { read(); }),
          writer_([this] { write(); }) {}

    /** End the connection, and wait for the threads. */
    ~Connection() {
        close();
        reader_.join();
        writer_.join();
    }

    /** Tell if the connection ended. */
    bool ended() const { return ended_; }

    /** Look at the state again. */
    void stateChanged() {
        const std::scoped_lock lock(mutex_);
        look_ = true;
        changed_.notify_all();
    }

    /**
     * Send a message after the others.
     * @param message  The message.
     */
    void send(ControlMessage message) {
        const std::scoped_lock lock(mutex_);
        // The other side does not read. It can connect again.
        if (messages_.size() >= kMaxWaiting) ended_ = true;
        else messages_.push_back(std::move(message));
        changed_.notify_all();
    }

    /**
     * Send a text for the person, if the window wants the state.
     * @param text  The text.
     */
    void tell(const std::string& text) {
        if (watches_) send({"event", {{"text", text}}});
    }

    /**
     * Send a chat message, if this is a window of the person at the computer.
     * @param message  The message.
     * @return False if it is not.
     */
    bool chat(const ControlMessage& message) {
        if (ended_ || !watches_ || !target_.atComputer(login_)) return false;
        send(message);
        return true;
    }

private:
    static constexpr std::size_t kMaxWaiting = 64;
    /** The time after which the state is examined without a signal, for example for a new network address. */
    static constexpr std::chrono::seconds kPace{5};

    /** End the connection. */
    void close() {
        {
            const std::scoped_lock lock(mutex_);
            ended_ = true;
        }
        changed_.notify_all();
        stream_->shutdown();
    }

    /** Answer the requests until the connection ends. */
    void read() {
        ControlReader reader(*stream_);
        while (const auto request = reader.receive()) {
            try {
                answer(*request);
            } catch (const std::exception& error) {
                send({"refused", {{"cause", error.what()}}});
            }
        }
        close();
    }

    /**
     * Answer one request.
     * @param request  The request.
     */
    void answer(const ControlMessage& request) {
        if (request.type == "watch") {
            watches_ = true;
            return stateChanged();
        }
        if (request.type == "state") return send(target_.state());
        if (request.type == "settings") return send(target_.settings());
        if (request.type == "chat") {
            // An administrator can change the server, but must not write for a different person.
            if (!target_.atComputer(login_)) throw std::runtime_error("Only the person at the computer can chat.");
            target_.chat(chatText(request));
            return send({"done", {}});
        }
        if (!administrator_) throw std::runtime_error("Only an administrator can change the server.");
        if (request.type == "change") {
            target_.change(request);
        } else if (request.type == "disconnect") {
            const std::string guest = request.value("guest");
            int number = 0;
            const auto [end, error] = std::from_chars(guest.data(), guest.data() + guest.size(), number);
            if (error != std::errc{} || end != guest.data() + guest.size()) throw std::runtime_error("The number is not correct.");
            target_.disconnect(number);
        } else if (request.type == "stop") {
            target_.stop();
        } else {
            throw std::runtime_error("This server does not know the request \"" + request.type + "\".");
        }
        send({"done", {}});
    }

    /** Send the messages and the state until the connection ends. */
    void write() {
        ControlMessage sent;
        std::unique_lock lock(mutex_);
        while (!ended_) {
            changed_.wait_for(lock, kPace, [&] { return ended_ || look_ || !messages_.empty(); });
            if (ended_) break;
            look_ = false;
            std::deque<ControlMessage> messages = std::exchange(messages_, {});
            lock.unlock();
            try {
                for (const ControlMessage& message : messages) sendControl(*stream_, message);
                if (watches_) {
                    ControlMessage state = target_.state();
                    if (state != sent) sendControl(*stream_, state);
                    sent = std::move(state);
                }
            } catch (const std::exception&) {
                lock.lock();
                ended_ = true;
                break;
            }
            lock.lock();
        }
        lock.unlock();
        stream_->shutdown();
    }

    const std::unique_ptr<Stream> stream_;
    const bool administrator_;
    const std::uint32_t login_;
    ControlTarget& target_;
    std::mutex mutex_;  ///< Protects look_ and messages_.
    std::condition_variable changed_;
    bool look_ = false;
    std::deque<ControlMessage> messages_;
    std::atomic<bool> watches_{false};
    std::atomic<bool> ended_{false};
    std::thread reader_;  ///< The threads are the last members, because they use all of the others.
    std::thread writer_;
};

ControlServer::ControlServer(const std::string& address, ServerMode mode, ControlTarget& target)
    : target_(target), listener_(address, mode), thread_([this] { accept(); }) {}

ControlServer::~ControlServer() {
    listener_.stop();
    thread_.join();
    connections_.clear();
}

void ControlServer::accept() {
    for (;;) {
        try {
            LocalConnection local = listener_.accept();
            if (!local.stream) return;
            const std::scoped_lock lock(mutex_);
            connections_.remove_if([](const auto& connection) { return connection->ended(); });
            if (connections_.size() < kMaxConnections) {
                connections_.push_back(std::make_unique<Connection>(std::move(local), target_));
            }
        } catch (const std::exception&) {
            // The system can have no more threads or handles for a short time.
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    }
}

void ControlServer::forEach(const std::function<void(Connection&)>& action) {
    const std::scoped_lock lock(mutex_);
    for (const auto& connection : connections_) action(*connection);
}

void ControlServer::stateChanged() {
    forEach([](Connection& connection) { connection.stateChanged(); });
}

void ControlServer::tell(const std::string& text) {
    forEach([&](Connection& connection) { connection.tell(text); });
}

bool ControlServer::chat(const std::string& text, const std::string& sender) {
    const ControlMessage message = makeChat(text, sender);
    bool sent = false;
    forEach([&](Connection& connection) { sent = connection.chat(message) || sent; });
    return sent;
}

}  // namespace solidvnc::server
