#include "stdafx.h"
#include "IEnvironmentRender.h"
#include "IRenderDeviceBackend.h"

EnvDescriptorRenderOwner::EnvDescriptorRenderOwner()
    : implementation(GetRenderDeviceBackend().CreateEnvDescriptorRender())
{
}

EnvDescriptorRenderOwner::EnvDescriptorRenderOwner(const EnvDescriptorRenderOwner& source)
    : implementation(GetRenderDeviceBackend().CreateEnvDescriptorRender())
{
    implementation->Copy(source.Get());
}

EnvDescriptorRenderOwner::~EnvDescriptorRenderOwner()
{
    GetRenderDeviceBackend().DestroyEnvDescriptorRender(implementation);
}

EnvDescriptorRenderOwner& EnvDescriptorRenderOwner::operator=(const EnvDescriptorRenderOwner& source)
{
    implementation->Copy(source.Get());
    return *this;
}

EnvDescriptorMixerRenderOwner::EnvDescriptorMixerRenderOwner()
    : implementation(GetRenderDeviceBackend().CreateEnvDescriptorMixerRender())
{
}

EnvDescriptorMixerRenderOwner::EnvDescriptorMixerRenderOwner(const EnvDescriptorMixerRenderOwner& source)
    : implementation(GetRenderDeviceBackend().CreateEnvDescriptorMixerRender())
{
    implementation->Copy(source.Get());
}

EnvDescriptorMixerRenderOwner::~EnvDescriptorMixerRenderOwner()
{
    GetRenderDeviceBackend().DestroyEnvDescriptorMixerRender(implementation);
}

EnvDescriptorMixerRenderOwner& EnvDescriptorMixerRenderOwner::operator=(const EnvDescriptorMixerRenderOwner& source)
{
    implementation->Copy(source.Get());
    return *this;
}

EnvironmentRenderOwner::EnvironmentRenderOwner()
    : implementation(GetRenderDeviceBackend().CreateEnvironmentRender())
{
}

EnvironmentRenderOwner::EnvironmentRenderOwner(const EnvironmentRenderOwner& source)
    : implementation(GetRenderDeviceBackend().CreateEnvironmentRender())
{
    implementation->Copy(source.Get());
}

EnvironmentRenderOwner::~EnvironmentRenderOwner()
{
    GetRenderDeviceBackend().DestroyEnvironmentRender(implementation);
}

EnvironmentRenderOwner& EnvironmentRenderOwner::operator=(const EnvironmentRenderOwner& source)
{
    implementation->Copy(source.Get());
    return *this;
}

