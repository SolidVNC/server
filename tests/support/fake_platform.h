// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/** A computer for the tests. It writes its actions to the list "steps". */
class FakePlatform : public Platform {
public:
    /** One method to read the screen. */
    struct Screen {
        std::string name;
        bool opens;
    };

    std::vector<std::string> describe() override { return {}; }
    std::vector<std::unique_ptr<InputSender>> senders() override { return {}; }
    std::unique_ptr<TestWindow> testWindow() override { return nullptr; }
    void lock() override { steps.push_back("lock"); }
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

    std::vector<std::string> steps;
    std::vector<Screen> screens;
    int failNextGrabs = 0;

private:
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
            image.resize(4, 4);
            return true;
        }

    private:
        FakePlatform& owner_;
        std::size_t index_;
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
        Effect(std::string name, bool works, std::vector<std::string>& steps)
            : SessionEffect(std::move(name)), works_(works), steps_(steps) {}

        void apply() override {
            if (!works_) throw NotPermitted(name() + " is not permitted.");
            steps_.push_back("+" + name());
        }
        void restore() override { steps_.push_back("-" + name()); }
        std::string evidence() override { return {}; }

    private:
        bool works_;
        std::vector<std::string>& steps_;
    };
};

}  // namespace solidvnc::server
