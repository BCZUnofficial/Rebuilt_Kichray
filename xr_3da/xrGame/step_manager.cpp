#include "stdafx.h"
#include "../skeletonanimated.h"
#include "step_manager_defs.h"
#include "step_manager.h"
#include "step_phase.h"
#include "../NativeWaterStepEvent.h"
#include "WaterImpactEffects.h"
#include "Actor.h"
#include "CharacterPhysicsSupport.h"
#include "entity_alive.h"
#include "level.h"
#include "gamepersistent.h"
#include "material_manager.h"
#include "profiler.h"
#include "IKLimbsController.h"

CStepManager::CStepManager() : m_legs_count(0), m_object(0), m_blend(0), m_previous_phase(0.f)
{
}

CStepManager::~CStepManager()
{
}

DLL_Pure *CStepManager::_construct	()
{
	m_object			= smart_cast<CEntityAlive*>(this);
	VERIFY				(m_object);
	return				(m_object);
}

void CStepManager::reload(LPCSTR section)
{
    m_step_info.disable = true;
    m_blend = 0;
    m_steps_map.clear();
    for (u32 i = 0; i < MAX_LEGS_COUNT; ++i) m_foot_bones[i] = BI_NONE;
	m_legs_count		= pSettings->r_u8		(section, "LegsCount");
	LPCSTR anim_section = pSettings->r_string	(section, "step_params");

	if (!pSettings->section_exist(anim_section)) return;
	VERIFY((m_legs_count>=MIN_LEGS_COUNT) && (m_legs_count<=MAX_LEGS_COUNT));

	SStepParam param = {};

	LPCSTR				anim_name, val;
	string16			cur_elem;

	CKinematicsAnimated	*skeleton_animated = smart_cast<CKinematicsAnimated*>(m_object->Visual());

	for (u32 i=0; pSettings->r_line(anim_section,i,&anim_name,&val); ++i) {
		_GetItem (val,0,cur_elem);

		param.cycles = u8(atoi(cur_elem));
		R_ASSERT(param.cycles >= 1);

		for (u32 j=0;j<m_legs_count;j++) {
			_GetItem	(val,1+j*2,		cur_elem);		param.step[j].time	= float(atof(cur_elem));
			_GetItem	(val,1+j*2+1,	cur_elem);		param.step[j].power	= float(atof(cur_elem));
			VERIFY		(_valid(param.step[j].power));			
		}
		
		MotionID motion_id = skeleton_animated->ID_Cycle_Safe(anim_name);
		if (!motion_id) continue;
		
		m_steps_map.insert(mk_pair(motion_id, param));
	}
	
	// reload foot bones
	reload_foot_bones	();

}

void CStepManager::on_animation_start(MotionID motion_id, CBlend* blend)
{
    m_blend = blend;
    m_step_info.disable = true;
    if (!blend) return;
    if (m_object->character_ik_controller())
        m_object->character_ik_controller()->PlayLegs(blend);
    const STEPS_MAP_IT it = m_steps_map.find(motion_id);
    if (it == m_steps_map.end() || blend->timeTotal <= EPS_S) return;

    m_step_info.params = it->second;
    m_step_info.motion = motion_id.val;
    m_step_info.disable = false;
    m_step_info.last_update_frame = u32(-1);
    m_previous_phase = animation_phase();
    // On gait changes the legs inherit their current pose. A marker at that
    // pose belongs to the old gait; only a fresh clip can start with contact.
    m_step_info.include_start = (m_previous_phase == 0.f);
}

float CStepManager::animation_phase() const
{
    return (m_blend->timeCurrent / m_blend->timeTotal) * m_step_info.params.cycles;
}

bool CStepManager::valid_step_blend() const
{
    return !m_step_info.disable && m_blend && m_blend->blend != CBlend::eFREE_SLOT
        && m_blend->motionID.val == m_step_info.motion && m_blend->timeTotal > EPS_S;
}

bool CStepManager::gait_phase(float& radians) const
{
    if (m_legs_count != 2 || !valid_step_blend() || m_blend->stop_at_end) return false;
    return step_phase::biped_radians(animation_phase(), m_step_info.params.step[eFrontLeft].time,
        m_step_info.params.step[eFrontRight].time, radians);
}

// A water contact uses the same authored group (including the surface wave)
// as the player's foot. The material pair remains authoritative for mods.
void water_impact_fx::play_actor_splash(Contact source, const Fvector& surface)
{
    if (g_dedicated_server || Device.dwPrecacheFrame || Device.Paused() || !Level().bReady ||
        surface.distance_to_sqr(Device.vCameraPosition) > 100.f * 100.f) return;

#ifdef KR_STATIC_GAME
    const auto setScale = IsNativeDX11Backend() ? &xrRender_SetWaterParticleScale : nullptr;
#else
    typedef void (__cdecl *SetScale)(IRender_Visual*, const Fvector*, float);
    HMODULE module = GetModuleHandleA("xrRender_R4.dll");
    const auto setScale = module ? reinterpret_cast<SetScale>(
        GetProcAddress(module, "xrRender_SetWaterParticleScale")) : 0;
#endif
    if (!setScale) return; // Earlier R4 builds draw the contact sprite themselves.

    const auto water = GMLib.GetMaterialIt("materials\\water");
    if (water == GMLib.LastMaterial()) return;
    CActor* actor = smart_cast<CActor*>(Level().CurrentEntity());
    u16 actorMaterial = actor ? actor->material().self_material_idx() : GAMEMTL_NONE_IDX;
    if (actorMaterial == GAMEMTL_NONE_IDX) {
        const auto material = GMLib.GetMaterialIt("creatures\\actor");
        if (material == GMLib.LastMaterial()) return;
        actorMaterial = u16(material - GMLib.FirstMaterial());
    }
    SGameMtlPair* pair = GMLib.GetMaterialPair(actorMaterial, u16(water - GMLib.FirstMaterial()));
    if (!pair || pair->CollideParticles.empty()) return;
    const auto& effects = pair->CollideParticles;
    LPCSTR name = *effects[effects.size() == 1 ? 0 : ::Random.randI(effects.size())];

    Fmatrix pose;
    pose.identity();
    pose.k.set(0.f, 1.f, 0.f);
    Fvector::generate_orthonormal_basis(pose.k, pose.j, pose.i);
    pose.c.set(surface);
    CParticlesObject* particle = CParticlesObject::Create(name, TRUE);
    particle->UpdateParent(pose, zero_vel);
    const bool npc = source == Contact::NpcStep;
    const char* kind = "npc";
    float scale = 1.f;
    switch (source) {
    case Contact::Bullet:       kind = "bullet";        scale = .45f; break;
    case Contact::Bolt:         kind = "bolt";          scale = .65f; break;
    case Contact::GrenadeEntry: kind = "grenade_entry"; scale = .80f; break;
    case Contact::GrenadeBlast: kind = "grenade_blast"; break;
    case Contact::NpcStep:      break;
    }
    if (!npc) setScale(particle->renderable.visual, &surface, scale);
    if (npc) GamePersistent().ps_needtoplay.push_back(particle);
    else particle->Play();

    static const bool profile = strstr(Core.Params, "-r4_impact_profile") != 0;
    if (profile) Msg("* [r4-water-contact-ps] frame=%u kind=%s group=%s scale=%.2f x=%.3f y=%.3f z=%.3f",
        Device.dwFrame, kind,
        name, scale, surface.x, surface.y, surface.z);
}

static native_water_step::Notify water_step_sink(CEntityAlive* object)
{
    if ((!object->cast_actor() && !object->cast_stalker()) ||
        Device.vCameraPosition.distance_to_sqr(object->Position()) > 45.f * 45.f)
        return 0;
#ifdef KR_STATIC_GAME
    return IsNativeDX11Backend() ? &xrRender_WaterStep : nullptr;
#else
    HMODULE r4 = GetModuleHandleA("xrRender_R4.dll");
    return r4 ? reinterpret_cast<native_water_step::Notify>(GetProcAddress(r4, "xrRender_WaterStep")) : 0;
#endif
}

static bool submit_water_step(native_water_step::Notify notify, CEntityAlive* object,
    u16 footBone, ELegType leg, float power, bool& replaceParticle)
{
    CActor* actor = object->cast_actor();
    if (actor) {
        CPHMovementControl* movement = actor->character_physics_support()->movement();
        const Fvector& velocity = movement->GetVelocity();
        if (actor->Holder() || movement->Environment() != CPHMovementControl::peOnGround ||
            !(actor->RealMovementState() & mcAnyMove) ||
            velocity.x * velocity.x + velocity.z * velocity.z < 0.01f) return false;
    }

    // The first-person body or an off-camera NPC can have stale cached bones.
    // Sample only the foot's parent chain from the same animation as the sound.
    CKinematicsAnimated* skeleton = smart_cast<CKinematicsAnimated*>(object->Visual());
    if (!skeleton) return false;
    Fmatrix foot;
    skeleton->Bone_GetAnimPos(foot, footBone, u8(-1), true);
    Fvector origin;
    object->XFORM().transform_tiny(origin, foot.c);
    origin.y += 0.20f;
    Fvector down;
    down.set(0.f, -1.f, 0.f);
    collide::rq_result hit;
    if (!Level().ObjectSpace.RayPick(origin, down, 0.58f, collide::rqtBoth, hit, object)) return false;
    unsigned flags = (leg == eFrontRight || leg == eBackRight) ? native_water_step::RightFoot : 0;
    if (actor && actor == Level().CurrentViewEntity() && actor->HUDview()) flags |= native_water_step::ViewActor;
    const u16 material = object->material().last_material_idx();
    if (material != GAMEMTL_NONE_IDX && GMLib.GetMaterialByIdx(material)->Flags.test(SGameMtl::flLiquid))
        flags |= native_water_step::LiquidMaterial;
    clamp(power, 0.f, 1.f);
    origin.y -= hit.range;
    notify(origin.x, origin.y, origin.z, power, object->ID(), flags);
    if (!actor) {
        Fvector surface;
        replaceParticle = water_impact_fx::water_at_sole(origin, surface);
        if (replaceParticle) water_impact_fx::play_actor_splash(water_impact_fx::Contact::NpcStep, surface);
    }
    return true;
}

void CStepManager::update()
{
    START_PROFILE("Step Manager")
    if (!valid_step_blend() || m_step_info.last_update_frame == Device.dwFrame) return;
    // Only the local actor's hidden body needs an explicit clock tick. NPCs
    // keep their existing animation scheduler, render visibility and LOD.
    if (m_object == Level().CurrentViewEntity() && m_object->cast_actor()) {
        CKinematicsAnimated* skeleton = smart_cast<CKinematicsAnimated*>(m_object->Visual());
        if (!skeleton) return;
        skeleton->UpdateTracks();
        if (!valid_step_blend()) return;
    }
    m_step_info.last_update_frame = Device.dwFrame;
    const float previous = m_previous_phase;
    const float current = animation_phase();
    const bool includeStart = m_step_info.include_start;
    m_previous_phase = current;
    m_step_info.include_start = false;
    CMaterialManager& material = m_object->material();
    SGameMtlPair* mtl_pair = (material.self_material_idx() != GAMEMTL_NONE_IDX &&
        material.last_material_idx() != GAMEMTL_NONE_IDX) ? material.get_current_pair() : 0;
    static const bool profile = strstr(Core.Params, "-r4_step_profile") != 0;

    for (u32 i = 0; i < m_legs_count; ++i) {
        const float marker = m_step_info.params.step[i].time;
        if (!step_phase::crossed(previous, current, marker, includeStart)) continue;
        const bool grounded = is_on_ground();
        const bool sound = grounded && mtl_pair && !mtl_pair->StepSounds.empty();
        if (sound) {
            Fvector sound_pos = m_object->Position();
            sound_pos.y += 0.5f;
            GET_RANDOM(mtl_pair->StepSounds).play_no_feedback(m_object,0,0,&sound_pos,&m_step_info.params.step[i].power);
        }
        const ELegType leg = ELegType(i);
        native_water_step::Notify notify = grounded ? water_step_sink(m_object) : 0;
        bool replaceParticle = false;
        bool submitted = notify && m_foot_bones[i] != BI_NONE &&
            submit_water_step(notify, m_object, m_foot_bones[i], leg, m_step_info.params.step[i].power, replaceParticle);
        if (profile)
            Msg("~ step contact frame=%u owner=%u leg=%u phase=%.4f marker=%.4f grounded=%u sound=%u submitted=%u",
                Device.dwFrame, unsigned(m_object->ID()), i, current, marker, unsigned(grounded), unsigned(sound), unsigned(submitted));

        if (!mtl_pair) continue;
        if (!replaceParticle && !mtl_pair->CollideParticles.empty()) {
            LPCSTR ps_name = *mtl_pair->CollideParticles[::Random.randI(0,mtl_pair->CollideParticles.size())];
            CParticlesObject* ps = CParticlesObject::Create(ps_name,TRUE);
            Fmatrix pos;
            pos.k.set(0.f,1.f,0.f);
            Fvector::generate_orthonormal_basis(pos.k, pos.j, pos.i);
            pos.c.set(get_foot_position(leg));
            ps->UpdateParent(pos,Fvector().set(0.f,0.f,0.f));
            GamePersistent().ps_needtoplay.push_back(ps);
        }
        event_on_step();
    }
    STOP_PROFILE
}

//////////////////////////////////////////////////////////////////////////
// Function for foot processing
//////////////////////////////////////////////////////////////////////////
Fvector	CStepManager::get_foot_position(ELegType leg_type)
{
	R_ASSERT2(m_foot_bones[leg_type] != BI_NONE, "foot bone had not been set");

	CKinematics *pK					= smart_cast<CKinematics*>(m_object->Visual());
	const Fmatrix& bone_transform = pK->LL_GetBoneInstance(m_foot_bones[leg_type]).mTransform;	

	Fmatrix					global_transform;
	global_transform.mul_43	(m_object->XFORM(),bone_transform);

	return global_transform.c;
}

void CStepManager::load_foot_bones	(CInifile::Sect &data)
{
	for (CInifile::SectCIt I=data.Data.begin(); I!=data.Data.end(); ++I){
		const CInifile::Item& item	= *I;

		u16 index = smart_cast<CKinematics*>(m_object->Visual())->LL_BoneID(*item.second);
		VERIFY3(index != BI_NONE, "foot bone not found", *item.second);

		if (xr_strcmp(*item.first, "front_left") == 0) 			m_foot_bones[eFrontLeft]	= index;
		else if (xr_strcmp(*item.first, "front_right")== 0)		m_foot_bones[eFrontRight]	= index;
		else if (xr_strcmp(*item.first, "back_right")== 0)		m_foot_bones[eBackRight]	= index;
		else if (xr_strcmp(*item.first, "back_left")== 0)		m_foot_bones[eBackLeft]		= index;
	}
}

void CStepManager::reload_foot_bones()
{
	CInifile* ini = smart_cast<CKinematics*>(m_object->Visual())->LL_UserData();
	if(ini&&ini->section_exist("foot_bones")){
		load_foot_bones(ini->r_section("foot_bones"));
	}
	else {
		if (!pSettings->line_exist(*m_object->cNameSect(),"foot_bones"))
			R_ASSERT2(false,"section [foot_bones] not found in monster user_data");
		load_foot_bones(pSettings->r_section(pSettings->r_string(*m_object->cNameSect(),"foot_bones")));
	}

	// проверка на соответсвие
	int count = 0;
	for (u32 i = 0; i < MAX_LEGS_COUNT; i++) 
		if (m_foot_bones[i] != BI_NONE) count++;

	VERIFY(count == m_legs_count);
}
