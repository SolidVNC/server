// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Screen sharing on macOS 11 and later. The program finds each function that
// is not in all of these versions when it operates.
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <QuartzCore/QuartzCore.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include <dlfcn.h>

#include <algorithm>
#include <condition_variable>
#include <map>
#include <mutex>
#include <utility>

#include "solidvnc/server/platform.h"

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

/** Reads the screen with ScreenCaptureKit, from macOS 12.3. */
class KitCapture : public ScreenCapture {
public:
    KitCapture() : ScreenCapture("ScreenCaptureKit") {}
    ~KitCapture() override { close(); }

    void open() override {
        close();
        if (@available(macOS 12.3, *)) start();
        else throw NotAvailable("ScreenCaptureKit needs macOS 12.3.");
    }

    bool grab(Image& image, milliseconds timeout) override {
        if (@available(macOS 12.3, *)) return [static_cast<SolidStreamOutput*>(output_) take:image timeout:timeout];
        return false;
    }

    bool reportsChanges() const override { return true; }

private:
    /** Start the stream of the main monitor. */
    API_AVAILABLE(macos(12.3)) void start() {
        requireScreenRecording();
        __block SCShareableContent* content = nil;
        waitFor(^(void (^done)(NSError*)) {
            [SCShareableContent getShareableContentWithCompletionHandler:^(SCShareableContent* found, NSError* error) {
                content = found;
                done(error);
            }];
        });
        if (content.displays.count == 0) throw NotAvailable("There is no monitor.");
        SCDisplay* display = content.displays.firstObject;
        for (SCDisplay* candidate in content.displays) {
            if (candidate.displayID == CGMainDisplayID()) display = candidate;
        }
        SCContentFilter* filter = [[SCContentFilter alloc] initWithDisplay:display excludingWindows:@[]];
        SCStreamConfiguration* configuration = [SCStreamConfiguration new];
        // One pixel for each point keeps the positions the same as for the input.
        configuration.width = static_cast<std::size_t>(display.width);
        configuration.height = static_cast<std::size_t>(display.height);
        configuration.pixelFormat = kCVPixelFormatType_32BGRA;
        configuration.minimumFrameInterval = CMTimeMake(1, 60);
        configuration.showsCursor = NO;
        SolidStreamOutput* output = [SolidStreamOutput new];
        SCStream* stream = [[SCStream alloc] initWithFilter:filter configuration:configuration delegate:output];
        NSError* error = nil;
        [stream addStreamOutput:output type:SCStreamOutputTypeScreen
             sampleHandlerQueue:dispatch_queue_create("solidvnc.capture", DISPATCH_QUEUE_SERIAL) error:&error];
        waitFor(^(void (^done)(NSError*)) { [stream startCaptureWithCompletionHandler:done]; });
        output_ = output;
        stream_ = stream;
    }

    /**
     * Do work that ends in a different thread.
     * @param work  Starts the work. It must call its parameter at the end.
     */
    static void waitFor(void (^work)(void (^done)(NSError*))) {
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

    /** Stop the stream. */
    void close() {
        if (@available(macOS 12.3, *)) {
            if (stream_) waitFor(^(void (^done)(NSError*)) { [static_cast<SCStream*>(stream_) stopCaptureWithCompletionHandler:done]; });
        }
        stream_ = nil;
        output_ = nil;
    }

    id stream_ = nil;
    id output_ = nil;
};

/** Reads the screen with the function of old versions. The headers of macOS 15 do not have it. */
class DisplayImageCapture : public ScreenCapture {
public:
    DisplayImageCapture() : ScreenCapture("CGDisplayCreateImage") {}

    void open() override {
        create_ = reinterpret_cast<CGImageRef (*)(CGDirectDisplayID)>(dlsym(RTLD_DEFAULT, "CGDisplayCreateImage"));
        if (!create_) throw NotAvailable("This macOS does not have CGDisplayCreateImage.");
        requireScreenRecording();
    }

    bool grab(Image& image, milliseconds) override {
        CGImageRef picture = create_(CGMainDisplayID());
        if (!picture) throw NotPermitted("macOS gives no picture.");
        // Draw the picture with one pixel for each point.
        const CGRect bounds = CGDisplayBounds(CGMainDisplayID());
        image.resize(static_cast<int>(bounds.size.width), static_cast<int>(bounds.size.height));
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
    CGImageRef (*create_)(CGDirectDisplayID) = nullptr;
};

/** Sends input as events of the HID system. */
class EventPostInput : public InputSender {
public:
    EventPostInput() : InputSender("CGEventPost"), source_(CGEventSourceCreate(kCGEventSourceStateHIDSystemState)) {}
    ~EventPostInput() override {
        if (source_) CFRelease(source_);
    }

    void open() override {
        if (!CGPreflightPostEventAccess()) {
            CGRequestPostEventAccess();
            throw NotPermitted("macOS needs the permission Accessibility for this program.");
        }
    }

    void key(std::uint32_t keysym, bool down) override {
        constexpr CGKeyCode kShiftKey = 56;
        if (keysym == 0xFFE1) {
            shift_ = down;
            post(CGEventCreateKeyboardEvent(source_, kShiftKey, down));
            return;
        }
        // The text in the event has priority over the key code, thus the keyboard layout has no effect.
        CGEventRef event = CGEventCreateKeyboardEvent(source_, 0, down);
        const UniChar letter = static_cast<UniChar>(keysym);
        CGEventKeyboardSetUnicodeString(event, 1, &letter);
        post(event);
    }

    void move(Point position) override {
        position_ = CGPointMake(position.x, position.y);
        post(CGEventCreateMouseEvent(source_, kCGEventMouseMoved, position_, kCGMouseButtonLeft));
    }

    void button(Button button, bool down) override {
        if (button >= kWheelUp) {
            if (down) post(CGEventCreateScrollWheelEvent(source_, kCGScrollEventUnitLine, 1, button == kWheelUp ? 1 : -1));
            return;
        }
        const CGMouseButton number = button == kLeft ? kCGMouseButtonLeft : button == kMiddle ? kCGMouseButtonCenter : kCGMouseButtonRight;
        const CGEventType type = button == kLeft    ? (down ? kCGEventLeftMouseDown : kCGEventLeftMouseUp)
                                 : button == kRight ? (down ? kCGEventRightMouseDown : kCGEventRightMouseUp)
                                                    : (down ? kCGEventOtherMouseDown : kCGEventOtherMouseUp);
        post(CGEventCreateMouseEvent(source_, type, position_, number));
    }

private:
    /**
     * Send an event, and release it.
     * @param event  The event.
     */
    void post(CGEventRef event) {
        CGEventSetFlags(event, shift_ ? kCGEventFlagMaskShift : static_cast<CGEventFlags>(0));
        CGEventSetIntegerValueField(event, kCGEventSourceUserData, kOwnEvent);
        CGEventPost(kCGHIDEventTap, event);
        CFRelease(event);
    }

    CGEventSourceRef source_;
    CGPoint position_{};
    bool shift_ = false;
};

/** Makes the monitors black with the gamma tables. The captured picture does not change. */
class GammaBlank : public SessionEffect {
public:
    GammaBlank() : SessionEffect("gamma") {}
    void apply() override {
        if (CGSetDisplayTransferByFormula(CGMainDisplayID(), 0, 0, 1, 0, 0, 1, 0, 0, 1) != kCGErrorSuccess) {
            throw NotAvailable("The monitor has no gamma tables.");
        }
    }
    void restore() override { CGDisplayRestoreColorSyncSettings(); }
    std::string evidence() override {
        CGGammaValue red[256], green[256], blue[256];
        std::uint32_t count = 0;
        CGGetDisplayTransferByTable(CGMainDisplayID(), 256, red, green, blue, &count);
        if (count == 0) return "";
        const CGGammaValue largest = std::max({red[count - 1], green[count - 1], blue[count - 1]});
        return largest < 0.01F ? "the gamma table of the monitor is black" : "";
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

    void processEvents() override {
        @autoreleasepool {
            while (NSEvent* event = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:nil inMode:NSDefaultRunLoopMode
                                                         dequeue:YES]) {
                [NSApp sendEvent:event];
            }
        }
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
