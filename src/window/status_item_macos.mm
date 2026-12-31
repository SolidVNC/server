// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Shows the icon in the menu bar of a Mac.
//
// The headers of the clang-retro compiler do not have all names of current
// macOS versions. For events, Core Graphics has the same numbers as AppKit.
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>

#include <utility>

#include "window/status_item.h"

/** Receives the clicks on the icon. */
@interface SolidStatusTarget : NSObject
@property(nonatomic) solidvnc::server::StatusItem::Handler handler;
- (void)click:(id)sender;
@end

@implementation SolidStatusTarget
- (void)click:(id)sender {
    using Event = solidvnc::server::StatusItem::Event;
    NSEvent* const event = NSApp.currentEvent;
    const bool wantsMenu = static_cast<CGEventType>(event.type) == kCGEventRightMouseUp ||
                           (static_cast<CGEventFlags>(event.modifierFlags) & kCGEventFlagMaskControl);
    self.handler(wantsMenu ? Event::Menu : Event::Open);
}
@end

namespace solidvnc::server {
namespace {

/** A number of AppKit. Its type is different in old and new headers. */
struct AppKitNumber {
    unsigned long long value;

    template <typename Type>
    operator Type() const { return static_cast<Type>(value); }
};

constexpr AppKitNumber kClicks{CGEventMaskBit(kCGEventLeftMouseUp) | CGEventMaskBit(kCGEventRightMouseUp)};
constexpr AppKitNumber kNotPremultiplied{2};  ///< The color of a pixel does not include its alpha value.
constexpr CGFloat kPoints = 18;  ///< The usual height of an icon in the menu bar.

/** The icon. Only the main thread can use it. */
class MenuBarItem : public StatusItem {
public:
    /** @param handler  Receives the events. */
    explicit MenuBarItem(Handler handler) : target_([SolidStatusTarget new]) {
        target_.handler = std::move(handler);
        item_ = [NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];
        button_ = [item_ valueForKey:@"button"];
        button_.target = target_;
        button_.action = @selector(click:);
        [button_ sendActionOn:kClicks];
    }
    ~MenuBarItem() override { [NSStatusBar.systemStatusBar removeStatusItem:item_]; }

    bool show(std::vector<StatusPicture> pictures, const std::string& tip) override {
        NSImage* const image = [[NSImage alloc] initWithSize:NSMakeSize(kPoints, kPoints)];
        for (const StatusPicture& picture : pictures) [image addRepresentation:copyPicture(picture)];
        button_.image = image;
        button_.toolTip = @(tip.c_str());
        [button_ setValue:@(tip.c_str()) forKey:@"accessibilityLabel"];
        return true;
    }

private:
    /**
     * Copy a picture for macOS.
     * @param picture  The picture.
     */
    static NSBitmapImageRep* copyPicture(const StatusPicture& picture) {
        NSBitmapImageRep* const copy = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr
                                                                               pixelsWide:picture.side
                                                                               pixelsHigh:picture.side
                                                                            bitsPerSample:8
                                                                          samplesPerPixel:4
                                                                                 hasAlpha:YES
                                                                                 isPlanar:NO
                                                                           colorSpaceName:NSDeviceRGBColorSpace
                                                                             bitmapFormat:kNotPremultiplied
                                                                              bytesPerRow:picture.side * 4
                                                                             bitsPerPixel:32];
        unsigned char* byte = copy.bitmapData;
        for (const std::uint32_t pixel : picture.pixels) {
            for (const int shift : {16, 8, 0, 24}) *byte++ = static_cast<unsigned char>(pixel >> shift);
        }
        copy.size = NSMakeSize(kPoints, kPoints);
        return copy;
    }

    SolidStatusTarget* target_;
    NSStatusItem* item_;
    NSButton* button_;
};

}  // namespace

std::unique_ptr<StatusItem> StatusItem::make(Handler handler) { return std::make_unique<MenuBarItem>(std::move(handler)); }

}  // namespace solidvnc::server
