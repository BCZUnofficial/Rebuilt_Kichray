#pragma once
#include "NativeDeviceDX11.h"
#include <d3d11.h>

// Optional capture-only timestamps. Never wait for the GPU on the render thread.
class NativePlanarMetrics {
    struct Sample {
        ID3D11Query *frequency=nullptr, *start=nullptr, *finish=nullptr;
        unsigned frame=0;
        bool pending=false;
    };
    Sample samples_[12];
    Sample* active_=nullptr;
    bool unavailable_=false;
    template<typename T> static void Release(T*& p) { if(p) p->Release(); p=nullptr; }
public:
    ~NativePlanarMetrics() { Reset(); }
    void Reset() {
        for(auto& s : samples_) {
            Release(s.frequency); Release(s.start); Release(s.finish);
            s={};
        }
        active_=nullptr; unavailable_=false;
    }
    void Poll(ID3D11DeviceContext* ctx) {
        const UINT flags=D3D11_ASYNC_GETDATA_DONOTFLUSH;
        for(auto& s : samples_) {
            if(!s.pending) continue;
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq={};
            UINT64 start=0,finish=0;
            const HRESULT f=ctx->GetData(s.frequency,&freq,sizeof(freq),flags);
            if(f==S_FALSE) continue;
            if(f==S_OK && !freq.Disjoint && freq.Frequency) {
                const HRESULT a=ctx->GetData(s.start,&start,sizeof(start),flags);
                const HRESULT b=ctx->GetData(s.finish,&finish,sizeof(finish),flags);
                if(a==S_FALSE || b==S_FALSE) continue;
                if(a==S_OK && b==S_OK && finish>=start)
                    Msg("* [r4-planar-gpu] frame=%u ms=%.4f",s.frame,1000.*double(finish-start)/double(freq.Frequency));
            }
            s.pending=false;
        }
    }
    void Begin(const NativeDeviceDX11::View& v,unsigned frame) {
        if(unavailable_) return;
        for(auto& s : samples_) {
            if(s.pending) continue;
            if(!s.frequency) {
                D3D11_QUERY_DESC d={D3D11_QUERY_TIMESTAMP_DISJOINT,0};
                HRESULT hr=v.device->CreateQuery(&d,&s.frequency);
                d.Query=D3D11_QUERY_TIMESTAMP;
                if(SUCCEEDED(hr)) hr=v.device->CreateQuery(&d,&s.start);
                if(SUCCEEDED(hr)) hr=v.device->CreateQuery(&d,&s.finish);
                if(FAILED(hr)) { unavailable_=true; return; }
            }
            s.frame=frame;
            v.context->Begin(s.frequency);
            v.context->End(s.start);
            active_=&s;
            return;
        }
    }
    void End(ID3D11DeviceContext* ctx) {
        if(!active_) return;
        ctx->End(active_->finish);
        ctx->End(active_->frequency);
        active_->pending=true;
        active_=nullptr;
    }
};
