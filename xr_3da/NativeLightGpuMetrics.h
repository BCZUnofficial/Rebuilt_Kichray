#pragma once
#include "NativeDeviceDX11.h"
#include <d3d11.h>

// Render-thread diagnostics. A frame that has not completed on the GPU keeps its
// slot; a busy ring drops new samples without blocking the render thread.
class NativeLightGpuMetrics
{
public:
    enum Pass { SunNear, SunFar, Shafts, ShaftsComposite, LocalNormal, LocalPending, WaterDirect, Count };

    NativeLightGpuMetrics(NativeDeviceDX11& device, bool enabled) : device_(device), enabled_(enabled) {}
    ~NativeLightGpuMetrics() { Reset(); }
    NativeLightGpuMetrics(const NativeLightGpuMetrics&) = delete;
    NativeLightGpuMetrics& operator=(const NativeLightGpuMetrics&) = delete;

    void Reset()
    {
        if (active_) EndFrame();
        for (auto& slot : slots_) {
            Release(slot.disjoint);
            for (auto& times : slot.time) {
                Release(times[0]);
                Release(times[1]);
            }
            slot = {};
        }
        context_ = nullptr;
        unavailable_ = false;
        sequence_ = next_ = 0;
    }

    void BeginFrame(unsigned frame)
    {
        if (!enabled_ || unavailable_) return;
        if (active_) EndFrame();
        if ((sequence_++ & 3u) != 0) return;
        const auto view = device_.BorrowedView();
        context_ = view.context;
        if (!view.device || !context_) return;
        for (auto& slot : slots_)
            if (slot.pending && frame - slot.frame >= 4) Resolve(slot);
        for (unsigned i = 0; i < SlotCount; ++i) {
            Slot& slot = slots_[next_];
            next_ = (next_ + 1) % SlotCount;
            if (slot.pending) continue;
            if (!slot.disjoint && !Allocate(view.device, slot)) {
                unavailable_ = true;
                Msg("! [r4-light-gpu] timestamp queries unavailable");
                return;
            }
            slot.frame = frame;
            slot.mask = 0;
            context_->Begin(slot.disjoint);
            active_ = &slot;
            return;
        }
    }

    void BeginPass(Pass pass)
    {
        if (active_) context_->End(active_->time[pass][0]);
    }
    void EndPass(Pass pass, bool rendered = true)
    {
        if (!active_ || !rendered) return;
        context_->End(active_->time[pass][1]);
        active_->mask |= 1u << pass;
    }
    void EndFrame()
    {
        if (!active_) return;
        context_->End(active_->disjoint);
        active_->pending = true;
        active_ = nullptr;
    }

private:
    static constexpr unsigned SlotCount = 4;
    struct Slot {
        ID3D11Query* disjoint = nullptr;
        ID3D11Query* time[Count][2] = {};
        unsigned frame = 0, mask = 0;
        bool pending = false;
    };
    static void Release(ID3D11Query*& query)
    {
        if (query) { query->Release(); query = nullptr; }
    }
    static bool Allocate(ID3D11Device* device, Slot& slot)
    {
        D3D11_QUERY_DESC desc = {D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        if (FAILED(device->CreateQuery(&desc, &slot.disjoint))) return false;
        desc.Query = D3D11_QUERY_TIMESTAMP;
        for (auto& pair : slot.time)
            for (auto& query : pair)
                if (FAILED(device->CreateQuery(&desc, &query))) return false;
        return true;
    }
    void Resolve(Slot& slot)
    {
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock = {};
        const UINT flags = D3D11_ASYNC_GETDATA_DONOTFLUSH;
        HRESULT hr = context_->GetData(slot.disjoint, &clock, sizeof(clock), flags);
        if (hr == S_FALSE) return;
        if (FAILED(hr) || clock.Disjoint || !clock.Frequency) { slot.pending = false; return; }

        double ms[Count];
        for (unsigned pass = 0; pass < Count; ++pass) {
            ms[pass] = -1;
            if (!(slot.mask & (1u << pass))) continue;
            UINT64 ticks[2] = {};
            for (unsigned edge = 0; edge < 2; ++edge) {
                hr = context_->GetData(slot.time[pass][edge], &ticks[edge], sizeof(ticks[edge]), flags);
                if (hr == S_FALSE) return;
                if (FAILED(hr)) { slot.pending = false; return; }
            }
            if (ticks[1] < ticks[0]) { slot.pending = false; return; }
            ms[pass] = 1000.0 * double(ticks[1] - ticks[0]) / double(clock.Frequency);
        }
        const double shafts = ms[Shafts] < 0 ? ms[ShaftsComposite] :
            (ms[ShaftsComposite] < 0 ? ms[Shafts] : ms[Shafts] + ms[ShaftsComposite]);
        Msg("* [r4-light-gpu] frame=%u near_ms=%.4f far_ms=%.4f shafts_ms=%.4f shafts_prepare_ms=%.4f shafts_composite_ms=%.4f local_normal_ms=%.4f local_pending_ms=%.4f water_visibility_ms=%.4f",
            slot.frame, ms[SunNear], ms[SunFar], shafts, ms[Shafts], ms[ShaftsComposite], ms[LocalNormal], ms[LocalPending], ms[WaterDirect]);
        slot.pending = false;
    }

    NativeDeviceDX11& device_;
    const bool enabled_;
    bool unavailable_ = false;
    unsigned sequence_ = 0, next_ = 0;
    Slot slots_[SlotCount];
    Slot* active_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;
};
