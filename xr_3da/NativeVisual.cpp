#include "stdafx.h"
#include "NativeVisual.h"
#include "NativeModelPool.h"
#include "FHierrarhyVisual.h"
#include "SkeletonAnimated.h"
#include "SkeletonX.h"
#include "EnnumerateVertices.h"
#include "xrRender/cl_intersect.h"
#include "fmesh.h"
#include <cstring>

const native_model::VisualData& NativeVisualOwner::Data() const { R_ASSERT(data_); return *data_; }
NativeVisualOwner::~NativeVisualOwner() { if(self_)pool_.Renderer().ForgetVisual(self_); }
NativeVisualOwner* NativeVisualData(IRender_Visual* v) { return dynamic_cast<NativeVisualOwner*>(v); }
const NativeVisualOwner* NativeVisualData(const IRender_Visual* v) { return dynamic_cast<const NativeVisualOwner*>(v); }
void NativeVisualOwner::LoadData(IRender_Visual& visual, const char* name, IReader* reader, u32 flags)
{
    R_ASSERT2(flags == 0, "Native visual partial GPU load flags are not a data-loading contract");
    data_ = pool_.Decode(reader);
    self_ = &visual;
    const auto& d = Data(); visual.Type = d.type;
    visual.vis.box.min.set(d.bounds.minimum.x,d.bounds.minimum.y,d.bounds.minimum.z);
    visual.vis.box.max.set(d.bounds.maximum.x,d.bounds.maximum.y,d.bounds.maximum.z);
    visual.vis.sphere.P.set(d.bounds.center.x,d.bounds.center.y,d.bounds.center.z);
    visual.vis.sphere.R = d.bounds.radius;
    R_ASSERT2(!visual.shader, "Native visual must not own a legacy shader");
#ifdef DEBUG
    visual.dbg_name = name;
#else
    (void)name;
#endif
}
void NativeVisualOwner::CopyData(IRender_Visual& destination, IRender_Visual* visual)
{
    const auto* owner = NativeVisualData(visual); R_ASSERT(owner);
    data_ = owner->data_;
    self_ = &destination;
    skin_cache_ = owner->skin_cache_;
}
void NativeVisualOwner::DrawMesh(IRender_Visual& visual, float lod, int& last_lod, CKinematics* parent)
{
    const auto& data = Data();
    const bool skin = data.skin.format != 0;
    const bool fast = !skin && data.has_fast_mesh && pool_.Renderer().ShadowPhase();
    const auto& mesh = fast ? data.fast_mesh : data.mesh;
    const auto& slides = fast ? data.fast_slides : data.slides;
    NativeModelDrawRange range{&mesh,mesh.first_vertex,mesh.vertex_count,mesh.first_index,mesh.primitive_count*3,fast};
    if (skin) { range.first_vertex = 0; range.first_index = 0; }
    if (slides)
    {
        int id = last_lod;
        if (fast) id = iFloor((1.f-clampr(lod,0.f,1.f))*float(slides->windows.size()-1)+.5f);
        else if (lod >= 0.f)
        {
            // FTreeVisual_PM does not clamp its source LOD; FProgressive and
            // CSkeletonX_PM do. Preserve this distinction.
            if (data.type != MT_TREE_PM) clamp(lod,0.f,1.f);
            id = iFloor((1.f-lod)*float(slides->windows.size()-1)+.5f); last_lod = id;
        }
        R_ASSERT(id >= 0 && static_cast<std::size_t>(id) < slides->windows.size());
        const auto& sw = slides->windows[id]; range.vertex_count = sw.vertices;
        range.first_index = (skin?0:mesh.first_index)+sw.offset; range.index_count = sw.triangles*3;
    }
    pool_.Renderer().Draw(visual,data,range,parent);
}

namespace
{
void LoadHierarchy(NativeModelPool& pool, FHierrarhyVisual& visual,
                   const std::shared_ptr<const native_model::VisualData>& data,
                   const char* name, IReader* reader)
{
    if (data->linked_children)
    {
        visual.children.resize(data->child_ids.size());
        for (std::size_t i=0;i<data->child_ids.size();++i) visual.children[i]=pool.LevelVisual(data->child_ids[i]);
        visual.bDontDelete=TRUE;
    }
    else
    {
        IReader* children=reader->open_chunk(OGF_CHILDREN);R_ASSERT(children);
        for (std::size_t i=0;i<data->children.size();++i)
        {
            IReader* child=children->open_chunk(static_cast<u32>(i));R_ASSERT(child);
            string_path short_name,child_name,number;
            strcpy_s(short_name,name);if(strext(short_name))*strext(short_name)=0;
            strconcat(sizeof(child_name),child_name,short_name,":",itoa(static_cast<int>(i+1),number,10));
            std::shared_ptr<const native_model::VisualData> alias(data,&data->children[i]);
            visual.children.push_back(pool.CreateChildDecoded(child_name,child,std::move(alias)));
            child->close();
        }
        children->close();visual.bDontDelete=FALSE;
    }
}
class NativeMeshVisual final : public IRender_Visual, public NativeVisualOwner
{
public:
    explicit NativeMeshVisual(NativeModelPool& pool):NativeVisualOwner(pool){}
    void Load(const char* n,IReader* r,u32 flags) override {LoadData(*this,n,r,flags);}
    void Copy(IRender_Visual* v) override {IRender_Visual::Copy(v);CopyData(*this,v);}
    void Release() override {IRender_Visual::Release();ReleaseData();}
    void Render(float lod) override {DrawMesh(*this,lod,last_lod_);}
private:int last_lod_=0;
};
class NativeHierarchyVisual final : public FHierrarhyVisual, public NativeVisualOwner
{
public:
    explicit NativeHierarchyVisual(NativeModelPool& pool):NativeVisualOwner(pool){}
    void Load(const char* n,IReader* r,u32 flags) override {LoadData(*this,n,r,flags);LoadHierarchy(pool_,*this,data_,n,r);}
    void Copy(IRender_Visual* v) override {FHierrarhyVisual::Copy(v);CopyData(*this,v);}
    void Release() override {FHierrarhyVisual::Release();ReleaseData();}
    // SoC FLOD::Render is empty; its visible billboards are submitted by the
    // dedicated dsgraph LOD queue, whose host calls DrawLOD explicitly.
};
template<class Base>class NativeSkeletonVisual final : public Base, public NativeVisualOwner
{
public:
    explicit NativeSkeletonVisual(NativeModelPool& pool):NativeVisualOwner(pool){}
    void Copy(IRender_Visual* v) override {Base::Copy(v);CopyData(*this,v);}
    void Release() override {Base::Release();ReleaseData();}
protected:
    void LoadRenderHierarchy(const char* n,IReader* r,u32 flags) override
    {LoadData(*this,n,r,flags);LoadHierarchy(pool_,*this,data_,n,r);}
};

struct BoneVertex
{
    Fvector position;u16 bone0,bone1;float weight;bool two;
};
class NativeSkinnedVisual final : public IRender_Visual, public NativeVisualOwner, public CSkeletonX
{
public:
    explicit NativeSkinnedVisual(NativeModelPool& pool):NativeVisualOwner(pool)
    {RenderMode=RM_SKINNING_SOFT;cache_DiscardID=cache_vCount=cache_vOffset=0;}
    CKinematics* SkeletonParent() const override {return Parent;}
    void Load(const char* n,IReader* r,u32 flags) override
    {
        LoadData(*this,n,r,flags);const auto& s=Data().skin;
        switch(s.mode)
        {
        case native_model::SkinMode::Software:
            RenderMode=RM_SKINNING_SOFT;
            // ref_smem's old API takes T*, but dock only compares/copies input.
            if(s.format==OGF_VERTEXFORMAT_FVF_1L)Vertices1W.create(crc32(s.source_vertices.data(),s.source_vertices.size()),s.count,const_cast<vertBoned1W*>(reinterpret_cast<const vertBoned1W*>(s.source_vertices.data())));
            else Vertices2W.create(crc32(s.source_vertices.data(),s.source_vertices.size()),s.count,const_cast<vertBoned2W*>(reinterpret_cast<const vertBoned2W*>(s.source_vertices.data())));
            break;
        case native_model::SkinMode::Single:RenderMode=RM_SINGLE;RMS_boneid=s.single_bone;break;
        case native_model::SkinMode::OneBone:RenderMode=RM_SKINNING_1B;RMS_bonecount=s.bone_count;break;
        case native_model::SkinMode::TwoBones:RenderMode=RM_SKINNING_2B;RMS_bonecount=s.bone_count;break;
        }
        if(!s.bones_used.empty())BonesUsed.create(crc32(s.bones_used.data(),s.bones_used.size()*2),s.bones_used.size(),const_cast<u16*>(s.bones_used.data()));
    }
    void Copy(IRender_Visual* v) override
    {IRender_Visual::Copy(v);CopyData(*this,v);auto* source=dynamic_cast<NativeSkinnedVisual*>(v);R_ASSERT(source);_Copy(source);}
    void Release() override {IRender_Visual::Release();ReleaseData();}
    void Render(float lod) override {R_ASSERT(Parent);DrawMesh(*this,lod,last_lod_,Parent);}
    void AfterLoad(CKinematics* parent,u16 index) override
    {
        CSkeletonX::AfterLoad(parent,index);const auto range=MaxRange();
        const auto& indices=Data().mesh.indices->indices;
        for(u32 n=0;n<range.second;++n)
        {
            const BoneVertex v=Vertex(indices[range.first+n]);
            Parent->LL_GetData(v.bone0).AppendFace(ChildIDX,static_cast<u16>(n/3));
            if(v.two)Parent->LL_GetData(v.bone1).AppendFace(ChildIDX,static_cast<u16>(n/3));
        }
    }
    void EnumBoneVertices(SEnumVerticesCallback& callback,u16 bone) override
    {
        const auto range=MaxRange();const auto& indices=Data().mesh.indices->indices;
        const auto& faces=Faces(bone);
        for(auto face:faces)for(u32 k=0;k<3;++k)callback(Vertex(indices[range.first+face*3+k]).position);
    }
    BOOL PickBone(Fvector& normal,float& distance,const Fvector& start,const Fvector& direction,u16 bone) override
    {
        const auto range=MaxRange();const auto& indices=Data().mesh.indices->indices;bool hit=false;
        for(auto face:Faces(bone))
        {
            Fvector p[3];for(u32 k=0;k<3;++k)Transform(Vertex(indices[range.first+face*3+k]),p[k]);
            float u,v,t=flt_max;
            if(CDB::TestRayTri(start,direction,p,u,v,t,true)&&(t>=0.f)&&(t<distance)) {normal.mknormal(p[0],p[1],p[2]);distance=t;hit=true;}
        }
        return hit;
    }
    void FillVertices(const Fmatrix& view,CSkeletonWallmark& wm,const Fvector& normal,float size,u16 bone) override
    {
        const auto range=MaxRange();const auto& indices=Data().mesh.indices->indices;
        for(auto face:Faces(bone))
        {
            Fvector p[3];CSkeletonWallmark::WMFace f;
            for(u32 k=0;k<3;++k)
            {
                const auto v=Vertex(indices[range.first+face*3+k]);f.bone_id[k][0]=v.bone0;f.bone_id[k][1]=v.bone1;
                f.weight[k]=v.weight;f.vert[k].set(v.position);Transform(v,p[k]);
            }
            Fvector test_normal;test_normal.mknormal(p[0],p[1],p[2]);const float cosine=test_normal.dotproduct(normal);
            if(cosine<EPS)continue;
            if(CDB::TestSphereTri(wm.ContactPoint(),size,p))
            {
                Fvector uv;for(u32 k=0;k<3;++k){view.transform_tiny(uv,p[k]);f.uv[k].x=(1+uv.x)*.5f;f.uv[k].y=(1-uv.y)*.5f;}
                wm.m_Faces.push_back(f);
            }
        }
    }
private:
    int last_lod_=0;
    std::pair<u32,u32> MaxRange() const
    {
        const auto& d=Data();
        if(d.slides){R_ASSERT(!d.slides->windows.empty());const auto& sw=d.slides->windows[0];return {d.mesh.first_index+sw.offset,sw.triangles*3};}
        return {d.mesh.first_index,d.mesh.index_count};
    }
    CBoneData::FacesVec& Faces(u16 bone) const
    {R_ASSERT(Parent&&ChildIDX!=u16(-1));return Parent->LL_GetData(bone).child_faces[ChildIDX];}
    BoneVertex Vertex(u16 index) const
    {
        const auto& d=Data();R_ASSERT(index<d.skin.count);BoneVertex v{};v.two=d.skin.format==OGF_VERTEXFORMAT_FVF_2L;
        if(d.skin.mode==native_model::SkinMode::Software)
        {
            if(v.two){vertBoned2W s;std::memcpy(&s,d.skin.source_vertices.data()+index*sizeof(s),sizeof(s));v.position=s.P;v.bone0=s.matrix0;v.bone1=s.matrix1;v.weight=s.w;}
            else{vertBoned1W s;std::memcpy(&s,d.skin.source_vertices.data()+index*sizeof(s),sizeof(s));v.position=s.P;v.bone0=static_cast<u16>(s.matrix);v.bone1=v.bone0;}
        }
        else
        {
            const auto* bytes=d.mesh.vertices->bytes.data()+std::size_t(index)*d.mesh.vertices->stride;
            s16 position[4];std::memcpy(position,bytes,8);v.position.set(float(position[0])/(32767.f/12.f),float(position[1])/(32767.f/12.f),float(position[2])/(32767.f/12.f));
            u32 normal;std::memcpy(&normal,bytes+8,4);
            if(v.two){s16 bones[2];std::memcpy(bones,bytes+24,4);v.bone0=u16(bones[0])/3;v.bone1=u16(bones[1])/3;v.weight=float(normal>>24)/255.f;}
            else{v.bone0=u16(normal>>24)/3;v.bone1=v.bone0;}
        }
        return v;
    }
    void Transform(const BoneVertex& v,Fvector& p) const
    {
        if(v.two){Fvector p0,p1;Parent->LL_GetBoneInstance(v.bone0).mRenderTransform.transform_tiny(p0,v.position);Parent->LL_GetBoneInstance(v.bone1).mRenderTransform.transform_tiny(p1,v.position);p.lerp(p0,p1,v.weight);}
        else Parent->LL_GetBoneInstance(v.bone0).mRenderTransform.transform_tiny(p,v.position);
    }
    // Legacy protected GPU helpers are never called: the public CSkeletonX
    // contract above consumes immutable CPU storage and current bone transforms.
    void _Load_hw(Fvisual&,void*) override {FATAL("NativeSkinnedVisual: legacy _Load_hw is not a native operation");}
    void _CollectBoneFaces(Fvisual*,u32,u32) override {FATAL("NativeSkinnedVisual: use CPU AfterLoad");}
    void _FillVerticesHW1W(const Fmatrix&,CSkeletonWallmark&,const Fvector&,float,Fvisual*,u16*,CBoneData::FacesVec&) override {FATAL("NativeSkinnedVisual: use CPU FillVertices");}
    void _FillVerticesHW2W(const Fmatrix&,CSkeletonWallmark&,const Fvector&,float,Fvisual*,u16*,CBoneData::FacesVec&) override {FATAL("NativeSkinnedVisual: use CPU FillVertices");}
    void _FillVertices(const Fmatrix&,CSkeletonWallmark&,const Fvector&,float,Fvisual*,u16,u32,u32) override {FATAL("NativeSkinnedVisual: use CPU FillVertices");}
    BOOL _PickBoneHW1W(Fvector&,float&,const Fvector&,const Fvector&,Fvisual*,u16*,CBoneData::FacesVec&) override {FATAL("NativeSkinnedVisual: use CPU PickBone");return FALSE;}
    BOOL _PickBoneHW2W(Fvector&,float&,const Fvector&,const Fvector&,Fvisual*,u16*,CBoneData::FacesVec&) override {FATAL("NativeSkinnedVisual: use CPU PickBone");return FALSE;}
    BOOL _PickBone(Fvector&,float&,const Fvector&,const Fvector&,Fvisual*,u16,u32,u32) override {FATAL("NativeSkinnedVisual: use CPU PickBone");return FALSE;}
};
}
IRender_Visual* CreateNativeVisual(NativeModelPool& pool,u32 type)
{
    switch(type)
    {
    case MT_NORMAL:case MT_PROGRESSIVE:case MT_TREE_ST:case MT_TREE_PM:return new NativeMeshVisual(pool);
    case MT_HIERRARHY:case MT_LOD:return new NativeHierarchyVisual(pool);
    case MT_SKELETON_ANIM:return new NativeSkeletonVisual<CKinematicsAnimated>(pool);
    case MT_SKELETON_RIGID:return new NativeSkeletonVisual<CKinematics>(pool);
    case MT_SKELETON_GEOMDEF_PM:case MT_SKELETON_GEOMDEF_ST:return new NativeSkinnedVisual(pool);
    default:FATAL("Native model visual type requires its own particle/effect owner");return nullptr;
    }
}
