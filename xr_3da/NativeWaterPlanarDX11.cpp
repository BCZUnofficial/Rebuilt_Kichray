#include "stdafx.h"
#include "NativeWaterPlanarDX11.h"
#include "NativeDeviceDX11.h"
#include "NativeRenderResourcesDX11.h"
#include "NativeShaderCompilerDX11.h"
#include "NativeWorldScene.h"
#include "FHierrarhyVisual.h"
#include "Environment.h"
#include "IGame_Persistent.h"
#include "fmesh.h"
#include "xrRender/xrRender_console.h"
#include <d3d11.h>
#include <map>
#include <set>
#include <tuple>

namespace
{
template<class T> void ReleasePlanar(T*& obj) {if(obj){obj->Release();obj=nullptr;}}

struct FrameConstants
{
    Fmatrix viewProjection;
    Fvector4 sunPlane,sunColor,hemisphere,ambient;
};
struct Instance
{
    float rows[3][4],material[4],hemiBias;
};
static_assert(sizeof(Instance)==68 && sizeof(FrameConstants)==128,"planar shader layout");

struct LayoutKey
{
    unsigned pos,normal,uv;
    DXGI_FORMAT normalFormat,uvFormat;
    bool operator<(const LayoutKey& rhs) const
    {return std::tie(pos,normal,uv,normalFormat,uvFormat)<std::tie(rhs.pos,rhs.normal,rhs.uv,rhs.normalFormat,rhs.uvFormat);}
};
bool Description(const native_model::VertexBuffer& bank,LayoutKey& key)
{
    using S=native_model::Semantic;
    using T=native_model::VertexType;
    key={~0u,0,0,DXGI_FORMAT_UNKNOWN,DXGI_FORMAT_UNKNOWN};
    for(const auto& e:bank.declaration)
    {
        if(e.stream || e.index)continue;
        if(e.semantic==S::Position && (e.type==T::Float3 || e.type==T::Float4))key.pos=e.offset;
        if(e.semantic==S::Normal)
        {
            key.normal=e.offset;
            if(e.type==T::ColorBGRA8)key.normalFormat=DXGI_FORMAT_R8G8B8A8_UNORM;
            if(e.type==T::Float3)key.normalFormat=DXGI_FORMAT_R32G32B32_FLOAT;
        }
        if(e.semantic==S::Texcoord)
        {
            key.uv=e.offset;
            if(e.type==T::Short2 || e.type==T::Short4)key.uvFormat=DXGI_FORMAT_R16G16_SNORM;
            else if(e.type==T::Float2 || e.type==T::Float3 || e.type==T::Float4)key.uvFormat=DXGI_FORMAT_R32G32_FLOAT;
        }
    }
    return key.pos!=~0u && key.normalFormat!=DXGI_FORMAT_UNKNOWN && key.uvFormat!=DXGI_FORMAT_UNKNOWN;
}
HRESULT CompileCapture(const char* entry,const char* profile,ID3DBlob** bytes,std::string& diagnostic)
{
    return NativeCompileShaderDX11("#include \"native/planar_capture.hlsl\"\n","world","native/planar_capture.hlsl",
        nullptr,entry,profile,D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_PACK_MATRIX_ROW_MAJOR,bytes,diagnostic);
}

// The color+Z pair is replaced atomically on resize. Blue/sky pixels retain zero depth.
struct Target
{
    ID3D11RenderTargetView* color=nullptr;
    ID3D11ShaderResourceView* view=nullptr;
    ID3D11DepthStencilView* depth=nullptr;
    unsigned width=0,height=0;
    void Clear(){ReleasePlanar(color);ReleasePlanar(view);ReleasePlanar(depth);width=height=0;}
    bool Ensure(ID3D11Device* device,unsigned w,unsigned h)
    {
        if(width==w && height==h && color)return true;
        if(!w||!h)return false;
        D3D11_TEXTURE2D_DESC desc={};
        desc.Width=w;desc.Height=h;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        Target next;ID3D11Texture2D* texture=nullptr;
        HRESULT hr=device->CreateTexture2D(&desc,nullptr,&texture);
        if(SUCCEEDED(hr))hr=device->CreateRenderTargetView(texture,nullptr,&next.color);
        if(SUCCEEDED(hr))hr=device->CreateShaderResourceView(texture,nullptr,&next.view);
        ReleasePlanar(texture);
        desc.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;desc.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        if(SUCCEEDED(hr))hr=device->CreateTexture2D(&desc,nullptr,&texture);
        if(SUCCEEDED(hr))hr=device->CreateDepthStencilView(texture,nullptr,&next.depth);
        ReleasePlanar(texture);
        if(FAILED(hr)){next.Clear();return false;}
        Clear();next.width=w;next.height=h;*this=next;return true;
    }
};
struct DrawRecord
{
    Fbox bounds;
    ID3D11Buffer* vb;
    ID3D11Buffer* ib;
    ID3D11InputLayout* layout;
    NativeTextureDX11* texture;
    unsigned stride,firstIndex,indexCount,baseVertex;
    bool twoSided;
    auto Key() const {return std::make_tuple(twoSided,texture,layout,vb,ib,stride,firstIndex,indexCount,baseVertex);}
};
struct Prepared
{
    DrawRecord draw;
    Instance instance;
};
}

struct NativeWaterPlanarDX11::Impl
{
    NativeWorldScene& scene;
    NativeDeviceDX11& owner;
    NativeRenderResourcesDX11& core;
    Target target;
    ID3D11VertexShader* vs=nullptr;
    ID3D11PixelShader* ps=nullptr;
    ID3DBlob* signature=nullptr;
    ID3D11Buffer* frame=nullptr;
    ID3D11Buffer* instances=nullptr;
    ID3D11SamplerState* sampler=nullptr;
    ID3D11RasterizerState* singleSided=nullptr;
    ID3D11RasterizerState* doubleSided=nullptr;
    std::map<LayoutKey,ID3D11InputLayout*> layouts;
    std::vector<DrawRecord> draws;
    bool prepared=false,failed=false;
    Impl(NativeWorldScene& s,NativeDeviceDX11& d,NativeRenderResourcesDX11& c):scene(s),owner(d),core(c){}
    void Unload()
    {
        prepared=failed=false;draws.clear();ReleasePlanar(instances);target.Clear();
    }
    void Reset()
    {
        Unload();
        for(auto& l:layouts)ReleasePlanar(l.second);
        layouts.clear();ReleasePlanar(vs);ReleasePlanar(ps);ReleasePlanar(signature);
        ReleasePlanar(frame);ReleasePlanar(sampler);ReleasePlanar(singleSided);ReleasePlanar(doubleSided);
    }
    bool Initialize(ID3D11Device* dev)
    {
        if(frame)return true;
        std::string error;ID3DBlob* pixel=nullptr;
        HRESULT hr=CompileCapture("captureVS","vs_4_0",&signature,error);
        if(SUCCEEDED(hr))hr=CompileCapture("capturePS","ps_4_0",&pixel,error);
        if(SUCCEEDED(hr))hr=dev->CreateVertexShader(signature->GetBufferPointer(),signature->GetBufferSize(),nullptr,&vs);
        if(SUCCEEDED(hr))hr=dev->CreatePixelShader(pixel->GetBufferPointer(),pixel->GetBufferSize(),nullptr,&ps);
        ReleasePlanar(pixel);
        D3D11_RASTERIZER_DESC raster={};
        raster.FillMode=D3D11_FILL_SOLID;raster.DepthClipEnable=TRUE;
        // One mirror of the player view reverses triangle winding.
        raster.CullMode=D3D11_CULL_BACK;raster.FrontCounterClockwise=TRUE;
        if(SUCCEEDED(hr))hr=dev->CreateRasterizerState(&raster,&singleSided);
        raster.CullMode=D3D11_CULL_NONE;
        if(SUCCEEDED(hr))hr=dev->CreateRasterizerState(&raster,&doubleSided);
        D3D11_SAMPLER_DESC s={};s.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_WRAP;
        s.MaxLOD=D3D11_FLOAT32_MAX;s.MaxAnisotropy=1;s.ComparisonFunc=D3D11_COMPARISON_NEVER;
        if(SUCCEEDED(hr))hr=dev->CreateSamplerState(&s,&sampler);
        D3D11_BUFFER_DESC cb={};cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;cb.ByteWidth=sizeof(FrameConstants);
        if(SUCCEEDED(hr))hr=dev->CreateBuffer(&cb,nullptr,&frame);
        if(FAILED(hr)){Msg("! R4 planar reflection initialization (0x%08x): %s",hr,error.c_str());Reset();return false;}
        return true;
    }
    ID3D11InputLayout* Layout(ID3D11Device* dev,const LayoutKey& key)
    {
        auto found=layouts.find(key);
        if(found!=layouts.end())return found->second;
        D3D11_INPUT_ELEMENT_DESC elements[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,key.pos,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"NORMAL",0,key.normalFormat,0,key.normal,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,key.uvFormat,0,key.uv,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"INSTANCE",0,DXGI_FORMAT_R32G32B32A32_FLOAT,1,0,D3D11_INPUT_PER_INSTANCE_DATA,1},
            {"INSTANCE",1,DXGI_FORMAT_R32G32B32A32_FLOAT,1,16,D3D11_INPUT_PER_INSTANCE_DATA,1},
            {"INSTANCE",2,DXGI_FORMAT_R32G32B32A32_FLOAT,1,32,D3D11_INPUT_PER_INSTANCE_DATA,1},
            {"INSTANCE",3,DXGI_FORMAT_R32G32B32A32_FLOAT,1,48,D3D11_INPUT_PER_INSTANCE_DATA,1},
            {"INSTANCE",4,DXGI_FORMAT_R32_FLOAT,1,64,D3D11_INPUT_PER_INSTANCE_DATA,1}};
        ID3D11InputLayout* layout=nullptr;
        HRESULT hr=dev->CreateInputLayout(elements,8,signature->GetBufferPointer(),signature->GetBufferSize(),&layout);
        if(FAILED(hr))Msg("! R4 planar reflection input layout 0x%08x",hr);
        layouts[key]=layout;return layout;
    }
    void AddMesh(ID3D11Device* dev,const IRender_Visual& visual,const native_model::VisualData& data,std::vector<Prepared>& records)
    {
        if(!data.has_mesh || data.skin.format || !data.mesh.vertices || !data.mesh.indices)return;
        auto& materials=scene.Materials();
        const auto* e=materials.Lookup(data,1);
        if(!e)e=materials.Lookup(data,0);
        if(!e || e->priority/2 || e->strict || e->wallmark || e->distort)return;
        const auto* material=materials.ElementRecordById(e->id);
        if(!material || material->passes.empty())return;
        const auto& pass=*material->passes.front();
        if(!pass.recipe || !pass.state.z_write || pass.state.blend)return;
        NativeTextureDX11* texture=pass.textures[unsigned(NativeWorldTextureSlotDX11::Base)];
        if(!texture)return;
        const auto& source=pass.recipe->passes[pass.pass];
        if(source.pixel_shader.find("deffer_")!=0)return;
        const bool alpha=source.pixel_shader.find("_aref")!=std::string::npos || pass.state.alpha_test;
        const auto& mesh=data.mesh;
        LayoutKey key;
        if(!Description(*mesh.vertices,key))return;
        auto* layout=Layout(dev,key);
        if(!layout)return;
        NativeWorldMeshBindingDX11 bound;std::string error;
        auto& draw=scene.DrawContext();
        if(!draw.LevelMesh(mesh,bound,error))return;
        Prepared record={};auto& r=record.draw;
        r.vb=draw.GPU().BorrowedVertexBuffer(*bound.vertices);r.ib=draw.GPU().BorrowedIndexBuffer(*bound.indices);
        if(!r.vb || !r.ib)return;
        r.bounds=visual.vis.box;r.layout=layout;r.texture=texture;r.stride=mesh.vertices->stride;
        r.firstIndex=mesh.first_index;r.indexCount=mesh.primitive_count*3;r.baseVertex=mesh.first_vertex;
        if(data.slides && !data.slides->windows.empty())
        {
            const auto& lod=data.slides->windows[data.slides->windows.size()/2];
            r.firstIndex+=lod.offset;r.indexCount=3u*lod.triangles;
        }
        if(!r.indexCount)return;
        const bool tree=data.type==MT_TREE_ST || data.type==MT_TREE_PM;
        // Foliage cards can be viewed from their back in the mirrored frustum.
        r.twoSided=alpha;
        Instance& ins=record.instance;
        Fmatrix world;world.identity();
        if(tree)std::memcpy(&world,data.tree.transform,sizeof(world));
        for(unsigned a=0;a<3;++a)for(unsigned b=0;b<4;++b)ins.rows[a][b]=world.m[b][a];
        ins.material[0]=key.uvFormat==DXGI_FORMAT_R16G16_SNORM?(tree?16.f:32.f):1.f;
        ins.material[1]=pass.state.alpha_test?pass.state.alpha_ref/255.f:(alpha?200.f/255.f:-1.f);
        ins.material[2]=key.normalFormat==DXGI_FORMAT_R8G8B8A8_UNORM?1.f:0.f;
        ins.material[3]=tree?data.tree.scale[3]*ps_r__Tree_SBC*1.3333f:1.f;
        ins.hemiBias=tree?data.tree.bias[3]*ps_r__Tree_SBC*1.3333f:0.f;
        records.push_back(record);
    }
    bool PrepareLevel()
    {
        if(prepared || failed || !scene.Ready())return prepared;
        auto* dev=owner.BorrowedView().device;
        if(!dev)return false;
        if(!Initialize(dev)){failed=true;return false;}
        std::vector<Prepared> records;
        std::vector<IRender_Visual*> stack(scene.Level().Visuals().begin(),scene.Level().Visuals().end());
        std::set<IRender_Visual*> visited;
        while(!stack.empty())
        {
            auto* visual=stack.back();stack.pop_back();
            if(!visual || !visited.insert(visual).second)continue;
            if(auto* ownerData=NativeVisualData(visual))AddMesh(dev,*visual,ownerData->Data(),records);
            if(auto* hierarchy=dynamic_cast<FHierrarhyVisual*>(visual))
                stack.insert(stack.end(),hierarchy->children.begin(),hierarchy->children.end());
        }
        std::sort(records.begin(),records.end(),[](const Prepared& a,const Prepared& b){return a.draw.Key()<b.draw.Key();});
        if(!records.empty())
        {
            std::vector<Instance> data;data.reserve(records.size());draws.reserve(records.size());
            for(const auto& r:records){data.push_back(r.instance);draws.push_back(r.draw);}
            D3D11_BUFFER_DESC d={};d.ByteWidth=UINT(sizeof(Instance)*data.size());
            d.BindFlags=D3D11_BIND_VERTEX_BUFFER;d.Usage=D3D11_USAGE_IMMUTABLE;
            D3D11_SUBRESOURCE_DATA src={data.data(),0,0};
            HRESULT hr=dev->CreateBuffer(&d,&src,&instances);
            if(FAILED(hr)){Msg("! R4 planar reflection instance buffer 0x%08x",hr);draws.clear();failed=true;return false;}
        }
        prepared=true;
        if(strstr(Core.Params,"-r4_water_profile"))Msg("* R4 planar reflection static index: %u meshes",unsigned(draws.size()));
        return true;
    }
    bool Capture(const Fmatrix& matrix,float plane,unsigned width,unsigned height)
    {
        auto device=owner.BorrowedView();
        if(!device.context || !g_pGamePersistent || !PrepareLevel() ||
            !target.Ensure(device.device,width,height))return false;
        auto* ctx=device.context;
        ID3D11RenderTargetView* oldColor[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]={};
        ID3D11DepthStencilView* oldDepth=nullptr;
        ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,oldColor,&oldDepth);
        unsigned viewportCount=D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
        D3D11_VIEWPORT oldViewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
        ctx->RSGetViewports(&viewportCount,oldViewports);
        ID3D11ShaderResourceView* nullSrv=nullptr;
        ctx->PSSetShaderResources(16,1,&nullSrv);
        ctx->OMSetRenderTargets(1,&target.color,target.depth);
        const float clear[4]={};
        ctx->ClearRenderTargetView(target.color,clear);
        ctx->ClearDepthStencilView(target.depth,D3D11_CLEAR_DEPTH,1.f,0);
        D3D11_VIEWPORT vp={0,0,float(width),float(height),0,1};
        ctx->RSSetViewports(1,&vp);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        ctx->OMSetDepthStencilState(nullptr,0);
        ctx->GSSetShader(nullptr,nullptr,0);ctx->HSSetShader(nullptr,nullptr,0);ctx->DSSetShader(nullptr,nullptr,0);
        ctx->VSSetShader(vs,nullptr,0);ctx->PSSetShader(ps,nullptr,0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetConstantBuffers(0,1,&frame);ctx->PSSetSamplers(0,1,&sampler);

        const auto& env=g_pGamePersistent->Environment().CurrentEnv;
        const auto& sun=scene.Lights().Checked(*scene.Lights().sun_adapted);
        FrameConstants constants={};constants.viewProjection=matrix;
        constants.sunPlane.set(sun.direction.x,sun.direction.y,sun.direction.z,plane);
        constants.sunColor.set(sun.color.r,sun.color.g,sun.color.b,0);
        constants.ambient.set(env.ambient.x,env.ambient.y,env.ambient.z,0);constants.ambient.mul(2.f*ps_r2_sun_lumscale_amb);
        constants.hemisphere.set(env.hemi_color.x,env.hemi_color.y,env.hemi_color.z,0);constants.hemisphere.mul(ps_r2_sun_lumscale_hemi);
        ctx->UpdateSubresource(frame,0,nullptr,&constants,0,0);

        Fmatrix clip=matrix;CFrustum frustum;frustum.CreateFromMatrix(clip,FRUSTUM_P_ALL);
        const unsigned instStride=sizeof(Instance),offset=0;
        ctx->IASetVertexBuffers(1,1,&instances,&instStride,&offset);
        const DrawRecord* last=nullptr;
        auto visible=[&](const DrawRecord& r){
            if(r.bounds.max.y<plane-.015f)return false;
            u32 mask=frustum.getMask();
            return frustum.testAABB(&r.bounds.min.x,mask)!=fcvNone;
        };
        for(unsigned i=0;i<draws.size();)
        {
            const unsigned first=i++;
            const DrawRecord& r=draws[first];
            if(!visible(r))continue;
            // Identical tree instances can share one draw across adjacent visible slots.
            while(i<draws.size() && r.Key()==draws[i].Key() && visible(draws[i]))++i;
            if(!last || r.twoSided!=last->twoSided)ctx->RSSetState(r.twoSided?doubleSided:singleSided);
            if(!last || r.layout!=last->layout)ctx->IASetInputLayout(r.layout);
            if(!last || r.ib!=last->ib)ctx->IASetIndexBuffer(r.ib,DXGI_FORMAT_R16_UINT,0);
            if(!last || r.vb!=last->vb || r.stride!=last->stride)ctx->IASetVertexBuffers(0,1,&r.vb,&r.stride,&offset);
            if(!last || r.texture!=last->texture)
            {
                core.PrepareTexture(*r.texture,Device.dwTimeContinual);
                auto* texture=core.TextureView(*r.texture);
                ctx->PSSetShaderResources(0,1,&texture);
            }
            ctx->DrawIndexedInstanced(r.indexCount,i-first,r.firstIndex,INT(r.baseVertex),first);
            last=&r;
        }
        ID3D11Buffer* nullBuffer=nullptr;
        ctx->IASetVertexBuffers(1,1,&nullBuffer,&instStride,&offset);
        ctx->PSSetShaderResources(0,1,&nullSrv);
        ctx->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,oldColor,oldDepth);
        for(auto*& view:oldColor)ReleasePlanar(view);
        ReleasePlanar(oldDepth);
        ctx->RSSetViewports(viewportCount,oldViewports);
        core.InvalidateBindings();scene.DrawContext().GPU().InvalidateBindings();
        return true;
    }
};

NativeWaterPlanarDX11::NativeWaterPlanarDX11(NativeWorldScene& scene,NativeDeviceDX11& device,NativeRenderResourcesDX11& core)
    :impl_(new Impl(scene,device,core)){}
NativeWaterPlanarDX11::~NativeWaterPlanarDX11(){impl_->Reset();delete impl_;}
bool NativeWaterPlanarDX11::PrepareLevel(){return impl_->PrepareLevel();}
bool NativeWaterPlanarDX11::Capture(const Fmatrix& viewProjection,float waterY,unsigned width,unsigned height)
{return impl_->Capture(viewProjection,waterY,width,height);}
ID3D11ShaderResourceView* NativeWaterPlanarDX11::View() const{return impl_->target.view;}
void NativeWaterPlanarDX11::Unload(){impl_->Unload();}
void NativeWaterPlanarDX11::Reset(){impl_->Reset();}
