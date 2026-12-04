#include "stdafx.h"
#include "NativeScreenshotDX11.h"
#include "NativeSavePreviewDX11.h"
#include "NativeDeviceDX11.h"
#include "IGame_Level.h"
#include "xr_effgamma.h"
#include <d3d11.h>
#include <wincodec.h>
#include <objidl.h>
#include <vector>
#include <limits>

namespace
{
template<class T> void CaptureRelease(T*& p){if(p){p->Release();p=0;}}
template<class T> struct CaptureCom
{
    T* p;CaptureCom():p(0){}~CaptureCom(){CaptureRelease(p);}
    T* operator->()const{return p;}
private:CaptureCom(const CaptureCom&);CaptureCom& operator=(const CaptureCom&);
};

// Identical LUT channel selection/division to SoC screenshot processing. Row
// pitch is handled explicitly; screenshot alpha is source color_xrgb (255).
void CaptureGamma(const unsigned char* source,UINT rowPitch,UINT width,UINT height,
                  bool rgba,const GammaRamp& gamma,std::vector<unsigned char>& pixels)
{
    pixels.resize(size_t(width)*height*4);
    for(UINT y=0;y<height;++y)for(UINT x=0;x<width;++x){
        const unsigned char* in=source+size_t(y)*rowPitch+size_t(x)*4;
        unsigned char* out=pixels.data()+(size_t(y)*width+x)*4;
        out[0]=static_cast<unsigned char>(gamma.blue[in[rgba?2:0]]/256);
        out[1]=static_cast<unsigned char>(gamma.green[in[1]]/256);
        out[2]=static_cast<unsigned char>(gamma.red[in[rgba?0:2]]/256);
        out[3]=255;
    }
}

HRESULT CaptureJpeg(const std::vector<unsigned char>& bgra,UINT width,UINT height,
                    std::vector<unsigned char>& encoded)
{
    const HRESULT initialized=CoInitializeEx(0,COINIT_MULTITHREADED);
    if(FAILED(initialized)&&initialized!=RPC_E_CHANGED_MODE)return initialized;
    HRESULT hr=S_OK;
    {
        CaptureCom<IWICImagingFactory> factory;CaptureCom<IStream> stream;
        CaptureCom<IWICBitmapEncoder> encoder;CaptureCom<IWICBitmapFrameEncode> frame;
        CaptureCom<IPropertyBag2> properties;
        hr=CoCreateInstance(CLSID_WICImagingFactory,0,CLSCTX_INPROC_SERVER,
                           IID_IWICImagingFactory,reinterpret_cast<void**>(&factory.p));
        if(SUCCEEDED(hr))hr=CreateStreamOnHGlobal(0,TRUE,&stream.p);
        if(SUCCEEDED(hr))hr=factory->CreateEncoder(GUID_ContainerFormatJpeg,0,&encoder.p);
        if(SUCCEEDED(hr))hr=encoder->Initialize(stream.p,WICBitmapEncoderNoCache);
        if(SUCCEEDED(hr))hr=encoder->CreateNewFrame(&frame.p,&properties.p);
        if(SUCCEEDED(hr))hr=frame->Initialize(properties.p);
        if(SUCCEEDED(hr))hr=frame->SetSize(width,height);
        WICPixelFormatGUID format=GUID_WICPixelFormat24bppBGR;
        if(SUCCEEDED(hr))hr=frame->SetPixelFormat(&format);
        if(SUCCEEDED(hr)&&!IsEqualGUID(format,GUID_WICPixelFormat24bppBGR))hr=WINCODEC_ERR_UNSUPPORTEDPIXELFORMAT;
        std::vector<unsigned char> bgr;
        if(SUCCEEDED(hr)){
            bgr.resize(size_t(width)*height*3);
            for(size_t i=0;i<size_t(width)*height;++i){bgr[i*3]=bgra[i*4];bgr[i*3+1]=bgra[i*4+1];bgr[i*3+2]=bgra[i*4+2];}
            hr=frame->WritePixels(height,width*3,static_cast<UINT>(bgr.size()),bgr.data());
        }
        if(SUCCEEDED(hr))hr=frame->Commit();if(SUCCEEDED(hr))hr=encoder->Commit();
        STATSTG info={};if(SUCCEEDED(hr))hr=stream->Stat(&info,STATFLAG_NONAME);
        if(SUCCEEDED(hr)&&info.cbSize.HighPart)hr=E_OUTOFMEMORY;
        LARGE_INTEGER zero={};if(SUCCEEDED(hr))hr=stream->Seek(zero,STREAM_SEEK_SET,0);
        if(SUCCEEDED(hr)){
            encoded.resize(info.cbSize.LowPart);ULONG read=0;
            hr=stream->Read(encoded.data(),static_cast<ULONG>(encoded.size()),&read);
            if(SUCCEEDED(hr)&&read!=encoded.size())hr=E_FAIL;
        }
    }
    if(SUCCEEDED(initialized))CoUninitialize();return hr;
}

HRESULT CaptureTga(const std::vector<unsigned char>& bgra,UINT width,UINT height,
                   std::vector<unsigned char>& encoded)
{
    if(width>65535||height>65535)return E_INVALIDARG;
    encoded.assign(18,0);encoded[2]=2; // uncompressed true color, no color map
    encoded[12]=static_cast<unsigned char>(width);encoded[13]=static_cast<unsigned char>(width>>8);
    encoded[14]=static_cast<unsigned char>(height);encoded[15]=static_cast<unsigned char>(height>>8);
    encoded[16]=32;encoded[17]=0x28; // top-left origin, eight alpha bits
    encoded.insert(encoded.end(),bgra.begin(),bgra.end());return S_OK;
}

HRESULT CaptureWrite(LPCSTR name,const std::vector<unsigned char>& bytes)
{
    IWriter* file=FS.w_open("$screenshots$",name);if(!file)return E_FAIL;
    file->w(bytes.data(),static_cast<u32>(bytes.size()));FS.w_close(file);return S_OK;
}
}

struct NativeScreenshotDX11::Impl
{
    NativeDeviceDX11* device=0;
    ID3D11Texture2D* presented=0;
    ID3D11Texture2D* pending=0;
    ID3D11Texture2D* staging=0;
    UINT width=0,height=0;
    bool rgba=false;
    std::uint64_t device_generation=0,target_generation=0;
    bool has_presented=false,has_pending=false;
    bool normalRequested=false;
    bool fullscreenHistory=false;
    HRESULT lastCaptureError=S_OK;
    struct SaveRequest
    {
        string_path path;
        DWORD requestFrame;
    };
    SaveRequest saves[8];
    unsigned saveCount=0;
    unsigned ReadySaves() const
    {
        unsigned ready=0;
        while (ready<saveCount && saves[ready].requestFrame!=Device.dwFrame)
            ++ready;
        return ready;
    }
    void Clear()
    {
        CaptureRelease(staging);CaptureRelease(pending);CaptureRelease(presented);
        width=height=0;device_generation=target_generation=0;has_presented=has_pending=false;
        fullscreenHistory=false;
    }
};

NativeScreenshotDX11::NativeScreenshotDX11():implementation(new Impl){}
NativeScreenshotDX11::~NativeScreenshotDX11(){Destroy();delete implementation;}
HRESULT NativeScreenshotDX11::Initialize(NativeDeviceDX11& device)
{
    Destroy();implementation->device=&device;return ResetEnd();
}
void NativeScreenshotDX11::ResetBegin(){implementation->Clear();}
HRESULT NativeScreenshotDX11::ResetEnd()
{
    if(!implementation->device)return E_UNEXPECTED;
    const NativeDeviceDX11::View v=implementation->device->BorrowedView();
    return v.device&&v.context&&v.color&&v.width&&v.height?S_OK:E_UNEXPECTED;
}
void NativeScreenshotDX11::Destroy(){CancelRequests();implementation->device=0;}
HRESULT NativeScreenshotDX11::CapturePresentedFrame()
{
    Impl& s=*implementation;s.has_pending=false;if(!s.device)return E_UNEXPECTED;
    const NativeDeviceDX11::View v=s.device->BorrowedView();
    // Use the swap chain's actual mode. The console setting may only take
    // effect at a later video reset.
    if (!v.fullscreen && !s.normalRequested && !s.ReadySaves()) {
        if (s.presented || s.pending || s.staging) s.Clear();
        return S_FALSE;
    }
    if(!v.device||!v.context||!v.color)return E_UNEXPECTED;
    CaptureCom<ID3D11Resource> resource;v.color->GetResource(&resource.p);
    CaptureCom<ID3D11Texture2D> backbuffer;
    HRESULT hr=resource->QueryInterface(__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&backbuffer.p));if(FAILED(hr))return hr;
    D3D11_TEXTURE2D_DESC td={};backbuffer->GetDesc(&td);
    if((td.Format!=DXGI_FORMAT_B8G8R8A8_UNORM&&td.Format!=DXGI_FORMAT_R8G8B8A8_UNORM)||td.SampleDesc.Count!=1||td.ArraySize!=1||td.MipLevels!=1)return E_NOTIMPL;
    if(s.device_generation!=v.device_generation||s.target_generation!=v.target_generation||
       s.width!=td.Width||s.height!=td.Height||s.fullscreenHistory!=v.fullscreen){
        s.Clear();td.Usage=D3D11_USAGE_DEFAULT;td.BindFlags=0;td.CPUAccessFlags=0;td.MiscFlags=0;
        hr=v.device->CreateTexture2D(&td,0,&s.pending);
        if(SUCCEEDED(hr)&&v.fullscreen)hr=v.device->CreateTexture2D(&td,0,&s.presented);
        if(FAILED(hr)){s.Clear();return hr;}
        s.width=td.Width;s.height=td.Height;s.rgba=td.Format==DXGI_FORMAT_R8G8B8A8_UNORM;s.device_generation=v.device_generation;s.target_generation=v.target_generation;
        s.fullscreenHistory=v.fullscreen;
    }
    // Private GPU copy: no Map/GetData/Flush or retained backbuffer reference.
    v.context->CopyResource(s.pending,backbuffer.p);s.has_pending=true;s.lastCaptureError=S_OK;return S_OK;
}
void NativeScreenshotDX11::CommitPresentedFrame()
{
    Impl& s=*implementation;if(!s.has_pending)return;
    ID3D11Texture2D* old=s.presented;s.presented=s.pending;s.pending=old;
    s.has_presented=true;s.has_pending=false;
    const unsigned ready=s.ReadySaves();
    if (!ready && !s.normalRequested) return;
    std::vector<unsigned char> pixels;
    const HRESULT read=ReadPresentedPixels(pixels);
    if (s.normalRequested) {
        const HRESULT hr=FAILED(read)?read:WriteNormal(pixels);
        if (FAILED(hr)) Msg("! R4 screenshot was not saved: mode=0, HRESULT=0x%08x",u32(hr));
        s.normalRequested=false;
    }
    if (ready) {
        const NativeDeviceDX11::View v=s.device->BorrowedView();
        std::vector<unsigned char> preview;
        const HRESULT hr=FAILED(read)?read:NativeSavePreviewDX11(v.device,v.context,pixels,s.width,s.height,preview);
        for (unsigned i=0;i<ready;++i) {
            const char* path=s.saves[i].path;
            IWriter* file=SUCCEEDED(hr)?FS.w_open(path):nullptr;
            if (file) {
                file->w(preview.data(),static_cast<u32>(preview.size()));
                FS.w_close(file);
            } else {
                Msg("! R4 save preview was not saved: %s, HRESULT=0x%08x",path,u32(FAILED(hr)?hr:E_FAIL));
            }
        }
        for (unsigned i=ready;i<s.saveCount;++i)
            s.saves[i-ready]=s.saves[i];
        s.saveCount-=ready;
    }
    if (!s.fullscreenHistory) s.Clear();
}

bool NativeScreenshotDX11::GameSavePending() const { return implementation->saveCount!=0; }

void NativeScreenshotDX11::CancelRequests()
{
    Impl& s=*implementation;
    if (s.normalRequested || s.saveCount)
        ReportCaptureFailure(HRESULT_FROM_WIN32(ERROR_CANCELLED));
    s.Clear();
}

void NativeScreenshotDX11::ReportCaptureFailure(HRESULT error)
{
    Impl& s=*implementation;
    if (s.normalRequested || (!s.saveCount && s.lastCaptureError!=error))
        Msg("! R4 screenshot capture failed: HRESULT=0x%08x",u32(error));
    for (unsigned i=0;i<s.saveCount;++i)
        Msg("! R4 save preview was not saved: %s, HRESULT=0x%08x",s.saves[i].path,u32(error));
    s.saveCount=0;
    s.normalRequested=false;
    s.lastCaptureError=error;
    s.Clear();
}
HRESULT NativeScreenshotDX11::Screenshot(std::uint32_t mode,const char* name)
{
    if(!Device.b_is_Ready)return HRESULT_FROM_WIN32(ERROR_NOT_READY);
    if(mode!=0&&mode!=2){Msg("! R4 native screenshot mode %u is not implemented",unsigned(mode));return E_NOTIMPL;}
    Impl& s=*implementation;
    if (!s.device) return E_UNEXPECTED;
    if (mode==2) {
        if (!name || !*name || strlen(name)>=sizeof(string_path)) return E_INVALIDARG;
        for (unsigned i=0;i<s.saveCount;++i)
            if (!stricmp(name,s.saves[i].path)) return S_OK;
        if (s.saveCount==sizeof(s.saves)/sizeof(s.saves[0])) {
            Msg("! R4 save preview queue is full: %s",name);
            return HRESULT_FROM_WIN32(ERROR_BUSY);
        }
        Impl::SaveRequest& request=s.saves[s.saveCount++];
        strcpy_s(request.path,name);
        request.requestFrame=Device.dwFrame;
        return S_OK;
    }
    const NativeDeviceDX11::View v=s.device->BorrowedView();
    if (v.fullscreen && s.fullscreenHistory && s.has_presented &&
        s.device_generation==v.device_generation && s.target_generation==v.target_generation) {
        std::vector<unsigned char> pixels;
        const HRESULT hr=ReadPresentedPixels(pixels);
        return FAILED(hr)?hr:WriteNormal(pixels);
    }
    s.normalRequested=true;
    return S_OK;
}

HRESULT NativeScreenshotDX11::ReadPresentedPixels(std::vector<unsigned char>& pixels)
{
    Impl& s=*implementation;
    const NativeDeviceDX11::View v=s.device->BorrowedView();
    if(!s.has_presented||!v.context||s.device_generation!=v.device_generation||s.target_generation!=v.target_generation)return E_UNEXPECTED;
    if(size_t(s.width)*s.height>(std::numeric_limits<UINT>::max)()/4)return E_OUTOFMEMORY;
    HRESULT hr=S_OK;
    if(!s.staging){
        D3D11_TEXTURE2D_DESC td={};s.presented->GetDesc(&td);td.Usage=D3D11_USAGE_STAGING;td.BindFlags=0;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;td.MiscFlags=0;
        hr=v.device->CreateTexture2D(&td,0,&s.staging);if(FAILED(hr))return hr;
    }
    pixels.resize(size_t(s.width)*s.height*4);
    v.context->CopyResource(s.staging,s.presented);
    D3D11_MAPPED_SUBRESOURCE mapped={};hr=v.context->Map(s.staging,0,D3D11_MAP_READ,0,&mapped);if(FAILED(hr))return hr;
    GammaRamp gamma;Device.Gamma.GenLUT(gamma);
    CaptureGamma(static_cast<const unsigned char*>(mapped.pData),mapped.RowPitch,s.width,s.height,s.rgba,gamma,pixels);
    v.context->Unmap(s.staging,0);
    return S_OK;
}

HRESULT NativeScreenshotDX11::WriteNormal(const std::vector<unsigned char>& pixels)
{
    const Impl& s=*implementation;
    std::vector<unsigned char> encoded;HRESULT hr=CaptureJpeg(pixels,s.width,s.height,encoded);if(FAILED(hr))return hr;
    string64 stamp;string_path path;
    sprintf_s(path,sizeof(path),"ss_%s_%s_(%s).jpg",Core.UserName,timestamp(stamp),g_pGameLevel?g_pGameLevel->name().c_str():"mainmenu");
    hr=CaptureWrite(path,encoded);if(FAILED(hr))return hr;
    if(strstr(Core.Params,"-ss_tga")){
        hr=CaptureTga(pixels,s.width,s.height,encoded);if(FAILED(hr))return hr;
        sprintf_s(path,sizeof(path),"ssq_%s_%s_(%s).tga",Core.UserName,timestamp(stamp),g_pGameLevel?g_pGameLevel->name().c_str():"mainmenu");
        hr=CaptureWrite(path,encoded);
    }
    return hr;
}
