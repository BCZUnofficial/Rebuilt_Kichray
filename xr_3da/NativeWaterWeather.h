#pragma once
#include "NativeRainMath.h"
#include "../gamedata/shaders/r4/shared/water_wave_parameters.h"

namespace native_water
{
constexpr float CalmWaveSpeed[3] = {.35f,.22f,.146f}; // radians per simulation second
// Owned by the R4 scene and ticked once before any lighting or surface pass.
struct Weather
{
    bool ready = false;
    unsigned rain_epoch = 0;            // exact 24-bit index of the ring-clock period
    float weather[4] = {};              // rain at impact, filtered normalized wind XZ, ring clock
    float phase[4] = {0,0,0,1};         // three wrapped wave travel phases, seconds since rain stopped

    void SeedClock(float timeOfDay)
    {
        // A reproducible starting phase for the saved game clock. Game time
        // is only read on load; subsequent phase speed is in simulation seconds.
        const float seconds = native_rain::Finite(timeOfDay) && timeOfDay>=0 ? timeOfDay * 0.1f : 0;
        for(unsigned i=0;i<3;++i) phase[i]=::fmodf(seconds*CalmWaveSpeed[i],6.28318530718f);
        weather[3]=::fmodf(seconds,100.f);
        rain_epoch=unsigned(seconds/100.f)&0x00ffffffu;
    }

    void Update(float density, float heading, float speed, float delta)
    {
        constexpr float tau = 6.28318530718f;
        float rain = native_rain::Density(density);
        if (rain < .001f) rain = 0;     // the same onset as CEffectorRain
        float wind[2];
        native_rain::WorldWind(heading, native_rain::Density(speed / 15.f), wind);
        const float dt = native_rain::Finite(delta) && delta > 0 ? (delta < .25f ? delta : .25f) : 0;
        if (!ready) {
            weather[0] = rain;
            weather[1] = wind[0]; weather[2] = wind[1];
            phase[3] = rain > 0 ? -1.f : 1.f;
            ready = true;
        }
        if (rain > 0) {
            const float limit = dt * (rain > weather[0] ? 4.f : 1.15f);
            const float change = rain - weather[0];
            weather[0] += change < -limit ? -limit : (change > limit ? limit : change);
        }
        // Wind accelerates the three fixed waves instead of rotating their
        // coordinates: a direction change cannot translate distant water instantly.
        const float follow = 1.f - ::expf(-.5f * dt);
        weather[1] += (wind[0]-weather[1]) * follow;
        weather[2] += (wind[1]-weather[2]) * follow;
        weather[3] += dt;
        if (weather[3] >= 100) {
            weather[3] -= 100; // integer cycles for all three ring layers
            rain_epoch=(rain_epoch+1)&0x00ffffffu;
        }
        if (rain > 0) phase[3] = -1.f;
        else {
            if (phase[3] < 0) phase[3] = 0;
            phase[3] += dt;
            // The last impact keeps its original density until its own life ends.
            if (phase[3] >= 1) {phase[3] = 1; weather[0] = 0;}
        }
        const float direction[3][2] = {{WATER_WAVE_DIR0_XZ},{WATER_WAVE_DIR1_XZ},{WATER_WAVE_DIR2_XZ}};
        const float frequency[3] = {WATER_WAVE_K_XYZ};
        for (unsigned i=0;i<3;++i) {
            const float windAlong = direction[i][0]*weather[1] + direction[i][1]*weather[2];
            phase[i] += dt * (CalmWaveSpeed[i] + 1.6f * frequency[i] * windAlong);
            if (phase[i] >= tau) phase[i] -= tau;
            if (phase[i] < 0) phase[i] += tau;
        }
    }

};
}
