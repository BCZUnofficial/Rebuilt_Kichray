#include "NativeCPUAllocation.h"
#include "NativeSavePreviewDX11.h"
#include "NativeSourceBCCodec.h"
#include <d3d11.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cstring>

namespace
{
using Microsoft::WRL::ComPtr;
constexpr UINT PreviewSize = 128;
constexpr UINT PreviewPitch = PreviewSize * 4;
constexpr UINT HeaderBytes = 128;
constexpr UINT BlockBytes = 8;

struct Apartment
{
    HRESULT status = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
};

HRESULT ScalePreview(const std::vector<unsigned char>& bgra, UINT width, UINT height,
    std::vector<unsigned char>& pixels)
{
    Apartment com;
    if (FAILED(com.status) && com.status != RPC_E_CHANGED_MODE) return com.status;
    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(hr)) return hr;
    ComPtr<IWICBitmap> bitmap;
    // WIC accepts a mutable address for the source buffer. The scaler only reads it.
    hr = factory->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat32bppBGRA,
        width * 4, static_cast<UINT>(bgra.size()), const_cast<BYTE*>(bgra.data()), &bitmap);
    if (FAILED(hr)) return hr;
    ComPtr<IWICBitmapScaler> scaler;
    hr = factory->CreateBitmapScaler(&scaler);
    if (FAILED(hr)) return hr;
    hr = scaler->Initialize(bitmap.Get(), PreviewSize, PreviewSize, WICBitmapInterpolationModeFant);
    if (FAILED(hr)) return hr;
    WICPixelFormatGUID format = {};
    hr = scaler->GetPixelFormat(&format);
    if (FAILED(hr)) return hr;
    const UINT bytes = static_cast<UINT>(pixels.size());
    if (IsEqualGUID(format, GUID_WICPixelFormat32bppBGRA))
        return scaler->CopyPixels(nullptr, PreviewPitch, bytes, pixels.data());
    // Some WIC scalers return premultiplied BGRA. Pass straight colors to BC1.
    ComPtr<IWICFormatConverter> straight;
    hr = factory->CreateFormatConverter(&straight);
    if (FAILED(hr)) return hr;
    hr = straight->Initialize(scaler.Get(), GUID_WICPixelFormat32bppBGRA,
        WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) return hr;
    return straight->CopyPixels(nullptr, PreviewPitch, bytes, pixels.data());
}

void EncodePreview(const std::vector<unsigned char>& pixels, std::vector<unsigned char>& dds)
{
    // Keep the legacy DDS/DXT1 header consumed by the save menu.
    std::uint32_t header[32] = {};
    header[0] = 0x20534444;
    header[1] = 124;
    header[2] = 0x1007;
    header[3] = header[4] = PreviewSize;
    header[19] = 32;
    header[20] = 4;
    header[21] = 0x31545844;
    header[27] = 0x1000;
    static_assert(sizeof(header) == HeaderBytes, "DDS header size");
    dds.resize(HeaderBytes + (PreviewSize / 4) * (PreviewSize / 4) * BlockBytes);
    std::memcpy(dds.data(), header, HeaderBytes);
    unsigned char* dst = dds.data() + HeaderBytes;
    for (UINT y = 0; y < PreviewSize; y += 4) {
        for (UINT x = 0; x < PreviewSize; x += 4) {
            native_source_bc::Pixel block[16];
            for (UINT row = 0; row < 4; ++row) {
                for (UINT col = 0; col < 4; ++col) {
                    const unsigned char* p = &pixels[(y + row) * PreviewPitch + (x + col) * 4];
                    block[row * 4 + col] = {p[2] / 255.f, p[1] / 255.f, p[0] / 255.f, p[3] / 255.f};
                }
            }
            native_source_bc::Encode(1, block, false, dst);
            dst += BlockBytes;
        }
    }
}
}

HRESULT NativeSavePreviewDX11(ID3D11Device* device, ID3D11DeviceContext* context,
    const std::vector<unsigned char>& bgra, std::uint32_t width,
    std::uint32_t height, std::vector<unsigned char>& encoded)
{
    encoded.clear();
    if (!device || !context || !width || !height ||
        width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
        bgra.size() != std::uint64_t(width) * height * 4)
        return E_INVALIDARG;
    try {
        std::vector<unsigned char> pixels(PreviewPitch * PreviewSize);
        const HRESULT hr = ScalePreview(bgra, width, height, pixels);
        if (FAILED(hr)) return hr;
        std::vector<unsigned char> result;
        EncodePreview(pixels, result);
        encoded.swap(result);
        return S_OK;
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    } catch (...) {
        return E_FAIL;
    }
}
