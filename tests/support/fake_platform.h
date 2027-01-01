// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

#include "solidvnc/files/local_files.h"
#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/** A list of actions. The thread of the test and the threads of the server can use it. */
class StepList {
public:
    /**
     * Add an action.
     * @param step  The text.
     */
    void add(std::string step) {
        {
            const std::scoped_lock lock(mutex_);
            steps_.push_back(std::move(step));
        }
        changed_.notify_all();
    }

    /**
     * Wait for a number of actions.
     * @param count  The number.
     * @return False if this uses too much time.
     */
    bool waitFor(std::size_t count) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, std::chrono::seconds(20), [&] { return steps_.size() >= count; });
    }

    /** Get a copy of the actions. */
    std::vector<std::string> list() const {
        const std::scoped_lock lock(mutex_);
        return steps_;
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<std::string> steps_;
};

/** A computer for the tests. It writes its actions to the list "steps". */
class FakePlatform : public Platform {
public:
    static constexpr int kWidth = 40;
    static constexpr int kHeight = 30;
    static constexpr std::uint32_t kColor = 0x336699;

    /** One method to read the screen. */
    struct Screen {
        std::string name;
        bool opens;
    };

    /** @param directory  The directory for files. If it is empty, there are no real files. */
    explicit FakePlatform(std::string directory = {}) : downloads(std::move(directory)) {}

    std::vector<std::string> describe() override { return {}; }
    std::vector<std::unique_ptr<InputSender>> senders() override {
        std::vector<std::unique_ptr<InputSender>> result;
        result.push_back(std::make_unique<Sender>(steps));
        return result;
    }
    std::unique_ptr<TestWindow> testWindow() override { return nullptr; }
    bool ask(const std::string&, const std::string&, std::chrono::seconds) override { return false; }
    void notify(const std::string&, const std::string& text) override { messages.add(text); }
    std::unique_ptr<Clipboard> clipboard() override { return std::make_unique<Memory>(*this); }

    /**
     * Change the clipboard as a program of the computer does.
     * @param text  The text.
     */
    void copy(std::string text) {
        const std::scoped_lock lock(clipboardMutex_);
        copied_ = std::move(text);
    }

    std::unique_ptr<PointerWatch> pointerWatch() override { return std::make_unique<StoreWatch>(pointer); }

    std::unique_ptr<SoundCapture> soundCapture() override {
        if (!playing) throw NotAvailable("There is no sound device.");
        return std::make_unique<Tone>(steps);
    }

    std::unique_ptr<FileDesk> fileDesk() override {
        if (!downloads.empty()) return std::make_unique<LocalFiles>(downloads);
        return std::make_unique<Desk>(steps);
    }

    std::unique_ptr<PrinterQueue> printerQueue() override { return std::make_unique<Queue>(printers); }

    std::string endCause() override { return ended ? "The desktop ended." : ""; }
    bool screenLocked() override { return locked; }
    void lock() override { steps.add("lock"); }
    void logOff() override { throw NotAvailable("No log-off."); }

    std::vector<std::unique_ptr<ScreenCapture>> captures() override {
        std::vector<std::unique_ptr<ScreenCapture>> result;
        for (std::size_t i = 0; i < screens.size(); ++i) result.push_back(std::make_unique<Capture>(*this, i));
        return result;
    }

    /** This computer has two methods to block the input, and the first one fails. */
    std::vector<EffectEntry> effects() override {
        using Kind = EffectEntry::Kind;
        std::vector<EffectEntry> result;
        result.push_back({Kind::Blank, std::make_unique<Effect>("blank", true, steps)});
        result.push_back({Kind::BlockInput, std::make_unique<Effect>("input-1", false, steps)});
        result.push_back({Kind::BlockInput, std::make_unique<Effect>("input-2", true, steps)});
        return result;
    }

    PointerStore pointer;  ///< The shape of the mouse pointer.
    StepList steps;
    std::atomic<bool> locked{false};
    std::atomic<bool> ended{false};  ///< The user logged off, and there is no new desktop.
    std::uint32_t color = kColor;
    std::atomic<bool> playing{false};  ///< There is a sound device, which plays a tone.
    const std::string downloads;
    StepList messages;
    StepList printers;  ///< The changes of the print system.
    std::vector<Screen> screens;
    std::vector<Rect> monitors;
    int failNextGrabs = 0;

private:
    /** Writes the changes of the print system. */
    class Queue : public PrinterQueue {
    public:
        /** @param steps  Gets the changes. */
        explicit Queue(StepList& steps) : steps_(steps) {}
        void add(const std::string& description, const std::string& address) override { steps_.add("add " + description + " " + address); }
        void remove() override { steps_.add("remove"); }

    private:
        StepList& steps_;
    };

    /** Gives a small picture, or fails as the test wants. */
    class Capture : public ScreenCapture {
    public:
        /**
         * Make a method.
         * @param owner  The computer.
         * @param index  The position in the list "screens".
         */
        Capture(FakePlatform& owner, std::size_t index)
            : ScreenCapture(owner.screens[index].name), owner_(owner), index_(index) {}

        void open() override {
            if (!owner_.screens[index_].opens) throw NotAvailable("closed");
        }
        bool grab(Image& image, std::chrono::milliseconds) override {
            if (owner_.failNextGrabs > 0) {
                --owner_.failNextGrabs;
                throw NotPermitted("The desktop changed.");
            }
            image.resize(kWidth, kHeight);
            std::fill_n(image.row(0), kWidth * kHeight, owner_.color);
            image.setMonitors(owner_.monitors);
            return true;
        }

    private:
        FakePlatform& owner_;
        std::size_t index_;
    };

    /** Writes the work for files to a list, and answers immediately. */
    class Desk : public FileDesk {
    public:
        static constexpr std::uint64_t kSize = 0x123456789A;  ///< More than 32 bits.

        /** @param steps  Gets the actions. */
        explicit Desk(StepList& steps) : steps_(steps) {}

        void start(FileDeskListener& listener) override {
            listener_ = &listener;
            listener.onDeskChanged("fake");
        }
        void receive(DeskNumber number, const FileInfo& info, const std::string& source) override {
            add("receive", number, info.name + " " + std::to_string(info.size) + " " + std::to_string(info.modified) + " " + source);
            name_ = info.name;
            listener_->onWritten(number, info.size);
        }
        void write(DeskNumber number, FileBlock data) override { add("write", number, std::string(data->begin(), data->end())); }
        void finish(DeskNumber number) override {
            add("finish", number, "");
            listener_->onSaved(number, name_);
        }
        void open(DeskNumber number, const std::string& path) override {
            add("open", number, path);
            listener_->onOpened(number, {path, kSize, -5});
        }
        void read(DeskNumber number, std::uint64_t position, std::size_t count) override {
            add("read", number, std::to_string(position) + " " + std::to_string(count));
            listener_->onRead(number, std::make_shared<const std::vector<std::uint8_t>>(std::initializer_list<std::uint8_t>{'d', 'a', 't', 'a'}));
        }
        void close(DeskNumber number, bool keepPart) override {
            add("close", number, std::to_string(keepPart));
            listener_->onFailed(number, FileStop::NoAccess);
        }

    private:
        /**
         * Add one action.
         * @param name    The name of the function.
         * @param number  The file.
         * @param text    The other values.
         */
        void add(const std::string& name, DeskNumber number, const std::string& text) {
            steps_.add(name + " " + std::to_string(number) + " " + text);
        }

        StepList& steps_;
        FileDeskListener* listener_ = nullptr;
        std::string name_;
    };

    /** Gives a square wave, and writes the start and the end to a list. */
    class Tone : public SoundCapture {
    public:
        /** @param steps  Gets the actions. */
        explicit Tone(StepList& steps) : steps_(steps) { steps_.add("+sound"); }
        ~Tone() override { steps_.add("-sound"); }

        SoundSamples read() override {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            SoundSamples samples(kBlock);
            for (std::size_t i = 0; i < samples.size(); ++i) samples[i] = i / 100 % 2 == 0 ? 8000 : -8000;
            return samples;
        }

    private:
        StepList& steps_;
    };

    /** Keeps the text of the clipboard. */
    class Memory : public Clipboard {
    public:
        /** @param owner  The computer. */
        explicit Memory(FakePlatform& owner) : owner_(owner) {}

        std::optional<std::string> take() override {
            const std::scoped_lock lock(owner_.clipboardMutex_);
            return std::exchange(owner_.copied_, std::nullopt);
        }
        void set(const std::string& text) override { owner_.steps.add("clipboard " + text); }

    private:
        FakePlatform& owner_;
    };

    /** Tells the shape from the variable "pointer". */
    class StoreWatch : public PointerWatch {
    public:
        /** @param store  The variable. */
        explicit StoreWatch(const PointerStore& store) : store_(store) {}

    protected:
        std::optional<PointerShape> read() override { return store_.get(version_); }

    private:
        const PointerStore& store_;
        unsigned version_ = 0;
    };

    /** Writes the input to a list. */
    class Sender : public InputSender {
    public:
        /** @param steps  Gets the input. */
        explicit Sender(StepList& steps) : InputSender("fake"), steps_(steps) {}

        void open() override {}
        void key(std::uint32_t keysym, bool down) override { add("key " + std::to_string(keysym), down); }
        void move(Point position) override {
            steps_.add("move " + std::to_string(position.x) + "," + std::to_string(position.y));
        }
        void button(Button button, bool down) override { add("button " + std::to_string(button), down); }

    private:
        /**
         * Add one press or release.
         * @param name  The key or the button.
         * @param down  True for a press.
         */
        void add(const std::string& name, bool down) { steps_.add((down ? "+" : "-") + name); }

        StepList& steps_;
    };

    /** Writes its actions to a list. */
    class Effect : public SessionEffect {
    public:
        /**
         * Make an effect.
         * @param name   The name.
         * @param works  False to fail.
         * @param steps  Gets the actions.
         */
        Effect(std::string name, bool works, StepList& steps)
            : SessionEffect(std::move(name)), works_(works), steps_(steps) {}

        void apply() override {
            if (!works_) throw NotPermitted(name() + " is not permitted.");
            steps_.add("+" + name());
        }
        void restore() override { steps_.add("-" + name()); }
        std::string evidence() override { return {}; }

    private:
        bool works_;
        StepList& steps_;
    };

    std::mutex clipboardMutex_;
    std::optional<std::string> copied_;
};

}  // namespace solidvnc::server
