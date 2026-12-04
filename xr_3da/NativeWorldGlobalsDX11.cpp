#include "stdafx.h"
#include "NativeWorldGlobalsDX11.h"
#include "IGame_Persistent.h"
#include "Environment.h"
#include <cstring>

extern ENGINE_API float r__dtex_range;
namespace {
void Put(float (&to)[4],float x,float y,float z,float w){to[0]=x;to[1]=y;to[2]=z;to[3]=w;}
void Copy(float (&to)[4],const float (&from)[4]){std::memcpy(to,from,sizeof(to));}
}
NativeWorldGlobalsDX11::NativeWorldGlobalsDX11()
{
    std::memset(fog_plane_,0,sizeof(fog_plane_));std::memset(fog_params_,0,sizeof(fog_params_));
    std::memset(fog_color_,0,sizeof(fog_color_));std::memset(sun_color_,0,sizeof(sun_color_));
    std::memset(sun_world_,0,sizeof(sun_world_));std::memset(sun_eye_,0,sizeof(sun_eye_));
    std::memset(ambient_,0,sizeof(ambient_));std::memset(hemi_,0,sizeof(hemi_));
}
void NativeWorldGlobalsDX11::Apply(NativeWorldConstantsDX11& output)
{
    // Literal Blender_Recorder_StandartBinding.cpp calculations. Source's
    // unadvanced markers are intentional here; no artistic normalization.
    if(Device.dwFrame!=0) {
        CEnvDescriptorMixer& env=g_pGamePersistent->Environment().CurrentEnv;
        Fmatrix& m=Device.mFullTransform;Fvector4 plane;
        plane.x=-(m._14+m._13);plane.y=-(m._24+m._23);
        plane.z=-(m._34+m._33);plane.w=-(m._44+m._43);
        float denom=-1.0f/_sqrt(_sqr(plane.x)+_sqr(plane.y)+_sqr(plane.z));plane.mul(denom);
        float a=env.fog_near;float b=1/(env.fog_far-a);
        Put(fog_plane_,-plane.x*b,-plane.y*b,-plane.z*b,1-(plane.w-a)*b);
        float n=env.fog_near;float f=env.fog_far;float r=1/(f-n);
        Put(fog_params_,-n*r,r,r,r);
        Put(fog_color_,env.fog_color.x,env.fog_color.y,env.fog_color.z,0);
        Put(sun_color_,env.sun_color.x,env.sun_color.y,env.sun_color.z,0);
        Put(sun_world_,env.sun_dir.x,env.sun_dir.y,env.sun_dir.z,0);
        Fvector direction;Device.mView.transform_dir(direction,env.sun_dir);direction.normalize();
        Put(sun_eye_,direction.x,direction.y,direction.z,0);
        Put(ambient_,env.ambient.x,env.ambient.y,env.ambient.z,env.weight);
        Put(hemi_,env.hemi_color.x,env.hemi_color.y,env.hemi_color.z,env.hemi_color.w);
    }
    Copy(output.fog_plane,fog_plane_);Copy(output.fog_params,fog_params_);Copy(output.fog_color,fog_color_);
    Copy(output.sun_color,sun_color_);Copy(output.sun_direction_world,sun_world_);Copy(output.sun_direction_eye,sun_eye_);
    Copy(output.ambient,ambient_);Copy(output.hemi_color,hemi_);
    float t=Device.fTimeGlobal;Put(output.timers,t,t*10,t/10,_sin(t));
    const Fvector& p=Device.vCameraPosition;Put(output.eye_position,p.x,p.y,p.z,1);
    const Fvector& d=Device.vCameraDirection;Put(output.eye_direction,d.x,d.y,d.z,0);
    const Fvector& top=Device.vCameraTop;Put(output.eye_normal,top.x,top.y,top.z,0);
}
void NativeWorldGlobalsDX11::Detail(NativeWorldConstantsDX11& output,float scale)
{Put(output.detail,scale,scale,scale,1/r__dtex_range);}
void NativeWorldGlobalsDX11::Material(NativeWorldConstantsDX11& output,float hemi,float sun,float material)
{Put(output.material,hemi,sun,0,(material+.5f)/4.f);}
