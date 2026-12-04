#include "NativeDeviceDX11.h"

#include <d3d11.h>
#include <dxgi.h>
#include <new>

namespace
{
template<class T> void Release(T*& value)
{
    if (value)
    {
        value->Release();
        value = nullptr;
    }
}
}

struct NativeDeviceDX11::Impl
{
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGIFactory1* factory = nullptr;
    IDXGIAdapter* adapter = nullptr;
    IDXGISwapChain* swap = nullptr;
    ID3D11RenderTargetView* color = nullptr;
    ID3D11Texture2D* depth_texture = nullptr;
    ID3D11DepthStencilView* depth = nullptr;
    Config config;
    Result result;
    std::uint32_t width = 0, height = 0;
    std::uint64_t device_generation = 0, target_generation = 0;
    bool suspended_by_config = false;
    bool fullscreen = false;
    std::uint64_t fullscreen_generation = 0;

    void PublishFullscreen(bool actual)
    {
        if (fullscreen != actual)
        {
            fullscreen = actual;
            ++fullscreen_generation;
        }
    }

    HRESULT QueryFullscreen(BOOL& actual, IDXGIOutput** output = nullptr)
    {
        actual = FALSE;
        if (output) *output = nullptr;
        if (!swap) return DXGI_ERROR_INVALID_CALL;
        const HRESULT hr = swap->GetFullscreenState(&actual, output);
        if (SUCCEEDED(hr)) PublishFullscreen(actual != FALSE);
        return hr;
    }

    Result Set(Status status, HRESULT hr)
    {
        result.status = status;
        result.hr = hr;
        result.removed_reason = status == Status::Fatal && device
            ? device->GetDeviceRemovedReason() : S_OK;
        return result;
    }

    Result Fail(HRESULT hr) { return Set(Status::Fatal, hr); }

    void ReleaseTargets()
    {
        if (context)
            context->ClearState();
        Release(depth);
        Release(depth_texture);
        Release(color);
        width = height = 0;
    }

    HRESULT ReleaseSwap()
    {
        ReleaseTargets();
        HRESULT hr = S_OK;
        if (swap)
            hr = swap->SetFullscreenState(FALSE, nullptr);
        Release(swap);
        PublishFullscreen(false);
        return hr;
    }

    void Destroy()
    {
        const HRESULT hr = ReleaseSwap();
        const Result release_result = FAILED(hr) ? Fail(hr) : Result();
        if (context)
            context->Flush();
        Release(context);
        Release(device);
        Release(adapter);
        Release(factory);
        suspended_by_config = false;
        config = Config();
        result = release_result;
    }

    HRESULT CreateTargets()
    {
        ID3D11Texture2D* buffer = nullptr;
        HRESULT hr = swap->GetBuffer(0, __uuidof(ID3D11Texture2D),
            reinterpret_cast<void**>(&buffer));
        if (FAILED(hr))
            return hr;
        D3D11_TEXTURE2D_DESC desc = {};
        buffer->GetDesc(&desc);
        hr = device->CreateRenderTargetView(buffer, nullptr, &color);
        Release(buffer);
        if (FAILED(hr))
            return hr;

        D3D11_TEXTURE2D_DESC depth_desc = {};
        depth_desc.Width = desc.Width;
        depth_desc.Height = desc.Height;
        depth_desc.MipLevels = 1;
        depth_desc.ArraySize = 1;
        depth_desc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        depth_desc.SampleDesc.Count = 1;
        depth_desc.Usage = D3D11_USAGE_DEFAULT;
        depth_desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        hr = device->CreateTexture2D(&depth_desc, nullptr, &depth_texture);
        if (SUCCEEDED(hr))
            hr = device->CreateDepthStencilView(depth_texture, nullptr, &depth);
        if (FAILED(hr))
        {
            ReleaseTargets();
            return hr;
        }
        width = desc.Width;
        height = desc.Height;
        ++target_generation;
        return S_OK;
    }

    HRESULT CreateSwap(const Config& input)
    {
        DXGI_SWAP_CHAIN_DESC desc = {};
        desc.BufferDesc.Width = input.width;
        desc.BufferDesc.Height = input.height;
        desc.BufferDesc.RefreshRate.Numerator = input.refresh_numerator;
        desc.BufferDesc.RefreshRate.Denominator = input.refresh_denominator;
        desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 1;
        desc.OutputWindow = input.window;
        desc.Windowed = input.windowed ? TRUE : FALSE;
        // SoC uses COPY in a window and DISCARD in exclusive fullscreen.
        desc.SwapEffect = input.windowed ? DXGI_SWAP_EFFECT_SEQUENTIAL : DXGI_SWAP_EFFECT_DISCARD;
        desc.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
        const HRESULT create_hr = factory->CreateSwapChain(device, &desc, &swap);
        HRESULT hr = create_hr;
        if (FAILED(hr))
            return hr;
        // The engine owns window style, activation and mode-change requests.
        hr = factory->MakeWindowAssociation(input.window,
            DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);
        if (FAILED(hr))
            return hr;
        hr = CreateTargets();
        return FAILED(hr) ? hr : create_hr;
    }

    bool WindowMinimized() const
    {
        RECT rect = {};
        return IsIconic(config.window) || !GetClientRect(config.window, &rect)
            || rect.right <= rect.left || rect.bottom <= rect.top;
    }

    Result SynchronizeFullscreen(bool retry, HRESULT previous = S_OK)
    {
        BOOL actual = FALSE;
        HRESULT hr = QueryFullscreen(actual);
        if (FAILED(hr)) return Fail(hr);
        const BOOL desired = config.windowed ? FALSE : TRUE;
        if (actual != desired && retry && IsWindowVisible(config.window)
            && !IsIconic(config.window) && GetForegroundWindow() == config.window)
        {
            hr = swap->SetFullscreenState(desired, nullptr);
            if (FAILED(hr))
            {
                const HRESULT removed = device->GetDeviceRemovedReason();
                if (FAILED(removed)) return Fail(hr);
                // Focus/output ownership can be unavailable while resources remain valid.
                // Preserve the actual HRESULT and retry only when this HWND is foreground.
                return Set(Status::Occluded, hr);
            }
            hr = QueryFullscreen(actual);
            if (FAILED(hr)) return Fail(hr);
        }
        if (actual != desired)
            return Set(Status::Occluded, previous == S_OK ? DXGI_STATUS_OCCLUDED : previous);
        if (previous == DXGI_STATUS_OCCLUDED)
            return Set(Status::Occluded, previous);
        return Set(Status::Ready, previous);
    }
};

NativeDeviceDX11::NativeDeviceDX11() : impl_(new (std::nothrow) Impl) {}
NativeDeviceDX11::~NativeDeviceDX11() { Destroy(); delete impl_; }

NativeDeviceDX11::Result NativeDeviceDX11::Create(const Config& config)
{
    if (!impl_)
    {
        Result result;
        result.hr = E_OUTOFMEMORY;
        return result;
    }
    Impl& p = *impl_;
    if (p.device || p.swap)
        return p.Fail(DXGI_ERROR_INVALID_CALL);
    if (!config.window || !IsWindow(config.window) || !config.refresh_denominator)
        return p.Fail(E_INVALIDARG);
    if (!config.width || !config.height)
        return p.Set(Status::Minimized, S_OK);

    IDXGIAdapter1* selected = nullptr;
    HRESULT hr = S_OK;
    if (config.driver == Driver::Hardware)
    {
        hr = CreateDXGIFactory1(__uuidof(IDXGIFactory1),
            reinterpret_cast<void**>(&p.factory));
        if (SUCCEEDED(hr))
            hr = p.factory->EnumAdapters1(0, &selected);
    }
    const D3D_FEATURE_LEVEL required = D3D_FEATURE_LEVEL_11_0;
    D3D_FEATURE_LEVEL actual = D3D_FEATURE_LEVEL_9_1;
    const D3D_DRIVER_TYPE driver = config.driver == Driver::Hardware ? D3D_DRIVER_TYPE_UNKNOWN
        : config.driver == Driver::Warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_REFERENCE;
    if (SUCCEEDED(hr))
        hr = D3D11CreateDevice(selected, driver, nullptr,
            config.debug_layer ? D3D11_CREATE_DEVICE_DEBUG : 0,
            &required, 1, D3D11_SDK_VERSION, &p.device, &actual, &p.context);
    Release(selected);
    if (SUCCEEDED(hr) && actual != required)
        hr = DXGI_ERROR_UNSUPPORTED;
    if (SUCCEEDED(hr))
    {
        IDXGIDevice* dxgi_device = nullptr;
        hr = p.device->QueryInterface(__uuidof(IDXGIDevice),
            reinterpret_cast<void**>(&dxgi_device));
        if (SUCCEEDED(hr))
            hr = dxgi_device->GetAdapter(&p.adapter);
        Release(dxgi_device);
        if (SUCCEEDED(hr) && !p.factory)
            hr = p.adapter->GetParent(__uuidof(IDXGIFactory1),
                reinterpret_cast<void**>(&p.factory));
    }
    if (SUCCEEDED(hr))
        hr = p.CreateSwap(config);
    if (FAILED(hr))
    {
        const Result failure = p.Fail(hr);
        p.Destroy();
        p.result = failure;
        return failure;
    }
    p.config = config;
    ++p.device_generation;
    p.suspended_by_config = false;
    return p.SynchronizeFullscreen(false, hr);
}

NativeDeviceDX11::Result NativeDeviceDX11::Reset(const Config& config)
{
    if (!impl_)
        return LastResult();
    Impl& p = *impl_;
    if (!p.device || !p.context)
        return p.Fail(DXGI_ERROR_INVALID_CALL);
    const HRESULT removed = p.device->GetDeviceRemovedReason();
    if (FAILED(removed))
        return p.Fail(removed);
    if (!config.window || !IsWindow(config.window) || !config.refresh_denominator
        || config.driver != p.config.driver || config.debug_layer != p.config.debug_layer)
        return p.Fail(E_INVALIDARG);
    if (!config.width || !config.height)
    {
        p.suspended_by_config = true;
        return p.Set(Status::Minimized, S_OK);
    }

    HRESULT hr = S_OK;
    if (!p.swap || config.windowed != p.config.windowed || config.window != p.config.window)
    {
        // SwapEffect is immutable. Changing COPY-like versus DISCARD recreates only the chain.
        hr = p.ReleaseSwap();
        if (SUCCEEDED(hr))
            hr = p.CreateSwap(config);
    }
    else
    {
        p.ReleaseTargets();
        if (!config.windowed)
        {
            DXGI_MODE_DESC mode = {};
            mode.Width = config.width;
            mode.Height = config.height;
            mode.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            mode.RefreshRate.Numerator = config.refresh_numerator;
            mode.RefreshRate.Denominator = config.refresh_denominator;
            hr = p.swap->ResizeTarget(&mode);
        }
        if (SUCCEEDED(hr))
            hr = p.swap->ResizeBuffers(1, config.width, config.height,
                DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH);
        if (SUCCEEDED(hr))
            hr = p.CreateTargets();
    }
    if (FAILED(hr))
        return p.Fail(hr);
    p.config = config;
    p.suspended_by_config = false;
    return p.SynchronizeFullscreen(false, hr);
}

NativeDeviceDX11::Result NativeDeviceDX11::Poll()
{
    if (!impl_)
        return LastResult();
    Impl& p = *impl_;
    if (p.result.status == Status::Fatal)
        return p.result;
    if (!p.swap || !p.color || !p.depth)
        return p.Fail(DXGI_ERROR_INVALID_CALL);
    if (p.suspended_by_config || p.WindowMinimized())
        return p.Set(Status::Minimized, S_OK);
    const bool was_occluded = p.result.status == Status::Occluded;
    const Result mode = p.SynchronizeFullscreen(true);
    if (mode.status != Status::Ready)
        return mode;
    if (was_occluded)
    {
        const HRESULT hr = p.swap->Present(0, DXGI_PRESENT_TEST);
        if (hr == DXGI_STATUS_OCCLUDED)
            return p.Set(Status::Occluded, hr);
        if (FAILED(hr))
            return p.Fail(hr);
        return p.Set(Status::Ready, hr);
    }
    return p.Set(Status::Ready, S_OK);
}

NativeDeviceDX11::Result NativeDeviceDX11::BeginFrame()
{
    const Result result = Poll();
    if (result.status != Status::Ready)
        return result;
    Impl& p = *impl_;
    p.context->OMSetRenderTargets(1, &p.color, p.depth);
    D3D11_VIEWPORT viewport = {};
    viewport.Width = static_cast<float>(p.width);
    viewport.Height = static_cast<float>(p.height);
    viewport.MaxDepth = 1.0f;
    p.context->RSSetViewports(1, &viewport);
    return result;
}

NativeDeviceDX11::Result NativeDeviceDX11::Clear(unsigned flags, const float color[4],
    float depth, unsigned char stencil)
{
    if (!impl_)
        return LastResult();
    Impl& p = *impl_;
    if (p.result.status != Status::Ready)
        return p.result;
    if ((flags & ~(ClearColor | ClearDepth | ClearStencil)) || ((flags & ClearColor) && !color))
        return p.Fail(E_INVALIDARG);
    if (flags & ClearColor)
        p.context->ClearRenderTargetView(p.color, color);
    unsigned depth_flags = 0;
    if (flags & ClearDepth) depth_flags |= D3D11_CLEAR_DEPTH;
    if (flags & ClearStencil) depth_flags |= D3D11_CLEAR_STENCIL;
    if (depth_flags)
        p.context->ClearDepthStencilView(p.depth, depth_flags, depth, stencil);
    return p.result;
}

NativeDeviceDX11::Result NativeDeviceDX11::Present()
{
    if (!impl_)
        return LastResult();
    Impl& p = *impl_;
    if (p.result.status != Status::Ready)
        return p.result;
    const HRESULT hr = p.swap->Present(p.config.vsync ? 1 : 0, 0);
    if (hr == DXGI_STATUS_OCCLUDED)
        return p.Set(Status::Occluded, hr);
    if (FAILED(hr))
        return p.Fail(hr);
    return p.Set(Status::Ready, hr);
}

void NativeDeviceDX11::Destroy() { if (impl_) impl_->Destroy(); }

NativeDeviceDX11::View NativeDeviceDX11::BorrowedView() const
{
    View view;
    if (impl_)
    {
        view.device = impl_->device;
        view.context = impl_->context;
        view.color = impl_->color;
        view.depth = impl_->depth;
        view.width = impl_->width;
        view.height = impl_->height;
        view.device_generation = impl_->device_generation;
        view.target_generation = impl_->target_generation;
        view.fullscreen = impl_->fullscreen;
        view.fullscreen_generation = impl_->fullscreen_generation;
    }
    return view;
}

NativeDeviceDX11::Result NativeDeviceDX11::LastResult() const
{
    if (impl_)
        return impl_->result;
    Result result;
    result.hr = E_OUTOFMEMORY;
    return result;
}

HRESULT NativeDeviceDX11::GetFullscreenState(bool& fullscreen) const
{
    fullscreen = false;
    if (!impl_) return E_OUTOFMEMORY;
    BOOL actual = FALSE;
    const HRESULT hr = impl_->QueryFullscreen(actual);
    fullscreen = actual != FALSE;
    return hr;
}

HRESULT NativeDeviceDX11::GetFullscreenOutput(IDXGIOutput** output) const
{
    if (!output) return E_POINTER;
    *output = nullptr;
    if (!impl_) return E_OUTOFMEMORY;
    BOOL actual = FALSE;
    const HRESULT hr = impl_->QueryFullscreen(actual, output);
    if (FAILED(hr)) return hr;
    if (!actual || !*output)
    {
        Release(*output);
        return DXGI_ERROR_NOT_CURRENTLY_AVAILABLE;
    }
    return hr;
}
