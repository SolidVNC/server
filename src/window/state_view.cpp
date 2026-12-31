// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "window/state_view.h"

#include <array>

#include "viewer/vector_shape.h"

namespace solidvnc::server {
namespace {

// The shape is the logo of the brand repository, and the colors are from its file tokens/colors.json.
constexpr double kMarkSide = 96;
constexpr const char* kMonitor =
    "M10 5H86A8 8 0 0 1 94 13V67A8 8 0 0 1 86 75H10A8 8 0 0 1 2 67V13A8 8 0 0 1 10 5Z"
    "M24 81H72V91H24Z";
constexpr const char* kLetter = "M18 15L37 15L46 36.95L36.5 60.12ZM59 15L78 15L57.5 65L38.5 65Z";
constexpr std::array<Pixel, 3> kColors{0x2459E0, 0xD9142B, 0xE3A000};
constexpr Pixel kWhite = 0xFFFFFF;

/**
 * Change a color of Windows to a pixel.
 * @param color  The color.
 */
Pixel pixelOf(COLORREF color) {
    return static_cast<Pixel>(GetRValue(color)) << 16 | static_cast<Pixel>(GetGValue(color)) << 8 | GetBValue(color);
}

}  // namespace

BEGIN_MESSAGE_MAP(StateView, CStatic)
    ON_WM_PAINT()
END_MESSAGE_MAP()

void StateView::show(Condition condition, const CString& text) {
    condition_ = condition;
    SetWindowText(text);
    Invalidate();
}

void StateView::OnPaint() {
    CPaintDC dc(this);
    CRect area;
    GetClientRect(area);
    const gui::Palette colors = gui::palette();
    dc.FillSolidRect(area, colors.band);

    const int side = area.Height();
    Framebuffer picture;
    picture.resize({side, side});
    picture.fill({0, 0, side, side}, pixelOf(colors.band));
    const viewer::ShapePlacement place{side / kMarkSide, {}};
    viewer::VectorShape(kMonitor).fill(picture, place, kColors[static_cast<std::size_t>(condition_)]);
    viewer::VectorShape(kLetter).fill(picture, place, kWhite);
    gui::drawPicture(dc, {area.right - side, area.top}, picture);

    CString text;
    GetWindowText(text);
    area.right -= side * 4 / 3;
    CFont* const old = dc.SelectObject(GetFont());
    dc.SetTextColor(colors.bandText);
    dc.SetBkMode(TRANSPARENT);
    dc.DrawText(text, area, DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX | DT_END_ELLIPSIS);
    dc.SelectObject(old);
}

}  // namespace solidvnc::server
