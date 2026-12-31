// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Shows the icon in the menu bar of a Mac.
#import <AppKit/AppKit.h>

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
    const bool wantsMenu = event.type == NSEventTypeRightMouseUp || (event.modifierFlags & NSEventModifierFlagControl);
    self.handler(wantsMenu ? Event::Menu : Event::Open);
}
@end

namespace solidvnc::server {
namespace {

constexpr CGFloat kPoints = 18;  ///< The usual height of an icon in the menu bar.

/** The icon. Only the main thread can use it. */
class MenuBarItem : public StatusItem {
public:
    /** @param handler  Receives the events. */
    explicit MenuBarItem(Handler handler) : target_([SolidStatusTarget new]) {
        target_.handler = std::move(handler);
        item_ = [NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];
        item_.button.target = target_;
        item_.button.action = @selector(click:);
        [item_.button sendActionOn:NSEventMaskLeftMouseUp | NSEventMaskRightMouseUp];
    }
    ~MenuBarItem() override { [NSStatusBar.systemStatusBar removeStatusItem:item_]; }

    bool show(std::vector<StatusPicture> pictures, const std::string& tip) override {
        NSImage* const image = [[NSImage alloc] initWithSize:NSMakeSize(kPoints, kPoints)];
        for (const StatusPicture& picture : pictures) [image addRepresentation:copyPicture(picture)];
        item_.button.image = image;
        item_.button.toolTip = @(tip.c_str());
        item_.button.accessibilityLabel = @(tip.c_str());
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
                                                                             bitmapFormat:NSBitmapFormatAlphaNonpremultiplied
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
};

}  // namespace

std::unique_ptr<StatusItem> StatusItem::make(Handler handler) { return std::make_unique<MenuBarItem>(std::move(handler)); }

}  // namespace solidvnc::server
