// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Reads the screen with DXGI desktop duplication, a part of DirectX 11.
#include "windows.h"
// The headers of DirectX must come after windows.h.
#include <d3d11.h>
#include <dxgi1_2.h>

#include <cstdio>
#include <utility>

#include "solidvnc/server/joined_capture.h"

namespace solidvnc::server {
namespace {

// The headers of some compilers have no library for these identifiers.
constexpr GUID kDxgiDevice = {0x54ec77fa, 0x1377, 0x44e6, {0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c}};
constexpr GUID kDxgiOutput1 = {0x00cddea8, 0x939b, 0x4b83, {0xa3, 0x40, 0xa6, 0x85, 0x22, 0x66, 0x66, 0xcc}};
constexpr GUID kTexture2D = {0x6f15aaf2, 0xd208, 0x4e89, {0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c}};

/** Releases a COM object at the end of its life. */
template <typename Type>
class ComPointer {
public:
    ComPointer() = default;
    ~ComPointer() { reset(); }
    ComPointer(const ComPointer&) = delete;
    ComPointer& operator=(const ComPointer&) = delete;

    /** Release the object, and get the position for a new one. */
    Type** put() {
        reset();
        return &object_;
    }
    void** putVoid() { return reinterpret_cast<void**>(put()); }

    void reset() {
        if (object_) std::exchange(object_, nullptr)->Release();
    }
    Type* get() const { return object_; }
    Type* operator->() const { return object_; }
    explicit operator bool() const { return object_ != nullptr; }

private:
    Type* object_ = nullptr;
};

/**
 * Change a DirectX error to an exception.
 * @param result  The result of a DirectX function.
 * @param action  The function.
 */
void check(HRESULT result, const char* action) {
    if (SUCCEEDED(result)) return;
    char text[120];
    std::snprintf(text, sizeof text, "%s gives the error 0x%08lX.", action, static_cast<unsigned long>(result));
    if (result == E_ACCESSDENIED) throw NotPermitted(text);
    if (result == DXGI_ERROR_UNSUPPORTED || result == E_NOTIMPL || result == E_NOINTERFACE) throw NotAvailable(text);
    throw std::runtime_error(text);
}

/** The DirectX device that all monitors of one graphics adapter use. */
struct GraphicsDevice {
    ComPointer<ID3D11Device> device;
    ComPointer<ID3D11DeviceContext> context;
};

/** Reads one monitor. */
class OutputDuplication : public MonitorSource {
public:
    /**
     * Start to read.
     * @param graphics  The device of the graphics adapter.
     * @param output    The monitor.
     */
    OutputDuplication(std::shared_ptr<GraphicsDevice> graphics, IDXGIOutput& output) : graphics_(std::move(graphics)) {
        ComPointer<IDXGIOutput1> output1;
        check(output.QueryInterface(kDxgiOutput1, output1.putVoid()), "IDXGIOutput1");
        check(output1->DuplicateOutput(graphics_->device.get(), duplication_.put()), "DuplicateOutput");
        DXGI_OUTDUPL_DESC description{};
        duplication_->GetDesc(&description);
        // DirectX does not turn the picture, but GDI does.
        if (description.Rotation > DXGI_MODE_ROTATION_IDENTITY) throw NotAvailable("A monitor is turned.");
    }

    bool grab(Image& image, std::chrono::milliseconds timeout) override {
        DXGI_OUTDUPL_FRAME_INFO information{};
        ComPointer<IDXGIResource> resource;
        const HRESULT result = duplication_->AcquireNextFrame(static_cast<UINT>(timeout.count()), &information, resource.put());
        if (result == DXGI_ERROR_WAIT_TIMEOUT) return false;
        check(result, "AcquireNextFrame");
        // The time is zero when only the pointer moved.
        const bool changed = information.LastPresentTime.QuadPart != 0;
        if (changed) copy(resource.get(), image);
        duplication_->ReleaseFrame();
        return changed;
    }

private:
    /**
     * Copy a picture from the graphics memory.
     * @param resource  The picture.
     * @param image     Gets the copy.
     */
    void copy(IDXGIResource* resource, Image& image) {
        ComPointer<ID3D11Texture2D> source, target;
        check(resource->QueryInterface(kTexture2D, source.putVoid()), "ID3D11Texture2D");
        D3D11_TEXTURE2D_DESC description{};
        source->GetDesc(&description);
        description.Usage = D3D11_USAGE_STAGING;
        description.BindFlags = 0;
        description.MiscFlags = 0;
        description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check(graphics_->device->CreateTexture2D(&description, nullptr, target.put()), "CreateTexture2D");
        ID3D11DeviceContext& context = *graphics_->context.get();
        context.CopyResource(target.get(), source.get());
        D3D11_MAPPED_SUBRESOURCE memory{};
        check(context.Map(target.get(), 0, D3D11_MAP_READ, 0, &memory), "Map");
        image.copyFrom(memory.pData, static_cast<std::ptrdiff_t>(memory.RowPitch), static_cast<int>(description.Width),
                       static_cast<int>(description.Height));
        context.Unmap(target.get(), 0);
    }

    std::shared_ptr<GraphicsDevice> graphics_;
    ComPointer<IDXGIOutputDuplication> duplication_;
};

/** Reads all monitors of the usual graphics adapter. If a different adapter also has a monitor, use GDI. */
class DxgiCapture : public JoinedCapture {
public:
    DxgiCapture() : JoinedCapture("dxgi") {}

    void open() override {
        // Windows permits only one duplication of a monitor in each program.
        clear();
        const auto create = findFunction<std::remove_pointer_t<PFN_D3D11_CREATE_DEVICE>>("d3d11.dll", "D3D11CreateDevice");
        if (!create) throw NotAvailable("Windows does not have DirectX 11.");
        const auto graphics = std::make_shared<GraphicsDevice>();
        HRESULT result = E_FAIL;
        // WARP is the software driver. It operates without a graphics adapter.
        for (const D3D_DRIVER_TYPE type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
            result = create(nullptr, type, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, graphics->device.put(), nullptr,
                            graphics->context.put());
            if (SUCCEEDED(result)) break;
        }
        check(result, "D3D11CreateDevice");

        ComPointer<IDXGIDevice> device;
        ComPointer<IDXGIAdapter> adapter;
        check(graphics->device->QueryInterface(kDxgiDevice, device.putVoid()), "IDXGIDevice");
        check(device->GetAdapter(adapter.put()), "GetAdapter");
        DXGI_ADAPTER_DESC description{};
        adapter->GetDesc(&description);
        char name[128] = "";
        WideCharToMultiByte(CP_ACP, 0, description.Description, -1, name, sizeof name, nullptr, nullptr);
        adapter_ = name;

        int count = 0;
        ComPointer<IDXGIOutput> output;
        for (UINT i = 0; SUCCEEDED(adapter->EnumOutputs(i, output.put())); ++i) {
            DXGI_OUTPUT_DESC monitor{};
            output->GetDesc(&monitor);
            if (!monitor.AttachedToDesktop) continue;
            const RECT& area = monitor.DesktopCoordinates;
            add(std::make_unique<OutputDuplication>(graphics, *output.get()),
                {area.left, area.top, area.right - area.left, area.bottom - area.top});
            ++count;
        }
        if (count == 0) throw NotAvailable("The adapter " + adapter_ + " has no monitor.");
        if (count != GetSystemMetrics(80 /* SM_CMONITORS */)) throw NotAvailable("Two graphics adapters have monitors.");
    }

    bool reportsChanges() const override { return true; }
    std::string detail() const override { return adapter_; }

private:
    std::string adapter_;
};

}  // namespace

std::unique_ptr<ScreenCapture> makeDxgiCapture() { return std::make_unique<DxgiCapture>(); }

}  // namespace solidvnc::server
