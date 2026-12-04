#pragma once

// Value-only, optional interface between xrGame and the DX11 renderer.
namespace native_water_impact {
struct Vec3 { float x, y, z; };
struct Span { float begin, end; unsigned flags; };
enum Boundary : unsigned { EnterSurface=1, ExitSurface=2 };
enum Kind : unsigned { Bullet=1, Bolt=2, GrenadeEntry=3, GrenadeBlast=4 };
// This optional export also signals support for both grenade contact kinds.
typedef int (__cdecl *GrenadeSurface)(float x,float y,float z,float* surfaceY);
struct Api {
    unsigned (__cdecl *trace)(const Vec3* from, const Vec3* to, Span* spans, unsigned capacity);
    int (__cdecl *submerged)(float x, float y, float z);
    void (__cdecl *emit)(unsigned kind, const Vec3* wetFrom, const Vec3* wetTo, unsigned flags);
};
typedef const Api* (__cdecl *Query)();
}
