#pragma once

class NativeWorldScene;
class NativeDeviceDX11;
class NativeRenderResourcesDX11;
struct ID3D11ShaderResourceView;

// A single immutable snapshot until the next successful capture.
// RGB is unexposed scene radiance; A is reflected eye Z (zero means sky).
class NativeWaterPlanarDX11
{
public:
    NativeWaterPlanarDX11(NativeWorldScene&,NativeDeviceDX11&,NativeRenderResourcesDX11&);
    ~NativeWaterPlanarDX11();
    NativeWaterPlanarDX11(const NativeWaterPlanarDX11&)=delete;
    NativeWaterPlanarDX11& operator=(const NativeWaterPlanarDX11&)=delete;
    bool PrepareLevel();
    bool Capture(const Fmatrix& mirroredViewProjection,float waterY,unsigned width,unsigned height);
    ID3D11ShaderResourceView* View() const;
    void Unload();
    void Reset();
private:
    struct Impl;
    Impl* impl_;
};
