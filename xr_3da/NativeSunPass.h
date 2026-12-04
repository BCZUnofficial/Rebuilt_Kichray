#pragma once
#include "NativeSunPlan.h"

namespace native_sun
{
struct PassSettings {bool translucent,ignore_portals,details,filtered;bool fit_far=true;};
// Host semantic contract:
// Build(cascade)->Plan: uses BuildPreliminary before any shadow scene mutation.
// SpecialGraphEmpty() is the source near-entry VERIFY, not a queue clear.
// DisableHOM(), ShadowPhase(), Priority(normal,special), Recorder(bool),
// ReserveCastersForReceivers(), Subspace(plan), AddAllSectorRoots(plan),
// FinalizeFar(plan): finalizes from the actual gathered caster/receiver lists.
// Publish(plan), ClearReceiverCasterBounds(): preserve source lifetime/order.
// NormalGraphAny()/SpecialGraphAny(), BeginShadow(cascade,plan),
// ShadowMatrices(plan), Graph(priority), Details(), SetTranslucent(bool),
// BeginTranslucentShadow(cascade,plan), Sorted(), Accumulator(),
// Accumulate(cascade), RestoreCameraMatrices(), AccumulateFiltered().
// Details has no invented null guard: source requires a live owner when enabled.
template<class Host> void Render(Host& h,const PassSettings& s,Cascade cascade)
{
    Plan plan=h.Build(cascade);
    if(cascade==Cascade::Near)h.VerifySpecialGraphEmpty();
    h.DisableHOM();h.ShadowPhase();h.Priority(true,s.translucent);
    const bool fit_far=cascade==Cascade::Far && s.fit_far;
    if(fit_far){h.ReserveCastersForReceivers();h.Recorder(true);}
    h.Subspace(plan);
    if(cascade!=Cascade::Near)
    {
        if(s.ignore_portals)h.AddAllSectorRoots(plan);
        if(fit_far){h.Recorder(false);h.FinalizeFar(plan);}
    }
    h.Publish(plan);
    if(cascade==Cascade::Far)h.ClearReceiverCasterBounds();
    const bool normal=h.NormalGraphAny();
    const bool special=h.SpecialGraphAny();
    // Accumulation consumes this map even when no caster entered either graph.
    h.BeginShadow(cascade,plan);h.SetTranslucent(false);
    if(normal||special)
    {
        h.ShadowMatrices(plan);h.Graph(0);
        if(cascade==Cascade::Near&&s.details)h.Details();
        if(special)
        {
            h.SetTranslucent(true);h.BeginTranslucentShadow(cascade,plan);
            h.Graph(1);h.Sorted();
        }
    }
    h.Priority(true,false);h.Accumulator();h.Accumulate(cascade);
    h.RestoreCameraMatrices();
}
template<class Host> void RenderFiltered(Host& h,const PassSettings& s)
{
    if(!s.filtered)return;
    h.Accumulator();h.AccumulateFiltered();
}
// Independent volume shadow capture. The caller supplies a camera-near to
// ray-far plan built with the original weather sun direction. No surface sun
// accumulation, cloud state, receiver/caster recording or Far focus is involved.
template<class Host> void RenderVolumeShadow(Host& h,const PassSettings& s,const Plan& plan)
{
    h.VerifySpecialGraphEmpty();
    h.DisableHOM();h.ShadowPhase();h.Priority(true,s.translucent);
    h.Recorder(false);h.Subspace(plan);
    if(s.ignore_portals)h.AddAllSectorRoots(plan);
    const bool normal=h.NormalGraphAny();
    const bool special=h.SpecialGraphAny();
    // Always clear the full shared map, including an empty caster graph.
    h.BeginVolumeShadow(plan);h.SetTranslucent(false);
    if(normal||special)
    {
        h.ShadowMatrices(plan);h.Graph(0);
        if(s.details)h.Details();
        if(special)
        {
            h.SetTranslucent(true);h.BeginTranslucentShadow(Cascade::Near,plan);
            h.Graph(1);h.Sorted();
        }
    }
    h.Priority(true,false);h.EndShadow();h.RestoreCameraMatrices();
}
}
