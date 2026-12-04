#include "stdafx.h"
#include "NativeDetailManager.h"
#include <algorithm>

// Keep the dense moving slot grid local to the player. Distant plants use the
// same authored palette, collision projection, models and lights, sampled on a
// coarser world-anchored grid. Only tiles in the current radius stay resident.
void NativeDetailManager::DescribeFarTile(FarTile& tile,int tx,int tz)
{
    const int x0=tx*far_tile_slots,z0=tz*far_tile_slots;
    const int x1=_min(x0+far_tile_slots,int(dtH.size_x));
    const int z1=_min(z0+far_tile_slots,int(dtH.size_z));
    for (int z=z0;z<z1;++z) for (int x=x0;x<x1;++x){
        DetailSlot& slot=dtSlots[z*dtH.size_x+x];
        if (slot.id0==DetailSlot::ID_Empty && slot.id1==DetailSlot::ID_Empty &&
            slot.id2==DetailSlot::ID_Empty && slot.id3==DetailSlot::ID_Empty) continue;
        const float wx=(x-dtH.offs_x)*DETAIL_SLOT_SIZE,wz=(z-dtH.offs_z)*DETAIL_SLOT_SIZE;
        const float y=slot.r_ybase();
        tile.bounds.box.modify(wx,y,wz);
        tile.bounds.box.modify(wx+DETAIL_SLOT_SIZE,y+slot.r_yheight(),wz+DETAIL_SLOT_SIZE);
    }
    if (tile.bounds.box.is_valid()){
        tile.bounds.box.grow(far_padding);
        tile.bounds.box.getsphere(tile.bounds.sphere.P,tile.bounds.sphere.R);
    }
}

void NativeDetailManager::PopulateFarTile(FarTile& tile,int tx,int tz)
{
    const int x0=tx*far_tile_slots,z0=tz*far_tile_slots;
    const int x1=_min(x0+far_tile_slots,int(dtH.size_x));
    const int z1=_min(z0+far_tile_slots,int(dtH.size_z));
    Slot sample;
    for (int z=z0;z<z1;++z) for (int x=x0;x<x1;++x){
        AssignSlot(sample,x-dtH.offs_x,z-dtH.offs_z);
        if (sample.empty) continue;
        cache_Decompress(&sample,true);
        CRandom ranking(0x9e3779b9u^(u32(x)*0x8da6b343u)^(u32(z)*0xd8163841u));
        for (auto& part:sample.G){
            for (auto* item:part.items) tile.items.push_back({item,part.id,0,ranking.randF(0.f,1.f)});
            part.items.clear_not_free(); // ownership transferred to the tile
        }
    }
    tile.populated=true;
}

void NativeDetailManager::ClearFar()
{
    for (auto& list:far_visible) list.clear_not_free();
    for (auto& list:far_lod_visible) list.clear_not_free();
    far_tiles.clear();
    // All tile pointers and render lists have been released. Return pool pages
    // when the slider goes back to its minimum as well as on level unload.
    far_pool.clear();
    far_active=false;
}

namespace
{
float Unit(float v){return _max(0.f,_min(v,1.f));}
}

void NativeDetailManager::UpdateFarVisible(CFrustum& frustum,const Fvector& eye)
{
    if (draw_distance<=near_distance){
        if (far_active) ClearFar();
        return;
    }
    const float limit=float(draw_distance);
    const float width=far_tile_slots*DETAIL_SLOT_SIZE;
    const float x=eye.x+dtH.offs_x*DETAIL_SLOT_SIZE,z=eye.z+dtH.offs_z*DETAIL_SLOT_SIZE;
    const FarCoord lo(_max(0,iFloor((x-limit)/width)),_max(0,iFloor((z-limit)/width)));
    const FarCoord hi(_min((int(dtH.size_x)-1)/far_tile_slots,iFloor((x+limit)/width)),
                      _min((int(dtH.size_z)-1)/far_tile_slots,iFloor((z+limit)/width)));
    if (!far_active || lo!=far_min || hi!=far_max){
        for (auto it=far_tiles.begin();it!=far_tiles.end();){
            const auto& coord=it->first;
            if (coord.first<lo.first || coord.first>hi.first || coord.second<lo.second || coord.second>hi.second){
                for (auto& item:it->second.items) far_pool.destroy(item.instance);
                it=far_tiles.erase(it);
            } else ++it;
        }
        for (int tz=lo.second;tz<=hi.second;++tz) for (int tx=lo.first;tx<=hi.first;++tx){
            if (far_active && tx>=far_min.first && tx<=far_max.first &&
                              tz>=far_min.second && tz<=far_max.second) continue;
            DescribeFarTile(far_tiles[FarCoord(tx,tz)],tx,tz);
        }
        far_min=lo;far_max=hi;far_active=true;
    }

    struct Pending {float distance; FarCoord coord; FarTile* tile;};
    xr_vector<Pending> pending;
    xr_vector<FarTile*> visible;
    for (auto& pair:far_tiles){
        FarTile& tile=pair.second;
        if (!tile.bounds.box.is_valid()) continue;
        Fsphere& sphere=tile.bounds.sphere;
        const float distance=eye.distance_to_sqr(sphere.P);
        const float outer=limit+sphere.R,inner=_max(0.f,32.f-sphere.R);
        if (distance>outer*outer || distance<inner*inner) continue;
        u32 mask=0xff;
        if (fcvNone==frustum.testSAABB(sphere.P,sphere.R,tile.bounds.box.data(),mask) ||
            !host_.Visible(tile.bounds)) continue;
        visible.push_back(&tile);
        if (!tile.populated) pending.push_back({distance,pair.first,&tile});
    }
    // A 360 m circle has over 100,000 source slots. Limit new collision
    // projections per frame and fill the nearest visible tiles first.
    const size_t count=_min(size_t(12),pending.size());
    std::partial_sort(pending.begin(),pending.begin()+count,pending.end(),
        [](const Pending& a,const Pending& b){return a.distance<b.distance;});
    for (size_t i=0;i<count;++i){
        auto& p=pending[i];
        PopulateFarTile(*p.tile,p.coord.first,p.coord.second);
    }

    const float limit2=limit*limit;
    const float outerFade2=.81f*limit2;
    const float density=.3f/host_.Density();
    const float strength=Unit((limit-near_distance)/12.f);
    // Distant detail is mostly a pixel or less in height. Keep a subpixel
    // contribution until the last ten percent of the requested radius.
    const float discard=host_.DiscardSSA()*.015625f;
    Fvector cameraDirection;
    const float projectionPixels=host_.ProjectionPixels(cameraDirection);
    const float eyeDepth=cameraDirection.dotproduct(eye);
    for (auto& list:far_visible) list.clear_not_free();
    for (auto& list:far_lod_visible) list.clear_not_free();
    for (auto* tile:visible) for (FarItem& record:tile->items){
        SlotItem& item=*record.instance;
        const float d2=eye.distance_to_sqr(item.mRotY.c);
        if (d2<=32.f*32.f || d2>=limit2) continue;
        const float coverage=Unit(density*density*90.f*90.f/d2);
        if (record.rank>=coverage) continue;
        const float lod=Unit((coverage-record.rank)*16.f);
        const float nearBlend=Unit((d2-32.f*32.f)/(56.f*56.f-32.f*32.f));
        const float farBlend=Unit((limit2-d2)/(limit2-outerFade2));
        item.scale_calculated=item.scale*strength*nearBlend*farBlend*lod;
        const float radius=item.scale_calculated*objects[record.model]->bv_sphere.R;
        if (radius*radius<=discard*d2) continue;
        if (far_mesh[record.model].triangles){
            const Fvector& p=item.mRotY.c;
            const float depth=cameraDirection.dotproduct(p)-eyeDepth;
            // Spread the switch over several metres and give each tuft a small
            // dead band. The projected size gate keeps large or zoomed tufts full.
            const float switchDistance=64.f+24.f*record.rank+(record.use_lod?-2.f:2.f);
            const float maxPixelRadius=record.use_lod?10.f:8.f;
            record.use_lod=d2>switchDistance*switchDistance && projectionPixels>0.f &&
                radius*projectionPixels<maxPixelRadius*(depth-radius);
        }
        auto& list=record.use_lod?far_lod_visible[record.model]:far_visible[record.model];
        list.push_back(&item);
    }
    for (u32 id=0;id<objects.size();++id){
        if (!far_visible[id].empty()) m_visibles[0][id].push_back(&far_visible[id]);
        // Kept at the tail so the instance packer needs no per-item LOD flag.
        if (!far_lod_visible[id].empty()) m_visibles[0][id].push_back(&far_lod_visible[id]);
    }
}
