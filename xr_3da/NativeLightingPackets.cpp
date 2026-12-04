#include "stdafx.h"
#include "NativeLightingPackets.h"
#include "Frustum.h"
#include <cstring>

namespace native_lighting {namespace {
Fmatrix Read(const Matrix& m){Fmatrix r;std::memcpy(&r,&m,64);return r;}
Fvector Read(const Vec3& v){Fvector r;std::memcpy(&r,&v,12);return r;}
void Rows(float* out,const Fmatrix& m,u32 rows=4)
{for(u32 r=0;r<rows;++r)for(u32 c=0;c<4;++c)out[r*4+c]=m.m[c][r];}
void Vector(float* out,const Fvector& v,float w){out[0]=v.x;out[1]=v.y;out[2]=v.z;out[3]=w;}
Fmatrix SunShadowRows(const Fmatrix& view,const Matrix& combine,u32 map_size,float range,float bias,
    const Fvector* far_direction,float tsm_bias,float out[16])
{
    float texel=.5f/float(map_size);
    Fmatrix adjust={.5f,0,0,0,0,-.5f,0,0,0,0,range,0,.5f+texel,.5f+texel,bias,1};
    FPU::m64r();
    Fmatrix inverse,project,shadow;
    inverse.invert(view);project.mul(adjust,Read(combine));shadow.mul(project,inverse);
    if(far_direction){
        Fvector b;b.mul(*far_direction,tsm_bias);Fmatrix translation;translation.translate(b);shadow.mulB_44(translation);
    }
    FPU::m24r();Rows(out,shadow);
    return inverse;
}
float Specular(const Fvector& c,float gloss)
{float v=(c.x+c.y+c.z)/3.f;return gloss*((v<1)?powf(v,2.f/3.f):v);}
Fmatrix VolumeMatrix(const PacketFrame& f,const Matrix& world)
{Fmatrix w=Read(world),v=Read(f.view),p=Read(f.projection),wv,wvp;wv.mul_43(v,w);wvp.mul(p,wv);return wvp;}
void Texgen(const PacketFrame& f,const Fmatrix& wvp,Fmatrix& screen,Fmatrix& jitter,bool need_jitter)
{
    float _w=float(f.width),_h=float(f.height),o_w=(.5f/_w),o_h=(.5f/_h);
    Fmatrix adjust={.5f,0,0,0,0,-.5f,0,0,0,0,1,0,.5f+o_w,.5f+o_h,0,1};
    screen.mul(adjust,wvp);
    if(!need_jitter)return;
    Fmatrix j={.5f,0,0,0,0,-.5f,0,0,0,0,1,0,.5f,.5f,0,1};
    jitter.mul(j,wvp);
    float scale_X=float(f.width)/float(64),scale_Y=float(f.height)/float(64),offset=(.5f/float(64));
    j.scale(scale_X,scale_Y,1.f);j.translate_over(offset,offset,0);jitter.mulA_44(j);
}
DepthBounds LocalBounds(const PacketFrame& f,const LocalInput& l)
{
    DepthBounds result={false,0,1};
    if(!f.depth_bounds_supported||!f.depth_bounds_enabled||!l.source_sphere_fully_visible)return result;
    Fbox box;Fvector rr;rr.set(l.spatial.radius,l.spatial.radius,l.spatial.radius);
    Fvector center=Read(l.spatial.center);box.setb(center,rr);
    Fbox projected;projected.invalidate();Fmatrix full=Read(f.full);
    for(u32 i=0;i<8;++i){Fvector p;box.getpoint(i,p);full.transform(p);projected.modify(p);}
    result.enabled=true;result.minimum=projected.min.z;result.maximum=projected.max.z;return result;
}
bool NearIntersect(const PacketFrame& f,const Sphere& sphere)
{
    Fmatrix M=Read(f.full);Fvector4 plane;
    plane.x=-(M._14+M._13);plane.y=-(M._24+M._23);
    plane.z=-(M._34+M._33);plane.w=-(M._44+M._43);
    float denom=-1.0f/_sqrt(_sqr(plane.x)+_sqr(plane.y)+_sqr(plane.z));plane.mul(denom);
    Fplane P;P.n.set(plane.x,plane.y,plane.z);P.d=plane.w;
    Fvector center=Read(sphere.center);float distance=P.classify(center)-sphere.radius;
    return distance<=0;
}
}
bool SourceDepthBoundsEligible(const CFrustum& view,const Sphere& sphere)
{u32 mask=0xffffffff;Fvector center=Read(sphere.center);return view.testSphere(center,sphere.radius*1.01f,mask)==fcvFully;}
void BuildVolumeMatrix(const PacketFrame& f,const Matrix& world,float out[16]){Rows(out,VolumeMatrix(f,world));}
void BuildVolumeShadowMatrix(const Matrix& view,const Matrix& combine,std::uint32_t map_size,
    float depth_scale,float depth_bias,float out[16])
{
    SunShadowRows(Read(view),combine,map_size,depth_scale,depth_bias,nullptr,0.f,out);
}
void BuildSunPacket(const PacketFrame& f,const SunInput& light,SunPhase phase,SunState& state,SunPacket& out)
{
    out={};std::memcpy(out.constants.material,f.material,16);
    Fmatrix view=Read(f.view),full=Read(f.full);
    Fvector direction=Read(light.direction),color=Read(light.color),L_dir;
    float spec=Specular(color,f.gloss_factor);view.transform_dir(L_dir,direction);L_dir.normalize();
    Vector(out.constants.light_direction,L_dir,0);Vector(out.constants.light_color,color,spec);
    if(phase==SunPhase::Near){
        float intensity=.3f*light.color.x+.48f*light.color.y+.22f*light.color.z;
        Fvector dir=L_dir;dir.normalize().mul(-_sqrt(intensity+EPS));Vector(out.mask_direction,dir,0);
    }
    Fvector camera=Read(f.camera),camera_direction=Read(f.camera_direction),center;
    center.mad(camera,camera_direction,f.sun_near);full.transform(center);out.clip_depth=center.z;
    out.depth_bounds={false,0,1};
    if(phase==SunPhase::Luminance)return;
    const bool stable=f.hardware_shadow && !f.sun_filter &&
        f.sun_blend_begin>0 && f.sun_blend_end>=f.sun_blend_begin;
    if(stable){
        // The two lightmap rows belong to spot projectors. In a sun packet the first
        // row carries the two raster depths and two view distances for cascade blending.
        const Fmatrix projection=Read(f.projection);
        Fvector edge={0,0,f.sun_blend_begin};projection.transform(edge);
        const float start=_max(0.f,_min(edge.z,1.f));
        edge.set(0,0,f.sun_blend_end);projection.transform(edge);
        const float end=_max(0.f,_min(edge.z,1.f));
        // A short weather frustum can put the split behind the far clip plane.
        // Snap sub-D24 intervals to one hard split, keeping the stable Near kernel.
        const float d24_step=1.f/16777215.f;
        out.constants.lightmap[0]=start;
        out.constants.lightmap[1]=end-start>d24_step?end:start;
        out.constants.lightmap[2]=f.sun_blend_begin;
        out.constants.lightmap[3]=f.sun_blend_end;
        out.clip_depth=out.constants.lightmap[phase==SunPhase::Near?1:0];
    }
    float range=phase==SunPhase::Near?f.near_scale:f.far_scale;
    float bias=phase==SunPhase::Near?f.near_bias:f.far_bias;
    const bool translate_far=phase!=SunPhase::Near&&(f.sun_filter||f.hardware_shadow);
    Fmatrix inverse=SunShadowRows(view,light.combine,f.shadow_size,range,bias,
        translate_far?&L_dir:nullptr,f.tsm_bias,out.constants.shadow);
    if(!f.sun_filter){
        Fmatrix clouds,xform,cloud_view;Fvector normal;
        normal.setHP(f.wind_direction,0);
        Fvector position;position.set(0,0,0);cloud_view.build_camera_dir(position,direction,normal);
        clouds.mul(cloud_view,inverse);xform.scale(.002f,.002f,1.f);clouds.mulA_44(xform);
        if(!stable || phase==SunPhase::Near)state.cloud_shift+=.003f*f.time_delta;
        Fvector localnormal;cloud_view.transform_dir(localnormal,normal);localnormal.normalize();
        xform.translate(localnormal.mul(state.cloud_shift));clouds.mulA_44(xform);
        Rows(out.constants.sunmask,clouds,3);
        if(stable && phase==SunPhase::Far)state.cloud_shift+=.003f*f.time_delta;
        float zMin=phase==SunPhase::Near?0:f.sun_near;
        float zMax=phase==SunPhase::Near?f.sun_near:180.f;
        center.mad(camera,camera_direction,zMin);full.transform(center);zMin=center.z;
        center.mad(camera,camera_direction,zMax);full.transform(center);zMax=center.z;
        if(stable){
            if(phase==SunPhase::Near){zMin=0;zMax=out.clip_depth;}
            else zMin=out.clip_depth;
        }
        out.depth_bounds={f.depth_bounds_supported&&f.depth_bounds_enabled,zMin,zMax};
        if (phase==SunPhase::Middle) {
            Fvector edge={0,0,f.sun_middle_end};
            Read(f.projection).transform(edge);
            // The dual-source shader accepts a raster-depth range even when the
            // optional legacy DBT setting is off. Far overwrites only its own band.
            out.depth_bounds={true,out.clip_depth,clampr(edge.z,0.f,1.f)};
        }
    }
}
void BuildLocalPacket(const PacketFrame& f,const LocalInput& light,LocalPacket& out)
{
    out={};out.volume=light.volume;std::memcpy(out.constants.material,f.material,16);
    const bool spot=light.volume==LightVolume::Spot||light.volume==LightVolume::OmniPart;
    Fmatrix view=Read(f.view),wvp=VolumeMatrix(f,light.world);Rows(out.constants.world_view_projection,wvp);
    Fmatrix screen,jitter;Texgen(f,wvp,screen,jitter,light.volume!=LightVolume::Reflected);Rows(out.constants.texgen,screen);
    if(spot)Rows(out.constants.texgen_jitter,jitter);
    Fvector color=Read(light.color),position=Read(light.position),direction=Read(light.direction),L_pos,L_dir;
    Fmatrix shadow,lmap;
    if(spot){
        float smapsize=float(f.shadow_size),texel=(.5f/smapsize);
        float dim=float(light.tile_size-2)/smapsize,sx=float(light.tile_x+1)/smapsize,sy=float(light.tile_y+1)/smapsize;
        float range=float(1.f)*f.local_scale,bias=f.local_bias;
        Fmatrix adjust={dim/2.f,0,0,0,0,-dim/2.f,0,0,0,0,range,0,dim/2.f+sx+texel,dim/2.f+sy+texel,bias,1};
        Fmatrix world;world.invert(view);Fmatrix shadow_view=Read(light.shadow_view),shadow_projection=Read(light.shadow_projection),project;
        project.mul(adjust,shadow_projection);shadow.mul(shadow_view,world);shadow.mulA_44(project);
        dim=1.f;sx=0.f;sy=0.f;
        Fmatrix adjust2={dim/2.f,0,0,0,0,-dim/2.f,0,0,0,0,range,0,dim/2.f+sx+texel,dim/2.f+sy+texel,bias,1};
        project.mul(adjust2,shadow_projection);lmap.mul(shadow_view,world);lmap.mulA_44(project);
        color.mul(light.lod);
    }
    float spec=Specular(color,f.gloss_factor);view.transform_tiny(L_pos,position);
    if(spot||light.volume==LightVolume::Reflected){view.transform_dir(L_dir,direction);L_dir.normalize();}
    out.element=LightElement::Unshadowed;
    if(light.shadow){
        const bool full=light.tile_size==f.shadow_size;
        if(light.translucent)out.element=LightElement::Translucent;
        else if(full)out.element=LightElement::FullSize;else out.element=LightElement::Normal;
    }
    else if(spot)shadow=lmap;
    float factor;
    if(spot){float range=light.range*.95f;factor=1.f/(range*range);}
    else factor=1/(light.range*light.range);
    Vector(out.constants.light_position,L_pos,factor);Vector(out.constants.light_color,color,spec);
    if(light.volume==LightVolume::Reflected)Vector(out.constants.light_direction,L_dir,0);
    if(spot){Rows(out.constants.shadow,shadow);Rows(out.constants.lightmap,lmap,2);}
    out.depth_bounds=LocalBounds(f,light);
    out.near_intersect=NearIntersect(f,light.spatial);
}
}
