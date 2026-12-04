#ifndef XR_ENVIRONMENT_RENDER_LEGACY_H
#define XR_ENVIRONMENT_RENDER_LEGACY_H
#pragma once

#include "IEnvironmentRender.h"
#include "Environment.h"
#include "Shader.h"

#include "blenders\blender.h"
class CBlender_skybox		: public IBlender  
{
public:
	virtual		LPCSTR		getComment()	{ return "INTERNAL: combiner";	}
	virtual		BOOL		canBeDetailed()	{ return FALSE;	}
	virtual		BOOL		canBeLMAPped()	{ return FALSE;	}

	virtual		void		Compile			(CBlender_Compile& C)
	{
		C.r_Pass			("sky2",		"sky2",			FALSE,	TRUE, FALSE);
		C.r_Sampler_clf		("s_sky0",		"$null"			);
		C.r_Sampler_clf		("s_sky1",		"$null"			);
		C.r_Sampler_rtf		("s_tonemap",	"$user$tonemap"	);	//. hack
		C.r_End				();
	}
};

class EnvDescriptorRenderLegacy : public IEnvDescriptorRender
{
    friend class EnvDescriptorMixerRenderLegacy;
public:
    virtual void Copy(const IEnvDescriptorRender& source);
    virtual void OnDeviceCreate(const CEnvDescriptor& owner);
    virtual void OnDeviceDestroy();
private:
	ref_texture			sky_texture		;
	ref_texture			sky_texture_env	;
	ref_texture			clouds_texture	;

};

class EnvDescriptorMixerRenderLegacy : public IEnvDescriptorMixerRender
{
public:
    virtual void Copy(const IEnvDescriptorMixerRender& source);
    virtual void Destroy();
    virtual void Clear();
    virtual void Lerp(const IEnvDescriptorRender& a, const IEnvDescriptorRender& b);
    // Legacy renderer access is explicit; the engine interface exposes no GPU lists.
	STextureList		sky_r_textures;		
	STextureList		sky_r_textures_env;	
	STextureList		clouds_r_textures;	
};

ENGINE_API EnvDescriptorMixerRenderLegacy& LegacyEnvironmentMixer(CEnvDescriptorMixer& current);

class EnvironmentRenderLegacy : public IEnvironmentRender
{
public:
    virtual void Copy(const IEnvironmentRender& source);
    virtual void CreateSkyAliases();
    virtual void OnLoad();
    virtual void OnUnload();
    virtual void OnDeviceCreate();
    virtual void OnDeviceDestroy();
    virtual void OnFrame(CEnvDescriptorMixer& CurrentEnv);
    virtual void SetFog(const CEnvDescriptorMixer& CurrentEnv);
    virtual void RenderSky(CEnvDescriptorMixer& CurrentEnv);
    virtual void RenderClouds(CEnvDescriptorMixer& CurrentEnv, FvectorVec& CloudsVerts, U16Vec& CloudsIndices);
private:
    CBlender_skybox m_b_skybox;
	ref_shader				sh_2sky;
	ref_geom				sh_2geom;

	ref_shader				clouds_sh;
	ref_geom				clouds_geom;

	ref_texture				tonemap;
	ref_texture				tsky0,tsky1;

};

#endif
