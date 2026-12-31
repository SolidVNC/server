// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "wayland_clipboard.h"

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <mutex>
#include <utility>

#include "wayland_connection.h"
#include "wlr-data-control-unstable-v1-client-protocol.h"

namespace solidvnc::server {

const std::vector<std::string> kTextTypes{"text/plain;charset=utf-8", "UTF8_STRING", "text/plain"};

void PipeReader::start(int descriptor) {
    stop();
    descriptor_ = descriptor;
    fcntl(descriptor_, F_SETFL, fcntl(descriptor_, F_GETFL) | O_NONBLOCK);
}

void PipeReader::stop() {
    if (descriptor_ >= 0) close(descriptor_);
    descriptor_ = -1;
    text_.clear();
}

std::optional<std::string> PipeReader::poll() {
    while (descriptor_ >= 0) {
        char part[16384];
        const ssize_t count = read(descriptor_, part, sizeof part);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0 && errno == EAGAIN) return std::nullopt;
        if (count > 0 && text_.size() + static_cast<std::size_t>(count) <= Clipboard::kMaxText) {
            text_.append(part, static_cast<std::size_t>(count));
            continue;
        }
        // The text is complete, or it is too long, or there is an error.
        std::string text = std::move(text_);
        stop();
        if (count == 0 && !text.empty()) return text;
    }
    return std::nullopt;
}

std::optional<std::string> PipeClipboard::take() {
    processEvents();
    return reader_.poll();
}

void PipeClipboard::set(const std::string& text) {
    reader_.stop();
    text_ = text;
    offer();
}

const char* PipeClipboard::selectType(const std::vector<std::string>& types) {
    for (const std::string& type : kTextTypes) {
        if (std::ranges::count(types, type) > 0) return type.c_str();
    }
    return nullptr;
}

bool PipeClipboard::send(int descriptor) const {
    constexpr int kStallTime = 200;  // milliseconds
    fcntl(descriptor, F_SETFL, fcntl(descriptor, F_GETFL) | O_NONBLOCK);
    std::size_t sent = 0;
    while (sent < text_.size()) {
        const ssize_t count = write(descriptor, text_.data() + sent, text_.size() - sent);
        if (count > 0) {
            sent += static_cast<std::size_t>(count);
            continue;
        }
        if (errno == EINTR) continue;
        pollfd state{descriptor, POLLOUT, 0};
        if (errno != EAGAIN || poll(&state, 1, kStallTime) <= 0) break;
    }
    close(descriptor);
    return sent == text_.size();
}

namespace {

/** Uses the data control protocol of wlroots. */
class WlrClipboard : public PipeClipboard {
public:
    WlrClipboard() {
        manager_ = wayland_.get<zwlr_data_control_manager_v1>(zwlr_data_control_manager_v1_interface, 1);
        auto seat = wayland_.get<wl_seat>(wl_seat_interface, 1);
        static const zwlr_data_control_device_v1_listener listener = [] {
            zwlr_data_control_device_v1_listener result{};
            result.data_offer = [](void* self, zwlr_data_control_device_v1*, zwlr_data_control_offer_v1* offer) {
                static_cast<WlrClipboard*>(self)->addOffer(offer);
            };
            result.selection = [](void* self, zwlr_data_control_device_v1*, zwlr_data_control_offer_v1* offer) {
                static_cast<WlrClipboard*>(self)->readOffer(offer);
            };
            result.finished = [](void*, zwlr_data_control_device_v1*) {};
            return result;
        }();
        device_ = zwlr_data_control_manager_v1_get_data_device(manager_, seat);
        zwlr_data_control_device_v1_add_listener(device_, &listener, this);
        // The first event has the text from before the connection, which is not a change.
        wl_display_roundtrip(wayland_.display);
        active_ = true;
    }
    ~WlrClipboard() override {
        if (offer_) zwlr_data_control_offer_v1_destroy(offer_);
        if (source_) zwlr_data_control_source_v1_destroy(source_);
        zwlr_data_control_device_v1_destroy(device_);
    }

protected:
    void processEvents() override { wayland_.dispatch(std::chrono::milliseconds(0)); }

    void offer() override {
        static const zwlr_data_control_source_v1_listener listener = [] {
            zwlr_data_control_source_v1_listener result{};
            result.send = [](void* self, zwlr_data_control_source_v1*, const char*, std::int32_t descriptor) {
                static_cast<WlrClipboard*>(self)->send(descriptor);
            };
            result.cancelled = [](void* self, zwlr_data_control_source_v1* source) {
                auto& current = static_cast<WlrClipboard*>(self)->source_;
                if (current == source) current = nullptr;
                zwlr_data_control_source_v1_destroy(source);
            };
            return result;
        }();
        // The desktop cancels the old source.
        source_ = zwlr_data_control_manager_v1_create_data_source(manager_);
        zwlr_data_control_source_v1_add_listener(source_, &listener, this);
        for (const std::string& type : kTextTypes) zwlr_data_control_source_v1_offer(source_, type.c_str());
        zwlr_data_control_source_v1_offer(source_, kOwnType);
        zwlr_data_control_device_v1_set_selection(device_, source_);
        wl_display_flush(wayland_.display);
    }

private:
    /** Marks the texts of this program, because the desktop also offers them to this program. */
    static constexpr char kOwnType[] = "application/x-solidvnc";

    /**
     * Collect the types of a new offer.
     * @param offer  The offer.
     */
    void addOffer(zwlr_data_control_offer_v1* offer) {
        if (offer_) zwlr_data_control_offer_v1_destroy(offer_);
        offer_ = offer;
        types_.clear();
        static const zwlr_data_control_offer_v1_listener listener = {
            [](void* self, zwlr_data_control_offer_v1*, const char* type) {
                static_cast<WlrClipboard*>(self)->types_.emplace_back(type);
            }};
        zwlr_data_control_offer_v1_add_listener(offer, &listener, this);
    }

    /**
     * Ask for the text of an offer.
     * @param offer  The offer that is on the clipboard now, or null.
     */
    void readOffer(zwlr_data_control_offer_v1* offer) {
        const char* const type = selectType(types_);
        int ends[2];
        if (!active_ || !offer || !type || std::ranges::count(types_, kOwnType) > 0 || pipe2(ends, O_CLOEXEC) != 0) return;
        zwlr_data_control_offer_v1_receive(offer, type, ends[1]);
        wl_display_flush(wayland_.display);
        close(ends[1]);
        receive(ends[0]);
    }

    Connection wayland_;
    zwlr_data_control_manager_v1* manager_ = nullptr;
    zwlr_data_control_device_v1* device_ = nullptr;
    zwlr_data_control_source_v1* source_ = nullptr;
    zwlr_data_control_offer_v1* offer_ = nullptr;
    std::vector<std::string> types_;
    bool active_ = false;
};

/** Uses the clipboard of the desktop portal. */
class PortalClipboard : public PipeClipboard {
public:
    /** @param session  The session. */
    explicit PortalClipboard(std::shared_ptr<PortalSession> session) : session_(std::move(session)) {
        session_->open();
        if (!session_->hasClipboard()) throw NotAvailable("The desktop portal does not share the clipboard.");
        session_->listenToClipboard([this](PortalSession::ClipboardEvent event) {
            const std::lock_guard lock(mutex_);
            events_.push_back(std::move(event));
        });
    }
    ~PortalClipboard() override { session_->listenToClipboard(nullptr); }

protected:
    void processEvents() override {
        std::vector<PortalSession::ClipboardEvent> events;
        session_->processSignals();
        {
            const std::lock_guard lock(mutex_);
            events.swap(events_);
        }
        for (const PortalSession::ClipboardEvent& event : events) {
            if (event.request) {
                const int descriptor = session_->writeClipboard(*event.request);
                session_->finishClipboard(*event.request, send(descriptor));
            } else if (const char* type = selectType(event.types)) {
                receive(session_->readClipboard(type));
            }
        }
    }

    void offer() override { session_->offerClipboard(kTextTypes); }

private:
    std::shared_ptr<PortalSession> session_;
    std::mutex mutex_;
    std::vector<PortalSession::ClipboardEvent> events_;
};

}  // namespace

std::unique_ptr<Clipboard> makeWlrClipboard() { return std::make_unique<WlrClipboard>(); }

std::unique_ptr<Clipboard> makePortalClipboard(std::shared_ptr<PortalSession> session) {
    return std::make_unique<PortalClipboard>(std::move(session));
}

}  // namespace solidvnc::server
