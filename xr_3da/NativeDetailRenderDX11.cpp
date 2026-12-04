// Engine bridge: normal engine/PCH exception policy. Pure GPU owner is separate.
#include "stdafx.h"
#include "NativeDetailRenderDX11.h"
#include "NativeDetailDrawSource.h"
#include "NativeRenderStartup.h"
#include "RenderBackendStatistics.h"
#include <cstddef>

struct NativeDetailRenderDX11::Impl
{
    NativeWorldDetailsDX11& gpu;NativeWorldMaterialSet& materials;INativeDetailFrameDX11& frame;
    struct Binding{NativeWorldDetailMaterialDX11* gpu;const NativeWorldMaterialSet::PassRecord* passes[2];};
    xr_map<NativeDetailModel*,Binding> bindings;
    xr_vector<NativeWorldDetailsDX11::Instance> instances;
    Impl(NativeWorldDetailsDX11&g,NativeWorldMaterialSet&m,INativeDetailFrameDX11&f):gpu(g),materials(m),frame(f){}
    static int Floor(float value){return iFloor(value);}
};
NativeDetailRenderDX11::NativeDetailRenderDX11(NativeWorldDetailsDX11&g,NativeWorldMaterialSet&m,INativeDetailFrameDX11&f):impl_(new Impl(g,m,f)){}
NativeDetailRenderDX11::~NativeDetailRenderDX11(){R_ASSERT(impl_->bindings.empty());xr_delete(impl_);}
void NativeDetailRenderDX11::CreateMaterial(NativeDetailModel& model,const char* shader,const char* texture)
{
    R_ASSERT(impl_->bindings.find(&model)==impl_->bindings.end());
    native_model::VisualData data;data.texture_override=true;data.shader=shader;data.texture=texture;
    std::string error;R_ASSERT2(impl_->materials.Prepare(data,error),error.c_str());
    const NativeWorldMaterialSet::PassRecord* passes[2]={};
    for(unsigned i=0;i<2;++i){const auto* element=impl_->materials.Lookup(data,i);R_ASSERT2(element,"Native Details requires both authored E0/E1 elements");
        const auto* record=impl_->materials.ElementRecordById(element->id);R_ASSERT(record&&record->passes.size()==1);passes[i]=record->passes[0];}
    NativeWorldDetailMaterialDX11* binding=nullptr;
    R_CHK(impl_->gpu.CreateMaterial(*passes[0],*passes[1],binding));impl_->bindings[&model]={binding,{passes[0],passes[1]}};
}
void NativeDetailRenderDX11::DestroyMaterial(NativeDetailModel& model)
{
    auto i=impl_->bindings.find(&model);if(i==impl_->bindings.end())return;
    impl_->gpu.DestroyMaterial(i->second.gpu);impl_->bindings.erase(i);
}
void NativeDetailRenderDX11::LoadModels(NativeDetailManager& manager)
{
    static_assert(sizeof(NativeDetailModel::fvfVertexIn)==20,"source detail vertex size");
    static_assert(offsetof(NativeDetailModel::fvfVertexIn,u)==12,"source detail UV offset");
    static_assert(offsetof(NativeDetailModel::fvfVertexIn,v)==16,"source detail UV offset");
    R_ASSERT2(manager.source_caps.geometry_major>=1,"Native Details software mode is outside hardware source profile");
    xr_vector<NativeWorldDetailsDX11::Model> models;
    for(auto* m:manager.objects){auto i=impl_->bindings.find(m);R_ASSERT(i!=impl_->bindings.end());
        NativeWorldDetailsDX11::Model model;model.vertices=m->vertices;model.indices=m->indices;
        model.vertex_count=m->number_vertices;model.index_count=m->number_indices;
        model.minimum_y=m->bv_bb.min.y;model.maximum_y=m->bv_bb.max.y;model.material=i->second.gpu;models.push_back(model);}
    R_CHK(impl_->gpu.LoadModels(models.data(),u32(models.size()),&Impl::Floor));
    for(u32 id=0;id<models.size();++id){
        const auto mesh=impl_->gpu.FarModel(id);
        manager.far_mesh[id]={mesh.vertices,mesh.triangles};
    }
}
void NativeDetailRenderDX11::UnloadModels(NativeDetailManager&)
{
    impl_->gpu.UnloadModels();
    xr_vector<NativeWorldDetailsDX11::Instance>().swap(impl_->instances);
}
void NativeDetailRenderDX11::Render(NativeDetailManager& manager)
{
    struct Host
    {
        typedef Fvector4 Vector;
        NativeWorldDetailsDX11& gpu;Impl& impl;NativeDetailManager& manager;NativeWorldDetailsDX11::Batch batch;
        float time,anisotropy,ambient;
        explicit Host(Impl& owner,NativeDetailManager& m):gpu(owner.gpu),impl(owner),manager(m){}
        float PiTimesTwo()const{return PI_MUL_2;}
        float Time()const{return time;}
        float LightAnisotropy()const{return anisotropy;}
        float LightAmbient()const{return ambient;}
        float Sin(float x)const{return _sin(x);}float Cos(float x)const{return _cos(x);}
        void Constants(float a,float b,float c,float d){batch.consts[0]=a;batch.consts[1]=b;batch.consts[2]=c;batch.consts[3]=d;}
        void Wave(const Vector& v){CopyMemory(batch.wave,&v,sizeof(v));}
        void Direction(const Vector& v){CopyMemory(batch.direction,&v,sizeof(v));}
        void StillTransform(){} // Shader has no xform binding; current WV/WVP already explicit.
        void ResetVisibleStatistic(){Device.Statistic->RenderDUMP_DT_Count=0;}
        void Material(unsigned model,unsigned element){auto i=impl.bindings.find(manager.objects[model]);R_ASSERT(i!=impl.bindings.end());
            float material[4];impl.frame.ApplyMaterial(*i->second.passes[element],material);R_CHK(gpu.SetMaterial(material));}
        void DrawMesh(unsigned model,unsigned element,unsigned first,unsigned count,unsigned vertices,unsigned primitives,bool farLod){
            R_CHK(gpu.Draw(model,element,first,count,batch,farLod));
            Device.Statistic->RenderDUMP_DT_Count+=count;
            auto&s=NativeStatisticsDX11();++s.calls;s.verts+=vertices;s.polys+=primitives;s.r.s_details.add(vertices);
        }
        void Draw(unsigned model,unsigned element,unsigned first,unsigned count,unsigned vertices,unsigned primitives){
            const unsigned lodCount=element==1 ? manager.FarLodCount(model) : 0;
            if(!lodCount){
                DrawMesh(model,element,first,count,vertices,primitives,false);
                return;
            }
            const unsigned fullCount=count-lodCount;
            if(fullCount){
                const auto& object=*manager.objects[model];
                DrawMesh(model,element,first,fullCount,vertices-lodCount*object.number_vertices,
                    primitives-lodCount*(object.number_indices/3),false);
            }
            const auto& mesh=manager.far_mesh[model];
            DrawMesh(model,element,first+fullCount,lodCount,lodCount*mesh.vertices,lodCount*mesh.triangles,true);
        }
    } host(*impl_,manager);
    NativeWorldDetailsDX11::Frame frame;impl_->frame.Frame(frame,host.time,host.anisotropy,host.ambient);
    R_CHK(impl_->gpu.Begin(frame));
    native_detail_draw::Range ranges[3][NativeDetailManager::max_objects];
    const unsigned count=native_detail_draw::Collect(manager,impl_->instances,ranges);
    R_CHK(impl_->gpu.UploadInstances(impl_->instances.data(),count));
    native_detail_draw::Render(manager,host,ranges);
    R_CHK(impl_->gpu.End());
}
