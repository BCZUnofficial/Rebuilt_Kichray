#include "NativeCPUAllocation.h"
#include "NativeTextureSourceNormalizeDX11.h"
#include "NativeTextureSourcePlan.h"
#include "NativeResourceDataDX11.h"
#include "NativeSourceBCCodec.h"
#include <d3d11.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <vector>
#if defined(_M_X64)
#include <xmmintrin.h>
#endif

namespace
{
using namespace native_resource_data;
using native_source_bc::Pixel;
template<class T> struct Owned
{
    T* p=nullptr;
    ~Owned(){if(p)p->Release();}
};
struct LoadInfo
{
    UINT width,height,depth,first_mip,mips;
    D3D11_USAGE usage;
    UINT bind,cpu,misc;
    DXGI_FORMAT format;
    UINT filter,mip_filter;
    void* source_info;
};
typedef HRESULT (WINAPI* LoadImage)(ID3D11Device*,const void*,SIZE_T,LoadInfo*,void*,ID3D11Resource**,HRESULT*);
struct Loader
{
    HMODULE module;
    LoadImage load;
    Loader():module(LoadLibraryW(L"d3dx11_43.dll")),
        load(module?reinterpret_cast<LoadImage>(GetProcAddress(module,"D3DX11CreateTextureFromMemory")):nullptr){}
    ~Loader(){if(module)FreeLibrary(module);}
};
unsigned Kind(ImageFormat f){return f==BC1?1:f==BC2?2:f==BC3?3:0;}
unsigned BlockBytes(unsigned kind){return kind==1?8:16;}
unsigned PixelBytes(ImageFormat f){return f==RGBA32F?16:f==RGBA8?4:2;}
ImageLevel Allocate(unsigned w,unsigned h,ImageFormat format,LoadMetrics* metrics)
{
    ImageLevel result;result.width=w;result.height=h;
    unsigned kind=Kind(format);
    result.row_pitch=kind?((w+3)/4)*BlockBytes(kind):w*PixelBytes(format);
    const std::uint64_t bytes=std::uint64_t(result.row_pitch)*(kind?(h+3)/4:h);
    if(bytes>SIZE_MAX)throw std::bad_alloc();
    result.bytes.resize(static_cast<size_t>(bytes));
    PayloadScope allocation(metrics,result.bytes.size());
    return result;
}
void Decode(const ImageLevel& level,ImageFormat format,std::vector<Pixel>& pixels,LoadMetrics* metrics)
{
    pixels.resize(size_t(level.width)*level.height);
    if(format==RGBA32F){
        Copied(metrics,std::uint64_t(level.width)*level.height*sizeof(Pixel));
        for(unsigned y=0;y<level.height;++y)
            std::memcpy(pixels.data()+size_t(y)*level.width,level.bytes.data()+size_t(y)*level.row_pitch,size_t(level.width)*sizeof(Pixel));
        return;
    }
    unsigned kind=Kind(format);
    if(kind){
        for(unsigned y=0;y<level.height;y+=4)for(unsigned x=0;x<level.width;x+=4){
            Pixel block[16];native_source_bc::Decode(kind,level.bytes.data()+(y/4)*level.row_pitch+(x/4)*BlockBytes(kind),block);
            for(unsigned j=0;j<4&&y+j<level.height;++j)for(unsigned i=0;i<4&&x+i<level.width;++i)
                pixels[size_t(y+j)*level.width+x+i]=block[j*4+i];
        }
        return;
    }
    for(unsigned y=0;y<level.height;++y)for(unsigned x=0;x<level.width;++x){
        const unsigned char* p=level.bytes.data()+y*level.row_pitch+x*PixelBytes(format);
        Pixel v;
        if(format==RGBA8) v={p[0]/255.f,p[1]/255.f,p[2]/255.f,p[3]/255.f};
        else {unsigned n=p[0]|unsigned(p[1])<<8;
            if(format==BGR565)v={float((n>>11)&31)/31,float((n>>5)&63)/63,float(n&31)/31,1};
            else if(format==BGRA5551)v={float((n>>10)&31)/31,float((n>>5)&31)/31,float(n&31)/31,float(n>>15)};
            else v={float((n>>8)&15)/15,float((n>>4)&15)/15,float(n&15)/15,float(n>>12)/15};
        }
        pixels[size_t(y)*level.width+x]=v;
    }
}
unsigned Quantize(float value,unsigned max)
{return unsigned((std::max)(0.f,(std::min)(1.f,value))*float(max)+.5f);}
struct BCBlockRows
{
    const unsigned char* pixels;
    size_t input_pitch;
    unsigned width, height, kind;
    bool dither;
    unsigned char* output;
    size_t output_pitch;

    void Encode(unsigned first, unsigned end) const
    {
        for (unsigned row = first; row < end; ++row) {
            unsigned char* dest = output + size_t(row) * output_pitch;
            for (unsigned x = 0; x < width; x += 4) {
                Pixel block[16];
                // Repeat a partial logical block, including authored 2x2 mip tails.
                for (unsigned j = 0; j < 4; ++j) {
                    const size_t offset = size_t((row * 4 + j) % height) * input_pitch;
                    const Pixel* source = reinterpret_cast<const Pixel*>(pixels + offset);
                    for (unsigned i = 0; i < 4; ++i)
                        block[j * 4 + i] = source[(x + i) % width];
                }
                native_source_bc::Encode(kind, block, dither, dest);
                dest += BlockBytes(kind);
            }
        }
    }
};

#if defined(_M_X64)
struct BCParallelRows
{
    const BCBlockRows& image;
    unsigned rows, lanes, owner_mxcsr;
    LONG last_worker_lane;

    void EncodeLane(unsigned lane) const
    {
        image.Encode(rows * lane / lanes, rows * (lane + 1) / lanes);
    }

    static void CALLBACK Run(PTP_CALLBACK_INSTANCE, void* context, PTP_WORK)
    {
        BCParallelRows& work = *static_cast<BCParallelRows*>(context);
        const unsigned lane = static_cast<unsigned>(InterlockedIncrement(&work.last_worker_lane));
        // The x64 codec uses SSE floating point. Its rounding, denormal and
        // exception modes must match the owner, even on a reused pool thread.
        const unsigned previous_mxcsr = _mm_getcsr();
        _mm_setcsr(work.owner_mxcsr);
        work.EncodeLane(lane);
        _mm_setcsr(previous_mxcsr);
    }
};

bool TryEncodeParallel(const BCBlockRows& image, unsigned rows, unsigned requested_lanes)
{
    const unsigned blocks_per_lane = 4096;
    const unsigned block_columns = (image.width + 3) / 4;
    const unsigned lanes = (std::min)((std::min)(requested_lanes, 8u),
        (std::min)(rows, rows * block_columns / blocks_per_lane));
    if (lanes < 2) return false;

    BCParallelRows slices = {image, rows, lanes, _mm_getcsr(), 0};
    PTP_WORK work = CreateThreadpoolWork(BCParallelRows::Run, &slices, nullptr);
    if (!work) return false;

    for (unsigned lane = 1; lane < lanes; ++lane)
        SubmitThreadpoolWork(work);
    slices.EncodeLane(0);
    WaitForThreadpoolWorkCallbacks(work, FALSE);
    CloseThreadpoolWork(work);
    return true;
}
#endif

void EncodeRows(const void* pixels,size_t pitch,unsigned w,unsigned h,ImageFormat format,bool dither,ImageLevel& out,LoadMetrics* metrics,unsigned encode_lanes=1)
{
    if(format==RGBA32F){
        Copied(metrics,std::uint64_t(w)*h*sizeof(Pixel));
        for(unsigned y=0;y<h;++y)
            std::memcpy(out.bytes.data()+size_t(y)*out.row_pitch,static_cast<const unsigned char*>(pixels)+size_t(y)*pitch,size_t(w)*sizeof(Pixel));
        return;
    }
    unsigned kind=Kind(format);
    if(kind){
        const BCBlockRows image = {static_cast<const unsigned char*>(pixels), pitch,
            w, h, kind, dither, out.bytes.data(), out.row_pitch};
        const unsigned rows = (h + 3) / 4;
#if defined(_M_X64)
        if (encode_lanes > 1 && TryEncodeParallel(image, rows, encode_lanes)) return;
#else
        (void)encode_lanes;
#endif
        image.Encode(0, rows);
        return;
    }
    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x){
        const Pixel& v=reinterpret_cast<const Pixel*>(static_cast<const unsigned char*>(pixels)+size_t(y)*pitch)[x];unsigned char* p=out.bytes.data()+y*out.row_pitch+x*PixelBytes(format);
        if(format==RGBA8){p[0]=static_cast<unsigned char>(Quantize(v.r,255));p[1]=static_cast<unsigned char>(Quantize(v.g,255));p[2]=static_cast<unsigned char>(Quantize(v.b,255));p[3]=static_cast<unsigned char>(Quantize(v.a,255));}
        else {unsigned n;
            if(format==BGR565)n=Quantize(v.r,31)<<11|Quantize(v.g,63)<<5|Quantize(v.b,31);
            else if(format==BGRA5551)n=Quantize(v.a,1)<<15|Quantize(v.r,31)<<10|Quantize(v.g,31)<<5|Quantize(v.b,31);
            else n=Quantize(v.a,15)<<12|Quantize(v.r,15)<<8|Quantize(v.g,15)<<4|Quantize(v.b,15);
            p[0]=static_cast<unsigned char>(n);p[1]=static_cast<unsigned char>(n>>8);
        }
    }
}
void Encode(const std::vector<Pixel>& pixels,unsigned w,unsigned h,ImageFormat format,bool dither,ImageLevel& out,LoadMetrics* metrics)
{
    out=Allocate(w,h,format,metrics);
    EncodeRows(pixels.data(),size_t(w)*sizeof(Pixel),w,h,format,dither,out,metrics);
}

// A Details shader clips at 200/255 in both the G-buffer and shadow pass.
// Preserve the closest representable covered area when filtering thin blades.
const float detail_alpha_ref = 200.f / 255.f;

float DetailCoverageScale(const std::vector<Pixel>& pixels, double coverage, ImageFormat format)
{
    // Quantization happens after filtering. BC1 and 5551 encode one alpha bit,
    // while a 4-bit source needs code 12 to pass the shader's cutoff.
    float cutoff = detail_alpha_ref;
    if (format == BC1 || format == BGRA5551) cutoff = .5f;
    if (format == BC2 || format == BGRA4444) cutoff = 11.5f / 15.f;

    size_t bins[256] = {};
    size_t covered = 0;
    for (const auto& p : pixels) {
        ++bins[Quantize(p.a, 255)];
        if (p.a >= cutoff) ++covered;
    }
    const double target = coverage * pixels.size();
    double best_error = std::abs(double(covered) - target);
    float best_scale = 1.f;
    covered = 0;
    for (int bin = 256; bin >= 1; --bin) {
        if (bin < 256) covered += bins[bin];
        const double error = std::abs(double(covered) - target);
        const float scale = cutoff * 255.f / (float(bin) - .5f);
        if (error < best_error || (error == best_error && std::abs(scale-1.f) < std::abs(best_scale-1.f))) {
            best_error = error;
            best_scale = scale;
        }
    }
    return best_scale;
}

void ReduceDetailMip(std::vector<Pixel>& pixels, unsigned width, unsigned height)
{
    const unsigned w = (std::max)(1u, width / 2), h = (std::max)(1u, height / 2);
    // Compact in place. Each source footprint follows the preceding output,
    // including one-dimensional tails and the last row/column of odd extents.
    for (unsigned y = 0; y < h; ++y) for (unsigned x = 0; x < w; ++x) {
        const unsigned left = x*width/w, right = (x+1)*width/w;
        const unsigned top = y*height/h, bottom = (y+1)*height/h;
        Pixel sum = {};
        for (unsigned j = top; j < bottom; ++j) for (unsigned i = left; i < right; ++i) {
            const Pixel& p = pixels[size_t(j)*width+i];
            sum.r += p.r*p.a; sum.g += p.g*p.a; sum.b += p.b*p.a; sum.a += p.a;
        }
        if (sum.a > 0.f) {
            sum.r /= sum.a; sum.g /= sum.a; sum.b /= sum.a;
            sum.a /= float((right-left)*(bottom-top));
        }
        pixels[size_t(y)*w+x] = sum;
    }
    pixels.resize(size_t(w)*h);
}
HRESULT Resample(ID3D11Device* device,ID3D11DeviceContext* context,const void* encoded,size_t bytes,
    const native_texture_source::Plan& plan,ImageFormat format,std::vector<ImageLevel>& levels,std::string& error,LoadMetrics* metrics,unsigned encode_lanes)
{
    static Loader loader;
    if(!loader.load){error="native source DDS resampler requires d3dx11_43.dll";return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);}
    // D3DX_DEFAULT source resizing uses TRIANGLE. BC encoding's source dither
    // is performed separately by the CPU source35 policy, never by D3DX11.
    LoadInfo info={plan.initial.width,plan.initial.height,1,0,plan.initial.mips,D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ,
        plan.faces==6?UINT(D3D11_RESOURCE_MISC_TEXTURECUBE):0u,DXGI_FORMAT_R32G32B32A32_FLOAT,4,4,nullptr};
    if(format==RGBA8){info.format=DXGI_FORMAT_R8G8B8A8_UNORM;info.filter|=0x80000u;info.mip_filter|=0x80000u;}
    Owned<ID3D11Resource> resource;
    HRESULT hr=loader.load(device,encoded,bytes,&info,nullptr,&resource.p,nullptr);
    if(FAILED(hr)){error="native source DDS initial float resample failed";return hr;}
    Owned<ID3D11Texture2D> texture;
    hr=resource.p->QueryInterface(__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&texture.p));
    if(FAILED(hr)){error="native source DDS resampler returned a non-2D resource";return hr;}
    D3D11_TEXTURE2D_DESC desc={};texture.p->GetDesc(&desc);
    if(desc.Width!=plan.initial.width||desc.Height!=plan.initial.height||desc.MipLevels!=plan.initial.mips||
        desc.ArraySize!=plan.faces||desc.Format!=info.format){error="native source DDS resampler layout mismatch";return E_FAIL;}
    PayloadScope level_payload(metrics,MetricsPayload(metrics,levels));
    levels.resize(size_t(plan.faces)*plan.initial.mips);
    level_payload.Set(MetricsPayload(metrics,levels));
    for(unsigned face=0;face<plan.faces;++face)for(unsigned mip=0;mip<plan.initial.mips;++mip){
        native_texture_source::Layout layout;
        if(!native_texture_source::Mip(plan.initial,mip,layout))return E_INVALIDARG;
        const unsigned index=face*plan.initial.mips+mip;
        levels[index]=Allocate(layout.width,layout.height,format,metrics);
        level_payload.Set(MetricsPayload(metrics,levels));
        D3D11_MAPPED_SUBRESOURCE map={};hr=context->Map(resource.p,index,D3D11_MAP_READ,0,&map);
        if(FAILED(hr)){error="native source DDS float readback failed";return hr;}
        const size_t row_bytes=size_t(layout.width)*(format==RGBA8?4:sizeof(Pixel));
        if(map.RowPitch<row_bytes){context->Unmap(resource.p,index);error="native source DDS readback row is truncated";return E_FAIL;}
        // All BC stripes read this mapping and finish before the owner's Unmap.
        if(format==RGBA8)Copied(metrics,std::uint64_t(levels[index].row_pitch)*layout.height);
        if(format==RGBA8)for(unsigned y=0;y<layout.height;++y)
            std::memcpy(levels[index].bytes.data()+size_t(y)*levels[index].row_pitch,static_cast<const unsigned char*>(map.pData)+size_t(y)*map.RowPitch,levels[index].row_pitch);
        else EncodeRows(map.pData,map.RowPitch,layout.width,layout.height,format,true,levels[index],metrics,encode_lanes);
        context->Unmap(resource.p,index);
    }
    return S_OK;
}
}

HRESULT NativeCompleteDetailMipsDX11(native_resource_data::Image& atlas, native_resource_data::LoadMetrics* metrics)
{
    using namespace native_resource_data;
    if (atlas.faces != 1 || atlas.levels.empty() || atlas.levels.size() != atlas.mips) return E_INVALIDARG;
    const auto& last = atlas.levels.back();
    unsigned width = last.width, height = last.height;
    if (!width || !height) return E_INVALIDARG;
    if (width == 1 && height == 1) return S_FALSE;
    try {
        std::vector<Pixel> pixels;
        if (size_t(width) > pixels.max_size() / height) return E_OUTOFMEMORY;
        Decode(last, atlas.format, pixels, metrics);
        PayloadScope pixel_memory(metrics, pixels.size()*sizeof(Pixel));
        const size_t covered = std::count_if(pixels.begin(), pixels.end(),
            [](const Pixel& p) { return p.a >= detail_alpha_ref; });
        const double coverage = double(covered) / pixels.size();
        std::vector<ImageLevel> tail;
        PayloadScope tail_memory(metrics);
        std::vector<Pixel> corrected;
        PayloadScope corrected_memory(metrics);
        while (width > 1 || height > 1) {
            ReduceDetailMip(pixels, width, height);
            width = (std::max)(1u, width / 2);
            height = (std::max)(1u, height / 2);
            corrected = pixels;
            corrected_memory.Set(corrected.capacity()*sizeof(Pixel));
            const float scale = DetailCoverageScale(pixels, coverage, atlas.format);
            for (auto& p : corrected) p.a = (std::min)(1.f, p.a*scale);
            tail.emplace_back();
            Encode(corrected, width, height, atlas.format, false, tail.back(), metrics);
            tail_memory.Set(MetricsPayload(metrics, tail));
        }
        atlas.levels.reserve(atlas.levels.size() + tail.size());
        for (auto& level : tail) atlas.levels.push_back(std::move(level));
        atlas.mips = static_cast<unsigned>(atlas.levels.size());
        return S_OK;
    } catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
}

HRESULT NativeNormalizeSourceDDSDX11(ID3D11Device* device,ID3D11DeviceContext* context,
    const void* encoded,size_t bytes,native_resource_data::Image&& source,
    const native_texture_source::Plan& plan,native_resource_data::Image& result,std::string& error,native_resource_data::LoadMetrics* metrics,unsigned encode_lanes)
{
    using namespace native_resource_data;
    if(!device||!context||!encoded||!bytes||source.width!=plan.file.width||source.height!=plan.file.height||
        source.mips!=plan.file.mips||source.faces!=plan.faces||source.levels.size()!=size_t(source.faces)*source.mips){
        error="source DDS normalization input/plan mismatch";return E_INVALIDARG;
    }
    try {
        PayloadScope source_payload(metrics,MetricsPayload(metrics,source)),initial_payload(metrics),final_payload(metrics);
        const ImageFormat format=source.format;
        const unsigned source_mips=source.mips;
        const bool resampled=plan.initial.width!=source.width||plan.initial.height!=source.height||plan.initial.mips>source.mips;
        Image initial;
        if(resampled){
            // The resampler reads the still-live encoded reader, not decoded mips.
            // Release those mips before allocating its output/readback resource.
            source=Image();source_payload.Set(0);
            HRESULT hr=Resample(device,context,encoded,bytes,plan,format,initial.levels,error,metrics,encode_lanes);if(FAILED(hr))return hr;
        }else if(plan.initial.mips!=source_mips){
            for(unsigned face=0;face<source.faces;++face)for(unsigned mip=0;mip<plan.initial.mips;++mip){
                initial.levels.push_back(std::move(source.levels[face*source_mips+mip]));
                source_payload.Set(MetricsPayload(metrics,source));initial_payload.Set(MetricsPayload(metrics,initial));
            }
            source=Image();source_payload.Set(0);
        }else{initial=std::move(source);source_payload.Set(0);}
        initial.width=plan.initial.width;initial.height=plan.initial.height;initial.mips=plan.initial.mips;
        initial.faces=plan.faces;initial.format=format;initial_payload.Set(MetricsPayload(metrics,initial));
        if(!resampled&&Kind(format))for(ImageLevel& level:initial.levels){
            // D3DX's initial DDS-to-SYSTEMMEM copy already decodes/re-encodes
            // non-block-aligned mip surfaces with its DEFAULT dither policy.
            // TW below performs a second copy with NONE. Keeping raw tails
            // here would skip the first source operation even for POT DDS.
            if((level.width%4)||(level.height%4)){
                std::vector<Pixel> pixels;Decode(level,format,pixels,metrics);
                PayloadScope pixels_payload(metrics,pixels.size()*sizeof(Pixel));
                Encode(pixels,level.width,level.height,format,true,level,metrics);
                initial_payload.Set(MetricsPayload(metrics,initial));
            }
        }
        if(!plan.uses_tw){result=std::move(initial);return S_OK;}
        Image final;final.width=plan.final.width;final.height=plan.final.height;final.mips=plan.final.mips;
        final.faces=1;final.format=format;final.levels.resize(final.mips);
        for(unsigned iteration=0;iteration<final.mips;++iteration){
            native_texture_source::Copy copy;
            if(!native_texture_source::ReverseCopy(plan,iteration,copy)){error="invalid source DDS reverse mip copy";return E_INVALIDARG;}
            ImageLevel& src=initial.levels[copy.source_mip];ImageLevel& dst=final.levels[copy.destination_mip];
            const unsigned kind=Kind(format);
            if(src.width==copy.destination.width&&src.height==copy.destination.height&&(!kind||((src.width%4)==0&&(src.height%4)==0))){dst=std::move(src);initial_payload.Set(MetricsPayload(metrics,initial));final_payload.Set(MetricsPayload(metrics,final));continue;}
            std::vector<Pixel> input,output;Decode(src,format,input,metrics);
            PayloadScope input_payload(metrics,input.size()*sizeof(Pixel)),output_payload(metrics);
            const unsigned w=copy.destination.width,h=copy.destination.height;
            output.resize(size_t(w)*h,Pixel{0,0,0,0});output_payload.Set(output.size()*sizeof(Pixel));
            Copied(metrics,std::uint64_t((std::min)(h,src.height))*(std::min)(w,src.width)*sizeof(Pixel));
            for(unsigned y=0;y<(std::min)(h,src.height);++y)
                std::copy_n(input.data()+size_t(y)*src.width,(std::min)(w,src.width),output.data()+size_t(y)*w);
            Encode(output,w,h,format,false,dst,metrics);
            final_payload.Set(MetricsPayload(metrics,final));
        }
        result=std::move(final);return S_OK;
    }catch(const std::bad_alloc&){error="source DDS normalization allocation failed";return E_OUTOFMEMORY;}
    catch(...){error="source DDS normalization failed";return E_FAIL;}
}
