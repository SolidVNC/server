// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The clipboard of a Wayland desktop. The programs exchange its text through pipes.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "desktop_session.h"
#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/** Reads text from a pipe without a wait. */
class PipeReader {
public:
    PipeReader() = default;
    ~PipeReader() { stop(); }
    PipeReader(const PipeReader&) = delete;
    PipeReader& operator=(const PipeReader&) = delete;

    /**
     * Start to read. An earlier text that is not complete is lost.
     * @param descriptor  The end of the pipe. This object closes it.
     */
    void start(int descriptor);

    /** Close the pipe. */
    void stop();

    /**
     * Read the data that arrived.
     * @return The text, after the other program closed the pipe. Empty and very long texts give no result.
     */
    std::optional<std::string> poll();

private:
    int descriptor_ = -1;
    std::string text_;
};

/** Offers the text of the clients to the programs of the desktop. A derived class talks to the desktop. */
class PipeClipboard : public Clipboard {
public:
    std::optional<std::string> take() final;
    void set(const std::string& text) final;

protected:
    /** Process the events of the desktop. The function does not wait. */
    virtual void processEvents() = 0;

    /** Tell the desktop that this program has a new text. */
    virtual void offer() = 0;

    /**
     * Select a type of text.
     * @param types  The types that a program offers.
     * @return The best type that this class can read, or null.
     */
    static const char* selectType(const std::vector<std::string>& types);

    /**
     * Read the text of a different program.
     * @param descriptor  The end of the pipe. The function closes it later.
     */
    void receive(int descriptor) { reader_.start(descriptor); }

    /**
     * Write the text for a different program. If the program does not read, the function stops after a short time.
     * @param descriptor  The end of the pipe. The function closes it.
     * @return True if the full text is in the pipe.
     */
    bool send(int descriptor) const;

private:
    PipeReader reader_;
    std::string text_;
};

/** The types of text that a program can ask for, with the best one first. */
extern const std::vector<std::string> kTextTypes;

/** Open the clipboard with the protocol of wlroots, which KDE has also. */
std::unique_ptr<Clipboard> makeWlrClipboard();

/**
 * Open the clipboard with the desktop portal.
 * @param session  The session of the portal. Its permission includes the clipboard.
 */
std::unique_ptr<Clipboard> makePortalClipboard(std::shared_ptr<PortalSession> session);

}  // namespace solidvnc::server
