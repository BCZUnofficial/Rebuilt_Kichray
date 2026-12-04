#pragma once

#include "associative_vector.h"

#define MIN_LEGS_COUNT	1
#define MAX_LEGS_COUNT	4 

struct MotionID;

struct SStepParam {
	struct{
		float	time;
		float	power;
	} step[MAX_LEGS_COUNT];

	u8			cycles;
};

//DEFINE_MAP(MotionID, SStepParam, STEPS_MAP, STEPS_MAP_IT);
typedef associative_vector<MotionID, SStepParam>	STEPS_MAP;
typedef STEPS_MAP::iterator							STEPS_MAP_IT;

struct SStepInfo {
    u32 last_update_frame;
    u16 motion;
    bool include_start;
    SStepParam params;
    bool disable;

    SStepInfo() : last_update_frame(u32(-1)), motion(u16(-1)), include_start(false), disable(true) {}
};

// CStepManager is embedded in actor, stalker and monster types across modules.
static_assert(sizeof(SStepInfo) == 48 && offsetof(SStepInfo, params) == 8, "step manager layout");

enum ELegType {
	eFrontLeft,
	eFrontRight,
	eBackRight,
	eBackLeft
};

