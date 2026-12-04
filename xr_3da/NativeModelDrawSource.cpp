#include "stdafx.h"
#include "NativeModelDrawSource.h"
#include "SkeletonX.h"
#include "fmesh.h"
#include "xrRender/FTreeVisual.h"
#include <cstring>

namespace
{
void MatrixRows(float* out, const Fmatrix& m, u32 rows)
{
    for(u32 row=0;row<rows;++row)for(u32 column=0;column<4;++column)
        out[row*4+column]=m.m[column][row];
}
void Vector(float* out, const Fvector4& v) {std::memcpy(out,&v,4*sizeof(float));}
}
void NativeModelMatrices(const Fmatrix& world,const Fmatrix& view,
                         const Fmatrix& projection,NativeWorldConstantsDX11& out)
{
    Fmatrix world_view,view_projection,world_view_projection;
    world_view.mul_43(view,world);
    view_projection.mul(projection,view);
    world_view_projection.mul(projection,world_view);
    MatrixRows(out.world,world,3);MatrixRows(out.view,view,3);
    MatrixRows(out.projection,projection,4);MatrixRows(out.world_view,world_view,3);
    MatrixRows(out.view_projection,view_projection,4);
    MatrixRows(out.world_view_projection,world_view_projection,4);
}
void NativeTreeFrameCache::Apply(const NativeTreeFrameInput& frame,
    const native_model::TreeData& tree,const Fmatrix& view,NativeWorldConstantsDX11& out)
{
    if(frame_!=frame.frame)
    {
        frame_=frame.frame;
        const float rotation=PI_MUL_2*frame.time_global/frame.wind_rotation;
        wind_.set(_sin(rotation),0,_cos(rotation),0);wind_.normalize();wind_.mul(frame.wind_amplitude);
        scale_=1.f/float(FTreeVisual_quant);
        wave_.set(frame.wave.x,frame.wave.y,frame.wave.z,frame.time_global*frame.wind_speed);
        wave_.div(PI_MUL_2);
    }
    Fmatrix transform,view_transform;std::memcpy(&transform,tree.transform,sizeof(transform));
    view_transform.mul_43(view,transform);
    MatrixRows(out.tree_transform,transform,3);MatrixRows(out.tree_view_transform,view_transform,3);
    out.tree_consts[0]=scale_;out.tree_consts[1]=scale_;out.tree_consts[2]=0;out.tree_consts[3]=0;
    Vector(out.tree_wave,wave_);Vector(out.tree_wind,wind_);
    float s=frame.brightness;s*=1.3333f;
    for(u32 i=0;i<4;++i){out.tree_scale[i]=s*tree.scale[i];out.tree_bias[i]=s*tree.bias[i];}
    out.tree_sun[0]=s*tree.scale[4];out.tree_sun[1]=s*tree.bias[4];out.tree_sun[2]=out.tree_sun[3]=0;
}
void NativeModelSkinWorld(const native_model::SkinData& skin,CKinematics& parent,
                          const Fmatrix& submitted_world,Fmatrix& out)
{
    if(skin.mode==native_model::SkinMode::Single)
        out.mul_43(submitted_world,parent.LL_GetTransform_R(skin.single_bone));
    else out.set(submitted_world);
}
u32 NativeModelBoneRows(const native_model::SkinData& skin,CKinematics& parent,
                        float* out,u32 capacity_rows)
{
    if(skin.mode!=native_model::SkinMode::OneBone&&skin.mode!=native_model::SkinMode::TwoBones)return 0;
    const u32 rows=skin.bone_count*3;R_ASSERT(out&&rows<=capacity_rows);
    for(u32 bone=0;bone<skin.bone_count;++bone)MatrixRows(out+bone*12,parent.LL_GetTransform_R(u16(bone)),3);
    return rows;
}
u32 NativeModelSoftwareSkin(const native_model::SkinData& skin,CKinematics& parent,u32 count,
                           NativeModelSkinCache& cache,INativeModelSkinStream& stream)
{
    R_ASSERT(skin.mode==native_model::SkinMode::Software&&count<=skin.count);
    u32 offset=cache.vertex_offset;
    if(cache.discard_id!=stream.DiscardId()||count>=cache.vertex_count)
    {
        vertRender* destination=stream.Lock(count,sizeof(vertRender),offset);
        R_ASSERT(destination||!count);
        cache.discard_id=stream.DiscardId();cache.vertex_count=count;cache.vertex_offset=offset;
        if(skin.format==OGF_VERTEXFORMAT_FVF_1L)
            PSGP.skin1W(destination,const_cast<vertBoned1W*>(reinterpret_cast<const vertBoned1W*>(skin.source_vertices.data())),count,&parent.LL_GetBoneInstance(0));
        else
        {
            R_ASSERT(skin.format==OGF_VERTEXFORMAT_FVF_2L);
            PSGP.skin2W(destination,const_cast<vertBoned2W*>(reinterpret_cast<const vertBoned2W*>(skin.source_vertices.data())),count,&parent.LL_GetBoneInstance(0));
        }
        stream.Unlock(count,sizeof(vertRender));
    }
    return offset;
}
