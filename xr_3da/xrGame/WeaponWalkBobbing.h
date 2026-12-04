#pragma once

#include <math.h>

// Cosmetic, local HUD motion driven by actual horizontal travel speed.
// Weapon mass changes the response, not the distance covered per step.
namespace WeaponWalkBobbing
{
struct Pose
{
    float x, y, z;
    float heading, pitch, bank;
    Pose() : x(0), y(0), z(0), heading(0), pitch(0), bank(0) {}
};

struct Profile
{
    float lateral, vertical, rotation, response;
    bool enabled;
};

inline float Limit(float value, float low, float high)
{
    return value < low ? low : (value > high ? high : value);
}

inline Profile MakeProfile(unsigned int weaponType, float mass)
{
    Profile p = {0, 0, 0, 0.1f, false};
    float referenceMass = 3.5f;
    // SoC ef_weapon_type: pistol, rifle/SMG, shotgun, sniper, launcher.
    switch (weaponType)
    {
    case 5: p = {0.012f, 0.006f, 0.017f, 0.070f, true}; referenceMass = 1.0f; break;
    case 6: p = {0.010f, 0.005f, 0.011f, 0.110f, true}; break;
    case 7: p = {0.010f, 0.005f, 0.011f, 0.120f, true}; break;
    case 8: p = {0.0085f, 0.004f, 0.008f, 0.140f, true}; referenceMass = 4.5f; break;
    case 9: p = {0.0075f, 0.004f, 0.007f, 0.160f, true}; referenceMass = 6.0f; break;
    default: return p; // Binoculars, knife and throwable items keep their poses.
    }
    if (!(mass > 0.0f)) mass = referenceMass;
    mass = Limit(mass, 0.4f, 12.0f);
    // Overall walking sway +20%; retain the existing mass response.
    const float scale = 1.2f * Limit(sqrtf(referenceMass / mass), 0.65f, 1.25f);
    p.lateral *= scale;
    // Emphasize the up/down pulse at each footfall after inertia filtering.
    p.vertical *= scale * 1.5f;
    p.rotation *= scale;
    p.response = Limit(p.response + 0.012f * (mass - referenceMass), 0.05f, 0.22f);
    return p;
}

class State
{
    Pose m_pose;
    unsigned int m_frame;
    float m_phase;
    float m_speed;

    static void Approach(float& value, float target, float blend)
    {
        value += (target - value) * blend;
        if (fabsf(value) < 0.000001f && target == 0.0f) value = 0.0f;
    }

public:
    State() { Reset(); }
    void Reset() { m_pose = Pose(); m_frame = ~0u; m_phase = 0.0f; m_speed = 0.0f; }

    void Update(unsigned int frame, float dt, bool walking, float groundSpeed,
        float postureScale, const Profile& profile, float strafeDirection = 0.0f, float gaitPhase = -1.f)
    {
        if (m_frame == frame) return; // Multiple HUD consumers share one pose.
        if (m_frame != ~0u && frame - m_frame > 1u) Reset();
        m_frame = frame;
        if (!(dt > 0.0f)) return;
        if (!profile.enabled) { m_pose = Pose(); m_speed = 0.0f; return; }

        // Shift changes actual speed, not whether the actor can bob. No steps
        // while pushing into a wall, airborne, sprinting or aiming (caller gate).
        walking = walking && groundSpeed > 0.1f;
        Pose target;
        if (walking)
        {
            const float speed = Limit(groundSpeed, 0.0f, 6.0f);
            const float speedResponse = 0.10f;
            const float decay = expf(-dt / speedResponse);
            // Exact integral of the smoothed speed over this frame: changing
            // speed never multiplies an absolute timer or jumps the phase.
            const float distance = speed * dt + (m_speed - speed) * speedResponse * (1.0f - decay);
            m_speed = speed + (m_speed - speed) * decay;
            m_phase = gaitPhase >= 0.f ? gaitPhase : fmodf(m_phase + 2.0f * distance, 6.28318530718f);
            const float phase = m_phase;
            const float side = cosf(phase);
            const float step = (gaitPhase >= 0.f ? -1.f : 1.f) * cosf(2.0f * phase);
            const float scale = Limit(postureScale, 0.0f, 1.0f)
                * sqrtf(Limit(m_speed / 3.5f, 0.0f, 1.0f));
            target.x = side * profile.lateral * scale;
            target.y = step * profile.vertical * scale;
            target.heading = sinf(phase) * profile.rotation * 0.25f * scale;
            target.pitch = sinf(2.0f * phase) * profile.rotation * 0.30f * scale;
            // A steady bank towards the strafe is filtered together with the footstep roll.
            target.bank = (3.6f * strafeDirection - side) * profile.rotation * scale;
        }
        if (!walking) m_speed = 0.0f;
        // Once walking ends, settle to rest without generating another step.
        const float response = walking ? profile.response : 0.055f;
        const float blend = 1.0f - expf(-dt / response);
        Approach(m_pose.x, target.x, blend);
        Approach(m_pose.y, target.y, blend);
        Approach(m_pose.z, target.z, blend);
        Approach(m_pose.heading, target.heading, blend);
        Approach(m_pose.pitch, target.pitch, blend);
        Approach(m_pose.bank, target.bank, blend);
    }

    Pose GetPose(float zoomFactor) const
    {
        Pose result = m_pose;
        // Smoothly remove the offset during the existing ADS animation. Fully
        // aimed weapons have exactly zero additional translation and rotation.
        const float hip = 1.0f - Limit(zoomFactor, 0.0f, 1.0f);
        const float scale = hip * hip;
        result.x *= scale; result.y *= scale; result.z *= scale;
        result.heading *= scale; result.pitch *= scale; result.bank *= scale;
        return result;
    }
};
}
