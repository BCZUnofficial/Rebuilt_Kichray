#include "stdafx.h"
#include "EnvironmentRenderLegacy.h"
#include "ResourceManager.h"
#include "Render.h"

//////////////////////////////////////////////////////////////////////////
// half box def
static	Fvector3	hbox_verts[24]	=
{
	{-1.f,	-1.f,	-1.f}, {-1.f,	-1.01f,	-1.f},	// down
	{ 1.f,	-1.f,	-1.f}, { 1.f,	-1.01f,	-1.f},	// down
	{-1.f,	-1.f,	 1.f}, {-1.f,	-1.01f,	 1.f},	// down
	{ 1.f,	-1.f,	 1.f}, { 1.f,	-1.01f,	 1.f},	// down
	{-1.f,	 1.f,	-1.f}, {-1.f,	 1.f,	-1.f},
	{ 1.f,	 1.f,	-1.f}, { 1.f,	 1.f,	-1.f},
	{-1.f,	 1.f,	 1.f}, {-1.f,	 1.f,	 1.f},
	{ 1.f,	 1.f,	 1.f}, { 1.f,	 1.f,	 1.f},
	{-1.f,	 0.f,	-1.f}, {-1.f,	-1.f,	-1.f},	// half
	{ 1.f,	 0.f,	-1.f}, { 1.f,	-1.f,	-1.f},	// half
	{ 1.f,	 0.f,	 1.f}, { 1.f,	-1.f,	 1.f},	// half
	{-1.f,	 0.f,	 1.f}, {-1.f,	-1.f,	 1.f}	// half
};
static	u16			hbox_faces[20*3]	=
{
	0,	 2,	 3,
	3,	 1,	 0,
	4,	 5,	 7,
	7,	 6,	 4,
	0,	 1,	 9,
	9,	 8,	 0,
	8,	 9,	 5,
	5,	 4,	 8,
	1,	 3,	10,
	10,	 9,	 1,
	9,	10,	 7,
	7,	 5,	 9,
	3,	 2,	11,
	11,	10,	 3,
	10,	11,	 6,
	6,	 7,	10,
	2,	 0,	 8,
	8,	11,	 2,
	11,	 8,	 4,
	4,	 6,	11
};

#pragma pack(push,1)
struct v_skybox				{
	Fvector3	p;
	u32			color;
	Fvector3	uv	[2];

	void		set			(Fvector3& _p, u32 _c, Fvector3& _tc)
	{
		p					= _p;
		color				= _c;
		uv[0]				= _tc;
		uv[1]				= _tc;
	}
};
const	u32 v_skybox_fvf	= D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX2 | D3DFVF_TEXCOORDSIZE3(0) | D3DFVF_TEXCOORDSIZE3(1);
struct v_clouds				{
	Fvector3	p;
	u32			color;
	u32			intensity;
	void		set			(Fvector3& _p, u32 _c, u32 _i)
	{
		p					= _p;
		color				= _c;
		intensity			= _i;
	}
};
const	u32 v_clouds_fvf	= D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_SPECULAR;
#pragma pack(pop)

EnvDescriptorMixerRenderLegacy& LegacyEnvironmentMixer(CEnvDescriptorMixer& current)
{
    return static_cast<EnvDescriptorMixerRenderLegacy&>(current.mixer_render.Get());
}

void EnvDescriptorRenderLegacy::Copy(const IEnvDescriptorRender& source)
{
    const EnvDescriptorRenderLegacy& other = static_cast<const EnvDescriptorRenderLegacy&>(source);
    sky_texture = other.sky_texture;
    sky_texture_env = other.sky_texture_env;
    clouds_texture = other.clouds_texture;
}

void EnvDescriptorRenderLegacy::OnDeviceCreate(const CEnvDescriptor& owner)
{
	if (owner.sky_texture_name.size())	sky_texture.create		(owner.sky_texture_name.c_str());
	if (owner.sky_texture_env_name.size())sky_texture_env.create	(owner.sky_texture_env_name.c_str());
	if (owner.clouds_texture_name.size())	clouds_texture.create	(owner.clouds_texture_name.c_str());
}

void EnvDescriptorRenderLegacy::OnDeviceDestroy()
{
	sky_texture.destroy		();
	sky_texture_env.destroy	();
	clouds_texture.destroy	();
}

void EnvDescriptorMixerRenderLegacy::Copy(const IEnvDescriptorMixerRender& source)
{
    const EnvDescriptorMixerRenderLegacy& other = static_cast<const EnvDescriptorMixerRenderLegacy&>(source);
    sky_r_textures = other.sky_r_textures;
    sky_r_textures_env = other.sky_r_textures_env;
    clouds_r_textures = other.clouds_r_textures;
}

void EnvDescriptorMixerRenderLegacy::Destroy()
{
	sky_r_textures.clear		();
	sky_r_textures_env.clear	();
	clouds_r_textures.clear		();
}

void EnvDescriptorMixerRenderLegacy::Clear()
{
	std::pair<u32,ref_texture>	zero = mk_pair(u32(0),ref_texture(0));
	sky_r_textures.clear		();
	sky_r_textures.push_back	(zero);
	sky_r_textures.push_back	(zero);
	sky_r_textures.push_back	(zero);

	sky_r_textures_env.clear	();
	sky_r_textures_env.push_back(zero);
	sky_r_textures_env.push_back(zero);
	sky_r_textures_env.push_back(zero);

	clouds_r_textures.clear		();
	clouds_r_textures.push_back	(zero);
	clouds_r_textures.push_back	(zero);
	clouds_r_textures.push_back	(zero);
}

void EnvDescriptorMixerRenderLegacy::Lerp(const IEnvDescriptorRender& a, const IEnvDescriptorRender& b)
{
    const EnvDescriptorRenderLegacy& A = static_cast<const EnvDescriptorRenderLegacy&>(a);
    const EnvDescriptorRenderLegacy& B = static_cast<const EnvDescriptorRenderLegacy&>(b);
	sky_r_textures.clear		();
	sky_r_textures.push_back	(mk_pair(0,A.sky_texture));
	sky_r_textures.push_back	(mk_pair(1,B.sky_texture));

	sky_r_textures_env.clear	();

	sky_r_textures_env.push_back(mk_pair(0,A.sky_texture_env));
	sky_r_textures_env.push_back(mk_pair(1,B.sky_texture_env));

	clouds_r_textures.clear		();
	clouds_r_textures.push_back	(mk_pair(0,A.clouds_texture));
	clouds_r_textures.push_back	(mk_pair(1,B.clouds_texture));
}

void EnvironmentRenderLegacy::Copy(const IEnvironmentRender& source)
{
    const EnvironmentRenderLegacy& other = static_cast<const EnvironmentRenderLegacy&>(source);
    m_b_skybox = other.m_b_skybox;
    sh_2sky = other.sh_2sky;
    sh_2geom = other.sh_2geom;
    clouds_sh = other.clouds_sh;
    clouds_geom = other.clouds_geom;
    tonemap = other.tonemap;
    tsky0 = other.tsky0;
    tsky1 = other.tsky1;
}

void EnvironmentRenderLegacy::CreateSkyAliases()
{
	tsky0					= Device.Resources->_CreateTexture("$user$sky0");
	tsky1					= Device.Resources->_CreateTexture("$user$sky1");
}

void EnvironmentRenderLegacy::OnLoad()
{
	tonemap					= Device.Resources->_CreateTexture("$user$tonemap");	//. hack
}

void EnvironmentRenderLegacy::OnUnload()
{
	tonemap				= 0;
}

void EnvironmentRenderLegacy::OnDeviceCreate()
{
	sh_2sky.create			(&m_b_skybox,"skybox_2t");
	sh_2geom.create			(v_skybox_fvf,RCache.Vertex.Buffer(), RCache.Index.Buffer());
	clouds_sh.create		("clouds","null");
	clouds_geom.create		(v_clouds_fvf,RCache.Vertex.Buffer(), RCache.Index.Buffer());
}

void EnvironmentRenderLegacy::OnDeviceDestroy()
{
	tsky0->surface_set						(NULL);
	tsky1->surface_set						(NULL);
	
	sh_2sky.destroy							();
	sh_2geom.destroy						();
	clouds_sh.destroy						();
	clouds_geom.destroy						();
}

void EnvironmentRenderLegacy::OnFrame(CEnvDescriptorMixer& CurrentEnv)
{
	if (::Render->get_generation()==IRender_interface::GENERATION_R2){
		//. very very ugly hack
		if (HW.Caps.raster_major >= 3 && HW.Caps.geometry.bVTF){
			// tonemapping in VS
			LegacyEnvironmentMixer(CurrentEnv).sky_r_textures.push_back		(mk_pair(u32(D3DVERTEXTEXTURESAMPLER0),tonemap));	//. hack
			LegacyEnvironmentMixer(CurrentEnv).sky_r_textures_env.push_back	(mk_pair(u32(D3DVERTEXTEXTURESAMPLER0),tonemap));	//. hack
			LegacyEnvironmentMixer(CurrentEnv).clouds_r_textures.push_back	(mk_pair(u32(D3DVERTEXTEXTURESAMPLER0),tonemap));	//. hack
		} else {
			// tonemapping in PS
			LegacyEnvironmentMixer(CurrentEnv).sky_r_textures.push_back		(mk_pair(2,tonemap));								//. hack
			LegacyEnvironmentMixer(CurrentEnv).sky_r_textures_env.push_back	(mk_pair(2,tonemap));								//. hack
			LegacyEnvironmentMixer(CurrentEnv).clouds_r_textures.push_back	(mk_pair(2,tonemap));								//. hack
		}
		
	}

	//. Setup skybox textures, somewhat ugly
	IDirect3DBaseTexture9*	e0	= LegacyEnvironmentMixer(CurrentEnv).sky_r_textures[0].second->surface_get();
	IDirect3DBaseTexture9*	e1	= LegacyEnvironmentMixer(CurrentEnv).sky_r_textures[1].second->surface_get();
	
	tsky0->surface_set		(e0);	_RELEASE(e0);
	tsky1->surface_set		(e1);	_RELEASE(e1);
}

void EnvironmentRenderLegacy::SetFog(const CEnvDescriptorMixer& CurrentEnv)
{
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_FOGCOLOR,	color_rgba_f(CurrentEnv.fog_color.x,CurrentEnv.fog_color.y,CurrentEnv.fog_color.z,0) )); 
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_FOGSTART,	*(u32 *)(&CurrentEnv.fog_near)	));
	CHK_DX(HW.pDevice->SetRenderState( D3DRS_FOGEND,	*(u32 *)(&CurrentEnv.fog_far)	));
}

void EnvironmentRenderLegacy::RenderSky(CEnvDescriptorMixer& CurrentEnv)
{
	::Render->rmFar				();

	// draw sky box
	Fmatrix						mSky;
	mSky.rotateY				(CurrentEnv.sky_rotation);
	mSky.translate_over			(Device.vCameraPosition);

	u32		i_offset,v_offset;
	u32		C					= color_rgba(iFloor(CurrentEnv.sky_color.x*255.f), iFloor(CurrentEnv.sky_color.y*255.f), iFloor(CurrentEnv.sky_color.z*255.f), iFloor(CurrentEnv.weight*255.f));

	// Fill index buffer
	u16*	pib					= RCache.Index.Lock	(20*3,i_offset);
	CopyMemory					(pib,hbox_faces,20*3*2);
	RCache.Index.Unlock			(20*3);

	// Fill vertex buffer
	v_skybox* pv				= (v_skybox*)	RCache.Vertex.Lock	(12,sh_2geom.stride(),v_offset);
	for (u32 v=0; v<12; v++)	pv[v].set		(hbox_verts[v*2],C,hbox_verts[v*2+1]);
	RCache.Vertex.Unlock		(12,sh_2geom.stride());

	// Render
	RCache.set_xform_world		(mSky);
	RCache.set_Geometry			(sh_2geom);
	RCache.set_Shader			(sh_2sky);
	RCache.set_Textures			(&LegacyEnvironmentMixer(CurrentEnv).sky_r_textures);
	RCache.Render				(D3DPT_TRIANGLELIST,v_offset,0,12,i_offset,20);

	// Sun
	::Render->rmNormal			();
}

void EnvironmentRenderLegacy::RenderClouds(CEnvDescriptorMixer& CurrentEnv, FvectorVec& CloudsVerts, U16Vec& CloudsIndices)
{
	::Render->rmFar				();

	Fmatrix						mXFORM, mScale;
	mScale.scale				(10,0.4f,10);
	mXFORM.rotateY				(CurrentEnv.sky_rotation);
	mXFORM.mulB_43				(mScale);
	mXFORM.translate_over		(Device.vCameraPosition);

	Fvector wd0,wd1;
	Fvector4 wind_dir;
	wd0.setHP					(PI_DIV_4,0);
	wd1.setHP					(PI_DIV_4+PI_DIV_8,0);
	wind_dir.set				(wd0.x,wd0.z,wd1.x,wd1.z).mul(0.5f).add(0.5f).mul(255.f);
	u32		i_offset,v_offset;
	u32		C0					= color_rgba(iFloor(wind_dir.x),iFloor(wind_dir.y),iFloor(wind_dir.w),iFloor(wind_dir.z));
	u32		C1					= color_rgba(iFloor(CurrentEnv.clouds_color.x*255.f),iFloor(CurrentEnv.clouds_color.y*255.f),iFloor(CurrentEnv.clouds_color.z*255.f),iFloor(CurrentEnv.clouds_color.w*255.f));

	// Fill index buffer
	u16*	pib					= RCache.Index.Lock	(CloudsIndices.size(),i_offset);
	CopyMemory					(pib,&CloudsIndices.front(),CloudsIndices.size()*sizeof(u16));
	RCache.Index.Unlock			(CloudsIndices.size());

	// Fill vertex buffer
	v_clouds* pv				= (v_clouds*)	RCache.Vertex.Lock	(CloudsVerts.size(),clouds_geom.stride(),v_offset);
	for (FvectorIt it=CloudsVerts.begin(); it!=CloudsVerts.end(); it++,pv++)
		pv->set					(*it,C0,C1);
	RCache.Vertex.Unlock		(CloudsVerts.size(),clouds_geom.stride());

	// Render
	RCache.set_xform_world		(mXFORM);
	RCache.set_Geometry			(clouds_geom);
	RCache.set_Shader			(clouds_sh);
	RCache.set_Textures			(&LegacyEnvironmentMixer(CurrentEnv).clouds_r_textures);
	RCache.Render				(D3DPT_TRIANGLELIST,v_offset,0,CloudsVerts.size(),i_offset,CloudsIndices.size()/3);

	::Render->rmNormal			();
}

