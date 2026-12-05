#include "stdafx.h"
#include "ai_object_location_impl.h"

void CAI_ObjectLocation::game_vertex(const GameGraph::_GRAPH_ID	game_vertex_id)
{
	VERIFY				(ai().game_graph().valid_vertex_id(game_vertex_id));
	m_game_vertex_id	= game_vertex_id;
}

void CAI_ObjectLocation::level_vertex(const u32 level_vertex_id)
{
	VERIFY				(ai().level_graph().valid_vertex_id(level_vertex_id));
	m_level_vertex_id	= level_vertex_id;
}
