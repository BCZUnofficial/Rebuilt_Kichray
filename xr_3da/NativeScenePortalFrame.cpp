#include "stdafx.h"
#include "NativeSceneVisibility.h"

namespace native_scene_visibility
{
void PortalScene::Unload()
{
    xr_delete(rmPortals);
    pLastSector=0;
    vLastCameraPos.set(0,0,0);
    for(u32 i=0;i<Sectors.size();++i)xr_delete(Sectors[i]);
    Sectors.clear();
    // Native owner releases its own portals; no renderer global owns them.
    for(u32 i=0;i<Portals.size();++i)xr_delete(Portals[i]);
    Portals.clear();
    static_model_=0;static_tris_=0;
}
void PortalScene::CalculateCamera(const Fvector& position)
{
    if(!vLastCameraPos.similar(position,EPS_S))
    {
        Sector* sector=detectSector(position);
        if(0==sector)sector=pLastSector;
        pLastSector=sector;
        vLastCameraPos.set(position);
    }
    if(rmPortals)
    {
        float eps=VIEWPORT_NEAR+EPS_L;
        Fvector box_radius;box_radius.set(eps,eps,eps);
        Sectors_xrc.box_options(CDB::OPT_FULL_TEST);
        Sectors_xrc.box_query(rmPortals,position,box_radius);
        for(int k=0;k<Sectors_xrc.r_count();++k)
        {
            Portal* portal=Portals[rmPortals->get_tris()[Sectors_xrc.r_begin()[k].id].dummy];
            portal->bDualRender=TRUE;
        }
    }
}
void PortalScene::PrecisePortals(const Fvector& position)
{
    if(!rmPortals)return;
    Fvector box_radius;box_radius.set(EPS_L*20,EPS_L*20,EPS_L*20);
    Sectors_xrc.box_options(CDB::OPT_FULL_TEST);
    Sectors_xrc.box_query(rmPortals,position,box_radius);
    for(int k=0;k<Sectors_xrc.r_count();++k)
    {
        Portal* portal=Portals[rmPortals->get_tris()[Sectors_xrc.r_begin()[k].id].dummy];
        portal->bDualRender=TRUE;
    }
}
void PortalTraversal::BuildFades(const Fvector& ambient,xr_vector<FadeVertex>& output)
{
    if(f_portals.empty())return;
    // Source comparator actually orders ascending despite its "back to front" comment.
    std::sort(f_portals.begin(),f_portals.end(),[this](const std::pair<Portal*,float>& a,const std::pair<Portal*,float>& b)
    {
        float d1=i_vBase.distance_to_sqr(a.first->S.P);
        float d2=i_vBase.distance_to_sqr(b.first->S.P);
        return d2>d1;
    });
    u32 count=0;
    for(u32 i=0;i<f_portals.size();++i)count+=f_portals[i].first->getPoly().size()-2;
    output.resize(count*3);
    FadeVertex* v=&*output.begin();
    float range=thresholds.lod_a-thresholds.lod_b;
    u32 ambient_color=color_rgba_f(ambient.x,ambient.y,ambient.z,0);
    for(u32 i=0;i<f_portals.size();++i)
    {
        std::pair<Portal*,float>& p=f_portals[i];
        float difference=p.second-thresholds.lod_b;
        float scale=difference/range;
        int alpha=iFloor((1-scale)*255.5f);clamp(alpha,0,255);
        u32 color=subst_alpha(ambient_color,u32(alpha));
        u32 polygons=p.first->getPoly().size()-2;
        for(u32 triangle=0;triangle<polygons;++triangle)
        {
            v->position=p.first->getPoly()[0];v->color=color;++v;
            v->position=p.first->getPoly()[triangle+1];v->color=color;++v;
            v->position=p.first->getPoly()[triangle+2];v->color=color;++v;
        }
    }
    f_portals.clear();
}
}
