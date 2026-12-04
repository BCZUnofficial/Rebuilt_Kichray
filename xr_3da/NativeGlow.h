#pragma once
#include "Render.h"

// Literal SoC xrRender_R2/r2.cpp CGlow: only the active flag has state.
// This is the R2 implementation contract, not an unsupported effect fallback.
class NativeGlow : public IRender_Glow
{
    bool active_;
public:
    NativeGlow():active_(false){}
    void set_active(bool value) override {active_=value;}
    bool get_active() override {return active_;}
    void set_position(const Fvector&) override {}
    void set_direction(const Fvector&) override {}
    void set_radius(float) override {}
    void set_texture(LPCSTR) override {}
    void set_color(const Fcolor&) override {}
    void set_color(float,float,float) override {}
};
