////////////////////////////////////////////////////////////////////////////
//	Module 		: cover_manager.cpp
//	Created 	: 24.03.2004
//  Modified 	: 24.03.2004
//	Author		: Dmitriy Iassenev
//	Description : Cover manager class
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "level_graph.h"
#include "cover_manager.h"
#include "ai_space.h"
#include "cover_point.h"
#include "object_broker.h"

#include "../../xrCore/xrCpuTasks.h"
#include "../../xrCore/xrLoadMetrics.h"

CCoverManager::CCoverManager				()
{
	m_covers				= 0;
}

CCoverManager::~CCoverManager				()
{
	clear					();
	xr_delete				(m_covers);
}

namespace
{
const u32 verticesPerWord = 32;

bool edge_vertex(const CLevelGraph& graph, const CLevelGraph::CVertex& vertex)
{
    if (!(vertex.cover(0) + vertex.cover(1) + vertex.cover(2) + vertex.cover(3)))
        return false;

    const u32 minCoverValue = 16;
    return (!graph.valid_vertex_id(vertex.link(0)) && vertex.cover(0) < minCoverValue) ||
           (!graph.valid_vertex_id(vertex.link(1)) && vertex.cover(1) < minCoverValue) ||
           (!graph.valid_vertex_id(vertex.link(2)) && vertex.cover(2) < minCoverValue) ||
           (!graph.valid_vertex_id(vertex.link(3)) && vertex.cover(3) < minCoverValue);
}

struct EdgeRange
{
    const CLevelGraph* graph;
    u32* words;
    u32 firstWord, endWord;
};

void __cdecl fill_edge_range(void* context)
{
    const EdgeRange& range = *static_cast<const EdgeRange*>(context);
    const CLevelGraph& graph = *range.graph;
    const u32 vertexCount = graph.header().vertex_count();
    for (u32 word = range.firstWord; word < range.endWord; ++word) {
        const u32 first = word * verticesPerWord;
        const u32 count = _min(verticesPerWord, vertexCount - first);
        u32 bits = 0;
        for (u32 bit = 0; bit < count; ++bit) {
            if (edge_vertex(graph, *graph.vertex(first + bit)))
                bits |= 1u << bit;
        }
        range.words[word] = bits;
    }
}

void build_edge_mask(const CLevelGraph& graph, xr_vector<u32>& words)
{
    // The shared executor has up to two workers; the loading thread fills one range.
    const u32 maxRanges = 3;
    const u32 rangeCount = words.size() >= maxRanges * 128 ? maxRanges : 1;
    EdgeRange ranges[maxRanges];
    xr_cpu_tasks::Task tasks[maxRanges - 1];
    for (u32 i = 0; i < rangeCount; ++i) {
        EdgeRange& range = ranges[i];
        range.graph = &graph;
        range.words = words.data();
        range.firstWord = words.size() * i / rangeCount;
        range.endWord = words.size() * (i + 1) / rangeCount;
        if (i + 1 == rangeCount || !xr_cpu_tasks::Submit(tasks[i], fill_edge_range, &range))
            fill_edge_range(&range);
    }
    // Wait also runs a queued range when no workers are available.
    for (u32 i = 0; i + 1 < rangeCount; ++i)
        xr_cpu_tasks::Wait(tasks[i]);
}

struct CoverTest
{
    const CLevelGraph& graph;
    const xr_vector<u32>& edges;

    bool marked(u32 id) const
    {
        return (edges[id / verticesPerWord] & (1u << (id % verticesPerWord))) != 0;
    }

    bool cover(const CLevelGraph::CVertex& vertex, u32 first, u32 second) const
    {
        const u32 neighbor = vertex.link(first);
        if (!graph.valid_vertex_id(neighbor))
            return false;
        const u32 diagonal = graph.vertex(neighbor)->link(second);
        return graph.valid_vertex_id(diagonal) && marked(diagonal);
    }

    bool critical_point(const CLevelGraph::CVertex& vertex, u32 side, u32 left, u32 right) const
    {
        return !graph.valid_vertex_id(vertex.link(side)) &&
            (!graph.valid_vertex_id(vertex.link(left)) || !graph.valid_vertex_id(vertex.link(right)) ||
             cover(vertex, left, side) || cover(vertex, right, side));
    }

    bool critical_cover(const CLevelGraph::CVertex& vertex) const
    {
        return critical_point(vertex, 0, 1, 3) || critical_point(vertex, 2, 1, 3) ||
               critical_point(vertex, 1, 0, 2) || critical_point(vertex, 3, 0, 2);
    }
};
} // namespace

void CCoverManager::compute_static_cover()
{
    clear();
    xr_delete(m_covers);
    const CLevelGraph& graph = ai().level_graph();
    m_covers = xr_new<CPointQuadTree>(graph.header().box(), graph.header().cell_size() * .5f, 4*65536, 2*65536);

    const bool metrics = xr_load_metrics::Enabled();
    const u64 start = metrics ? CPU::QPC() : 0;
    const u32 vertexCount = graph.header().vertex_count();
    xr_vector<u32> edges(vertexCount / verticesPerWord + (vertexCount % verticesPerWord != 0));
    build_edge_mask(graph, edges);
    const u64 maskEnd = metrics ? CPU::QPC() : 0;

    const CoverTest test = {graph, edges};
    u32 pointCount = 0, idsHash = 2166136261u;
    for (u32 word = 0; word < edges.size(); ++word) {
        for (u32 pending = edges[word], id = word * verticesPerWord; pending; ++id, pending >>= 1) {
            if (!(pending & 1u))
                continue;
            const CLevelGraph::CVertex* vertex = graph.vertex(id);
            if (!test.critical_cover(*vertex))
                continue;
            m_covers->insert(xr_new<CCoverPoint>(graph.vertex_position(vertex), id));
            if (metrics) {
                ++pointCount;
                idsHash = (idsHash ^ id) * 16777619u;
            }
        }
    }
    if (metrics) {
        const u64 end = CPU::QPC();
        const double msPerTick = 1000.0 / double(CPU::qpc_freq);
        Msg("* [cover-build] vertices=%u points=%u ids_hash=%08x workers=%u mask_ms=%.3f insert_ms=%.3f",
            vertexCount, pointCount, idsHash, xr_cpu_tasks::WorkerCount(),
            double(maskEnd - start) * msPerTick, double(end - maskEnd) * msPerTick);
    }
}

void CCoverManager::clear					()
{
	if (!get_covers())
		return;

	covers().all			(m_nearest);
	delete_data				(m_nearest);
	m_covers->clear			();
}
