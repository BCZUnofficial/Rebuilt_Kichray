#include "../stdafx.h"
#ifdef KR_STATIC_GAME
#include "../NativeRenderStatic.h"
#endif
#include "../NativeRenderModule.h"
#include "../NativeRenderStartup.h"
#include "../NativeWaterStepQueue.h"
#include "../NativeWaterImpactQueue.h"
#include "../NativeWaterImpactSurface.h"

native_water::ImpactQueue& native_water::WaterImpacts()
{
    static ImpactQueue queue;
    return queue;
}

namespace {
using namespace native_water_impact;
bool ValidPoint(const Vec3& p) { return _valid(p.x) && _valid(p.y) && _valid(p.z); }
unsigned __cdecl TraceWater(const Vec3* from,const Vec3* to,Span* spans,unsigned capacity)
{
    if(!from || !to || !spans || !capacity || !ValidPoint(*from) || !ValidPoint(*to)) return 0;
    return native_water::ImpactTrace(*from,*to,spans,capacity);
}
int __cdecl WaterCovers(float x,float y,float z)
{
    return _valid(x) && _valid(y) && _valid(z) && native_water::ImpactSubmerged(x,y,z);
}
void __cdecl ReportWetSpan(unsigned kind,const Vec3* from,const Vec3* to,unsigned flags)
{
    if(kind!=Bullet && kind!=Bolt && kind!=GrenadeEntry && kind!=GrenadeBlast) return;
    if(!from || !to || !ValidPoint(*from) || !ValidPoint(*to)) return;
    if(kind!=Bullet && !(flags & EnterSurface)) return;
    native_water::WaterImpacts().Push({*from,*to,kind,flags,Device.dwTimeGlobal});
}
}

extern "C" const native_water_impact::Api* __cdecl xrRender_QueryWaterImpacts()
{
    static const native_water_impact::Api api={TraceWater,WaterCovers,ReportWetSpan};
    return &api;
}

extern "C" int __cdecl xrRender_WaterFootHeight(float x,float y,float z,float* surfaceY)
{
    return surfaceY && _valid(x) && _valid(y) && _valid(z) && native_water::FootHeight(x,y,z,*surfaceY);
}

extern "C" int __cdecl xrRender_WaterGrenadeSurface(float x,float y,float z,float* surfaceY)
{
    return surfaceY && native_water::GrenadeSurfaceHeight(x,y,z,*surfaceY);
}

native_water::StepQueue& native_water::WaterSteps()
{
    static StepQueue queue;
    return queue;
}

extern "C" void __cdecl xrRender_WaterStep(float x,float y,float z,float power,unsigned owner,unsigned flags)
{
    if(!_valid(x) || !_valid(y) || !_valid(z) || !_valid(power)) return;
    native_water::WaterSteps().Push({x,y,z,clampr(power,0.f,1.f),owner,flags,Device.dwTimeGlobal});
}

namespace
{
IRenderDeviceBackend* __cdecl Backend() { return &XR_R4_ENTRY(GetNativeDX11Backend)(); }
const NativeRenderModuleAPI api = {
    sizeof(NativeRenderModuleAPI), NativeRenderModuleVersion, Backend,
    XR_R4_ENTRY(InitializeNativeRenderInterface), XR_R4_ENTRY(DestroyNativeRenderInterface),
    XR_R4_ENTRY(NativeRenderInitializeConsole)
};
}

// Explicit entry point: no renderer work or engine callbacks from DllMain.
extern "C" const NativeRenderModuleAPI* __cdecl xrRender_QueryInterface(
    std::uint32_t version, std::uint32_t size)
{
    return version == NativeRenderModuleVersion && size == sizeof(NativeRenderModuleAPI) ? &api : 0;
}
