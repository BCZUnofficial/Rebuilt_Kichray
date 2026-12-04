////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_update_manager.h
//	Created 	: 25.12.2002
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife Simulator update manager
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "alife_update_manager.h"
#include "staggered_stalker_spawns.h"
#include "alife_simulator_header.h"
#include "alife_time_manager.h"
#include "alife_graph_registry.h"
#include "alife_schedule_registry.h"
#include "alife_spawn_registry.h"
#include "alife_object_registry.h"
#include "ef_storage.h"
#include "xrserver.h"
#include "level.h"
#include "graph_engine.h"
#include "../x_ray.h"
#include "restriction_space.h"
#include "profiler.h"
#include "mt_config.h"

using namespace ALife;

extern string_path g_last_saved_game;

namespace {
// ALife has one simulator per single-player session. Its update manager owns this state.
struct StalkerSpawnPacing {
	CALifeUpdateManager& simulator;
	xr_vector<shared_str> names;
	xr_map<ALife::_OBJECT_ID, shared_str> owners;
	GameGraph::_LEVEL_ID indexed_level;
	bool indexed;
	xr_vector<ALife::_OBJECT_ID> pending;
	bool sent_since_receive;
	bool has_spawned;
	u32 scheduled_frame;
	u32 last_spawn_frame;
	bool active;

	explicit StalkerSpawnPacing(CALifeUpdateManager* owner) : simulator(*owner), indexed_level(0), indexed(false), sent_since_receive(false), has_spawned(false), scheduled_frame(0),
		last_spawn_frame(0), active(false)
	{
		string_path path;
		if (!FS.exist(path, "$game_config$", "misc\\staggered_stalker_spawns.ltx"))
			return;
		CInifile settings(path, TRUE);
		if (!settings.section_exist("stalkers"))
			return;
		for (const auto& entry : settings.r_section("stalkers").Data)
			names.push_back(entry.first);
	}

	void index_level(const CALifeLevelRegistry& level)
	{
		if (indexed && indexed_level == level.level_id())
			return;
		indexed = true;
		indexed_level = level.level_id();
		owners.clear();
		pending.clear();
		sent_since_receive = false;
		has_spawned = false;
		if (names.empty())
			return;
		for (const auto& entry : level.objects()) {
			CSE_ALifeDynamicObject* object = entry.second;
			if (object->ID_Parent != u16(-1) || !object->cast_human_abstract())
				continue;
			LPCSTR alias = object->name_replace();
			if (!alias)
				continue;
			for (const shared_str& name : names)
				if (!xr_strcmp(*name, alias)) {
					owners.insert(std::make_pair(object->ID, name));
					break;
				}
		}
	}

	bool matches(CSE_ALifeDynamicObject* object) const
	{
		if (object->m_bOnline || object->ID_Parent != u16(-1))
			return false;
		const auto owner = owners.find(object->ID);
		if (owner == owners.end())
			return false;
		// IDs can be reused when an object is destroyed.
		LPCSTR alias = object->name_replace();
		return object->cast_human_abstract() && alias && !xr_strcmp(*owner->second, alias);
	}
	bool wait_for_next_owner(u32 frame) const
	{
		// Leave two frames for the previous stalker's first client/AI updates.
		return has_spawned && frame - last_spawn_frame < 3u;
	}

	void defer(ALife::_OBJECT_ID id)
	{
		if (std::find(pending.begin(), pending.end(), id) == pending.end())
			pending.push_back(id);
	}

	bool switch_owner(CALifeSwitchManager& manager, CSE_ALifeDynamicObject* object, u32 frame)
	{
		const ALife::_OBJECT_ID id = object->ID;
		manager.switch_object(object);
		// The stock switch can instead reject online, or release a redundant object.
		const CALifeSwitchManager& registry = manager;
		CSE_ALifeDynamicObject* result = registry.objects().object(id, true);
		if (!result || !result->m_bOnline)
			return false;
		has_spawned = true;
		last_spawn_frame = frame;
		sent_since_receive = true;
		return true;
	}

};

StalkerSpawnPacing* stalker_spawn_pacing = 0;

class CSwitchPredicate {
private:
	CALifeSwitchManager *m_switch_manager;
	StalkerSpawnPacing* m_pacing;

public:
	CSwitchPredicate(CALifeSwitchManager* manager, StalkerSpawnPacing* pacing)
		: m_switch_manager(manager), m_pacing(pacing) {}

	IC	bool	operator()		(CALifeLevelRegistry::_iterator &i, u64 cycle_count, bool) const
	{
		if ((*i).second->m_switch_counter	== cycle_count)
			return					(false);

		(*i).second->m_switch_counter	= cycle_count;
		return						(true);
	}

	IC	void	operator()		(CALifeLevelRegistry::_iterator &i, u64 cycle_count) const
	{
		CSE_ALifeDynamicObject* object = i->second;
		if (!m_pacing || !m_pacing->matches(object)) {
			m_switch_manager->switch_object(object);
			return;
		}
		// Keep a family together. Older deferred owners retain their original order.
		if (m_pacing->sent_since_receive || !m_pacing->pending.empty() ||
			m_pacing->wait_for_next_owner(m_pacing->scheduled_frame)) {
			m_pacing->defer(object->ID);
			return;
		}
		m_pacing->switch_owner(*m_switch_manager, object, m_pacing->scheduled_frame);
	}
};

void switch_level_objects(CALifeUpdateManager& manager, StalkerSpawnPacing* pacing)
{
	START_PROFILE("ALife/switch");
	manager.graph().level().update(CSwitchPredicate(&manager, pacing));
	STOP_PROFILE
}
} // namespace

void continue_stalker_spawns_after_events(CLevel& level)
{
	StalkerSpawnPacing* pacing = stalker_spawn_pacing;
	if (!pacing || !pacing->active || !level.bReady || Device.Paused() || Device.dwPrecacheFrame)
		return;
	// Local SP SendTo_LL calls Level().OnMessage synchronously. Anything issued
	// before this frame's ClientReceive/ProcessGameEvents has now left their FIFO.
	pacing->sent_since_receive = false;
	if (pacing->pending.empty() || pacing->wait_for_next_owner(Device.dwFrame))
		return;

	if (!ai().get_alife())
		return;
	CALifeUpdateManager& simulator = pacing->simulator;
	if (!simulator.initialized())
		return;
	const CALifeLevelRegistry& registry = simulator.graph().level();
	if (registry.level_id() != pacing->indexed_level) {
		pacing->pending.clear();
		return;
	}

	// This runs on the main thread after the previous frame's ALife worker
	// has joined and before the current frame's worker is dispatched.
	ai().ef_storage().alife_evaluation(true);
	while (!pacing->pending.empty()) {
		const ALife::_OBJECT_ID id = pacing->pending.front();
		pacing->pending.erase(pacing->pending.begin());
		CSE_ALifeDynamicObject* object = registry.object(id, true);
		if (object && pacing->matches(object) && pacing->switch_owner(simulator, object, Device.dwFrame))
			break;
	}
}

CALifeUpdateManager::CALifeUpdateManager	(xrServer *server, LPCSTR section) :
	CALifeSwitchManager		(server,section),
	CALifeSurgeManager		(server,section),
	CALifeStorageManager	(server,section),
	CALifeSimulatorBase		(server,section)
{
	shedule.t_min			= pSettings->r_s32	(section,"schedule_min");
	shedule.t_max			= pSettings->r_s32	(section,"schedule_max");
	shedule_register		();

	m_max_process_time		= pSettings->r_s32	(section,"process_time");
	m_update_monster_factor	= pSettings->r_float(section,"update_monster_factor");
	m_objects_per_update	= pSettings->r_u32	(section,"objects_per_update");
	m_changing_level		= false;
	m_first_time			= true;
}

CALifeUpdateManager::~CALifeUpdateManager	()
{
	shedule_unregister		();
	Device.remove_from_seq_parallel	(
		fastdelegate::FastDelegate0<>(
			this,
			&CALifeUpdateManager::update
		)
	);
	xr_delete(stalker_spawn_pacing);
}

float CALifeUpdateManager::shedule_Scale	()
{
	return					(.5f); // (schedule_min + schedule_max)*0.5f
}

void CALifeUpdateManager::update_switch	()
{
	init_ef_storage						();

	if (stalker_spawn_pacing)
		stalker_spawn_pacing->index_level(graph().level());
	switch_level_objects(*this, 0);
}

void CALifeUpdateManager::update_scheduled	(bool init_ef)
{
	if (init_ef)
		init_ef_storage					();

	START_PROFILE("ALife/scheduled");
	scheduled().update					();
	STOP_PROFILE
}

void CALifeUpdateManager::update			()
{
	init_ef_storage();
	switch_level_objects(*this, stalker_spawn_pacing && stalker_spawn_pacing->active ? stalker_spawn_pacing : 0);
	update_scheduled					(false);
}

void CALifeUpdateManager::shedule_Update	(u32 dt)
{
	ISheduled::shedule_Update		(dt);

	if (!initialized())
		return;

	// Capture frame and load state on the main thread before scheduling ALife.
	if (stalker_spawn_pacing) {
		stalker_spawn_pacing->index_level(graph().level());
		stalker_spawn_pacing->scheduled_frame = Device.dwFrame;
		stalker_spawn_pacing->active = !m_first_time && !m_changing_level &&
			g_pGameLevel && g_pGameLevel->bReady && !Device.dwPrecacheFrame &&
			!stalker_spawn_pacing->owners.empty();
	}

	if (!m_first_time && g_mt_config.test(mtALife)) {
		Device.seqParallel.push_back(
			fastdelegate::FastDelegate0<>(
				this,
				&CALifeUpdateManager::update
			)
		);
		return;
	}

	m_first_time					= false;

	START_PROFILE("ALife/update")
	update							();
	STOP_PROFILE
}

void CALifeUpdateManager::set_process_time	(int microseconds)
{
	graph().set_process_time		(float(microseconds) - float(microseconds)*update_monster_factor()/1000000.f);
}

void CALifeUpdateManager::objects_per_update(const u32 &objects_per_update)
{
	scheduled().objects_per_update	(objects_per_update);
}

void CALifeUpdateManager::init_ef_storage() const
{
	ai().ef_storage().alife_evaluation(true);
}

bool CALifeUpdateManager::change_level	(NET_Packet &net_packet)
{
	if (m_changing_level)
		return						(false);

//	prepare_objects_for_save		();
	// we couldn't use prepare_objects_for_save since we need 
	// get updates from client 
	// then change actor server entity 
	// then call client net_Save 
	// then restore actor server entity 
	Level().ClientSend				();

	m_changing_level				= true;
    const bool pacing_was_active = stalker_spawn_pacing && stalker_spawn_pacing->active;
    if (stalker_spawn_pacing)
        stalker_spawn_pacing->active = false;

	GameGraph::_GRAPH_ID			safe_graph_vertex_id	= graph().actor()->m_tGraphID;
	u32								safe_level_vertex_id	= graph().actor()->m_tNodeID;
	Fvector							safe_position			= graph().actor()->o_Position;
	Fvector							safe_angles				= graph().actor()->o_Angle;
	SRotation						safe_torso				= graph().actor()->o_torso;
	
	GameGraph::_GRAPH_ID			holder_safe_graph_vertex_id = GameGraph::_GRAPH_ID(-1);
	u32								holder_safe_level_vertex_id = u32(-1);
	Fvector							holder_safe_position = Fvector().set(flt_max,flt_max,flt_max);
	Fvector							holder_safe_angles = Fvector().set(flt_max,flt_max,flt_max);
	CSE_ALifeObject					*holder = 0;

	net_packet.r					(&graph().actor()->m_tGraphID,sizeof(graph().actor()->m_tGraphID));
	net_packet.r					(&graph().actor()->m_tNodeID,sizeof(graph().actor()->m_tNodeID));
	net_packet.r_vec3				(graph().actor()->o_Position);
	net_packet.r_vec3				(graph().actor()->o_Angle);

	Level().ClientSave				();

	graph().actor()->o_torso.yaw	= graph().actor()->o_Angle.y;
	graph().actor()->o_torso.pitch	= graph().actor()->o_Angle.x;
	graph().actor()->o_torso.roll	= 0.f;

	if (graph().actor()->m_holderID != 0xffff) {
		holder						= objects().object(graph().actor()->m_holderID);

		holder_safe_graph_vertex_id	= holder->m_tGraphID;
		holder_safe_level_vertex_id	= holder->m_tNodeID;
		holder_safe_position		= holder->o_Position;
		holder_safe_angles			= holder->o_Angle;

		holder->m_tGraphID			= graph().actor()->m_tGraphID;
		holder->m_tNodeID			= graph().actor()->m_tNodeID;
		holder->o_Position			= graph().actor()->o_Position;
		holder->o_Angle				= graph().actor()->o_Angle;
	}

	string256						autoave_name;
	strconcat						(sizeof(autoave_name),autoave_name,Core.UserName,"_","autosave");
    const bool saved = save(autoave_name);

	graph().actor()->m_tGraphID		= safe_graph_vertex_id;
	graph().actor()->m_tNodeID		= safe_level_vertex_id;
	graph().actor()->o_Position		= safe_position;
	graph().actor()->o_Angle		= safe_angles;
	graph().actor()->o_torso		= safe_torso;

	if (graph().actor()->m_holderID != 0xffff) {
		VERIFY						(holder);
		holder->m_tGraphID			= holder_safe_graph_vertex_id;
		holder->m_tNodeID			= holder_safe_level_vertex_id;
		holder->o_Position			= holder_safe_position;
		holder->o_Angle				= holder_safe_angles;
	}

    if (!saved) {
        m_changing_level = false;
        if (stalker_spawn_pacing)
            stalker_spawn_pacing->active = pacing_was_active;
        return false;
    }

    if (stalker_spawn_pacing)
        stalker_spawn_pacing->pending.clear();
    LPCSTR options = strstr(**m_server_command_line, "/");
    VERIFY(options);
    string256 command;
    *m_server_command_line = strconcat(sizeof(command), command, autoave_name, options);
    return true;
}

#include "../igame_persistent.h"
#include "../Environment.h"
void CALifeUpdateManager::new_game			(LPCSTR save_name)
{
	g_pGamePersistent->Environment().ResetSurfaceWetness();
	g_pGamePersistent->LoadTitle		("st_creating_new_game");
	Msg									("* Creating new game...");

	unload								();
	reload								(m_section);
	spawns().load						(save_name);

#ifdef PRIQUEL
	graph().on_load						();
#endif // PRIQUEL

	server().PerformIDgen				(0x0000);
	time_manager().init					(m_section);
	VERIFY								(can_register_objects());
	
	can_register_objects				(false);
	spawn_new_objects					();
	can_register_objects				(true);

	CALifeObjectRegistry::OBJECT_REGISTRY::iterator	I = objects().objects().begin();
	CALifeObjectRegistry::OBJECT_REGISTRY::iterator	E = objects().objects().end();
	for ( ; I != E; ++I)
		(*I).second->on_register		();

	if (save(save_name))
        Msg("* New game is successfully created!");
}

void CALifeUpdateManager::load			(LPCSTR game_name, bool no_assert, bool new_only)
{
	g_pGamePersistent->LoadTitle		("st_loading_alife_simulator");

#ifdef DEBUG
	Memory.mem_compact					();
	u32									memory_usage = Memory.mem_usage();
#endif

	if (new_only || !CALifeStorageManager::load(game_name)) {
		R_ASSERT3						(new_only || no_assert && xr_strlen(game_name),"Cannot find the specified saved game ",game_name);
		new_game						(game_name);
	} else {
		strcpy_s(g_last_saved_game, m_save_name);
		*strext(g_last_saved_game) = 0;
	}

#ifdef DEBUG
	Msg									("* Loading alife simulator is successfully completed (%7.3f Mb)",float(Memory.mem_usage() - memory_usage)/1048576.0);
#endif
	g_pGamePersistent->LoadTitle		("st_server_connecting");
}

void CALifeUpdateManager::reload		(LPCSTR section)
{
	CALifeSimulatorBase::reload			(section);
	xr_delete(stalker_spawn_pacing);
	stalker_spawn_pacing = xr_new<StalkerSpawnPacing>(this);
	set_process_time					((int)m_max_process_time);
	objects_per_update					(m_objects_per_update);
}

bool CALifeUpdateManager::load_game		(LPCSTR game_name, bool no_assert)
{
	{
		string_path				temp,file_name;
		strconcat				(sizeof(temp),temp,game_name,SAVE_EXTENSION);
		FS.update_path			(file_name,"$game_saves$",temp);
		if (!FS.exist(file_name)) {
			R_ASSERT3			(no_assert,"There is no saved game ",file_name);
			return				(false);
		}
	}
	string512					S,S1;
	strcpy						(S,**m_server_command_line);
	LPSTR						temp = strchr(S,'/');
	R_ASSERT2					(temp,"Invalid server options!");
	strconcat					(sizeof(S1),S1,game_name,temp);
	*m_server_command_line		= S1;
	return						(true);
}

void CALifeUpdateManager::set_switch_online		(ALife::_OBJECT_ID id, bool value)
{
	CSE_ALifeDynamicObject			*object = objects().object(id);
	VERIFY							(object);
	object->can_switch_online		(value);
}

void CALifeUpdateManager::set_switch_offline	(ALife::_OBJECT_ID id, bool value)
{
	CSE_ALifeDynamicObject			*object = objects().object(id);
	VERIFY							(object);
	object->can_switch_offline		(value);
}

void CALifeUpdateManager::set_interactive		(ALife::_OBJECT_ID id, bool value)
{
	CSE_ALifeDynamicObject			*object = objects().object(id);
	VERIFY							(object);
	object->interactive				(value);
}

void CALifeUpdateManager::jump_to_level			(LPCSTR level_name) const
{
	const CGameGraph::SLevel			&level = ai().game_graph().header().level(level_name);
	GameGraph::_GRAPH_ID				dest = GameGraph::_GRAPH_ID(-1);
	GraphEngineSpace::CGameLevelParams	evaluator(level.id());
	bool								failed = !ai().graph_engine().search(ai().game_graph(),graph().actor()->m_tGraphID,GameGraph::_GRAPH_ID(-1),0,evaluator);
	if (failed) {
		Msg								("! Cannot build path via game graph from the current level to the level %s!",level_name);
		float							min_dist = flt_max;
		Fvector							current = ai().game_graph().vertex(graph().actor()->m_tGraphID)->game_point();
		GameGraph::_GRAPH_ID			n = ai().game_graph().header().vertex_count();
		for (GameGraph::_GRAPH_ID i=0; i<n; ++i)
			if (ai().game_graph().vertex(i)->level_id() == level.id()) {
				float					distance = ai().game_graph().vertex(i)->game_point().distance_to_sqr(current);
				if (distance < min_dist) {
					min_dist			= distance;
					dest				= i;
				}
			}
		if (!ai().game_graph().vertex(dest)) {
			Msg							("! There is no game vertices on the level %s, cannot jump to the specified level",level_name);
			return;
		}
	}
	else
		dest							= (GameGraph::_GRAPH_ID)evaluator.selected_vertex_id();
	NET_Packet							net_packet;
	net_packet.w_begin					(M_CHANGE_LEVEL);
	net_packet.w						(&dest,sizeof(dest));
	
	u32									vertex_id = ai().game_graph().vertex(dest)->level_vertex_id();
	net_packet.w						(&vertex_id,sizeof(vertex_id));
	
	Fvector								level_point = ai().game_graph().vertex(dest)->level_point();
	net_packet.w						(&level_point,sizeof(level_point));
	net_packet.w_vec3					(Fvector().set(0.f,0.f,0.f));
	Level().Send						(net_packet,net_flags(TRUE));
}

void CALifeUpdateManager::teleport_object	(ALife::_OBJECT_ID id, GameGraph::_GRAPH_ID game_vertex_id, u32 level_vertex_id, const Fvector &position)
{
	CSE_ALifeDynamicObject					*object = objects().object(id,true);
	if (!object) {
		Msg									("! cannot teleport entity with id %d",id);
		return;
	}

#ifdef DEBUG
	if (psAI_Flags.test(aiALife)) {
		Msg									("[LSS] teleporting object [%s][%s][%d] from level [%s], position [%f][%f][%f] to level [%s], position [%f][%f][%f]",
			object->name_replace(),
			*object->s_name,
			object->ID,
			*(ai().game_graph().header().level(ai().game_graph().vertex(object->m_tGraphID)->level_id()).name()),
			VPUSH(ai().game_graph().vertex(object->m_tGraphID)->level_point()),
			*(ai().game_graph().header().level(ai().game_graph().vertex(game_vertex_id)->level_id()).name()),
			VPUSH(ai().game_graph().vertex(game_vertex_id)->level_point())
		);
	}
#endif

	if (object->m_bOnline)
		switch_offline						(object);
	graph().change							(object,object->m_tGraphID,game_vertex_id);
	object->m_tNodeID						= level_vertex_id;
	object->o_Position						= position;
	CSE_ALifeMonsterAbstract				*monster_abstract = smart_cast<CSE_ALifeMonsterAbstract*>(object);
	if (monster_abstract)
		monster_abstract->m_tNextGraphID	= object->m_tGraphID;
}

void CALifeUpdateManager::add_restriction	(ALife::_OBJECT_ID id, ALife::_OBJECT_ID restriction_id, const RestrictionSpace::ERestrictorTypes &restriction_type)
{
	CSE_ALifeDynamicObject					*object = objects().object(id,true);
	if (!object) {
		Msg									("! cannot add restriction with id %d to the entity with id %d, because there is no creature with the specified id",restriction_id,id);
		return;
	}
	
	CSE_ALifeDynamicObject					*object_restrictor = objects().object(restriction_id,true);
	if (!object_restrictor) {
		Msg									("! cannot add restriction with id %d to the entity with id %d, because there is no space restrictor with the specified id",restriction_id,id);
		return;
	}

	CSE_ALifeCreatureAbstract				*creature = smart_cast<CSE_ALifeCreatureAbstract*>(object);
	if (!creature) {
		Msg									("! cannot add restriction with id %d to the entity with id %d, because there is an object with the specified id, but it is not a creature",restriction_id,id);
		return;
	}
	
	CSE_ALifeSpaceRestrictor				*restrictor = smart_cast<CSE_ALifeSpaceRestrictor*>(object_restrictor);
	if (!restrictor) {
		Msg									("! cannot add restriction with id %d to the entity with id %d, because there is an object with the specified id, but it is not a space restrictor",restriction_id,id);
		return;
	}

	switch (restriction_type) {
		case RestrictionSpace::eRestrictorTypeOut : {
#ifdef DEBUG
			if (std::find(creature->m_dynamic_out_restrictions.begin(),creature->m_dynamic_out_restrictions.end(),restriction_id) != creature->m_dynamic_out_restrictions.end()) {
				Msg							("! cannot add out-restriction with id %d, name %s to the entity with id %d, name %s, because it is already added",restriction_id,restrictor->name_replace(),id,creature->name_replace());
				return;
			}
#endif

			creature->m_dynamic_out_restrictions.push_back(restriction_id);

			break;
		}
		case RestrictionSpace::eRestrictorTypeIn : {
#ifdef DEBUG
			if (std::find(creature->m_dynamic_in_restrictions.begin(),creature->m_dynamic_in_restrictions.end(),restriction_id) != creature->m_dynamic_in_restrictions.end()) {
				Msg							("! cannot add in-restriction with id %d, name %s to the entity with id %d, name %s, because it is already added",restriction_id,restrictor->name_replace(),id,creature->name_replace());
				return;
			}
#endif

			creature->m_dynamic_in_restrictions.push_back(restriction_id);

			break;
		}
		default :  {
			Msg								("! Invalid restriction type!");
			return;
		}
	}
}

void CALifeUpdateManager::remove_restriction(ALife::_OBJECT_ID id, ALife::_OBJECT_ID restriction_id, const RestrictionSpace::ERestrictorTypes &restriction_type)
{
	CSE_ALifeDynamicObject					*object = objects().object(id,true);
	if (!object) {
		Msg									("! cannot remove restriction with id %d to the entity with id %d, because there is no creature with the specified id",restriction_id,id);
		return;
	}
	
	CSE_ALifeDynamicObject					*object_restrictor = objects().object(restriction_id,true);
	if (!object_restrictor) {
		Msg									("! cannot remove restriction with id %d to the entity with id %d, because there is no space restrictor with the specified id",restriction_id,id);
		return;
	}

	CSE_ALifeCreatureAbstract				*creature = smart_cast<CSE_ALifeCreatureAbstract*>(object);
	if (!creature) {
		Msg									("! cannot remove restriction with id %d to the entity with id %d, because there is an object with the specified id, but it is not a creature",restriction_id,id);
		return;
	}
	
	CSE_ALifeSpaceRestrictor				*restrictor = smart_cast<CSE_ALifeSpaceRestrictor*>(object_restrictor);
	if (!restrictor) {
		Msg									("! cannot remove restriction with id %d to the entity with id %d, because there is an object with the specified id, but it is not a space restrictor",restriction_id,id);
		return;
	}

	switch (restriction_type) {
		case RestrictionSpace::eRestrictorTypeOut : {
			xr_vector<ALife::_OBJECT_ID>::iterator	I = std::find(creature->m_dynamic_out_restrictions.begin(),creature->m_dynamic_out_restrictions.end(),restriction_id);
			if (I == creature->m_dynamic_out_restrictions.end()) {
				Msg							("~ cannot remove restriction with id [%d][%s] to the entity with id [%d][%s], because it is not added",restriction_id,object_restrictor->name_replace(),id,object->name_replace());
				return;
			}

			creature->m_dynamic_out_restrictions.erase(I);

			break;
		}
		case RestrictionSpace::eRestrictorTypeIn : {
			xr_vector<ALife::_OBJECT_ID>::iterator	I = std::find(creature->m_dynamic_in_restrictions.begin(),creature->m_dynamic_in_restrictions.end(),restriction_id);
			if (I == creature->m_dynamic_in_restrictions.end()) {
				Msg							("~ cannot remove restriction with id [%d][%s] to the entity with id [%d][%s], because it is not added",restriction_id,object_restrictor->name_replace(),id,object->name_replace());
				return;
			}

			creature->m_dynamic_in_restrictions.erase(I);

			break;
		}
		default :  {
			Msg								("! Invalid restriction type!");
			return;
		}
	}
}

void CALifeUpdateManager::remove_all_restrictions	(ALife::_OBJECT_ID id, const RestrictionSpace::ERestrictorTypes &restriction_type)
{
	CSE_ALifeDynamicObject					*object = objects().object(id,true);
	if (!object) {
		Msg									("! cannot remove restrictions to the entity with id %d, because there is no creature with the specified id",id);
		return;
	}

	CSE_ALifeCreatureAbstract				*creature = smart_cast<CSE_ALifeCreatureAbstract*>(object);
	if (!creature) {
		Msg									("! cannot remove restriction to the entity with id %d, because there is an object with the specified id, but it is not a creature",id);
		return;
	}

	switch (restriction_type) {
		case RestrictionSpace::eRestrictorTypeOut : {
			creature->m_dynamic_out_restrictions.clear();
			break;
		}
		case RestrictionSpace::eRestrictorTypeIn : {
			creature->m_dynamic_in_restrictions.clear();
			break;
		}
		default : NODEFAULT;
	}
}
