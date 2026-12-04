#pragma once
#include "NativeRainMath.h"

namespace native_rain
{
constexpr unsigned LensRainCapacity = 32;
constexpr unsigned LensSplashCapacity = 24;
constexpr unsigned LensDropCapacity = LensRainCapacity + LensSplashCapacity;

// One float4 per live drop. Radius is a fraction of the viewport height.
struct LensDropSprite
{
    float x, y, radius, opacity;
};
static_assert(sizeof(LensDropSprite) == 4 * sizeof(float), "lens drop shader layout");

struct LensDropLight
{
    float r, g, b, splash;
};
static_assert(sizeof(LensDropLight) == 4 * sizeof(float), "lens light shader layout");

class LensDrops
{
    struct Life
    {
        float age, duration;
    };

    LensDropSprite sprites_[LensDropCapacity] = {};
    LensDropLight lights_[LensDropCapacity] = {};
    Life lives_[LensDropCapacity] = {};
    unsigned count_ = 0;
    unsigned rain_count_ = 0;
    unsigned random_ = 0x735ac9e1u;
    unsigned splash_random_ = 0x3acd7821u;
    unsigned last_frame_ = 0;
    bool has_frame_ = false;
    float arrivals_ = 0.f;
    float next_arrival_ = 0.6f;

    static float RandomUnit(unsigned& state)
    {
        state = 1664525u * state + 1013904223u;
        return (state >> 8) * (1.f / 16777216.f);
    }

    static float SmoothUnit(float value)
    {
        const float x = Density(value);
        return x * x * (3.f - 2.f * x);
    }

    static float Opacity(const Life& life, bool splash)
    {
        const float remaining = life.duration - life.age;
        const float onset = splash ? .045f : .12f;
        return SmoothUnit(life.age / onset) * SmoothUnit(remaining / (.22f * life.duration));
    }

    void Age(float seconds, bool keepRain)
    {
        unsigned live = 0;
        rain_count_ = 0;
        for (unsigned i = 0; i < count_; ++i)
        {
            const bool splash = lights_[i].splash > 0.f;
            Life life = lives_[i];
            life.age += seconds;
            if (life.age >= life.duration || (!splash && !keepRain))
                continue;
            lives_[live] = life;
            sprites_[live] = sprites_[i];
            lights_[live] = lights_[i];
            sprites_[live].opacity = Opacity(life, splash);
            if (!splash) ++rain_count_;
            ++live;
        }
        count_ = live;
    }

    void Spawn(float age, const LensDropLight& incident)
    {
        const float x = RandomUnit(random_);
        const float y = RandomUnit(random_);
        const float size = RandomUnit(random_);
        const Life life = {age, 3.4f + 3.2f * RandomUnit(random_)};
        lives_[count_] = life;
        sprites_[count_] = {x, y, .007f + .021f * size * size, Opacity(life, false)};
        lights_[count_] = incident;
        lights_[count_].splash = 0.f;
        ++rain_count_;
        ++count_;
    }

public:
    void Reset()
    {
        count_ = 0;
        rain_count_ = 0;
        random_ = 0x735ac9e1u;
        splash_random_ = 0x3acd7821u;
        has_frame_ = false;
        arrivals_ = 0.f;
        next_arrival_ = .6f;
    }

    void ClearRain()
    {
        if (rain_count_ != 0) Age(0.f, false);
        arrivals_ = 0.f;
        next_arrival_ = .6f;
    }

    // One accepted foot contact. Pitch sets the number of arrivals only.
    void SplashStep(float lookY, const LensDropLight& incident)
    {
        if (!Finite(lookY)) return;
        const float amount = SmoothUnit(.5f - lookY);
        const unsigned requested = static_cast<unsigned>(6.f * amount + .5f);
        const unsigned available = LensSplashCapacity - (count_ - rain_count_);
        const unsigned drops = requested < available ? requested : available;
        for (unsigned i = 0; i < drops; ++i)
        {
            const float x = .025f + .95f * RandomUnit(splash_random_);
            const float y = .06f + .92f * std::sqrt(RandomUnit(splash_random_));
            const float size = RandomUnit(splash_random_);
            const Life life = {.012f, 1.05f + .9f * RandomUnit(splash_random_)};
            lives_[count_] = life;
            sprites_[count_] = {x, y, .010f + .020f * size * size, Opacity(life, true)};
            lights_[count_] = incident;
            lights_[count_].splash = 1.f;
            ++count_;
        }
    }

    // Called once per rendered gameplay frame with unpaused simulation delta.
    // Weather, cover and sight direction govern only the arrival of new drops.
    void Update(unsigned frame, float seconds, float look_y, float rain_density, float exposure,
                const LensDropLight& incident)
    {
        if (has_frame_ && last_frame_ == frame)
            return;
        if (!has_frame_)
            random_ ^= frame * 2654435761u;
        last_frame_ = frame;
        has_frame_ = true;
        if (!Finite(seconds) || seconds <= 0.f)
            return;
        const float dt = seconds < .25f ? seconds : .25f;
        Age(dt, true);

        // A two-degree band tolerates hand movement when looking at the horizon.
        // Arrival fades to zero by six degrees below it.
        const float level = Finite(look_y) ? SmoothUnit((look_y + .105f) / .07f) : 0.f;
        const float upward = SmoothUnit((look_y - .035f) / .965f);
        const float rate = (4.f + 4.42f * upward) * level * EffectiveRain(rain_density) * Density(exposure);
        const unsigned target = 10u + static_cast<unsigned>(19.f * upward + .5f);
        if (rate <= 0.f || rain_count_ >= target)
        {
            arrivals_ = 0.f;
            return;
        }

        arrivals_ += dt * rate;
        while (arrivals_ >= next_arrival_ && rain_count_ < target)
        {
            arrivals_ -= next_arrival_;
            Spawn(arrivals_ / rate, incident);
            next_arrival_ = .8f + .4f * RandomUnit(random_);
        }
        if (rain_count_ == target)
            arrivals_ = 0.f;
    }

    unsigned Count() const { return count_; }
    const LensDropSprite* Sprites() const { return sprites_; }
    const LensDropLight* Lights() const { return lights_; }
};
}
