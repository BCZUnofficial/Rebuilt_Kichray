#include "stdafx.h"
#include "EnvironmentRenderNative.h"
#include "Environment.h"
#include "NativeEnvironmentSupport.h"
#include "NativeHosekSky.h"
#include "NativeHosekSolar.h"
#include "IGame_Level.h"
#include "IGame_Persistent.h"
#include <memory>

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
#pragma pack(pop)

namespace
{
void AssignTexture(NativeTextureDX11*& target, NativeTextureDX11* value)
{
    if(value) NativeResourcesDX11().RetainTexture(value);
    NativeResourcesDX11().ReleaseTexture(target); target=value;
}
void CreateTexture(NativeTextureDX11*& target, LPCSTR name)
{
    NativeTextureDX11* replacement=NativeResourcesDX11().AcquireTexture(name);
    NativeResourcesDX11().ReleaseTexture(target); target=replacement;
}
typedef std::pair<u32,NativeEnvironmentTextureRef> TextureBinding;
typedef xr_vector<TextureBinding> TextureList;
}

NativeEnvironmentFogDX11& NativeEnvironmentFog()
{
    static NativeEnvironmentFogDX11 value = {};
    return value;
}

EnvDescriptorRenderNative::EnvDescriptorRenderNative() : sky_texture(0),sky_texture_env(0),clouds_texture(0),weather_key(this) {}
EnvDescriptorRenderNative::~EnvDescriptorRenderNative()
{
    NativeResourcesDX11().ReleaseTexture(clouds_texture);
    NativeResourcesDX11().ReleaseTexture(sky_texture_env);
    NativeResourcesDX11().ReleaseTexture(sky_texture);
}
void EnvDescriptorRenderNative::Copy(const IEnvDescriptorRender& source)
{
    const EnvDescriptorRenderNative& other=static_cast<const EnvDescriptorRenderNative&>(source);
    // Weather effects copy the active keys on entry and a future cycle key on exit.
    weather_key = other.weather_key;
    AssignTexture(sky_texture,other.sky_texture);
    AssignTexture(sky_texture_env,other.sky_texture_env);
    AssignTexture(clouds_texture,other.clouds_texture);
}
const EnvDescriptorRenderNative* EnvDescriptorRenderNative::WeatherKey(const CEnvDescriptor& descriptor)
{
    return static_cast<const EnvDescriptorRenderNative&>(descriptor.descriptor_render.Get()).weather_key;
}
void EnvDescriptorRenderNative::OnDeviceCreate(const CEnvDescriptor& owner)
{
    if(owner.sky_texture_name.size()) CreateTexture(sky_texture,owner.sky_texture_name.c_str());
    if(owner.sky_texture_env_name.size()) CreateTexture(sky_texture_env,owner.sky_texture_env_name.c_str());
    if(owner.clouds_texture_name.size()) CreateTexture(clouds_texture,owner.clouds_texture_name.c_str());
}
void EnvDescriptorRenderNative::OnDeviceDestroy()
{
    NativeResourcesDX11().ReleaseTexture(sky_texture);
    NativeResourcesDX11().ReleaseTexture(sky_texture_env);
    NativeResourcesDX11().ReleaseTexture(clouds_texture);
}

struct EnvDescriptorMixerRenderNative::Impl
{
    TextureList sky,sky_env,clouds;
};
EnvDescriptorMixerRenderNative::EnvDescriptorMixerRenderNative() : impl(xr_new<Impl>()) {}
EnvDescriptorMixerRenderNative::~EnvDescriptorMixerRenderNative() { xr_delete(impl); }
void EnvDescriptorMixerRenderNative::Copy(const IEnvDescriptorMixerRender& source)
{
    const EnvDescriptorMixerRenderNative& other=static_cast<const EnvDescriptorMixerRenderNative&>(source);
    impl->sky=other.impl->sky; impl->sky_env=other.impl->sky_env; impl->clouds=other.impl->clouds;
}
void EnvDescriptorMixerRenderNative::Destroy()
{ impl->sky.clear(); impl->sky_env.clear(); impl->clouds.clear(); }
void EnvDescriptorMixerRenderNative::Clear()
{
    const TextureBinding zero(0,NativeEnvironmentTextureRef());
    impl->sky.clear(); impl->sky.push_back(zero); impl->sky.push_back(zero); impl->sky.push_back(zero);
    impl->sky_env.clear(); impl->sky_env.push_back(zero); impl->sky_env.push_back(zero); impl->sky_env.push_back(zero);
    impl->clouds.clear(); impl->clouds.push_back(zero); impl->clouds.push_back(zero); impl->clouds.push_back(zero);
}
void EnvDescriptorMixerRenderNative::Lerp(const IEnvDescriptorRender& a,const IEnvDescriptorRender& b)
{
    const EnvDescriptorRenderNative& A=static_cast<const EnvDescriptorRenderNative&>(a);
    const EnvDescriptorRenderNative& B=static_cast<const EnvDescriptorRenderNative&>(b);
    impl->sky.clear();
    impl->sky.push_back(TextureBinding(0,NativeEnvironmentTextureRef(A.sky_texture)));
    impl->sky.push_back(TextureBinding(1,NativeEnvironmentTextureRef(B.sky_texture)));
    impl->sky_env.clear();
    impl->sky_env.push_back(TextureBinding(0,NativeEnvironmentTextureRef(A.sky_texture_env)));
    impl->sky_env.push_back(TextureBinding(1,NativeEnvironmentTextureRef(B.sky_texture_env)));
    impl->clouds.clear();
    impl->clouds.push_back(TextureBinding(0,NativeEnvironmentTextureRef(A.clouds_texture)));
    impl->clouds.push_back(TextureBinding(1,NativeEnvironmentTextureRef(B.clouds_texture)));
}
NativeTextureDX11* EnvDescriptorMixerRenderNative::SkyEnvironment(unsigned index) const
{ R_ASSERT(index<impl->sky_env.size()); return impl->sky_env[index].second.Get(); }
EnvDescriptorMixerRenderNative& NativeEnvironmentMixer(CEnvDescriptorMixer& current)
{ return static_cast<EnvDescriptorMixerRenderNative&>(current.mixer_render.Get()); }

struct EnvironmentRenderNative::Impl
{
    std::shared_ptr<NativeEnvironmentGPU> gpu;
    NativeEnvironmentTextureRef tonemap,sky0,sky1;

    // References are valid for one CEnvironment::load/unload cycle. Resolve the actual
    // descriptor owners so a different weather with matching clock times has no effect.
    struct SkyKey { const EnvDescriptorRenderNative* origin; float weight, horizon_fade; };
    xr_vector<SkyKey> sky_keys;
    shared_str dawn_level;
    bool dawn_profile_loaded = false;
    float last_sun_height = -1.f;
    NativeSkyAtmosphereDX11 dawn = {};
    float disc_tint = 0.f;
    float disc_weight = 0.f;
    u32 disc_frame = 0;
    float disc_rgb[3] = {};

    void ResetDawn()
    {
        sky_keys.clear();
        dawn_level = nullptr;
        dawn_profile_loaded = false;
        last_sun_height = -1.f;
        disc_tint = 0.f;
        disc_weight = 0.f;
    }

    void LoadDawn(const CEnvironment& env)
    {
        dawn_profile_loaded = true;
        string_path path;
        if (!FS.exist(path, "$game_config$", "weathers\\r4_sky_dawn.ltx")) return;
        CInifile ini(path);
        if (!ini.line_exist("profile","level") || !ini.line_exist("profile","cycle") ||
            !ini.section_exist("weights")) return;
        dawn_level = ini.r_string("profile","level");
        if (ini.line_exist("profile","disc_tint"))
        {
            disc_tint = ini.r_float("profile","disc_tint");
            clamp(disc_tint,0.f,1.f);
        }
        const shared_str cycle = ini.r_string("profile","cycle");
        const auto found = env.WeatherCycles.find(cycle);
        if (found == env.WeatherCycles.end() || !pSettings->line_exist("weathers",*cycle)) return;
        const char* schedule = pSettings->r_string("weathers",*cycle);
        for (const CEnvDescriptor* key : found->second)
        {
            const unsigned t = unsigned(key->exec_time_loaded);
            char clock[16];
            sprintf_s(clock,"%02u:%02u:%02u",t/3600,(t/60)%60,t%60);
            if (key->rain_density > 0.f || !pSettings->line_exist(schedule,clock)) continue;
            const char* section = pSettings->r_string(schedule,clock);
            if (!ini.line_exist("weights",section)) continue;
            float weight = 0.f, horizon_fade = 0.f;
            if (sscanf_s(ini.r_string("weights",section),"%f , %f",&weight,&horizon_fade) < 1) continue;
            clamp(weight,0.f,1.f);
            clamp(horizon_fade,0.f,1.f);
            if (weight > 0.f) sky_keys.push_back({EnvDescriptorRenderNative::WeatherKey(*key),weight,horizon_fade});
        }
    }

    const NativeSkyAtmosphereDX11* Dawn(const CEnvDescriptorMixer& current, const Fmatrix& world)
    {
        disc_weight = 0.f;
        if (!g_pGameLevel || !g_pGamePersistent) return nullptr;
        const CEnvironment& env = g_pGamePersistent->Environment();
        if (!dawn_profile_loaded && !env.WeatherCycles.empty()) LoadDawn(env);
        if (sky_keys.empty() || !env.Current[0] || !env.Current[1]) return nullptr;
        const auto* first = EnvDescriptorRenderNative::WeatherKey(*env.Current[0]);
        const auto* second = EnvDescriptorRenderNative::WeatherKey(*env.Current[1]);
        float weight = 0.f, horizon_weight = 0.f;
        for (const SkyKey& key : sky_keys)
        {
            float key_weight = 0.f;
            if (key.origin == first) key_weight += (1.f-current.weight)*key.weight;
            if (key.origin == second) key_weight += current.weight*key.weight;
            weight += key_weight;
            horizon_weight += key_weight*key.horizon_fade;
        }
        const float height = -current.sun_dir.y;
        if (weight <= 0.f || height <= 0.f || g_pGameLevel->name() != dawn_level) return nullptr;
        if (height != last_sun_height)
        {
            const float elevation = asinf(_min(height,1.f));
            NativeHosekSkyCoefficients(elevation,dawn.coefficients);
            if (disc_tint > 0.f) NativeHosekSolarRGB(elevation,disc_rgb);
            last_sun_height = height;
        }
        disc_frame = Device.dwFrame;
        disc_weight = weight * disc_tint;
        dawn.sun_direction_weight[0] = -current.sun_dir.x;
        dawn.sun_direction_weight[1] = height;
        dawn.sun_direction_weight[2] = -current.sun_dir.z;
        dawn.sun_direction_weight[3] = weight;
        dawn.sky_rotation[0] = world.i.x;
        dawn.sky_rotation[1] = world.k.x;
        dawn.sky_rotation[2] = horizon_weight / weight;
        return &dawn;
    }
};
EnvironmentRenderNative::EnvironmentRenderNative() : impl(xr_new<Impl>()) {}
EnvironmentRenderNative::~EnvironmentRenderNative() { xr_delete(impl); }
u32 EnvironmentRenderNative::SunDiscColor(u32 authored) const
{
    if (impl->disc_weight <= 0.f || impl->disc_frame != Device.dwFrame) return authored;

    // The authored sky sprite multiplies UNORM colour with its texture. Blend
    // the physical and authored chromaticities in linear RGB at the authored peak.
    float channel[3] = { float(color_get_R(authored)),float(color_get_G(authored)),float(color_get_B(authored)) };
    for (float& c : channel)
    {
        const float encoded = c/255.f;
        c = encoded <= 0.04045f ? encoded/12.92f : powf((encoded+0.055f)/1.055f,2.4f);
    }
    const float peak = _max(channel[0],_max(channel[1],channel[2]));
    if (peak <= 0.f) return authored;
    for (unsigned i=0; i<3; ++i)
        channel[i] += impl->disc_weight * (peak*impl->disc_rgb[i] - channel[i]);

    const float scale = peak/_max(channel[0],_max(channel[1],channel[2]));
    u32 result[3];
    for (unsigned i=0; i<3; ++i)
    {
        const float c = clampr(channel[i]*scale,0.f,1.f);
        const float encoded = c <= 0.0031308f ? 12.92f*c : 1.055f*powf(c,1.f/2.4f)-0.055f;
        result[i] = u32(encoded*255.f+0.5f);
    }
    return color_rgba(result[0],result[1],result[2],color_get_A(authored));
}
void EnvironmentRenderNative::Copy(const IEnvironmentRender& source)
{
    const EnvironmentRenderNative& other=static_cast<const EnvironmentRenderNative&>(source);
    impl->ResetDawn();
    impl->gpu=other.impl->gpu; impl->tonemap=other.impl->tonemap;
    impl->sky0=other.impl->sky0; impl->sky1=other.impl->sky1;
}
void EnvironmentRenderNative::CreateSkyAliases()
{ impl->sky0.Create("$user$sky0"); impl->sky1.Create("$user$sky1"); }
void EnvironmentRenderNative::OnLoad() { impl->ResetDawn(); impl->tonemap.Create("$user$tonemap"); }
void EnvironmentRenderNative::OnUnload() { impl->ResetDawn(); impl->tonemap.Reset(); }
void EnvironmentRenderNative::OnDeviceCreate()
{
    impl->gpu.reset(new NativeEnvironmentGPU(NativeDevice()));
    NativeEnvironmentCheck(impl->gpu->Initialize(),"create sky2/clouds programs",*impl->gpu);
}
void EnvironmentRenderNative::OnDeviceDestroy()
{
    impl->disc_weight = 0.f;
    if(impl->sky0.Get()) NativeResourcesDX11().SetTextureView(*impl->sky0.Get(),0);
    if(impl->sky1.Get()) NativeResourcesDX11().SetTextureView(*impl->sky1.Get(),0);
    impl->gpu.reset();
}
void EnvironmentRenderNative::OnFrame(CEnvDescriptorMixer& current)
{
    impl->disc_weight = 0.f;
    EnvDescriptorMixerRenderNative::Impl& mixer=*NativeEnvironmentMixer(current).impl;
    // Explicit VS texture slot 2 replaces the source D3DVERTEXTEXTURESAMPLER0 tag.
    // The named tonemap owner remains unresolved until the native world binds it.
    const TextureBinding tone(2,impl->tonemap);
    mixer.sky.push_back(tone); mixer.sky_env.push_back(tone); mixer.clouds.push_back(tone);
    R_ASSERT(mixer.sky.size()>=2);
    ID3D11ShaderResourceView* a=NativeEnvironmentTextureView(mixer.sky[0].second.Get(),"native sky0 missing");
    ID3D11ShaderResourceView* b=NativeEnvironmentTextureView(mixer.sky[1].second.Get(),"native sky1 missing");
    NativeResourcesDX11().SetTextureView(*impl->sky0.Get(),a);
    NativeResourcesDX11().SetTextureView(*impl->sky1.Get(),b);
}
void EnvironmentRenderNative::SetFog(const CEnvDescriptorMixer& current)
{
    NativeEnvironmentFogDX11& fog=NativeEnvironmentFog();
    const u32 c=color_rgba_f(current.fog_color.x,current.fog_color.y,current.fog_color.z,0);
    fog.color[0]=float(color_get_R(c))/255.f; fog.color[1]=float(color_get_G(c))/255.f;
    fog.color[2]=float(color_get_B(c))/255.f; fog.color[3]=0;
    fog.parameters[0]=current.fog_near; fog.parameters[1]=current.fog_far;
}
void EnvironmentRenderNative::RenderSky(CEnvDescriptorMixer& current)
{
    R_ASSERT2(impl->gpu.get(),"native sky geometry not created");
    Fmatrix world;
    world.rotateY(current.sky_rotation); world.translate_over(Device.vCameraPosition);
    u32 C=color_rgba(iFloor(current.sky_color.x*255.f),iFloor(current.sky_color.y*255.f),
        iFloor(current.sky_color.z*255.f),iFloor(current.weight*255.f));
    v_skybox vertices[12];
    for(u32 v=0;v<12;++v) vertices[v].set(hbox_verts[v*2],C,hbox_verts[v*2+1]);
    EnvDescriptorMixerRenderNative::Impl& mixer=*NativeEnvironmentMixer(current).impl;
    R_ASSERT(mixer.sky.size()>=2);
    auto a=NativeEnvironmentTextureView(mixer.sky[0].second.Get(),"native sky A missing");
    auto b=NativeEnvironmentTextureView(mixer.sky[1].second.Get(),"native sky B missing");
    auto tone=NativeEnvironmentTextureView(impl->tonemap.Get(),"native sky requires world $user$tonemap");
    u32 aniso; float bias; NativeResourcesDX11().GetSamplerGlobals(aniso,bias);
    NativeResourcesDX11().InvalidateBindings();
    const HRESULT hr=impl->gpu->DrawSky(NativeEnvironmentFrame(world),vertices,12,hbox_faces,60,a,b,tone,bias,
        impl->Dawn(current,world));
    NativeResourcesDX11().InvalidateBindings();
    NativeEnvironmentCheck(hr,"draw sky2",*impl->gpu); NativeEnvironmentCount(12,60);
}
void EnvironmentRenderNative::RenderClouds(CEnvDescriptorMixer& current,FvectorVec& points,U16Vec& indices)
{
    R_ASSERT2(impl->gpu.get(),"native clouds geometry not created");
    Fmatrix world,scale;
    scale.scale(10,0.4f,10); world.rotateY(current.sky_rotation);
    world.mulB_43(scale); world.translate_over(Device.vCameraPosition);
    Fvector wd0,wd1; Fvector4 wind_dir;
    wd0.setHP(PI_DIV_4,0); wd1.setHP(PI_DIV_4+PI_DIV_8,0);
    wind_dir.set(wd0.x,wd0.z,wd1.x,wd1.z).mul(0.5f).add(0.5f).mul(255.f);
    const u32 C0=color_rgba(iFloor(wind_dir.x),iFloor(wind_dir.y),iFloor(wind_dir.w),iFloor(wind_dir.z));
    const u32 C1=color_rgba(iFloor(current.clouds_color.x*255.f),iFloor(current.clouds_color.y*255.f),
        iFloor(current.clouds_color.z*255.f),iFloor(current.clouds_color.w*255.f));
    xr_vector<v_clouds> vertices(points.size());
    for(u32 i=0;i<points.size();++i) vertices[i].set(points[i],C0,C1);
    EnvDescriptorMixerRenderNative::Impl& mixer=*NativeEnvironmentMixer(current).impl;
    R_ASSERT(mixer.clouds.size()>=2);
    auto a=NativeEnvironmentTextureView(mixer.clouds[0].second.Get(),"native clouds A missing");
    auto b=NativeEnvironmentTextureView(mixer.clouds[1].second.Get(),"native clouds B missing");
    auto tone=NativeEnvironmentTextureView(impl->tonemap.Get(),"native clouds require world $user$tonemap");
    u32 aniso; float bias; NativeResourcesDX11().GetSamplerGlobals(aniso,bias);
    NativeResourcesDX11().InvalidateBindings();
    const HRESULT hr=impl->gpu->DrawClouds(NativeEnvironmentFrame(world),&vertices.front(),u32(vertices.size()),
        &indices.front(),u32(indices.size()),a,b,tone,aniso,bias);
    NativeResourcesDX11().InvalidateBindings();
    NativeEnvironmentCheck(hr,"draw clouds",*impl->gpu); NativeEnvironmentCount(u32(vertices.size()),u32(indices.size()));
}

