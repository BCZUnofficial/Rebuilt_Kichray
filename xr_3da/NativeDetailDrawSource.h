#pragma once

// The visibility producer owns the slot items. Pack them in source draw order
// for one upload and keep the range used by each model/variant.
namespace native_detail_draw
{
struct Range { unsigned first, count; };

template<class Manager,class Instances,class Ranges>
unsigned Collect(const Manager& manager,Instances& instances,Ranges& ranges)
{
    unsigned count=0;
    for(const auto& variant:manager.m_visibles)
        for(const auto& visible:variant)
            for(const auto* items:visible)
                count+=static_cast<unsigned>(items->size());
    if(instances.size()<count) instances.resize(count);

    const unsigned order[]={1,2,0}; // two wind variants followed by still grass
    unsigned next=0;
    for(unsigned variant:order){
        for(unsigned model=0;model<manager.objects.size();++model){
            auto& range=ranges[variant][model];
            range.first=next;
            for(const auto* items:manager.m_visibles[variant][model]){
                for(const auto* item:*items){
                    const auto& m=item->mRotY;
                    const float scale=item->scale_calculated;
                    instances[next++]={
                        {{m._11*scale,m._21*scale,m._31*scale,m._41},
                         {m._12*scale,m._22*scale,m._32*scale,m._42},
                         {m._13*scale,m._23*scale,m._33*scale,m._43}},
                        item->c_sun,item->c_hemi
                    };
                }
            }
            range.count=next-range.first;
        }
    }
    return count;
}

template<class Manager,class Host,class Ranges>
void Dump(Manager& manager,Host& host,const Ranges& ranges,unsigned variant,unsigned element)
{
    host.ResetVisibleStatistic();
    for(unsigned model=0;model<manager.objects.size();++model){
        auto& object=*manager.objects[model];auto& visible=manager.m_visibles[variant][model];
        if(visible.empty())continue;
        host.Material(model,element);
        const auto range=ranges[variant][model];
        if(range.count){
            host.Draw(model,element,range.first,range.count,
                range.count*object.number_vertices,range.count*(object.number_indices/3));
        }
        visible.clear_not_free();
    }
}
template<class Manager,class Host,class Ranges>
void Render(Manager& manager,Host& host,const Ranges& ranges)
{
    using Vector=typename Host::Vector;
    Vector direction1,direction2;
    const float tau=host.PiTimesTwo();
    const float time=host.Time();
    float rotation1=tau*time/manager.swing_current.rot1;
    float rotation2=tau*time/manager.swing_current.rot2;
    direction1.set(host.Sin(rotation1),0,host.Cos(rotation1),0).normalize().mul(manager.swing_current.amp1);
    direction2.set(host.Sin(rotation2),0,host.Cos(rotation2),0).normalize().mul(manager.swing_current.amp2);
    const float scale=1.f/float(16384);Vector wave;
    wave.set(1.f/5.f,1.f/7.f,1.f/3.f,time*manager.swing_current.speed);
    host.Constants(scale,scale,host.LightAnisotropy(),host.LightAmbient());
    host.Wave(wave.div(tau));host.Direction(direction1);
    Dump(manager,host,ranges,1,0);
    wave.set(1.f/3.f,1.f/7.f,1.f/5.f,time*manager.swing_current.speed);
    host.Wave(wave.div(tau));host.Direction(direction2);
    Dump(manager,host,ranges,2,0);
    host.Constants(scale,scale,scale,1.f);
    // Source sets xform=Device.mFullTransform here, but this R2 shader has no
    // xform constant. It consumes current m_WV/m_WVP for still and wave alike.
    host.StillTransform();
    Dump(manager,host,ranges,0,1);
}
}
