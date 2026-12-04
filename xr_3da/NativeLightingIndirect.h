#pragma once
class NativeSceneLight;
class NativeSceneLightOwner;

class INativeReflectedLightConsumer
{
public:
    virtual ~INativeReflectedLightConsumer(){}
    virtual void AccumulateReflected(NativeSceneLight&)=0;
};

// Literal render_indirect. The temporary reflected light is reused throughout
// the photon list, including the source same-frame xform cache behavior.
// Its first cache stamp is explicitly defined; the SoC constructor leaves that
// stamp uninitialized. No native claim is made for undefined first-read bytes.
void NativeRenderIndirect(NativeSceneLight&,NativeSceneLightOwner&,INativeReflectedLightConsumer&);
