#pragma once
#include "../NativeWaterImpactEvent.h"
#ifdef KR_STATIC_GAME
#include "../NativeRenderStatic.h"
#include "../RenderBackendSelection.h"
#endif

namespace water_impact_fx
{
enum class Contact { NpcStep, Bullet, Bolt, GrenadeEntry, GrenadeBlast };
void play_actor_splash(Contact source, const Fvector& surface);

inline const native_water_impact::Api* renderer()
{
#ifdef KR_STATIC_GAME
    return IsNativeDX11Backend() ? xrRender_QueryWaterImpacts() : nullptr;
#else
    HMODULE module = GetModuleHandleA("xrRender_R4.dll");
    if (!module) return 0;
    const auto query = reinterpret_cast<native_water_impact::Query>(
        GetProcAddress(module, "xrRender_QueryWaterImpacts"));
    return query ? query() : 0;
#endif
}

// The new export doubles as the capability check for the two grenade events.
inline native_water_impact::GrenadeSurface grenade_surface()
{
#ifdef KR_STATIC_GAME
    return IsNativeDX11Backend() ? &xrRender_WaterGrenadeSurface : nullptr;
#else
    HMODULE module = GetModuleHandleA("xrRender_R4.dll");
    return module ? reinterpret_cast<native_water_impact::GrenadeSurface>(
        GetProcAddress(module, "xrRender_WaterGrenadeSurface")) : 0;
#endif
}

// The renderer clips a traveled segment to actual water triangles. Its returned
// intervals are parametric along the original segment, including surface-only hits.
inline void travel(const native_water_impact::Api& api, native_water_impact::Kind kind,
                   const Fvector& start, const Fvector& end)
{
    using namespace native_water_impact;
    const Vec3 from = {start.x,start.y,start.z}, to = {end.x,end.y,end.z};
    Span spans[8];
    const unsigned count = api.trace(&from, &to, spans, 8);
    Fvector delta;
    delta.sub(end,start);
    for (unsigned i = 0; i < count && i < 8; ++i) {
        const Span& span = spans[i];
        if (kind != Bullet && !(span.flags & EnterSurface)) continue;
        const Vec3 wetFrom = {start.x+delta.x*span.begin, start.y+delta.y*span.begin, start.z+delta.z*span.begin};
        const Vec3 wetTo = {start.x+delta.x*span.end, start.y+delta.y*span.end, start.z+delta.z*span.end};
        api.emit(kind, &wetFrom, &wetTo, span.flags);
        if (span.flags & EnterSurface) {
            Fvector surface;
            surface.set(wetFrom.x, wetFrom.y, wetFrom.z);
            const Contact contact = kind == GrenadeEntry ? Contact::GrenadeEntry :
                                    (kind == Bullet ? Contact::Bullet : Contact::Bolt);
            play_actor_splash(contact, surface);
        }
    }
}

// Query the sheet used by the rendered foot ripple, including stacked water.
inline bool water_at_sole(const Fvector& sole, Fvector& surface)
{
    using namespace native_water_impact;
#ifdef KR_STATIC_GAME
    const auto height = IsNativeDX11Backend() ? &xrRender_WaterFootHeight : nullptr;
#else
    typedef int (__cdecl *FootHeight)(float, float, float, float*);
    HMODULE module = GetModuleHandleA("xrRender_R4.dll");
    const auto height = module ? reinterpret_cast<FootHeight>(
        GetProcAddress(module, "xrRender_WaterFootHeight")) : 0;
#endif
    surface = sole;
    if (height) return height(sole.x, sole.y, sole.z, &surface.y) != 0;

    // Older R4 builds handle NPC water splashes inside the renderer.
    const Api* api = renderer();
    if (!api) return false;
    const Vec3 from = {sole.x,sole.y+.9001f,sole.z}, to = {sole.x,sole.y-.025f,sole.z};
    Span spans[4];
    const unsigned count = api->trace(&from,&to,spans,4);
    for (unsigned i=0; i<count && i<4; ++i)
        if (spans[i].flags & EnterSurface) return true;
    return false;
}
}
