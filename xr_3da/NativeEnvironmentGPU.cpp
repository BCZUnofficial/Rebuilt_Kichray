#include "NativeCPUAllocation.h"
#include "NativeShaderCompilerDX11.h"
#include "NativeEnvironmentGPU.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace
{
thread_local const NativeRainImpactSurfaceScopeDX11* impact_surfaces = nullptr;
thread_local bool source_depth_enabled = true;
thread_local bool source_cull_none = false;

using Effect=NativeEnvironmentGPU::Effect;
constexpr unsigned ProgramCount=static_cast<unsigned>(Effect::PlainRainStreak)+1;

void FillRainGrid(NativeEnvironmentFrameDX11& frame)
{
    if(!impact_surfaces)return;
    const auto& water=impact_surfaces->water;
    frame.rain_water_grid[0]=water.x; frame.rain_water_grid[1]=water.z;
    frame.rain_water_grid[2]=water.inverse_cell; frame.rain_water_grid[3]=water.max_y;
    frame.rain_water_cells[0]=float(water.width); frame.rain_water_cells[1]=float(water.height);
}

// Contact meshes test the collision centre in VS. Streaks test each fragment
// so the part still in the air can remain visible across a roof or waterline.
void BindRainInputs(ID3D11DeviceContext* ctx,bool vertex,const NativeRainImpactSurfaceScopeDX11* inputs)
{
    using RainMap=NativeWorldGeometryDX11::WaterRainView;
    ID3D11ShaderResourceView* textures[3]={};
    ID3D11SamplerState* sampler=nullptr;
    ID3D11Buffer* projection=nullptr;
    if(inputs){
        textures[0]=inputs->rain.depth; textures[1]=inputs->water.lookup; textures[2]=inputs->water.triangles;
        sampler=inputs->rain.sampler; projection=inputs->rain.projection;
    }
    if(vertex){
        ctx->VSSetShaderResources(RainMap::ForwardSlot,3,textures);
        ctx->VSSetSamplers(RainMap::SamplerSlot,1,&sampler);
        ctx->VSSetConstantBuffers(RainMap::ConstantsSlot,1,&projection);
    }else{
        ctx->PSSetShaderResources(RainMap::ForwardSlot,3,textures);
        ctx->PSSetSamplers(RainMap::SamplerSlot,1,&sampler);
        ctx->PSSetConstantBuffers(RainMap::ConstantsSlot,1,&projection);
    }
}

template<class T> void Release(T*& p) { if (p) p->Release(); p = nullptr; }

// SoC sky2/clouds shaders use VTF on the frozen SM3 hardware baseline.
// Fmatrix is stored for row-vector multiplication; this is the same transform
// as the source transposed constant upload followed by mul(m_WVP, position).

}

struct NativeEnvironmentGPU::Impl
{
    NativeDeviceDX11& owner;
    std::uint64_t generation = 0;
    ID3D11VertexShader* vs[ProgramCount] = {};
    ID3D11PixelShader* ps[ProgramCount] = {};
    ID3D11InputLayout* layout[ProgramCount] = {};
    ID3D11Buffer* constants = nullptr;
    ID3D11PixelShader* dawn_sky_ps = nullptr;
    ID3D11Buffer* sky_constants = nullptr;
    unsigned sky_constant_bytes = 0;
    ID3D11Buffer* vertices = nullptr;
    ID3D11Buffer* indices = nullptr;
    unsigned vertex_bytes = 0, index_bytes = 0;
    ID3D11RasterizerState* raster[2] = {};
    std::map<unsigned, ID3D11BlendState*> blend_states;
    std::map<unsigned, ID3D11DepthStencilState*> depth_states;
    std::map<std::uint64_t, ID3D11SamplerState*> samplers;
    ID3D11PixelShader* impact_ps = nullptr;
    ID3D11VertexShader* impact_vs = nullptr;
    ID3D11InputLayout* impact_layout = nullptr;
    ID3D11Buffer* impact_indices = nullptr;
    ID3D11BlendState* impact_blend = nullptr;
    std::string error;

    explicit Impl(NativeDeviceDX11& device) : owner(device) {}
    ~Impl() { Destroy(); }
    void Destroy()
    {
        for (unsigned i = 0; i < ProgramCount; ++i) { Release(layout[i]); Release(ps[i]); Release(vs[i]); }
        Release(constants); Release(vertices); Release(indices);
        Release(dawn_sky_ps); Release(sky_constants); sky_constant_bytes = 0;
        for (auto& item : blend_states) Release(item.second);
        for (auto& item : depth_states) Release(item.second);
        for (auto& item : samplers) Release(item.second);
        blend_states.clear(); depth_states.clear(); samplers.clear();
        Release(impact_layout); Release(impact_ps); Release(impact_vs); Release(impact_indices); Release(impact_blend);
        Release(raster[0]); Release(raster[1]);
        vertex_bytes = index_bytes = 0; generation = 0;
    }
    HRESULT Fail(HRESULT hr, const char* what) { error = what; return hr; }

    HRESULT PrepareProgram(unsigned i)
    {
        if (vs[i] && ps[i] && layout[i]) return S_OK;
        Release(vs[i]); Release(ps[i]); Release(layout[i]);
        const auto view = owner.BorrowedView();
        const char* files[][2]={{"sky.vs","sky.ps"},{"clouds.vs","clouds.ps"},{"effect.vs","effect.ps"},
            {"rain_streak.vs","rain_streak_clipped.ps"},{"effect.vs","effect.ps"},{"effect.vs","rain_streak_plain.ps"}};
        const char* names[][2]={{"SkyVS","SkyPS"},{"CloudsVS","CloudsPS"},{"EffectVS","EffectPS"},
            {"RainStreakVS","RainStreakPS"},{"EffectVS","EffectPS"},{"EffectVS","EffectPS"}};
        D3D11_INPUT_ELEMENT_DESC sky[] = {
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,12,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32B32_FLOAT,0,16,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32B32_FLOAT,0,28,D3D11_INPUT_PER_VERTEX_DATA,0}};
        D3D11_INPUT_ELEMENT_DESC clouds[] = {sky[0],sky[1],
            {"COLOR",1,DXGI_FORMAT_R8G8B8A8_UNORM,0,16,D3D11_INPUT_PER_VERTEX_DATA,0}};
        D3D11_INPUT_ELEMENT_DESC effect[] = {sky[0],sky[1],
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,16,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32B32_FLOAT,0,24,D3D11_INPUT_PER_VERTEX_DATA,0}};
        const bool splash=i==static_cast<unsigned>(Effect::RainSplash);
        const bool plain_streak=i==static_cast<unsigned>(Effect::PlainRainStreak);
        const D3D_SHADER_MACRO macros[]={{splash?"R4_RAIN_SPLASH":"R4_PLAIN_RAIN_STREAK","1"},{nullptr,nullptr}};
        for (unsigned stage = 0; stage < 2; ++stage)
        {
            ID3DBlob* code = nullptr;
            const std::string source=std::string("#include \"")+files[i][stage]+"\"\n";
            HRESULT hr=NativeCompileShaderDX11(source,"environment","native_soc_environment",splash||plain_streak?macros:nullptr,
                names[i][stage],stage?"ps_5_0":"vs_5_0",
                D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,&code,error);
            if(FAILED(hr)){Release(code);return hr;}
            if (stage) hr = view.device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &ps[i]);
            else
            {
                hr = view.device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &vs[i]);
                if (SUCCEEDED(hr)) hr = view.device->CreateInputLayout(i == 0 ? sky : i == 1 ? clouds : effect,
                    i == 0 || splash ? 4 : 3, code->GetBufferPointer(), code->GetBufferSize(), &layout[i]);
            }
            Release(code);
            if (FAILED(hr)) return Fail(hr, names[i][stage]);
        }
        return S_OK;
    }

    HRESULT PrepareDawnSky()
    {
        if (dawn_sky_ps) return S_OK;
        const D3D_SHADER_MACRO macros[] = {{"R4_DAWN_SKY", "1"}, {nullptr, nullptr}};
        ID3DBlob* code = nullptr;
        HRESULT hr = NativeCompileShaderDX11("#include \"sky.ps\"\n", "environment", "native_dawn_sky",
            macros, "SkyPS", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
            &code, error);
        if (FAILED(hr)) { Release(code); return hr; }
        hr = owner.BorrowedView().device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(),
            nullptr, &dawn_sky_ps);
        Release(code);
        return FAILED(hr) ? Fail(hr, "dawn sky pixel shader") : S_OK;
    }

    HRESULT Initialize()
    {
        const auto view = owner.BorrowedView();
        if (!view.device || !view.context) return Fail(E_UNEXPECTED, "native environment device unavailable");
        if (generation == view.device_generation && constants) return S_OK;
        Destroy();
        for (unsigned i = 0; i < 3; ++i)
        {
            const HRESULT hr = PrepareProgram(i);
            if (FAILED(hr)) return hr;
        }
        D3D11_BUFFER_DESC cb = {};
        cb.ByteWidth = sizeof(NativeEnvironmentFrameDX11); cb.Usage = D3D11_USAGE_DYNAMIC;
        cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER; cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        HRESULT hr = view.device->CreateBuffer(&cb, nullptr, &constants);
        if (FAILED(hr)) return Fail(hr, "environment constant buffer");
        for (unsigned i = 0; i < 2; ++i)
        {
            D3D11_RASTERIZER_DESC desc = {};
            desc.FillMode = D3D11_FILL_SOLID; desc.CullMode = i ? D3D11_CULL_NONE : D3D11_CULL_BACK;
            desc.DepthClipEnable = TRUE;
            hr = view.device->CreateRasterizerState(&desc, &raster[i]);
            if (FAILED(hr)) return Fail(hr, "environment raster state");
        }
        generation = view.device_generation;
        error.clear();
        return S_OK;
    }

    HRESULT Stream(ID3D11Buffer*& buffer, unsigned& capacity, const void* data, unsigned bytes, UINT bind)
    {
        const auto view = owner.BorrowedView();
        if (capacity < bytes)
        {
            Release(buffer); capacity = 0;
            D3D11_BUFFER_DESC desc = {};
            desc.ByteWidth = bytes; desc.Usage = D3D11_USAGE_DYNAMIC;
            desc.BindFlags = bind; desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            HRESULT hr = view.device->CreateBuffer(&desc, nullptr, &buffer);
            if (FAILED(hr)) return Fail(hr, "environment stream allocation");
            capacity = bytes;
        }
        D3D11_MAPPED_SUBRESOURCE mapped = {};
        HRESULT hr = view.context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
        if (FAILED(hr)) return Fail(hr, "environment stream map");
        std::memcpy(mapped.pData, data, bytes); view.context->Unmap(buffer, 0);
        return S_OK;
    }

    HRESULT Sampler(bool clamp, bool anisotropic, unsigned anisotropy, float bias,
        bool point, bool mipmapped, ID3D11SamplerState*& result)
    {
        std::uint32_t bits = 0; std::memcpy(&bits, &bias, sizeof(bits));
        const std::uint64_t key = (std::uint64_t(bits) << 32) | (anisotropy << 4)
            | (point ? 8 : 0) | (mipmapped ? 4 : 0) | (anisotropic ? 2 : 0) | (clamp ? 1 : 0);
        auto found = samplers.find(key);
        if (found != samplers.end()) { result = found->second; return S_OK; }
        D3D11_SAMPLER_DESC desc = {};
        desc.Filter = anisotropic ? D3D11_FILTER_ANISOTROPIC
            : point ? D3D11_FILTER_MIN_MAG_MIP_POINT : D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        desc.AddressU = desc.AddressV = desc.AddressW = clamp ? D3D11_TEXTURE_ADDRESS_CLAMP : D3D11_TEXTURE_ADDRESS_WRAP;
        desc.MaxAnisotropy = anisotropy; desc.MipLODBias = bias;
        desc.ComparisonFunc = D3D11_COMPARISON_NEVER; desc.MaxLOD = mipmapped ? D3D11_FLOAT32_MAX : 0.f;
        HRESULT hr = owner.BorrowedView().device->CreateSamplerState(&desc, &result);
        if (FAILED(hr)) return Fail(hr, "environment sampler");
        samplers[key] = result;
        return S_OK;
    }

    HRESULT States(const NativeEnvironmentStateDX11& state, bool clouds, ID3D11BlendState*& blend,
        ID3D11DepthStencilState*& depth)
    {
        const unsigned mode = clouds ? 1 : state.blend_mode;
        if (mode > 9) return Fail(E_INVALIDARG, "unsupported ScreenSET blend mode");
        auto found = blend_states.find(mode);
        if (found != blend_states.end()) blend = found->second;
        else
        {
            D3D11_BLEND_DESC desc = {};
            auto& rt = desc.RenderTarget[0];
            rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            rt.BlendEnable = mode != 0;
            static const D3D11_BLEND src[] = {D3D11_BLEND_ONE,D3D11_BLEND_SRC_ALPHA,D3D11_BLEND_ONE,D3D11_BLEND_DEST_COLOR,D3D11_BLEND_DEST_COLOR,D3D11_BLEND_SRC_ALPHA,D3D11_BLEND_DEST_COLOR,D3D11_BLEND_ONE,D3D11_BLEND_SRC_ALPHA,D3D11_BLEND_SRC_ALPHA};
            static const D3D11_BLEND dst[] = {D3D11_BLEND_ZERO,D3D11_BLEND_INV_SRC_ALPHA,D3D11_BLEND_ONE,D3D11_BLEND_ZERO,D3D11_BLEND_SRC_COLOR,D3D11_BLEND_ONE,D3D11_BLEND_SRC_COLOR,D3D11_BLEND_ZERO,D3D11_BLEND_INV_SRC_ALPHA,D3D11_BLEND_INV_SRC_ALPHA};
            rt.SrcBlend = src[mode]; rt.DestBlend = dst[mode];
            // D3D9 non-separate alpha uses the alpha component of color factors.
            rt.SrcBlendAlpha = rt.SrcBlend == D3D11_BLEND_DEST_COLOR ? D3D11_BLEND_DEST_ALPHA : rt.SrcBlend;
            rt.DestBlendAlpha = rt.DestBlend == D3D11_BLEND_SRC_COLOR ? D3D11_BLEND_SRC_ALPHA : rt.DestBlend;
            rt.BlendOp = rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
            HRESULT hr = owner.BorrowedView().device->CreateBlendState(&desc, &blend);
            if (FAILED(hr)) return Fail(hr, "environment blend state");
            blend_states[mode] = blend;
        }
        const unsigned key = unsigned(state.z_test) | (unsigned(state.z_write) << 1);
        auto ds = depth_states.find(key);
        if (ds != depth_states.end()) depth = ds->second;
        else
        {
            D3D11_DEPTH_STENCIL_DESC desc = {};
            desc.DepthEnable = state.z_test; desc.DepthWriteMask = state.z_write ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
            desc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
            HRESULT hr = owner.BorrowedView().device->CreateDepthStencilState(&desc, &depth);
            if (FAILED(hr)) return Fail(hr, "environment depth state");
            depth_states[key] = depth;
        }
        return S_OK;
    }

    HRESULT ImpactPrograms()
    {
        if (impact_blend) return S_OK;
        auto* device=owner.BorrowedView().device;
        Release(impact_layout); Release(impact_vs); Release(impact_ps); Release(impact_indices);
        const UINT flags=D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3;
        ID3DBlob* code=nullptr;
        HRESULT hr=NativeCompileShaderDX11("#include \"rain_impact.vs\"\n","environment","native_rain_impact",
            nullptr,"main","vs_5_0",flags,&code,error);
        if (FAILED(hr)) { Release(code); return hr; }
        const D3D11_INPUT_ELEMENT_DESC instance[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_INSTANCE_DATA,1},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,16,D3D11_INPUT_PER_INSTANCE_DATA,1}};
        hr=device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&impact_vs);
        if (SUCCEEDED(hr)) hr=device->CreateInputLayout(instance,2,code->GetBufferPointer(),code->GetBufferSize(),&impact_layout);
        Release(code);
        if (FAILED(hr)) return Fail(hr,"rain impact instance layout or vertex shader");
        hr=NativeCompileShaderDX11("#include \"rain_impact.ps\"\n","environment","native_rain_impact",
            nullptr,"main","ps_5_0",flags,&code,error);
        if (FAILED(hr)) { Release(code); return hr; }
        hr=device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&impact_ps);
        Release(code);
        if (FAILED(hr)) return Fail(hr,"rain impact pixel shader");
        unsigned short topology[ImpactIndexCount];
        unsigned cursor=0;
        auto quad=[&](unsigned a,unsigned b,unsigned c,unsigned d)
        {
            topology[cursor++]=static_cast<unsigned short>(a); topology[cursor++]=static_cast<unsigned short>(b);
            topology[cursor++]=static_cast<unsigned short>(c); topology[cursor++]=static_cast<unsigned short>(c);
            topology[cursor++]=static_cast<unsigned short>(b); topology[cursor++]=static_cast<unsigned short>(d);
        };
        for(unsigned band=0;band<2;++band)
        {
            const unsigned start=2*ImpactSides*band;
            for(unsigned i=0;i<ImpactSides;++i)
            {
                const unsigned a=start+2*i,c=start+2*((i+1)%ImpactSides);
                quad(a,a+1,c,c+1);
            }
        }
        for(unsigned bead=0;bead<ImpactBeads;++bead)
        {
            const unsigned a=4*ImpactSides+4*bead;
            quad(a,a+1,a+2,a+3);
        }
        D3D11_BUFFER_DESC desc={};
        desc.ByteWidth=sizeof(topology); desc.BindFlags=D3D11_BIND_INDEX_BUFFER; desc.Usage=D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA init={};init.pSysMem=topology;
        hr=device->CreateBuffer(&desc,&init,&impact_indices);
        if (FAILED(hr)) return Fail(hr,"rain impact topology");
        // The optional bed displacement modulates the already lit pavement;
        // specular light adds separately. Preserve the combine target's alpha.
        D3D11_BLEND_DESC blend={};
        auto& rt=blend.RenderTarget[0];rt.BlendEnable=TRUE;
        rt.SrcBlend=D3D11_BLEND_ONE;rt.DestBlend=D3D11_BLEND_SRC1_COLOR;rt.BlendOp=D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha=D3D11_BLEND_ZERO;rt.DestBlendAlpha=D3D11_BLEND_ONE;rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED|D3D11_COLOR_WRITE_ENABLE_GREEN|D3D11_COLOR_WRITE_ENABLE_BLUE;
        hr=device->CreateBlendState(&blend,&impact_blend);
        return FAILED(hr)?Fail(hr,"rain impact blend"):S_OK;
    }


    HRESULT Draw(unsigned program, const NativeEnvironmentFrameDX11& input, const NativeEnvironmentStateDX11& authored_state,
        const void* data, unsigned count, const unsigned short* index_data, unsigned index_count,
        ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b, ID3D11ShaderResourceView* tonemap,
        const NativeSkyAtmosphereDX11* atmosphere = nullptr)
    {
        NativeEnvironmentStateDX11 state = authored_state;
        state.z_test = state.z_test && source_depth_enabled;
        state.cull_none = state.cull_none || source_cull_none;
        HRESULT hr = Initialize(); if (FAILED(hr)) return hr;
        const bool rain=program>static_cast<unsigned>(Effect::Standard);
        const bool splash=program==static_cast<unsigned>(Effect::RainSplash);
        if (rain) { hr = PrepareProgram(program); if (FAILED(hr)) return hr; }
        if (atmosphere)
        {
            hr = PrepareDawnSky();
            if (SUCCEEDED(hr)) hr = Stream(sky_constants, sky_constant_bytes, atmosphere,
                sizeof(*atmosphere), D3D11_BIND_CONSTANT_BUFFER);
            if (FAILED(hr)) return hr;
        }
        if (!data || !index_data || !count || !index_count || index_count % 3)
            return Fail(E_INVALIDARG, "invalid environment triangles");
        if (!a || (program < 2 && (!b || !tonemap)))
            return Fail(E_UNEXPECTED, program < 2 ? "weather textures or $user$tonemap not bound" : "effect base texture not bound");
        const auto view = owner.BorrowedView();
        ID3D11RenderTargetView* targets[2] = {}; ID3D11DepthStencilView* depth_target = nullptr;
        view.context->OMGetRenderTargets(2, targets, &depth_target);
        const bool targets_ready = targets[0] && (program != 0 || targets[1]) && (!state.z_test || depth_target);
        Release(targets[0]); Release(targets[1]); Release(depth_target);
        if (!targets_ready) return Fail(E_UNEXPECTED, program == 0 ? "sky requires native world low/high MRT and depth" : "effect/cloud world target or depth unavailable");
        const unsigned stride = program == 0 ? 40 : program == 1 ? 20 : splash ? 36 : 24;
        if (count > UINT_MAX / stride || index_count > UINT_MAX / sizeof(unsigned short))
            return Fail(E_INVALIDARG, "environment stream size overflow");
        hr = Stream(vertices, vertex_bytes, data, count * stride, D3D11_BIND_VERTEX_BUFFER);
        if (FAILED(hr)) return hr;
        hr = Stream(indices, index_bytes, index_data, index_count * sizeof(unsigned short), D3D11_BIND_INDEX_BUFFER);
        if (FAILED(hr)) return hr;
        NativeEnvironmentFrameDX11 frame = input;
        if(rain)FillRainGrid(frame);
        const unsigned mode = state.blend_mode;
        frame.material[0] = static_cast<float>(mode);
        frame.material[1] = (mode == 7 ? 0.f : static_cast<float>(state.alpha_ref)) / 255.f;
        frame.material[2] = mode == 1 || mode == 5 || mode == 7 || mode == 8 || mode == 9 ? 1.f : 0.f;
        frame.material[3] = state.fog ? 1.f : 0.f;
        unsigned cb_capacity = sizeof(frame);
        hr = Stream(constants, cb_capacity, &frame, sizeof(frame), D3D11_BIND_CONSTANT_BUFFER);
        if (FAILED(hr)) return hr;
        ID3D11BlendState* blend = nullptr; ID3D11DepthStencilState* depth = nullptr;
        hr = States(state, program == 1, blend, depth); if (FAILED(hr)) return hr;
        ID3D11SamplerState* surface = nullptr; ID3D11SamplerState* tone = nullptr;
        hr = Sampler(program == 0 || state.clamp, program == 1, state.max_anisotropy,
            state.mip_bias, false, program != 0, surface);
        if (FAILED(hr)) return hr;
        if (program < 2) { hr = Sampler(program == 0, false, 1, 0, program == 0, program != 0, tone); if (FAILED(hr)) return hr; }
        view.context->IASetInputLayout(layout[program]);
        UINT offset = 0;
        view.context->IASetVertexBuffers(0, 1, &vertices, &stride, &offset);
        view.context->IASetIndexBuffer(indices, DXGI_FORMAT_R16_UINT, 0);
        view.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        view.context->VSSetShader(vs[program], nullptr, 0);
        view.context->PSSetShader(atmosphere ? dawn_sky_ps : ps[program], nullptr, 0);
        view.context->GSSetShader(nullptr, nullptr, 0); view.context->HSSetShader(nullptr, nullptr, 0); view.context->DSSetShader(nullptr, nullptr, 0);
        view.context->VSSetConstantBuffers(0, 1, &constants); view.context->PSSetConstantBuffers(0, 1, &constants);
        if (atmosphere) view.context->PSSetConstantBuffers(1, 1, &sky_constants);
        ID3D11ShaderResourceView* textures[3] = {a,b,tonemap};
        ID3D11SamplerState* sampler[3] = {surface,surface,tone};
        view.context->PSSetShaderResources(0, 3, textures); view.context->PSSetSamplers(0, 3, sampler);
        view.context->VSSetShaderResources(2, 1, &tonemap); view.context->VSSetSamplers(2, 1, &tone);
        view.context->OMSetBlendState(blend, nullptr, UINT_MAX); view.context->OMSetDepthStencilState(depth, 0);
        view.context->RSSetState(raster[state.cull_none ? 1 : 0]);
        D3D11_VIEWPORT viewport = {};
        viewport.Width = static_cast<float>(view.width); viewport.Height = static_cast<float>(view.height);
        viewport.MinDepth = program < 2 ? .99999f : 0.f; viewport.MaxDepth = 1.f;
        if (program < 2) view.context->RSSetViewports(1, &viewport);
        if(rain)BindRainInputs(view.context,splash,impact_surfaces);
        view.context->DrawIndexed(index_count, 0, 0);
        if(rain)BindRainInputs(view.context,splash,nullptr);
        if (atmosphere)
        {
            ID3D11Buffer* clear = nullptr;
            view.context->PSSetConstantBuffers(1, 1, &clear);
        }
        if (program < 2) { viewport.MinDepth = 0; view.context->RSSetViewports(1, &viewport); }
        if (program >= 2 && state.cull_none) view.context->RSSetState(raster[source_cull_none ? 1 : 0]);
        error.clear();
        return S_OK;
    }
};

NativeEnvironmentStateScopeDX11::NativeEnvironmentStateScopeDX11(bool depth_enabled, bool cull_none)
    : previous_depth(source_depth_enabled), previous_cull_none(source_cull_none)
{ source_depth_enabled = depth_enabled; source_cull_none = cull_none; }
NativeRainImpactSurfaceScopeDX11::NativeRainImpactSurfaceScopeDX11(ID3D11ShaderResourceView* p,
    ID3D11ShaderResourceView* a,ID3D11ShaderResourceView* w,NativeLevelWaterViewDX11 level_water,
    NativeWorldGeometryDX11::WaterRainView rain_map)
    :position(p),albedo(a),puddles(w),water(level_water),rain(rain_map),previous(impact_surfaces)
{ impact_surfaces=this; }
NativeRainImpactSurfaceScopeDX11::~NativeRainImpactSurfaceScopeDX11() { impact_surfaces=previous; }

NativeEnvironmentStateScopeDX11::~NativeEnvironmentStateScopeDX11()
{ source_depth_enabled = previous_depth; source_cull_none = previous_cull_none; }

NativeEnvironmentGPU::NativeEnvironmentGPU(NativeDeviceDX11& device) : impl(new Impl(device)) {}
NativeEnvironmentGPU::~NativeEnvironmentGPU() { delete impl; }
HRESULT NativeEnvironmentGPU::Initialize() { return impl->Initialize(); }
const char* NativeEnvironmentGPU::Error() const { return impl->error.c_str(); }
HRESULT NativeEnvironmentGPU::DrawRainImpacts(const NativeEnvironmentFrameDX11& input,const void* instances,unsigned count)
{
    if (!count || !impact_surfaces || !impact_surfaces->position || !impact_surfaces->albedo) return S_FALSE;
    if (!instances || count>UINT_MAX/32) return E_INVALIDARG;
    auto& p=*impl;
    HRESULT hr=p.Initialize();
    if (SUCCEEDED(hr)) hr=p.ImpactPrograms();
    if (FAILED(hr)) return hr;
    auto frame=input;
    FillRainGrid(frame);
    unsigned cb_capacity=sizeof(frame);
    hr=p.Stream(p.constants,cb_capacity,&frame,sizeof(frame),D3D11_BIND_CONSTANT_BUFFER);
    if (SUCCEEDED(hr)) hr=p.Stream(p.vertices,p.vertex_bytes,instances,32*count,D3D11_BIND_VERTEX_BUFFER);
    if (FAILED(hr)) return hr;
    ID3D11DepthStencilState* depth=nullptr;
    ID3D11BlendState* unused=nullptr;
    NativeEnvironmentStateDX11 state;
    hr=p.States(state,false,unused,depth);
    if (FAILED(hr)) return hr;
    const auto view=p.owner.BorrowedView();
    auto* ctx=view.context;
    const UINT stride=32,offset=0;
    ctx->IASetInputLayout(p.impact_layout);
    ctx->IASetVertexBuffers(0,1,&p.vertices,&stride,&offset);
    ctx->IASetIndexBuffer(p.impact_indices,DXGI_FORMAT_R16_UINT,0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(p.impact_vs,nullptr,0); ctx->PSSetShader(p.impact_ps,nullptr,0);
    ctx->GSSetShader(nullptr,nullptr,0); ctx->HSSetShader(nullptr,nullptr,0); ctx->DSSetShader(nullptr,nullptr,0);
    ctx->VSSetConstantBuffers(0,1,&p.constants); ctx->PSSetConstantBuffers(0,1,&p.constants);
    ID3D11ShaderResourceView* surfaces[]={impact_surfaces->puddles,impact_surfaces->position,impact_surfaces->albedo};
    ctx->VSSetShaderResources(4,2,surfaces); ctx->PSSetShaderResources(4,3,surfaces);
    ctx->RSSetState(p.raster[1]);
    const D3D11_VIEWPORT vp={0,0,float(view.width),float(view.height),0,1};
    ctx->RSSetViewports(1,&vp);
    ctx->OMSetBlendState(p.impact_blend,nullptr,UINT_MAX); ctx->OMSetDepthStencilState(depth,0);
    BindRainInputs(ctx,true,impact_surfaces);
    ctx->DrawIndexedInstanced(ImpactIndexCount,count,0,0,0);
    BindRainInputs(ctx,true,nullptr);
    ID3D11ShaderResourceView* clear[3]={};
    ctx->VSSetShaderResources(4,2,clear); ctx->PSSetShaderResources(4,3,clear);
    return S_OK;
}


HRESULT NativeEnvironmentGPU::DrawSky(const NativeEnvironmentFrameDX11& frame, const void* vertices, unsigned count,
    const unsigned short* indices, unsigned index_count, ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b,
    ID3D11ShaderResourceView* tonemap, float mip_bias, const NativeSkyAtmosphereDX11* atmosphere)
{
    NativeEnvironmentStateDX11 state; state.mip_bias = mip_bias;
    return impl->Draw(0, frame, state, vertices, count, indices, index_count, a, b, tonemap,
        atmosphere && atmosphere->sun_direction_weight[3] > 0.f ? atmosphere : nullptr);
}
HRESULT NativeEnvironmentGPU::DrawClouds(const NativeEnvironmentFrameDX11& frame, const void* vertices, unsigned count,
    const unsigned short* indices, unsigned index_count, ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b,
    ID3D11ShaderResourceView* tonemap, unsigned max_anisotropy, float mip_bias)
{
    NativeEnvironmentStateDX11 state; state.clamp = false; state.max_anisotropy = max_anisotropy; state.mip_bias = mip_bias;
    return impl->Draw(1, frame, state, vertices, count, indices, index_count, a, b, tonemap);
}
HRESULT NativeEnvironmentGPU::DrawEffect(const NativeEnvironmentFrameDX11& frame, const NativeEnvironmentStateDX11& state,
    const void* vertices, unsigned count, const unsigned short* indices, unsigned index_count, ID3D11ShaderResourceView* texture, Effect effect)
{ return impl->Draw(static_cast<unsigned>(effect), frame, state, vertices, count, indices, index_count, texture, nullptr, nullptr); }
