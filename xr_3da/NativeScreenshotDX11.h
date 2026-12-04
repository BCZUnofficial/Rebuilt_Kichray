#pragma once
#include <windows.h>
#include <cstdint>
#include <vector>

class NativeDeviceDX11;

// Owns private copies only; never retains a swapchain backbuffer across Reset.
// Capture copies current color before Present; Commit is called ONLY for S_OK.
// Fullscreen normal shots use the committed image. Other requests can wait for Present.
class NativeScreenshotDX11
{
    struct Impl;
    Impl* implementation;
    NativeScreenshotDX11(const NativeScreenshotDX11&);
    NativeScreenshotDX11& operator=(const NativeScreenshotDX11&);
public:
    NativeScreenshotDX11();
    ~NativeScreenshotDX11();
    HRESULT Initialize(NativeDeviceDX11& device);
    void ResetBegin();
    HRESULT ResetEnd();
    void Destroy();
    HRESULT CapturePresentedFrame();
    void CommitPresentedFrame();
    void ReportCaptureFailure(HRESULT error);
    void CancelRequests();
    bool GameSavePending() const;
private:
    HRESULT ReadPresentedPixels(std::vector<unsigned char>& pixels);
    HRESULT WriteNormal(const std::vector<unsigned char>& pixels);
public:
    // Mode is IRender_interface::ScreenshotMode without exposing D3D9 Render.h.
    // SM_NORMAL(0): existing JPG/TGA; SM_FOR_GAMESAVE(2): DDS to full name path.
    HRESULT Screenshot(std::uint32_t mode, const char* name = 0);
};
