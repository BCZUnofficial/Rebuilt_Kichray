#include "stdafx.h"
#include "NativeLightingIndirect.h"
#include "NativeSceneLights.h"

void NativeRenderIndirect(NativeSceneLight& source,NativeSceneLightOwner& owner,INativeReflectedLightConsumer& consumer)
{
    if (!owner.Settings().gi_enabled) return;

    NativeSceneLight LIGEN(owner);
    // Defined native boundary for the original uninitialized stack cache stamp.
    LIGEN.m_xform_frame=u32(-1);
    LIGEN.set_type(IRender_Light::REFLECTED);
    LIGEN.set_shadow(false);
    LIGEN.set_cone(PI_DIV_2*2.f);

    xr_vector<NativeSceneIndirectLight>& Lvec=source.indirect;
    if (Lvec.empty()) return;
    float LE=source.color.intensity();
    for (u32 it=0; it<Lvec.size(); it++) {
        NativeSceneIndirectLight& LI=Lvec[it];
        float LIE=LE*LI.E;
        if (LIE < owner.Settings().gi_clip) continue;
        Fvector T;T.set(source.color.r,source.color.g,source.color.b).mul(LI.E);
        LIGEN.set_color(T.x,T.y,T.z);

        Fvector L_up,L_right;L_up.set(0,1,0);
        if (_abs(L_up.dotproduct(LI.D))>.99f) L_up.set(0,0,1);
        L_right.crossproduct(L_up,LI.D).normalize();
        LIGEN.spatial.sector=LI.S;
        LIGEN.set_position(LI.P);
        LIGEN.set_rotation(LI.D,L_right);

        float Emax=LIE;
        float Emin=1.f/255.f;
        float x=(Emax-Emin)/Emin;
        if (x < 0.1f) continue;
        LIGEN.set_range(x);

        consumer.AccumulateReflected(LIGEN);
    }
}
