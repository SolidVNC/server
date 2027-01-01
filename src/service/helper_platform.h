// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>

#include "helper_channel.h"
#include "solidvnc/base/stream.h"
#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/**
 * The computer as the service sees it.
 *
 * A service has no desktop. A helper program operates on the desktop, and this
 * class sends all work to it. When a different user gets the screen, the
 * service starts a new helper and calls attach() again. The connected clients
 * then continue with the new desktop.
 */
class HelperPlatform : public Platform {
public:
    using Problem = std::function<void(const std::string&)>;

    /**
     * Prepare the computer without a helper.
     * @param directX          False to ignore the DirectX method of Windows.
     * @param problem          Receives a problem that no function can report.
     * @param secureAttention  Does the work of Ctrl+Alt+Delete. If it is empty, the helper gets the keys.
     */
    explicit HelperPlatform(bool directX, Problem problem = {}, std::function<void()> secureAttention = {});
    ~HelperPlatform() override;

    /**
     * Use a new helper. The function ends the connection to the old one.
     * @param stream  The connection to the helper, or null if there is no desktop now.
     * @param owner   The person whose files the helper can use, or an empty text.
     */
    void attach(std::unique_ptr<Stream> stream, const std::string& owner = {});

    std::vector<std::string> describe() override { return {"A helper program supplies the desktop."}; }
    std::vector<std::unique_ptr<ScreenCapture>> captures() override;
    std::vector<std::unique_ptr<InputSender>> senders() override;
    std::vector<EffectEntry> effects() override;
    std::unique_ptr<TestWindow> testWindow() override { return nullptr; }
    std::unique_ptr<Clipboard> clipboard() override;
    std::unique_ptr<PointerWatch> pointerWatch() override;
    std::unique_ptr<SoundCapture> soundCapture() override;
    std::unique_ptr<FileDesk> fileDesk() override;
    bool ask(const std::string& title, const std::string& text, std::chrono::seconds timeout) override;
    void notify(const std::string& title, const std::string& text) override;
    void lock() override;
    void logOff() override;
    void unlock(const std::string& password) override;

private:
    class Link;
    class RemoteCapture;
    class RemoteInput;
    class RemoteEffect;
    class RemoteClipboard;
    class RemotePointer;
    class RemoteSound;
    class RemoteFiles;

    /**
     * Start or stop some work of this helper and of the next helpers.
     * @param use     Remembers the selection for the next helpers.
     * @param active  True to start.
     * @param action  The request to the current helper.
     */
    void select(bool& use, bool active, Action action);

    /**
     * Get the connection to the helper.
     * @throws NotAvailable  There is no helper now.
     */
    std::shared_ptr<Link> link();

    /** Tell the listener for files which person uses the desktop. The caller must lock filesMutex_. */
    void tellOwner();

    /**
     * Give the result for a file to the listener.
     * @param frame  The message of the helper.
     */
    void useFiles(Frame& frame);

    /** Get the connection to the helper, or null. */
    std::shared_ptr<Link> linkIfAny();

    const bool directX_;
    const Problem problem_;
    const std::function<void()> secureAttention_;
    std::mutex mutex_;  ///< Protects all of the values below.
    std::shared_ptr<Link> link_;
    std::set<EffectEntry::Kind> effects_;  ///< A new helper must start these effects again.
    bool usesClipboard_ = false;
    bool usesPointer_ = false;
    bool usesSound_ = false;
    std::string owner_;  ///< The person whose files the helper can use.

    /** Protects files_ also while it gets an event. Do not lock it after mutex_. */
    std::mutex filesMutex_;
    FileDeskListener* files_ = nullptr;
};

}  // namespace solidvnc::server
