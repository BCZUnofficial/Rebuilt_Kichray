#pragma once
#include "NativeWaterFootprint.h"

namespace native_water
{
// Keep only positions, and retain the very same per-cell triangle IDs uploaded
// for rain. An XZ cell narrows the search, not the actual shoreline.
class StepSurface
{
    struct Triangle { native_model::Float3 p[3]; };
    std::vector<Triangle> triangles_;
    std::vector<unsigned> cells_;
    float x_=0.f,z_=0.f,inverseCell_=0.f;
    unsigned width_=0,height_=0;
public:
    void Clear()
    {
        std::vector<Triangle>().swap(triangles_);
        std::vector<unsigned>().swap(cells_);
        width_=height_=0;
    }
    void TakeGrid(native_rain::WaterGrid& grid,const std::vector<native_rain::WaterTriangle>& water)
    {
        triangles_.resize(water.size());
        for(size_t i=0;i<water.size();++i)
            for(unsigned j=0;j<3;++j) triangles_[i].p[j]=water[i].p[j];
        cells_.swap(grid.lookup);
        x_=grid.x;z_=grid.z;inverseCell_=grid.inverse_cell;
        width_=grid.width;height_=grid.height;
    }
    bool Height(float x,float soleY,float z,float& result) const
    {
        const float u=(x-x_)*inverseCell_,v=(z-z_)*inverseCell_;
        if(!(u>=0.f && v>=0.f && u<width_ && v<height_))return false;
        const unsigned cell=unsigned(v)*width_+unsigned(u);
        float nearest=1.f;
        bool found=false;
        for(unsigned j=cells_[cell];j<cells_[cell+1];++j) {
            const auto& t=triangles_[cells_[j]];
            const auto& a=t.p[0]; const auto& b=t.p[1]; const auto& c=t.p[2];
            const float bx=b.x-a.x,bz=b.z-a.z,cx=c.x-a.x,cz=c.z-a.z;
            const float determinant=bx*cz-bz*cx;
            if(std::abs(determinant)<=1e-8f)continue;
            const float dx=x-a.x,dz=z-a.z;
            const float wb=(dx*cz-dz*cx)/determinant,wc=(bx*dz-bz*dx)/determinant;
            if(wb<-.000002f || wc<-.000002f || wb+wc>1.000002f)continue;
            const float y=a.y+(b.y-a.y)*wb+(c.y-a.y)*wc;
            const float depth=y-soleY;
            if(depth>=-.025f && depth<=.9f && std::abs(depth)<nearest) {
                result=y; nearest=std::abs(depth); found=true;
            }
        }
        return found;
    }
};
}
