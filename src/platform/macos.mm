// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Screen sharing on macOS 11 and later. The program finds each function that
// is not in all of these versions when it operates.
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#import <Carbon/Carbon.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <QuartzCore/QuartzCore.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include <dlfcn.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <map>
#include <mutex>
#include <utility>

#include "icon_bytes.h"
#include "keyboard_input.h"
#include "solidvnc/server/joined_capture.h"

using solidvnc::server::Image;
using std::chrono::milliseconds;

/** Receives the pictures of ScreenCaptureKit, in a thread of the system. */
API_AVAILABLE(macos(12.3))
@interface SolidStreamOutput : NSObject <SCStreamOutput, SCStreamDelegate>
/**
 * Get the newest picture.
 * @param image    Gets the picture.
 * @param timeout  The maximum time to wait.
 * @return False if there is no new picture.
 */
- (BOOL)take:(Image&)image timeout:(milliseconds)timeout;
@end

@implementation SolidStreamOutput {
    std::mutex _mutex;
    std::condition_variable _changed;
    Image _latest;
    BOOL _fresh;
    NSError* _error;
}

- (void)stream:(SCStream*)stream didOutputSampleBuffer:(CMSampleBufferRef)sample ofType:(SCStreamOutputType)type {
    // A sample without a picture tells that the screen did not change.
    CVPixelBufferRef pixels = CMSampleBufferGetImageBuffer(sample);
    if (type != SCStreamOutputTypeScreen || !pixels) return;
    CVPixelBufferLockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly);
    {
        const std::lock_guard lock(_mutex);
        _latest.copyFrom(CVPixelBufferGetBaseAddress(pixels), static_cast<std::ptrdiff_t>(CVPixelBufferGetBytesPerRow(pixels)),
                         static_cast<int>(CVPixelBufferGetWidth(pixels)), static_cast<int>(CVPixelBufferGetHeight(pixels)));
        _fresh = YES;
    }
    CVPixelBufferUnlockBaseAddress(pixels, kCVPixelBufferLock_ReadOnly);
    _changed.notify_one();
}

- (void)stream:(SCStream*)stream didStopWithError:(NSError*)error {
    const std::lock_guard lock(_mutex);
    _error = error;
    _changed.notify_one();
}

- (BOOL)take:(Image&)image timeout:(milliseconds)timeout {
    std::unique_lock lock(_mutex);
    _changed.wait_for(lock, timeout, [&] { return _fresh || _error; });
    if (_error) throw std::runtime_error(_error.localizedDescription.UTF8String);
    if (!_fresh) return NO;
    std::swap(image, _latest);
    _fresh = NO;
    return YES;
}
@end

/** Receives the sound of ScreenCaptureKit, in a thread of the system. */
API_AVAILABLE(macos(13.0))
@interface SolidSoundOutput : NSObject <SCStreamOutput, SCStreamDelegate>
/** Get the next sound, or throw an exception if the recording ended. */
- (solidvnc::server::SoundSamples)take;
@end

@implementation SolidSoundOutput {
    solidvnc::server::SoundBuffer _buffer;
    std::mutex _mutex;
    NSError* _error;
}

- (void)stream:(SCStream*)stream didOutputSampleBuffer:(CMSampleBufferRef)sample ofType:(SCStreamOutputType)type {
    using Capture = solidvnc::server::SoundCapture;
    if (type != SCStreamOutputTypeAudio) return;
    // Each channel has its own list of 32-bit floating-point samples.
    struct {
        AudioBufferList list;
        AudioBuffer second;
    } storage{};
    CMBlockBufferRef block = nullptr;
    if (CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(sample, nullptr, &storage.list, sizeof storage, nullptr, nullptr,
                                                                0, &block) != noErr) {
        return;
    }
    const AudioBuffer* const buffers = storage.list.mBuffers;
    const std::size_t count = static_cast<std::size_t>(CMSampleBufferGetNumSamples(sample));
    if (storage.list.mNumberBuffers == Capture::kChannels && buffers[1].mDataByteSize >= count * sizeof(float)) {
        solidvnc::server::SoundSamples samples(count * Capture::kChannels);
        bool silent = true;
        for (std::size_t channel = 0; channel < Capture::kChannels; ++channel) {
            const auto* const source = static_cast<const float*>(buffers[channel].mData);
            for (std::size_t i = 0; i < count; ++i) {
                const float value = std::clamp(source[i], -1.0F, 1.0F) * 32767;
                samples[i * Capture::kChannels + channel] = static_cast<std::int16_t>(value);
                silent = silent && value == 0;
            }
        }
        if (!silent) _buffer.add(samples);
    }
    CFRelease(block);
}

- (void)stream:(SCStream*)stream didStopWithError:(NSError*)error {
    const std::lock_guard lock(_mutex);
    _error = error;
}

- (solidvnc::server::SoundSamples)take {
    {
        const std::lock_guard lock(_mutex);
        if (_error) throw std::runtime_error(_error.localizedDescription.UTF8String);
    }
    return _buffer.take(milliseconds(100));
}
@end

namespace solidvnc::server {
/** The view of the test window, which gives its events to the window. */
class MacWindow;
}  // namespace solidvnc::server

/** Draws the four areas, and records the input. */
@interface SolidTestView : NSView
@property(nonatomic) solidvnc::server::MacWindow* owner;
@end

/** A window without a title bar that accepts the keyboard. */
@interface SolidTestPanel : NSWindow
@end

@implementation SolidTestPanel
- (BOOL)canBecomeKeyWindow {
    return YES;
}
@end

namespace solidvnc::server {
namespace {

// The program writes this number into its own events, to find them in the event tap.
constexpr std::int64_t kOwnEvent = 0x534F4C49;

/** Throw an exception if macOS does not permit screen recording. */
void requireScreenRecording() {
    if (!CGPreflightScreenCaptureAccess()) {
        CGRequestScreenCaptureAccess();
        throw NotPermitted("macOS needs the permission Screen Recording for this program.");
    }
}

/** Get the active monitors. The first one is the main monitor. */
std::vector<CGDirectDisplayID> activeDisplays() {
    CGDirectDisplayID displays[32] = {};
    std::uint32_t count = 0;
    if (CGGetActiveDisplayList(32, displays, &count) != kCGErrorSuccess || count == 0) return {CGMainDisplayID()};
    return {displays, displays + count};
}

/**
 * Get the position of a monitor on the desktop, in points.
 * @param display  The monitor.
 */
Rect displayArea(CGDirectDisplayID display) {
    const CGRect bounds = CGDisplayBounds(display);
    return {static_cast<int>(bounds.origin.x), static_cast<int>(bounds.origin.y), static_cast<int>(bounds.size.width),
            static_cast<int>(bounds.size.height)};
}

/** Get the position of the picture on the desktop. */
Point desktopOrigin() {
    std::vector<Rect> areas;
    for (const CGDirectDisplayID display : activeDisplays()) areas.push_back(displayArea(display));
    const Rect all = joinAreas(areas);
    return {all.x, all.y};
}

/**
 * Do work that ends in a different thread.
 * @param work  Starts the work. It must call its parameter at the end.
 */
void waitFor(void (^work)(void (^done)(NSError*))) {
    dispatch_semaphore_t ready = dispatch_semaphore_create(0);
    __block NSError* problem = nil;
    work(^(NSError* error) {
        problem = error;
        dispatch_semaphore_signal(ready);
    });
    if (dispatch_semaphore_wait(ready, dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_SEC)) != 0) {
        throw NotPermitted("macOS did not answer. A permission prompt can be open.");
    }
    if (problem) throw NotPermitted(problem.localizedDescription.UTF8String);
}

/** Get the monitors that ScreenCaptureKit can read. */
API_AVAILABLE(macos(12.3)) SCShareableContent* shareableContent() {
    requireScreenRecording();
    __block SCShareableContent* content = nil;
    waitFor(^(void (^done)(NSError*)) {
        [SCShareableContent getShareableContentWithCompletionHandler:^(SCShareableContent* found, NSError* error) {
            content = found;
            done(error);
        }];
    });
    return content;
}

/** A stream of ScreenCaptureKit that operates until the end of the object. */
class API_AVAILABLE(macos(12.3)) RunningStream {
public:
    /**
     * Start the stream.
     * @param display        The monitor.
     * @param configuration  The properties.
     * @param output         Gets the data.
     * @param type           The type of the data.
     */
    RunningStream(SCDisplay* display, SCStreamConfiguration* configuration, id<SCStreamOutput, SCStreamDelegate> output,
                  SCStreamOutputType type) {
        SCContentFilter* filter = [[SCContentFilter alloc] initWithDisplay:display excludingWindows:@[]];
        SCStream* stream = [[SCStream alloc] initWithFilter:filter configuration:configuration delegate:output];
        NSError* error = nil;
        [stream addStreamOutput:output type:type
             sampleHandlerQueue:dispatch_queue_create("solidvnc.capture", DISPATCH_QUEUE_SERIAL) error:&error];
        waitFor(^(void (^done)(NSError*)) { [stream startCaptureWithCompletionHandler:done]; });
        stream_ = stream;
    }

    ~RunningStream() {
        SCStream* stream = stream_;
        try {
            waitFor(^(void (^done)(NSError*)) { [stream stopCaptureWithCompletionHandler:done]; });
        } catch (const std::exception&) {
            // The stream stopped before, for example because the monitor is gone.
        }
    }
    RunningStream(const RunningStream&) = delete;
    RunningStream& operator=(const RunningStream&) = delete;

private:
    SCStream* stream_ = nil;
};

/** Records the sound with ScreenCaptureKit. */
class API_AVAILABLE(macos(13.0)) KitSound : public SoundCapture {
public:
    KitSound() : output_([SolidSoundOutput new]) {
        SCDisplay* const display = shareableContent().displays.firstObject;
        if (!display) throw NotAvailable("There is no monitor, thus macOS gives no sound.");
        SCStreamConfiguration* configuration = [SCStreamConfiguration new];
        configuration.capturesAudio = YES;
        configuration.excludesCurrentProcessAudio = YES;
        configuration.sampleRate = kRate;
        configuration.channelCount = kChannels;
        // The stream must also have a picture. Make it small and slow.
        configuration.width = 2;
        configuration.height = 2;
        configuration.minimumFrameInterval = CMTimeMake(1, 1);
        stream_ = std::make_unique<RunningStream>(display, configuration, output_, SCStreamOutputTypeAudio);
    }

    SoundSamples read() override { return [output_ take]; }

private:
    SolidSoundOutput* output_;
    std::unique_ptr<RunningStream> stream_;
};

/** Reads one monitor with ScreenCaptureKit. */
class API_AVAILABLE(macos(12.3)) DisplayStream : public MonitorSource {
public:
    /** @param display  The monitor. */
    explicit DisplayStream(SCDisplay* display) : output_([SolidStreamOutput new]) {
        SCStreamConfiguration* configuration = [SCStreamConfiguration new];
        // One pixel for each point keeps the positions the same as for the input.
        configuration.width = static_cast<std::size_t>(display.width);
        configuration.height = static_cast<std::size_t>(display.height);
        configuration.pixelFormat = kCVPixelFormatType_32BGRA;
        configuration.minimumFrameInterval = CMTimeMake(1, 60);
        configuration.showsCursor = NO;
        stream_ = std::make_unique<RunningStream>(display, configuration, output_, SCStreamOutputTypeScreen);
    }

    bool grab(Image& image, milliseconds timeout) override { return [output_ take:image timeout:timeout]; }

private:
    SolidStreamOutput* output_;
    std::unique_ptr<RunningStream> stream_;
};

/** Reads the screen with ScreenCaptureKit, from macOS 12.3. */
class KitCapture : public JoinedCapture {
public:
    KitCapture() : JoinedCapture("ScreenCaptureKit") {}

    void open() override {
        clear();
        if (@available(macOS 12.3, *)) start();
        else throw NotAvailable("ScreenCaptureKit needs macOS 12.3.");
    }

    bool grab(Image& image, milliseconds timeout) override {
        if (activeDisplays() != displays_) throw std::runtime_error("The monitors changed.");
        return JoinedCapture::grab(image, timeout);
    }

    bool reportsChanges() const override { return true; }

private:
    /** Start the streams of all monitors. */
    API_AVAILABLE(macos(12.3)) void start() {
        SCShareableContent* const content = shareableContent();
        displays_ = activeDisplays();
        bool found = false;
        for (SCDisplay* display in content.displays) {
            if (std::ranges::find(displays_, display.displayID) == displays_.end()) continue;
            add(std::make_unique<DisplayStream>(display), displayArea(display.displayID));
            found = true;
        }
        if (!found) throw NotAvailable("There is no monitor.");
    }

    std::vector<CGDirectDisplayID> displays_;
};

/** Reads the screen with the function of old versions. The headers of macOS 15 do not have it. */
class DisplayImageCapture : public JoinedCapture {
public:
    DisplayImageCapture() : JoinedCapture("CGDisplayCreateImage") {}

    void open() override {
        clear();
        const auto create = reinterpret_cast<Create*>(dlsym(RTLD_DEFAULT, "CGDisplayCreateImage"));
        if (!create) throw NotAvailable("This macOS does not have CGDisplayCreateImage.");
        requireScreenRecording();
        displays_ = activeDisplays();
        for (const CGDirectDisplayID display : displays_) add(std::make_unique<Source>(create, display), displayArea(display));
    }

    bool grab(Image& image, milliseconds timeout) override {
        if (activeDisplays() != displays_) throw std::runtime_error("The monitors changed.");
        return JoinedCapture::grab(image, timeout);
    }

private:
    using Create = CGImageRef(CGDirectDisplayID);

    /** Reads one monitor. */
    class Source : public MonitorSource {
    public:
        /**
         * Prepare the source.
         * @param create   The function CGDisplayCreateImage().
         * @param display  The monitor.
         */
        Source(Create* create, CGDirectDisplayID display) : create_(create), display_(display) {}

        bool grab(Image& image, milliseconds) override {
            CGImageRef picture = create_(display_);
            if (!picture) throw NotPermitted("macOS gives no picture.");
            // Draw the picture with one pixel for each point.
            const Rect area = displayArea(display_);
            image.resize(area.width, area.height);
            CGColorSpaceRef colors = CGImageGetColorSpace(picture);
            CGContextRef context = CGBitmapContextCreate(
                image.row(0), static_cast<std::size_t>(image.width()), static_cast<std::size_t>(image.height()), 8,
                static_cast<std::size_t>(image.width()) * 4, colors,
                static_cast<std::uint32_t>(kCGImageAlphaNoneSkipFirst) | static_cast<std::uint32_t>(kCGBitmapByteOrder32Little));
            CGContextDrawImage(context, CGRectMake(0, 0, image.width(), image.height()), picture);
            CGContextRelease(context);
            CGImageRelease(picture);
            return true;
        }

    private:
        Create* const create_;
        const CGDirectDisplayID display_;
    };

    std::vector<CGDirectDisplayID> displays_;
};

/** Sends input as events of the HID system. */
class EventPostInput : public KeyboardInput {
public:
    EventPostInput() : KeyboardInput("CGEventPost"), source_(CGEventSourceCreate(kCGEventSourceStateHIDSystemState)) {}
    ~EventPostInput() override {
        if (source_) CFRelease(source_);
    }

    void open() override {
        if (!CGPreflightPostEventAccess()) {
            CGRequestPostEventAccess();
            throw NotPermitted("macOS needs the permission Accessibility for this program.");
        }
    }

    void move(Point position) override {
        const Point origin = desktopOrigin();
        position_ = CGPointMake(position.x + origin.x, position.y + origin.y);
        // A program sees a drag only if the event has the type for the button.
        const CGEventType type = buttons_ & kLeft    ? kCGEventLeftMouseDragged
                                 : buttons_ & kRight ? kCGEventRightMouseDragged
                                 : buttons_ ? kCGEventOtherMouseDragged : kCGEventMouseMoved;
        const CGMouseButton number = buttons_ & kLeft || !buttons_ ? kCGMouseButtonLeft
                                     : buttons_ & kRight ? kCGMouseButtonRight : kCGMouseButtonCenter;
        post(CGEventCreateMouseEvent(source_, type, position_, number), modifiers());
    }

    void button(Button button, bool down) override {
        if (button >= kWheelUp) {
            if (down) post(CGEventCreateScrollWheelEvent(source_, kCGScrollEventUnitLine, 1, button == kWheelUp ? 1 : -1), modifiers());
            return;
        }
        const CGMouseButton number = button == kLeft ? kCGMouseButtonLeft : button == kMiddle ? kCGMouseButtonCenter : kCGMouseButtonRight;
        const CGEventType type = button == kLeft    ? (down ? kCGEventLeftMouseDown : kCGEventLeftMouseUp)
                                 : button == kRight ? (down ? kCGEventRightMouseDown : kCGEventRightMouseUp)
                                                    : (down ? kCGEventOtherMouseDown : kCGEventOtherMouseUp);
        buttons_ = down ? buttons_ | button : buttons_ & ~button;
        if (down) countClick(button);
        CGEventRef event = CGEventCreateMouseEvent(source_, type, position_, number);
        CGEventSetIntegerValueField(event, kCGMouseEventClickState, clicks_);
        post(event, modifiers());
    }

protected:
    static constexpr std::uint32_t kCharacter = 0x80000000U;  ///< The code is a character, and not a key.
    static constexpr std::uint32_t kWithShift = 0x100;        ///< The character needs Shift.
    static constexpr std::uint32_t kWithOption = 0x200;       ///< The character needs Option.
    static constexpr std::uint32_t kFromLayout = 0x400;       ///< The key has a character in the keyboard layout.

    Stroke find(std::uint32_t keysym) override {
        if (const SpecialKey* special = findSpecialKey(keysym)) {
            if (special->mac == SpecialKey::kNone) throw std::runtime_error("A Mac does not have this key.");
            return {special->mac, {}, false};
        }
        const char32_t character = characterOf(keysym);
        if (!character) throw std::runtime_error("macOS does not have the key " + std::to_string(keysym) + ".");
        readLayout();
        const auto found = layout_.find(character);
        return {found != layout_.end() ? found->second : kCharacter | character, {}, false};
    }

    void sendKey(std::uint32_t code, bool down) override {
        CGEventFlags flags = 0;
        CGEventRef event = nullptr;
        if (code & kCharacter) {
            // The text in the event has priority over the key, thus the keyboard layout has no effect.
            const char32_t character = code & ~kCharacter;
            UniChar text[2] = {static_cast<UniChar>(character), 0};
            const bool pair = character > 0xFFFF;
            if (pair) {
                text[0] = static_cast<UniChar>(0xD7C0 + (character >> 10));
                text[1] = static_cast<UniChar>(0xDC00 | (character & 0x3FF));
            }
            event = CGEventCreateKeyboardEvent(source_, 0, down);
            CGEventKeyboardSetUnicodeString(event, pair ? 2 : 1, text);
        } else {
            const auto key = static_cast<CGKeyCode>(code & 0xFF);
            changeModifier(key, down);
            event = CGEventCreateKeyboardEvent(source_, key, down);
            flags = modifiers();
            // Each event tells its modifiers, thus it is not necessary to press the Shift key.
            if (code & kFromLayout) {
                flags &= ~static_cast<CGEventFlags>(kCGEventFlagMaskShift | kCGEventFlagMaskAlternate);
                if (code & kWithShift) flags |= kCGEventFlagMaskShift;
                if (code & kWithOption) flags |= kCGEventFlagMaskAlternate;
            }
            // macOS adds the flags of the arrow keys and of the number pad itself.
            flags |= CGEventGetFlags(event) & (kCGEventFlagMaskNumericPad | kCGEventFlagMaskSecondaryFn);
        }
        post(event, flags);
    }

private:
    /**
     * Record the state of a modifier key.
     * @param key   The virtual key.
     * @param down  True if the key is down.
     */
    void changeModifier(CGKeyCode key, bool down) {
        static const std::map<CGKeyCode, CGEventFlags> kModifiers{
            {0x36, kCGEventFlagMaskCommand}, {0x37, kCGEventFlagMaskCommand},     {0x38, kCGEventFlagMaskShift},
            {0x3C, kCGEventFlagMaskShift},   {0x3A, kCGEventFlagMaskAlternate},   {0x3D, kCGEventFlagMaskAlternate},
            {0x3B, kCGEventFlagMaskControl}, {0x3E, kCGEventFlagMaskControl}};
        const auto found = kModifiers.find(key);
        if (found == kModifiers.end()) return;
        if (down) held_[key] = found->second;
        else held_.erase(key);
    }

    /** Get the flags of the modifier keys that are down. */
    CGEventFlags modifiers() const {
        CGEventFlags flags = 0;
        for (const auto& [key, flag] : held_) flags |= flag;
        return flags;
    }

    /**
     * Read the characters of the current keyboard layout, if the user changed it.
     * The functions of macOS for this operate only in the main thread.
     */
    void readLayout() {
        TISInputSourceRef source = TISCopyCurrentKeyboardLayoutInputSource();
        if (!source) return;
        const auto data = static_cast<CFDataRef>(TISGetInputSourceProperty(source, kTISPropertyUnicodeKeyLayoutData));
        const auto name = static_cast<CFStringRef>(TISGetInputSourceProperty(source, kTISPropertyInputSourceID));
        NSString* identity = (__bridge NSString*)name;
        if (data && ![identity isEqualToString:layoutName_]) {
            layoutName_ = [identity copy];
            layout_.clear();
            const auto table = reinterpret_cast<const UCKeyboardLayout*>(CFDataGetBytePtr(data));
            // The simplest combination comes first, and emplace() keeps it.
            for (const std::uint32_t with : {0U, kWithShift, kWithOption, kWithShift | kWithOption}) {
                // The function wants the modifiers of the old Event Manager, moved by 8 bits.
                const UInt32 state = (with & kWithShift ? shiftKey >> 8 : 0) | (with & kWithOption ? optionKey >> 8 : 0);
                for (std::uint32_t key = 0; key < 0x80; ++key) {
                    UInt32 dead = 0;
                    UniChar text[4];
                    UniCharCount length = 0;
                    const OSStatus status =
                        UCKeyTranslate(table, static_cast<UInt16>(key), kUCKeyActionDown, state, LMGetKbdType(),
                                       kUCKeyTranslateNoDeadKeysMask, &dead, 4, &length, text);
                    if (status == noErr && length == 1 && text[0] >= 0x20) layout_.emplace(text[0], key | with | kFromLayout);
                }
            }
        }
        CFRelease(source);
    }

    /**
     * Count the clicks at one position. Programs use the number to find a double click.
     * @param button  The button.
     */
    void countClick(Button button) {
        const auto now = std::chrono::steady_clock::now();
        const auto limit = std::chrono::duration<double>(NSEvent.doubleClickInterval);
        const bool near = std::abs(position_.x - clickPosition_.x) <= 4 && std::abs(position_.y - clickPosition_.y) <= 4;
        clicks_ = near && button == clickButton_ && now - clickTime_ <= limit ? clicks_ + 1 : 1;
        clickPosition_ = position_;
        clickButton_ = button;
        clickTime_ = now;
    }

    /**
     * Send an event, and release it.
     * @param event  The event.
     * @param flags  The modifier keys.
     */
    void post(CGEventRef event, CGEventFlags flags) {
        CGEventSetFlags(event, flags);
        CGEventSetIntegerValueField(event, kCGEventSourceUserData, kOwnEvent);
        CGEventPost(kCGHIDEventTap, event);
        CFRelease(event);
    }

    CGEventSourceRef source_;
    CGPoint position_{};
    unsigned buttons_ = 0;
    std::map<CGKeyCode, CGEventFlags> held_;
    std::map<char32_t, std::uint32_t> layout_;  ///< The key and the modifiers for each character.
    NSString* layoutName_ = nil;
    int clicks_ = 0;
    CGPoint clickPosition_{};
    Button clickButton_ = kLeft;
    std::chrono::steady_clock::time_point clickTime_;
};

/** Shares the general pasteboard. */
class PasteboardClipboard : public Clipboard {
public:
    std::optional<std::string> take() override {
        @autoreleasepool {
            NSPasteboard* board = NSPasteboard.generalPasteboard;
            const NSInteger now = board.changeCount;
            if (now == std::exchange(count_, now)) return std::nullopt;
            NSString* text = [board stringForType:NSPasteboardTypeString];
            if (!text || text.length > kMaxText) return std::nullopt;
            return std::string(text.UTF8String);
        }
    }

    void set(const std::string& text) override {
        @autoreleasepool {
            NSPasteboard* board = NSPasteboard.generalPasteboard;
            [board clearContents];
            [board setString:[NSString stringWithUTF8String:text.c_str()] ?: @"" forType:NSPasteboardTypeString];
            count_ = board.changeCount;
        }
    }

private:
    NSInteger count_ = NSPasteboard.generalPasteboard.changeCount;
};

/** Watches the pointer of the program that has the focus. */
class SystemPointer : public PointerWatch {
protected:
    std::optional<PointerShape> read() override {
        // The system does not count the changes, and it uses some time to supply the picture.
        const auto now = std::chrono::steady_clock::now();
        if (now - lastLook_ < milliseconds(50)) return std::nullopt;
        lastLook_ = now;
        @autoreleasepool {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            // Newer functions tell only the pointer of this program.
            NSCursor* const cursor = NSCursor.currentSystemCursor;
#pragma clang diagnostic pop
            if (!cursor) return std::nullopt;
            NSImage* const image = cursor.image;
            // One pixel for each point agrees with the picture of the screen.
            const int width = static_cast<int>(std::ceil(image.size.width));
            const int height = static_cast<int>(std::ceil(image.size.height));
            if (width <= 0 || height <= 0 || width > kMaxSide || height > kMaxSide) return std::nullopt;
            PointerShape shape{width, height, {static_cast<int>(cursor.hotSpot.x), static_cast<int>(cursor.hotSpot.y)}, {}};
            shape.pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
            CGColorSpaceRef colors = CGColorSpaceCreateDeviceRGB();
            CGContextRef context = CGBitmapContextCreate(
                shape.pixels.data(), static_cast<std::size_t>(width), static_cast<std::size_t>(height), 8,
                static_cast<std::size_t>(width) * 4, colors,
                static_cast<std::uint32_t>(kCGImageAlphaPremultipliedFirst) | static_cast<std::uint32_t>(kCGBitmapByteOrder32Little));
            CGColorSpaceRelease(colors);
            if (!context) return std::nullopt;
            [NSGraphicsContext saveGraphicsState];
            NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithCGContext:context flipped:NO];
            [image drawInRect:NSMakeRect(0, 0, width, height)];
            [NSGraphicsContext restoreGraphicsState];
            CGContextRelease(context);
            std::ranges::transform(shape.pixels, shape.pixels.begin(), solidPixel);
            return shape;
        }
    }

private:
    std::chrono::steady_clock::time_point lastLook_;
};

/** Makes the monitors black with the gamma tables. The captured picture does not change. */
class GammaBlank : public SessionEffect {
public:
    GammaBlank() : SessionEffect("gamma") {}
    void apply() override {
        for (const CGDirectDisplayID display : activeDisplays()) {
            if (CGSetDisplayTransferByFormula(display, 0, 0, 1, 0, 0, 1, 0, 0, 1) == kCGErrorSuccess) continue;
            restore();
            throw NotAvailable("A monitor has no gamma tables.");
        }
    }
    void restore() override { CGDisplayRestoreColorSyncSettings(); }
    std::string evidence() override {
        for (const CGDirectDisplayID display : activeDisplays()) {
            CGGammaValue red[256], green[256], blue[256];
            std::uint32_t count = 0;
            CGGetDisplayTransferByTable(display, 256, red, green, blue, &count);
            if (count == 0 || std::max({red[count - 1], green[count - 1], blue[count - 1]}) >= 0.01F) return "";
        }
        return "the gamma tables of all monitors are black";
    }
};

/** Stops the local input with an event tap, which removes each event that this program did not make. */
class EventTapBlock : public SessionEffect {
public:
    EventTapBlock() : SessionEffect("event-tap") {}

    void apply() override {
        tap_ = CGEventTapCreate(kCGHIDEventTap, kCGHeadInsertEventTap, kCGEventTapOptionDefault, kCGEventMaskForAllEvents,
                                filter, this);
        if (!tap_) throw NotPermitted("macOS needs the permission Accessibility for this program.");
        source_ = CFMachPortCreateRunLoopSource(nullptr, tap_, 0);
        CFRunLoopAddSource(CFRunLoopGetMain(), source_, kCFRunLoopCommonModes);
    }
    void restore() override {
        CFRunLoopRemoveSource(CFRunLoopGetMain(), source_, kCFRunLoopCommonModes);
        CFMachPortInvalidate(tap_);
        CFRelease(std::exchange(source_, nullptr));
        CFRelease(std::exchange(tap_, nullptr));
    }
    std::string evidence() override {
        return tap_ && CGEventTapIsEnabled(tap_) ? "the event tap operates, " + std::to_string(removed_) + " local events removed" : "";
    }

private:
    /** Remove an event if this program did not make it. */
    static CGEventRef filter(CGEventTapProxy, CGEventType type, CGEventRef event, void* self) {
        auto block = static_cast<EventTapBlock*>(self);
        if (type == kCGEventTapDisabledByTimeout) {
            CGEventTapEnable(block->tap_, true);
            return event;
        }
        if (CGEventGetIntegerValueField(event, kCGEventSourceUserData) == kOwnEvent) return event;
        ++block->removed_;
        return nullptr;
    }

    CFMachPortRef tap_ = nullptr;
    CFRunLoopSourceRef source_ = nullptr;
    int removed_ = 0;
};

/** Replaces the desktop picture with a picture that has one color. */
class NoWallpaper : public SessionEffect {
public:
    NoWallpaper() : SessionEffect("wallpaper") {}

    void apply() override {
        saved_ = current();
        NSURL* plain = [NSURL fileURLWithPath:@"/System/Library/Desktop Pictures/Solid Colors/Black.png"];
        if (![NSFileManager.defaultManager fileExistsAtPath:plain.path]) throw NotAvailable("There is no picture with one color.");
        if ([saved_ isEqual:plain]) throw NotAvailable("The desktop picture is already black.");
        set(plain);
        plain_ = plain;
    }
    void restore() override {
        if (saved_) set(saved_);
    }
    std::string evidence() override { return [current() isEqual:plain_] ? "macOS reports a black desktop picture" : ""; }

private:
    static NSURL* current() { return [NSWorkspace.sharedWorkspace desktopImageURLForScreen:NSScreen.mainScreen]; }

    /**
     * Change the desktop picture.
     * @param picture  The file.
     */
    static void set(NSURL* picture) {
        NSError* error = nil;
        if (![NSWorkspace.sharedWorkspace setDesktopImageURL:picture forScreen:NSScreen.mainScreen options:@{} error:&error]) {
            throw std::runtime_error(error.localizedDescription.UTF8String);
        }
    }

    NSURL* saved_ = nil;
    NSURL* plain_ = nil;
};

}  // namespace

/** A window that is above all other windows. */
class MacWindow : public TestWindow {
public:
    MacWindow() {
        // Cocoa measures the vertical position from the bottom.
        const CGFloat height = NSScreen.screens.firstObject.frame.size.height;
        const NSRect frame = NSMakeRect(area_.x, height - area_.y - area_.height, area_.width, area_.height);
        window_ = [[SolidTestPanel alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless
                                                      backing:NSBackingStoreBuffered defer:NO];
        SolidTestView* view = [SolidTestView new];
        view.owner = this;
        window_.releasedWhenClosed = NO;
        window_.contentView = view;
        window_.level = NSScreenSaverWindowLevel;
        window_.acceptsMouseMovedEvents = YES;
        [NSApp activateIgnoringOtherApps:YES];
        [window_ makeKeyAndOrderFront:nil];
        [window_ makeFirstResponder:view];
    }
    ~MacWindow() override { [window_ close]; }

    void draw(const std::uint32_t (&colors)[4]) override {
        std::copy(colors, colors + 4, colors_);
        window_.contentView.needsDisplay = YES;
        [window_ displayIfNeeded];
        [CATransaction flush];
    }

    void pump(milliseconds time) override {
        NSDate* end = [NSDate dateWithTimeIntervalSinceNow:static_cast<double>(time.count()) / 1000];
        while (NSEvent* event = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:end inMode:NSDefaultRunLoopMode dequeue:YES]) {
            [NSApp sendEvent:event];
        }
    }

    Rect area() const override { return area_; }

    /**
     * Get the color of an area.
     * @param index  The number of the area.
     */
    NSColor* color(int index) const {
        const std::uint32_t value = colors_[index];
        return [NSColor colorWithSRGBRed:(value >> 16 & 255) / 255.0 green:(value >> 8 & 255) / 255.0
                                    blue:(value & 255) / 255.0 alpha:1];
    }

    /**
     * Record the pointer position from an event.
     * @param event  The event.
     */
    void moved(NSEvent* event) {
        const NSPoint point = event.locationInWindow;
        received.pointer = {area_.x + static_cast<int>(point.x), area_.y + area_.height - static_cast<int>(point.y)};
    }

private:
    SolidTestPanel* window_ = nil;
    Rect area_{80, 80, 480, 320};
    std::uint32_t colors_[4] = {};
};

namespace {

/**
 * Write the icon of the approval question to a file, because the system reads the icon from a file.
 * @return The file, or nil when the program cannot write it. Then the question has the icon of the system.
 */
NSURL* questionIcon() {
    NSURL* const folder = [NSFileManager.defaultManager URLsForDirectory:NSCachesDirectory
                                                               inDomains:NSUserDomainMask].firstObject;
    NSURL* const own = [folder URLByAppendingPathComponent:@"SolidVNC" isDirectory:YES];
    if (!own || ![NSFileManager.defaultManager createDirectoryAtURL:own withIntermediateDirectories:YES attributes:nil
                                                              error:nil]) {
        return nil;
    }
    NSURL* const file = [own URLByAppendingPathComponent:@"question.png"];
    NSData* const bytes = [NSData dataWithBytes:icons::kQuestionBytes length:sizeof icons::kQuestionBytes];
    return [bytes writeToURL:file atomically:YES] ? file : nil;
}

/** Makes the parts for macOS. */
class MacPlatform : public Platform {
public:
    MacPlatform() {
        [NSApplication sharedApplication];
        NSApp.activationPolicy = NSApplicationActivationPolicyRegular;
        [NSApp finishLaunching];
    }

    std::vector<std::string> describe() override {
        const CGRect bounds = CGDisplayBounds(CGMainDisplayID());
        return {std::string("macOS ") + NSProcessInfo.processInfo.operatingSystemVersionString.UTF8String,
                "Screen: " + std::to_string(static_cast<int>(bounds.size.width)) + "x" + std::to_string(static_cast<int>(bounds.size.height)),
                std::string("Screen Recording: ") + (CGPreflightScreenCaptureAccess() ? "permitted" : "not permitted"),
                std::string("Accessibility: ") + (AXIsProcessTrusted() ? "permitted" : "not permitted"),
                std::string("Send input: ") + (CGPreflightPostEventAccess() ? "permitted" : "not permitted")};
    }

    void requestPermission() override {
        // Each call opens a window only if macOS did not ask before.
        if (!CGPreflightScreenCaptureAccess()) CGRequestScreenCaptureAccess();
        if (!CGPreflightPostEventAccess()) CGRequestPostEventAccess();
    }

    std::vector<std::unique_ptr<ScreenCapture>> captures() override {
        std::vector<std::unique_ptr<ScreenCapture>> result;
        result.push_back(std::make_unique<KitCapture>());
        result.push_back(std::make_unique<DisplayImageCapture>());
        return result;
    }

    std::vector<std::unique_ptr<InputSender>> senders() override {
        std::vector<std::unique_ptr<InputSender>> result;
        result.push_back(std::make_unique<EventPostInput>());
        return result;
    }

    std::vector<EffectEntry> effects() override {
        using Kind = EffectEntry::Kind;
        std::vector<EffectEntry> result;
        result.push_back({Kind::Blank, std::make_unique<GammaBlank>()});
        result.push_back({Kind::BlockInput, std::make_unique<EventTapBlock>()});
        result.push_back({Kind::Background, std::make_unique<NoWallpaper>()});
        return result;
    }

    std::unique_ptr<TestWindow> testWindow() override { return std::make_unique<MacWindow>(); }

    std::unique_ptr<Clipboard> clipboard() override { return std::make_unique<PasteboardClipboard>(); }

    std::unique_ptr<PointerWatch> pointerWatch() override { return std::make_unique<SystemPointer>(); }

    std::unique_ptr<SoundCapture> soundCapture() override {
        if (@available(macOS 13.0, *)) return std::make_unique<KitSound>();
        throw NotAvailable("The server needs macOS 13 to record the sound.");
    }

    bool ask(const std::string& title, const std::string& text, std::chrono::seconds timeout) override {
        // The system shows this window, thus any thread can use the function.
        CFOptionFlags answer = 0;
        NSURL* const icon = questionIcon();
        const SInt32 error = CFUserNotificationDisplayAlert(
            static_cast<CFTimeInterval>(timeout.count()), kCFUserNotificationNoteAlertLevel, (__bridge CFURLRef)icon, nullptr, nullptr,
            (__bridge CFStringRef)@(title.c_str()), (__bridge CFStringRef)@(text.c_str()), CFSTR("No"), CFSTR("Yes"),
            nullptr, &answer);
        if (error) throw NotAvailable("macOS cannot show the question.");
        return (answer & 3) == kCFUserNotificationAlternateResponse;
    }

    void notify(const std::string& title, const std::string& text) override {
        constexpr CFTimeInterval kSeconds = 5;
        CFUserNotificationDisplayNotice(kSeconds, kCFUserNotificationNoteAlertLevel, nullptr, nullptr, nullptr,
                                        (__bridge CFStringRef)@(title.c_str()), (__bridge CFStringRef)@(text.c_str()),
                                        CFSTR("OK"));
    }

    void processEvents() override {
        @autoreleasepool {
            while (NSEvent* event = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:nil inMode:NSDefaultRunLoopMode
                                                         dequeue:YES]) {
                [NSApp sendEvent:event];
            }
        }
    }

    bool screenLocked() override {
        const CFDictionaryRef session = CGSessionCopyCurrentDictionary();
        if (!session) return false;
        // Apple does not document this key, but its value did not change since Mac OS X 10.6.
        const void* locked = CFDictionaryGetValue(session, CFSTR("CGSSessionScreenIsLocked"));
        const bool result = locked && CFBooleanGetValue(static_cast<CFBooleanRef>(locked));
        CFRelease(session);
        return result;
    }

    void lock() override {
        // There is no public function to lock the screen.
        void* library = dlopen("/System/Library/PrivateFrameworks/login.framework/login", RTLD_LAZY);
        const auto lockScreen = library ? reinterpret_cast<int (*)()>(dlsym(library, "SACLockScreenImmediate")) : nullptr;
        if (!lockScreen) throw NotAvailable("This macOS has no function to lock the screen.");
        if (const int error = lockScreen()) throw std::runtime_error("SACLockScreenImmediate gives " + std::to_string(error));
    }

    void logOff() override {
        // The program loginwindow does the usual log-off steps after this event.
        NSAppleEventDescriptor* target =
            [NSAppleEventDescriptor descriptorWithBundleIdentifier:@"com.apple.loginwindow"];
        NSAppleEventDescriptor* event =
            [NSAppleEventDescriptor appleEventWithEventClass:kCoreEventClass
                                                     eventID:kAEReallyLogOut
                                            targetDescriptor:target
                                                    returnID:kAutoGenerateReturnID
                                               transactionID:kAnyTransactionID];
        NSError* error = nil;
        if (![event sendEventWithOptions:NSAppleEventSendNoReply timeout:5 error:&error]) {
            throw NotPermitted(error.localizedDescription.UTF8String);
        }
    }
};

}  // namespace

std::unique_ptr<Platform> makePlatform() { return std::make_unique<MacPlatform>(); }

}  // namespace solidvnc::server

using namespace solidvnc::server;

@implementation SolidTestView
- (BOOL)acceptsFirstResponder {
    return YES;
}
- (BOOL)acceptsFirstMouse:(NSEvent*)event {
    return YES;
}
- (void)drawRect:(NSRect)dirty {
    const NSSize size = self.bounds.size;
    for (int i = 0; i < 4; ++i) {
        [self.owner->color(i) setFill];
        // The first two areas are at the top.
        NSRectFill(NSMakeRect(i % 2 * size.width / 2, i < 2 ? size.height / 2 : 0, size.width / 2, size.height / 2));
    }
}
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    for (NSTrackingArea* area in self.trackingAreas) [self removeTrackingArea:area];
    [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:self.bounds
                                                       options:NSTrackingMouseMoved | NSTrackingActiveAlways owner:self userInfo:nil]];
}
- (void)mouseMoved:(NSEvent*)event {
    self.owner->moved(event);
}
- (void)mouseDown:(NSEvent*)event {
    self.owner->received.buttons |= kLeft;
}
- (void)otherMouseDown:(NSEvent*)event {
    self.owner->received.buttons |= kMiddle;
}
- (void)rightMouseDown:(NSEvent*)event {
    self.owner->received.buttons |= kRight;
}
- (void)scrollWheel:(NSEvent*)event {
    // The setting for natural scrolling can change the direction, but not for these events.
    if (event.scrollingDeltaY != 0) self.owner->received.buttons |= event.scrollingDeltaY > 0 ? kWheelUp : kWheelDown;
}
- (void)keyDown:(NSEvent*)event {
    self.owner->received.text += event.characters.UTF8String;
}
@end
