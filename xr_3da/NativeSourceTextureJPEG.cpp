#include "NativeCPUAllocation.h"
#include "NativeSourceTextureJPEG.h"
#include "NativeResourceDataDX11.h"
#include <wincodec.h>
#include <climits>
#include <limits>
#include <utility>

namespace
{
template<class T> struct Owner
{
    T* p = nullptr;
    ~Owner() { if (p) p->Release(); }
    T* operator->() const { return p; }
    Owner() = default;
    Owner(const Owner&) = delete;
    Owner& operator=(const Owner&) = delete;
};
struct Apartment
{
    HRESULT status;
    Apartment() : status(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
};
HRESULT Failure(HRESULT hr, const char* text, std::string& error) noexcept
{
    try { error = text; } catch (...) { error.clear(); }
    return hr;
}
}

HRESULT NativeDecodeSourceTextureJPEG(const void* encoded, std::size_t size,
    native_resource_data::Image& result, std::string& error)
{
    try
    {
        if (!encoded || !size || size > (std::numeric_limits<DWORD>::max)())
            return Failure(E_INVALIDARG, "invalid JPEG byte span", error);
        Apartment apartment;
        if (FAILED(apartment.status) && apartment.status != RPC_E_CHANGED_MODE)
            return Failure(apartment.status, "JPEG COM initialization failed", error);
        Owner<IWICImagingFactory> factory;
        HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&factory.p));
        if (FAILED(hr)) return Failure(hr, "JPEG WIC factory creation failed", error);
        Owner<IWICStream> stream;
        hr = factory->CreateStream(&stream.p);
        if (FAILED(hr)) return Failure(hr, "JPEG stream creation failed", error);
        hr = stream->InitializeFromMemory(static_cast<BYTE*>(const_cast<void*>(encoded)), DWORD(size));
        if (FAILED(hr)) return Failure(hr, "JPEG stream initialization failed", error);
        Owner<IWICBitmapDecoder> decoder;
        hr = factory->CreateDecoderFromStream(stream.p, nullptr, WICDecodeMetadataCacheOnLoad, &decoder.p);
        if (FAILED(hr)) return Failure(hr, "JPEG container decode failed", error);
        GUID container = {};
        hr = decoder->GetContainerFormat(&container);
        if (FAILED(hr)) return Failure(hr, "JPEG container query failed", error);
        if (container != GUID_ContainerFormatJpeg)
            return Failure(WINCODEC_ERR_UNKNOWNIMAGEFORMAT, "non-JPEG texture container", error);
        Owner<IWICBitmapFrameDecode> frame;
        hr = decoder->GetFrame(0, &frame.p);
        if (FAILED(hr)) return Failure(hr, "JPEG frame decode failed", error);
        UINT width = 0, height = 0;
        hr = frame->GetSize(&width, &height);
        if (FAILED(hr)) return Failure(hr, "JPEG dimensions query failed", error);
        const std::size_t maximum = (std::numeric_limits<std::size_t>::max)();
        if (!width || !height || width > (std::numeric_limits<UINT>::max)() / 4)
            return Failure(WINCODEC_ERR_VALUEOUTOFRANGE, "JPEG dimensions exceed WIC pitch", error);
        const UINT pitch = width * 4;
        if (height > maximum / pitch)
            return Failure(E_OUTOFMEMORY, "JPEG decoded size overflows address space", error);
        const std::size_t bytes = std::size_t(pitch) * height;
        Owner<IWICFormatConverter> converter;
        hr = factory->CreateFormatConverter(&converter.p);
        if (FAILED(hr)) return Failure(hr, "JPEG format converter creation failed", error);
        hr = converter->Initialize(frame.p, GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);
        if (FAILED(hr)) return Failure(hr, "JPEG RGBA conversion failed", error);

        native_resource_data::Image decoded;
        decoded.width = width; decoded.height = height;
        decoded.mips = 1; decoded.faces = 1; decoded.format = native_resource_data::RGBA8;
        decoded.levels.resize(1);
        native_resource_data::ImageLevel& level = decoded.levels[0];
        level.width = width; level.height = height; level.row_pitch = pitch;
        if (bytes > level.bytes.max_size())
            return Failure(E_OUTOFMEMORY, "JPEG decoded size exceeds container capacity", error);
        level.bytes.resize(bytes);
        if (bytes <= (std::numeric_limits<UINT>::max)())
            hr = converter->CopyPixels(nullptr, pitch, UINT(bytes), level.bytes.data());
        else
        {
            // WIC's buffer-size argument is UINT. Large x64 images use bounded
            // row spans instead of imposing a decoded-image size limit.
            if (width > INT_MAX || height > INT_MAX)
                return Failure(WINCODEC_ERR_VALUEOUTOFRANGE, "JPEG dimensions exceed WIC rectangle", error);
            const UINT rows_per_copy = (std::numeric_limits<UINT>::max)() / pitch;
            for (UINT y = 0; y < height; )
            {
                const UINT rows = (std::min)(height - y, rows_per_copy);
                WICRect rect = {0, INT(y), INT(width), INT(rows)};
                hr = converter->CopyPixels(&rect, pitch, pitch * rows,
                    level.bytes.data() + std::size_t(y) * pitch);
                if (FAILED(hr)) break;
                y += rows;
            }
        }
        if (FAILED(hr)) return Failure(hr, "JPEG pixel decode failed", error);
        result = std::move(decoded);
        error.clear();
        return S_OK;
    }
    catch (const std::bad_alloc&)
    { return Failure(E_OUTOFMEMORY, "JPEG allocation failed", error); }
    catch (...)
    { return Failure(E_FAIL, "JPEG decoder exception", error); }
}
