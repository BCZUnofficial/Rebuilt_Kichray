#ifndef XR_ENVIRONMENT_RENDER_NATIVE_H
#define XR_ENVIRONMENT_RENDER_NATIVE_H
#pragma once
#include "IEnvironmentRender.h"

struct NativeTextureDX11;

class EnvDescriptorRenderNative : public IEnvDescriptorRender
{
    friend class EnvDescriptorMixerRenderNative;
    NativeTextureDX11* sky_texture;
    NativeTextureDX11* sky_texture_env;
    NativeTextureDX11* clouds_texture;
    const EnvDescriptorRenderNative* weather_key;
public:
    EnvDescriptorRenderNative();
    virtual ~EnvDescriptorRenderNative();
    static const EnvDescriptorRenderNative* WeatherKey(const CEnvDescriptor& descriptor);
    virtual void Copy(const IEnvDescriptorRender& source);
    virtual void OnDeviceCreate(const CEnvDescriptor& owner);
    virtual void OnDeviceDestroy();
};

class EnvDescriptorMixerRenderNative : public IEnvDescriptorMixerRender
{
    struct Impl;
    Impl* impl;
    friend class EnvironmentRenderNative;
public:
    EnvDescriptorMixerRenderNative();
    virtual ~EnvDescriptorMixerRenderNative();
    virtual void Copy(const IEnvDescriptorMixerRender& source);
    virtual void Destroy();
    virtual void Clear();
    virtual void Lerp(const IEnvDescriptorRender& a, const IEnvDescriptorRender& b);
    // Borrowed weather textures for the future native world combine pass.
    NativeTextureDX11* SkyEnvironment(unsigned index) const;
};

EnvDescriptorMixerRenderNative& NativeEnvironmentMixer(CEnvDescriptorMixer& current);

class EnvironmentRenderNative : public IEnvironmentRender
{
    struct Impl;
    Impl* impl;
public:
    EnvironmentRenderNative();
    virtual ~EnvironmentRenderNative();
    virtual void Copy(const IEnvironmentRender& source);
    virtual void CreateSkyAliases();
    virtual void OnLoad();
    virtual void OnUnload();
    virtual void OnDeviceCreate();
    virtual void OnDeviceDestroy();
    virtual void OnFrame(CEnvDescriptorMixer& current);
    virtual void SetFog(const CEnvDescriptorMixer& current);
    virtual void RenderSky(CEnvDescriptorMixer& current);
    u32 SunDiscColor(u32 authored) const;
    virtual void RenderClouds(CEnvDescriptorMixer& current, FvectorVec& vertices, U16Vec& indices);
};

#endif
