#pragma once
#include "NativeDetailManager.h"
class NativeWorldScene;
class NativeDeviceDX11;
class NativeRenderResourcesDX11;
class NativeWorldDetailsDX11;

// Level-scoped source Details owner. GPU model buffers are managed equivalents:
// target resize does not discard the cache, source wind phase or model data.
class NativeWorldDetailsPass
{
public:
    NativeWorldDetailsPass(NativeWorldScene&,NativeDeviceDX11&,NativeRenderResourcesDX11&,const NativeDetailSourceCaps&);
    ~NativeWorldDetailsPass();
    void Load();
    void Unload();
    void Schedule();
    void StopParallel();
    void Render();
    NativeDetailManager& Manager();
    NativeWorldDetailsDX11& GPU();
private:
    struct Impl;Impl* impl_;
    NativeWorldDetailsPass(const NativeWorldDetailsPass&)=delete;
    NativeWorldDetailsPass& operator=(const NativeWorldDetailsPass&)=delete;
};
