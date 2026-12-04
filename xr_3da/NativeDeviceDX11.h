#ifndef XR_NATIVE_DEVICE_DX11_H
#define XR_NATIVE_DEVICE_DX11_H
#pragma once

#include <windows.h>
#include <cstdint>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;
struct ID3D11DepthStencilView;
struct IDXGIOutput;

// Private native-service boundary. No engine, legacy HW or D3D9 declarations.
class NativeDeviceDX11
{
public:
    enum class Driver { Hardware, Warp, Reference };
    enum class Status { Ready, Occluded, Minimized, Fatal };
    enum ClearFlags { ClearColor = 1, ClearDepth = 2, ClearStencil = 4 };

    struct Config
    {
        HWND window = nullptr;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t refresh_numerator = 0;
        std::uint32_t refresh_denominator = 1;
        bool windowed = true;
        bool vsync = false;
        bool debug_layer = false;
        Driver driver = Driver::Hardware;
    };

    struct Result
    {
        Status status = Status::Fatal;
        HRESULT hr = E_UNEXPECTED;
        HRESULT removed_reason = S_OK;
    };

    struct View
    {
        ID3D11Device* device = nullptr;
        ID3D11DeviceContext* context = nullptr;
        ID3D11RenderTargetView* color = nullptr;
        ID3D11DepthStencilView* depth = nullptr;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint64_t device_generation = 0;
        std::uint64_t target_generation = 0;
        bool fullscreen = false;
        std::uint64_t fullscreen_generation = 0;
    };

    NativeDeviceDX11();
    ~NativeDeviceDX11();
    NativeDeviceDX11(const NativeDeviceDX11&) = delete;
    NativeDeviceDX11& operator=(const NativeDeviceDX11&) = delete;

    Result Create(const Config& config);
    Result Reset(const Config& config);
    Result Poll();
    Result BeginFrame();
    Result Clear(unsigned flags, const float color[4], float depth, unsigned char stencil);
    Result Present();
    void Destroy();

    // Borrowed pointers: never retain backbuffer references across Reset/Destroy.
    // Reacquire this snapshot after each target/device generation change.
    View BorrowedView() const;
    Result LastResult() const;
    HRESULT GetFullscreenState(bool& fullscreen) const;
    // Returns an owned reference only to the actual exclusive swapchain output.
    // Windowed/unattained exclusive mode returns DXGI_ERROR_NOT_CURRENTLY_AVAILABLE.
    HRESULT GetFullscreenOutput(IDXGIOutput** output) const;

private:
    struct Impl;
    Impl* impl_;
};

#endif
