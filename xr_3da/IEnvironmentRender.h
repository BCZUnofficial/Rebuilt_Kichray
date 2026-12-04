#ifndef XR_ENVIRONMENT_RENDER_H
#define XR_ENVIRONMENT_RENDER_H
#pragma once

class CEnvDescriptor;
class CEnvDescriptorMixer;

class IEnvDescriptorRender
{
public:
    virtual ~IEnvDescriptorRender() {}
    virtual void Copy(const IEnvDescriptorRender& source) = 0;
    virtual void OnDeviceCreate(const CEnvDescriptor& owner) = 0;
    virtual void OnDeviceDestroy() = 0;
};

class IEnvDescriptorMixerRender
{
public:
    virtual ~IEnvDescriptorMixerRender() {}
    virtual void Copy(const IEnvDescriptorMixerRender& source) = 0;
    virtual void Destroy() = 0;
    virtual void Clear() = 0;
    virtual void Lerp(const IEnvDescriptorRender& a, const IEnvDescriptorRender& b) = 0;
};

class IEnvironmentRender
{
public:
    virtual ~IEnvironmentRender() {}
    virtual void Copy(const IEnvironmentRender& source) = 0;
    virtual void CreateSkyAliases() = 0;
    virtual void OnLoad() = 0;
    virtual void OnUnload() = 0;
    virtual void OnDeviceCreate() = 0;
    virtual void OnDeviceDestroy() = 0;
    virtual void OnFrame(CEnvDescriptorMixer& current) = 0;
    virtual void SetFog(const CEnvDescriptorMixer& current) = 0;
    virtual void RenderSky(CEnvDescriptorMixer& current) = 0;
    virtual void RenderClouds(CEnvDescriptorMixer& current, FvectorVec& vertices, U16Vec& indices) = 0;
};

// Value owners preserve descriptor/mixer copy assignment and implicit release
// positions. Each copy has its own service and shares only underlying resources.
class ENGINE_API EnvDescriptorRenderOwner
{
    IEnvDescriptorRender* implementation;
public:
    EnvDescriptorRenderOwner();
    EnvDescriptorRenderOwner(const EnvDescriptorRenderOwner& source);
    ~EnvDescriptorRenderOwner();
    EnvDescriptorRenderOwner& operator=(const EnvDescriptorRenderOwner& source);
    IEnvDescriptorRender& Get() { return *implementation; }
    const IEnvDescriptorRender& Get() const { return *implementation; }
    IEnvDescriptorRender* operator->() const { return implementation; }
};

class ENGINE_API EnvDescriptorMixerRenderOwner
{
    IEnvDescriptorMixerRender* implementation;
public:
    EnvDescriptorMixerRenderOwner();
    EnvDescriptorMixerRenderOwner(const EnvDescriptorMixerRenderOwner& source);
    ~EnvDescriptorMixerRenderOwner();
    EnvDescriptorMixerRenderOwner& operator=(const EnvDescriptorMixerRenderOwner& source);
    IEnvDescriptorMixerRender& Get() { return *implementation; }
    const IEnvDescriptorMixerRender& Get() const { return *implementation; }
    IEnvDescriptorMixerRender* operator->() const { return implementation; }
};

class ENGINE_API EnvironmentRenderOwner
{
    IEnvironmentRender* implementation;
public:
    EnvironmentRenderOwner();
    EnvironmentRenderOwner(const EnvironmentRenderOwner& source);
    ~EnvironmentRenderOwner();
    EnvironmentRenderOwner& operator=(const EnvironmentRenderOwner& source);
    IEnvironmentRender& Get() { return *implementation; }
    const IEnvironmentRender& Get() const { return *implementation; }
    IEnvironmentRender* operator->() const { return implementation; }
};

#endif
