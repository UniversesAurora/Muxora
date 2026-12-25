// SPDX-License-Identifier: MIT
#include <windows.h>
#include <d3d11_4.h>
#include <d3dcompiler.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.UI.h>

#include "../screen_capture.hpp"

#include <QLoggingCategory>
#include <QQuickWindow>
#include <QRect>
#include <QThreadPool>
#include <algorithm>
#include <mutex>
#include <optional>
#include <rhi/qrhi.h>
#include <utility>
#include <vector>

using namespace winrt::Windows::Graphics;
using namespace winrt::Windows::Graphics::Capture;
using winrt::Windows::Graphics::DirectX::DirectXPixelFormat;
using winrt::Windows::UI::WindowId;

namespace glass_ui {
namespace {

Q_STATIC_LOGGING_CATEGORY(log, "glassui.capture", QtWarningMsg)

QRect screenRect(HMONITOR monitor)
{
    MONITORINFO info{.cbSize = sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info)) // it may have just been unplugged
        return {};
    const RECT& rect = info.rcMonitor;
    return {rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top};
}

D3D11_BOX box(const QRect& rect)
{
    return {UINT(rect.x()), UINT(rect.y()), 0, UINT(rect.x() + rect.width()), UINT(rect.y() + rect.height()), 1};
}

// Tells whether two textures differ in a part. The system also reports parts
// that were only drawn again, among them every frame of the window that is
// left out, and answering those with a new frame would never end.
class Comparison {
public:
    explicit Comparison(ID3D11Device* device);
    void record(ID3D11DeviceContext* context, ID3D11Texture2D* before, ID3D11Texture2D* now, const QRect& part);
    // Waits for the graphics card, but only the thread that calls it.
    bool differed(ID3D11DeviceContext* context);

private:
    winrt::com_ptr<ID3D11Device> device_;
    winrt::com_ptr<ID3D11VertexShader> corner_;
    winrt::com_ptr<ID3D11PixelShader> difference_;
    winrt::com_ptr<ID3D11RenderTargetView> target_; // pixels only count on one
    QSize targetSize_;
    winrt::com_ptr<ID3D11Predicate> anyLeft_;
    winrt::com_ptr<ID3D11Fence> fence_;
    winrt::handle done_{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    UINT64 count_ = 0;
};

Comparison::Comparison(ID3D11Device* device)
{
    device_.copy_from(device);
    static constexpr char source[] = R"(
        float4 corner(uint index : SV_VertexID) : SV_Position
        {
            return float4(index == 1 ? 3 : -1, index == 2 ? -3 : 1, 0, 1);
        }
        Texture2D before : register(t0);
        Texture2D now : register(t1);
        float difference(float4 place : SV_Position) : SV_Target
        {
            if (all(before.Load(int3(place.xy, 0)).rgb == now.Load(int3(place.xy, 0)).rgb))
                discard;
            return 1;
        })";
    const auto compile = [](const char* entry, const char* target) {
        winrt::com_ptr<ID3DBlob> code;
        winrt::check_hresult(D3DCompile(source, sizeof(source) - 1, nullptr, nullptr, nullptr, entry, target, 0, 0,
                                        code.put(), nullptr));
        return code;
    };
    static const auto vertex = compile("corner", "vs_5_0");
    static const auto pixel = compile("difference", "ps_5_0");
    winrt::check_hresult(device->CreateVertexShader(vertex->GetBufferPointer(), vertex->GetBufferSize(), nullptr, corner_.put()));
    winrt::check_hresult(device->CreatePixelShader(pixel->GetBufferPointer(), pixel->GetBufferSize(), nullptr, difference_.put()));
    const D3D11_QUERY_DESC query{D3D11_QUERY_OCCLUSION_PREDICATE, 0};
    winrt::check_hresult(device->CreatePredicate(&query, anyLeft_.put()));
    winrt::check_hresult(device_.as<ID3D11Device5>()->CreateFence(0, D3D11_FENCE_FLAG_NONE, IID_PPV_ARGS(fence_.put())));
}

void Comparison::record(ID3D11DeviceContext* context, ID3D11Texture2D* before, ID3D11Texture2D* now, const QRect& part)
{
    winrt::com_ptr<ID3D11ShaderResourceView> views[2];
    winrt::check_hresult(device_->CreateShaderResourceView(before, nullptr, views[0].put()));
    winrt::check_hresult(device_->CreateShaderResourceView(now, nullptr, views[1].put()));
    ID3D11ShaderResourceView* const both[]{views[0].get(), views[1].get()};
    D3D11_TEXTURE2D_DESC screen{};
    now->GetDesc(&screen);
    if (targetSize_ != QSize(int(screen.Width), int(screen.Height))) {
        targetSize_ = {int(screen.Width), int(screen.Height)};
        const CD3D11_TEXTURE2D_DESC plain(DXGI_FORMAT_R8_UNORM, screen.Width, screen.Height, 1, 1, D3D11_BIND_RENDER_TARGET);
        winrt::com_ptr<ID3D11Texture2D> texture;
        winrt::check_hresult(device_->CreateTexture2D(&plain, nullptr, texture.put()));
        target_ = nullptr;
        winrt::check_hresult(device_->CreateRenderTargetView(texture.get(), nullptr, target_.put()));
    }
    ID3D11RenderTargetView* const target = target_.get();
    const D3D11_VIEWPORT viewport{float(part.x()), float(part.y()), float(part.width()), float(part.height()), 0, 1};
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(corner_.get(), nullptr, 0);
    context->PSSetShader(difference_.get(), nullptr, 0);
    context->PSSetShaderResources(0, 2, both);
    context->OMSetRenderTargets(1, &target, nullptr);
    context->RSSetViewports(1, &viewport);
    context->Begin(anyLeft_.get());
    context->Draw(3, 0);
    context->End(anyLeft_.get());
    context->ClearState();
}

bool Comparison::differed(ID3D11DeviceContext* context)
{
    winrt::check_hresult(fence_->SetEventOnCompletion(++count_, done_.get()));
    winrt::com_ptr<ID3D11DeviceContext4> signaller;
    winrt::check_hresult(context->QueryInterface(IID_PPV_ARGS(signaller.put())));
    winrt::check_hresult(signaller->Signal(fence_.get(), count_));
    context->Flush();
    WaitForSingleObject(done_.get(), 1000);
    BOOL left = FALSE;
    // When in doubt it is a difference.
    return context->GetData(anyLeft_.get(), &left, sizeof(left), 0) != S_OK || left;
}

// Belongs to the capture and to the thread that brings its frames.
struct Picture {
    std::mutex mutex;
    winrt::com_ptr<ID3D11Device> device;
    winrt::com_ptr<ID3D11DeviceContext> context; // the one Qt draws with
    winrt::com_ptr<ID3D11DeviceContext> recorder;
    std::unique_ptr<Comparison> comparison;
    winrt::com_ptr<ID3D11Texture2D> texture; // of the whole screen
    QRect copied;                            // the part last asked for, from the corner of the screen
    QRect cleared;                           // the last one that stuck out
    std::vector<quint32> empty;              // what is there
    uint64_t iteration = UINT64_MAX;         // frames before it still show windows to leave out
    bool blank = false;                      // then the first one does not, as the window has drawn nothing yet
    std::function<void(bool there)> changed; // null when stopped

    // Returns the size the pool needs for the next frames if it is another.
    std::optional<SizeInt32> take(const Direct3D11CaptureFramePool& pool);

private:
    bool store(const Direct3D11CaptureFrame& frame);

    std::vector<QRect> parts_; // of the last frame
    bool missed_ = false;      // what has changed in one that was not taken
};

// Returns whether the comparison has to tell if there is something new.
bool Picture::store(const Direct3D11CaptureFrame& frame)
{
    winrt::com_ptr<ID3D11Texture2D> source;
    winrt::check_hresult(frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>()
                             ->GetInterface(IID_PPV_ARGS(source.put())));
    D3D11_TEXTURE2D_DESC now{};
    source->GetDesc(&now);
    D3D11_TEXTURE2D_DESC before{};
    if (texture)
        texture->GetDesc(&before);
    if (now.Width != before.Width || now.Height != before.Height) {
        now.Usage = D3D11_USAGE_DEFAULT;
        now.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        now.CPUAccessFlags = 0;
        now.MiscFlags = 0;
        texture = nullptr;
        winrt::check_hresult(device->CreateTexture2D(&now, nullptr, texture.put()));
        context->CopyResource(texture.get(), source.get());
        changed(true);
        return false;
    }
    const QRect whole(0, 0, int(now.Width), int(now.Height));
    QRect visible;
    parts_.clear();
    if (std::exchange(missed_, false)) {
        parts_.push_back(whole);
    } else {
        for (const RectInt32& region : frame.as<IDirect3D11CaptureFrame2>().DirtyRegions())
            parts_.push_back(whole & QRect(region.X, region.Y, region.Width, region.Height));
    }
    for (const QRect& part : parts_)
        visible |= part & copied;
    if (!visible.isEmpty())
        comparison->record(recorder.get(), texture.get(), source.get(), visible);
    if (parts_.empty())
        return false;
    for (const QRect& part : parts_) {
        const D3D11_BOX area = box(part);
        if (!part.isEmpty())
            recorder->CopySubresourceRegion(texture.get(), 0, area.left, area.top, 0, source.get(), 0, &area);
    }
    // As one command that leaves everything as Qt had set it.
    winrt::com_ptr<ID3D11CommandList> commands;
    winrt::check_hresult(recorder->FinishCommandList(FALSE, commands.put()));
    context->ExecuteCommandList(commands.get(), TRUE);
    return !visible.isEmpty();
}

std::optional<SizeInt32> Picture::take(const Direct3D11CaptureFramePool& pool)
{
    const auto frame = pool.TryGetNextFrame();
    if (!frame)
        return {};
    const SizeInt32 size = frame.ContentSize();
    const auto surface = frame.Surface().Description();
    if (size.Width != surface.Width || size.Height != surface.Height) // the resolution was changed
        return size;
    {
        std::lock_guard lock(mutex);
        if (!changed)
            return {};
        const bool first = blank && !texture;
        if (!first && frame.as<IDirect3D11CaptureFrame3>().ConfigurationIteration() < iteration) {
            missed_ = true;
            return {};
        }
        if (!store(frame))
            return {};
    }
    // Without the lock, or the next frame of the window would wait as well.
    const bool differed = comparison->differed(context.get());
    std::lock_guard lock(mutex);
    if (differed && changed)
        changed(true);
    return {};
}

} // namespace

class ScreenCapture::Private {
public:
    // Takes its place above those that are open already.
    void enter();
    // All of these take long enough to be seen when a menu opens, so they are
    // left to other threads. Once ended it does not begin any more.
    void tellThoseBelow();
    void begin();
    void end();

    HWND window = nullptr;
    HMONITOR monitor = nullptr;
    std::shared_ptr<Picture> picture = std::make_shared<Picture>();

private:
    // With allMutex: leaves out this window and those above.
    void updateList();

    std::mutex mutex_;
    bool ended_ = false;
    GraphicsCaptureSession session_{nullptr}; // guarded by allMutex
    Direct3D11CaptureFramePool pool_{nullptr};
    winrt::event_token arrived_;

    // A window opened later lies above. If the lower one saw it, both would
    // draw anew because of each other without end. In the order in which they
    // were opened, whenever their sessions are there.
    static inline std::mutex allMutex;
    static inline std::vector<Private*> all;
};

void ScreenCapture::Private::updateList()
{
    if (!session_) // it does this itself once it begins
        return;
    std::vector<WindowId> windows;
    for (auto capture = std::ranges::find(all, this); capture != all.end(); ++capture)
        windows.push_back({reinterpret_cast<uint64_t>((*capture)->window)});
    try {
        const auto iteration = session_.as<IDisplayGraphicsCaptureSession>().SetWindowExclusionList(
            winrt::single_threaded_vector(std::move(windows)).GetView());
        std::lock_guard lock(picture->mutex);
        picture->iteration = iteration;
    } catch (const winrt::hresult_error& error) { // that one's affair
        qCWarning(log) << "cannot leave a window out:" << QString::fromStdWString(error.message().c_str());
    }
}

void ScreenCapture::Private::tellThoseBelow()
{
    std::lock_guard lock(allMutex);
    for (auto capture = all.begin(); capture != std::ranges::find(all, this); ++capture)
        (*capture)->updateList();
}

void ScreenCapture::Private::enter()
{
    std::lock_guard lock(allMutex);
    all.push_back(this);
}

void ScreenCapture::Private::begin()
{
    std::lock_guard lock(mutex_);
    if (ended_)
        return;
    winrt::check_hresult(picture->device->CreateDeferredContext(0, picture->recorder.put()));
    picture->comparison = std::make_unique<Comparison>(picture->device.get());

    winrt::com_ptr<::IInspectable> inspectable;
    winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(picture->device.as<IDXGIDevice>().get(), inspectable.put()));
    const auto device = inspectable.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();
    GraphicsCaptureItem item{nullptr};
    winrt::check_hresult(winrt::get_activation_factory<GraphicsCaptureItem, IGraphicsCaptureItemInterop>()->CreateForMonitor(
        monitor, winrt::guid_of<GraphicsCaptureItem>(), winrt::put_abi(item)));
    const auto resize = [device](const Direct3D11CaptureFramePool& pool, SizeInt32 size) {
        pool.Recreate(device, DirectXPixelFormat::B8G8R8A8UIntNormalized, 1, size);
    };
    // More buffers would only make the picture lag further behind.
    const auto pool = Direct3D11CaptureFramePool::CreateFreeThreaded(
        device, DirectXPixelFormat::B8G8R8A8UIntNormalized, 1, item.Size());
    const auto session = pool.CreateCaptureSession(item);
    pool_ = pool;
    session.IsCursorCaptureEnabled(false);
    session.IsBorderRequired(false);
    // As often as the screen is refreshed.
    session.MinUpdateInterval(std::chrono::milliseconds(1));
    arrived_ = pool.FrameArrived([picture = picture, resize](const Direct3D11CaptureFramePool& pool, const auto&) {
        try {
            if (const auto size = picture->take(pool))
                resize(pool, *size);
        } catch (const winrt::hresult_error& error) {
            qCWarning(log) << "cannot take a picture of the screen:" << QString::fromStdWString(error.message().c_str());
        }
    });
    // Leaving windows out takes the system longer than all the rest.
    if (picture->blank)
        session.StartCapture();
    {
        std::lock_guard allLock(allMutex);
        session_ = session;
        updateList();
    }
    if (!picture->blank)
        session.StartCapture();
}

void ScreenCapture::Private::end()
{
    std::lock_guard lock(mutex_);
    if (std::exchange(ended_, true))
        return;
    GraphicsCaptureSession session{nullptr};
    {
        std::lock_guard allLock(allMutex);
        session = std::exchange(session_, nullptr);
        const auto below = std::vector(all.begin(), std::ranges::find(all, this));
        std::erase(all, this);
        for (Private* capture : below)
            capture->updateList();
    }
    if (pool_) {
        pool_.FrameArrived(arrived_);
        if (session)
            session.Close();
        pool_.Close();
    }
    std::lock_guard pictureLock(picture->mutex);
    picture->texture = nullptr;
}

ScreenCapture::ScreenCapture(std::shared_ptr<Private> d)
    : d_(std::move(d))
{
}

ScreenCapture::~ScreenCapture()
{
    stop();
}

void ScreenCapture::stop()
{
    {
        std::lock_guard lock(d_->picture->mutex);
        if (!std::exchange(d_->picture->changed, nullptr))
            return;
    }
    QThreadPool::globalInstance()->start([d = d_] {
        try {
            d->end();
        } catch (const winrt::hresult_error& error) {
            qCWarning(log) << "cannot stop following the screen:" << QString::fromStdWString(error.message().c_str());
        }
    });
}

bool ScreenCapture::supported()
{
    static const bool supported = [] {
        // The render thread uses these interfaces without an apartment of its own.
        CO_MTA_USAGE_COOKIE cookie; // kept for as long as the program runs
        if (FAILED(CoIncrementMTAUsage(&cookie)))
            return false;
        try {
            return winrt::Windows::Foundation::Metadata::ApiInformation::IsApiContractPresent(
                       L"Windows.Foundation.UniversalApiContract", 19)
                && GraphicsCaptureSession::IsSupported();
        } catch (const winrt::hresult_error&) {
            return false;
        }
    }();
    return supported;
}

std::shared_ptr<ScreenCapture> ScreenCapture::start(QQuickWindow* window, bool blank, std::function<void(bool there)> changed)
{
    if (!supported() || window->rhi()->backend() != QRhi::D3D11)
        return nullptr;
    auto d = std::make_shared<Private>();
    d->window = reinterpret_cast<HWND>(window->winId());
    d->monitor = MonitorFromWindow(d->window, MONITOR_DEFAULTTONEAREST);
    const auto* handles = static_cast<const QRhiD3D11NativeHandles*>(window->rhi()->nativeHandles());
    d->picture->device.copy_from(static_cast<ID3D11Device*>(handles->dev));
    d->picture->context.copy_from(static_cast<ID3D11DeviceContext*>(handles->context));
    // The frames are copied on the thread they arrive on.
    d->picture->context.as<ID3D11Multithread>()->SetMultithreadProtected(TRUE);
    d->picture->blank = blank;
    d->picture->changed = std::move(changed);
    d->enter();
    // At the same time, so that they know before there is anything to see.
    QThreadPool::globalInstance()->start([d] { d->tellThoseBelow(); });
    QThreadPool::globalInstance()->start([d] {
        try {
            d->begin();
        } catch (const winrt::hresult_error& error) {
            qCWarning(log) << "cannot follow the screen:" << QString::fromStdWString(error.message().c_str());
            std::lock_guard lock(d->picture->mutex);
            if (d->picture->changed)
                d->picture->changed(false);
        }
    });
    return std::shared_ptr<ScreenCapture>(new ScreenCapture(std::move(d)));
}

bool ScreenCapture::followsWindow() const
{
    return MonitorFromWindow(d_->window, MONITOR_DEFAULTTONEAREST) == d_->monitor;
}

bool ScreenCapture::copy(QRhiTexture* target, const QPoint& origin)
{
    POINT corner{origin.x(), origin.y()};
    ClientToScreen(d_->window, &corner);
    const QRect area(QPoint(corner.x, corner.y) - screenRect(d_->monitor).topLeft(), target->pixelSize());

    Picture& picture = *d_->picture;
    std::lock_guard lock(picture.mutex);
    picture.copied = area;
    if (!picture.texture)
        return false;
    D3D11_TEXTURE2D_DESC screen{};
    picture.texture->GetDesc(&screen);
    // Nothing is behind what sticks out of the screen.
    const QRect part = area & QRect(0, 0, int(screen.Width), int(screen.Height));
    auto* texture = reinterpret_cast<ID3D11Texture2D*>(target->nativeTexture().object);
    if (part == area) {
        picture.cleared = {};
    } else if (area != std::exchange(picture.cleared, area)) {
        picture.empty.resize(size_t(area.width()) * size_t(area.height()));
        picture.context->UpdateSubresource(texture, 0, nullptr, picture.empty.data(), UINT(area.width()) * 4, 0);
    }
    if (part.isEmpty())
        return true;
    const D3D11_BOX source = box(part);
    picture.context->CopySubresourceRegion(texture, 0, UINT(part.x() - area.x()), UINT(part.y() - area.y()), 0,
                                           picture.texture.get(), 0, &source);
    return true;
}

} // namespace glass_ui
