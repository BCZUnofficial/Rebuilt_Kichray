// xrCDB.cpp : Defines the entry point for the DLL application.
//

#include "stdafx.h"
#pragma hdrstop

#include "xrCDB.h"
#include <process.h>
#include <limits>
#include "CDBLevelCache.h"

using namespace CDB;
using namespace Opcode;

#ifndef KR_STATIC_SERVICES
BOOL APIENTRY DllMain( HANDLE hModule, 
					  u32  ul_reason_for_call, 
					  LPVOID lpReserved
					  )
{
    switch (ul_reason_for_call)
	{
	case DLL_PROCESS_ATTACH:
	case DLL_THREAD_ATTACH:
	case DLL_THREAD_DETACH:
	case DLL_PROCESS_DETACH:
		break;
    }
    return TRUE;
}

#endif

// Model building
MODEL::MODEL	()
#ifdef PROFILE_CRITICAL_SECTIONS
	:cs(MUTEX_PROFILE_ID(MODEL))
#endif // PROFILE_CRITICAL_SECTIONS
{
	tree		= 0;
	tris		= 0;
	tris_count	= 0;
	verts		= 0;
	verts_count	= 0;
	status		= S_INIT;
}
MODEL::~MODEL()
{
    syncronize();
    clear_data();
}

void MODEL::clear_data()
{
    xr_delete(tree);
    xr_free(tris); tris_count = 0;
    xr_free(verts); verts_count = 0;
}

struct BTHREAD_params
{
    MODEL* M; Fvector* V; int Vcnt; TRI* T; int Tcnt;
    build_callback* BC; void* BCP; BuildCache cache; bool level;
};

void MODEL::build_thread(void* params)
{
    thread_name("CDB-construction");
    _initialize_cpu_thread();
    FPU::m64r();
    const BTHREAD_params p = *static_cast<BTHREAD_params*>(params);
    p.M->construct(p.V, p.Vcnt, p.T, p.Tcnt, p.BC, p.BCP, p.level ? &p.cache : nullptr);
    // No model access after build_internal publishes its terminal state.
}

void MODEL::build(Fvector* V, int Vcnt, TRI* T, int Tcnt, build_callback* bc, void* bcp)
{
    build_configured(V,Vcnt,T,Tcnt,bc,bcp,nullptr);
}

void MODEL::build_level_cached(Fvector* V, int Vcnt, TRI* T, int Tcnt, build_callback* bc, void* bcp,
                               const char* directory, const char* level_name, const void* cform, size_t cform_bytes)
{
    BuildCache cache={};
    char level[65];
    const cform_cache::Span name={level_name,level_name ? strlen(level_name) : 0};
    if (directory && level_name && cform_cache::Key(&name,1,level) &&
        strlen(directory)+1+64+5<=sizeof(cache.path)) {
        sprintf_s(cache.path,"%s\\%s.bin",directory,level);
        if (!strstr(Core.Params,"-no_cform_cache") && cform && cform_bytes) {
            const cform_cache::Span source={cform,cform_bytes};
            cform_cache::Key(&source,1,cache.source);
        }
    }
    build_configured(V,Vcnt,T,Tcnt,bc,bcp,&cache);
}

void MODEL::build_configured(Fvector* V, int Vcnt, TRI* T, int Tcnt, build_callback* bc, void* bcp, const BuildCache* cache)
{
    R_ASSERT(S_INIT == build_state());
    _initialize_cpu_thread();
    publish_state(S_COPYING);
#ifndef _EDITOR
    if (strstr(Core.Params, "-mt_cdb"))
    {
        BTHREAD_params p = {this, V, Vcnt, T, Tcnt, bc, bcp};
        p.level=cache!=nullptr;
        if (cache) p.cache=*cache;
        // The legacy void thread_spawn discards launch failures. Fall back to
        // synchronous construction rather than waiting forever for a worker.
        if (_beginthread(build_thread, 0, &p) != static_cast<uintptr_t>(-1L))
        {
            // COPY finishes the callback too: all caller-owned inputs and its
            // parameter block may be released immediately after this return.
            while (build_state() == S_COPYING) Sleep(1);
            return;
        }
    }
#endif
    construct(V,Vcnt,T,Tcnt,bc,bcp,cache);
}

void MODEL::build_internal(Fvector* V, int Vcnt, TRI* T, int Tcnt, build_callback* bc, void* bcp)
{
    construct(V,Vcnt,T,Tcnt,bc,bcp,nullptr);
}

void MODEL::construct(Fvector* V, int Vcnt, TRI* T, int Tcnt, build_callback* bc, void* bcp, const BuildCache* cache)
{
    publish_state(S_COPYING);
    cs.Enter();
    const bool success = build_data(V, Vcnt, T, Tcnt, bc, bcp,cache);
    if (!success) clear_data();
    cs.Leave();
    // Last access to this object by the worker. Queries and destruction acquire
    // this publication only after the complete tree or complete cleanup exists.
    publish_state(success ? S_READY : S_FAILED);
}

bool MODEL::build_data(Fvector* V, int Vcnt, TRI* T, int Tcnt, build_callback* bc, void* bcp, const BuildCache* cache)
{
    const u64 start=cache ? CPU::QPC() : 0;
    if (!V || !T || Vcnt < 4 || Tcnt < 2 ||
        static_cast<size_t>(Vcnt) > std::numeric_limits<size_t>::max() / sizeof(Fvector) ||
        static_cast<size_t>(Tcnt) > std::numeric_limits<size_t>::max() / sizeof(TRI))
        return false;

    verts = xr_alloc<Fvector>(Vcnt);
    if (!verts) return false;
    verts_count = Vcnt;
    CopyMemory(verts, V, Vcnt * sizeof(Fvector));
    tris = xr_alloc<TRI>(Tcnt);
    if (!tris) return false;
    tris_count = Tcnt;
    CopyMemory(tris, T, Tcnt * sizeof(TRI));
    if (bc) bc(verts, Vcnt, tris, Tcnt, bcp);

    // Callback and input copies are complete before releasing the caller.
    publish_state(S_BUILD);
    // A hit still validates geometry and runs the game-specific material callback.
    // Its outputs, including material indices, suppress bits and sectors, are part of the key.
    const char* level=cache ? strrchr(cache->path,'\\') : nullptr;
    level=level ? level+1 : "level";
    char key[65]={};
    bool cache_hit = false;
    if (cache && cache->path[0] && cache->source[0] && cform_cache::CanStore(Tcnt-1) &&
        cform_cache::ModelKey(*cache,verts,Vcnt,tris,Tcnt,key)) {
        const bool parallel = !strstr(Core.Params,"-cform_serial_validate");
        const bool measure = !!strstr(Core.Params,"-cache_metrics");
        cform_cache::ValidationMetrics timings = {};
        cache_hit = cform_cache::Read(cache->path,key,Tcnt-1,&tree,cform_cache::Restore,
                                      parallel,measure ? &timings : nullptr);
        if (measure && (timings.checksum_ticks || timings.tree_ticks) && CPU::qpc_freq) {
            const double ms = 1000.0 / double(CPU::qpc_freq);
            Msg("* [cform_validate] hit=%d nodes=%u submitted=%d worker_hash=%d checksum_ms=%.3f tree_ms=%.3f wait_ms=%.3f",
                int(cache_hit),u32(Tcnt-1),int(timings.submitted),int(timings.worker_checksum),
                timings.checksum_ticks*ms,timings.tree_ticks*ms,timings.wait_ticks*ms);
        }
    }
    if (cache_hit) {
        for (int i=0;i<Tcnt;++i)
            for (unsigned j=0;j<3;++j)
                if (tris[i].verts[j]>=static_cast<u32>(Vcnt)) return false;
        Msg("* [cform_cache] result=hit stored=0 nodes=%u elapsed_ms=%.3f level=%s key=%s",
            tree->GetNbNodes(),double(CPU::QPC()-start)*1000.0/double(CPU::qpc_freq),level,key);
        return true;
    }

    u32* temp_tris = xr_alloc<u32>(static_cast<size_t>(Tcnt) * 3);
    if (!temp_tris) return false;
    for (int i = 0; i < Tcnt; ++i)
        for (unsigned j = 0; j < 3; ++j)
        {
            const u32 index = tris[i].verts[j];
            if (index >= static_cast<u32>(Vcnt)) { xr_free(temp_tris); return false; }
            temp_tris[i * 3 + j] = index;
        }

    OPCODECREATE create;
    create.NbTris = tris_count;
    create.NbVerts = verts_count;
    create.Tris = reinterpret_cast<unsigned*>(temp_tris);
    create.Verts = reinterpret_cast<Point*>(verts);
    create.Rules = SPLIT_COMPLETE | SPLIT_SPLATTERPOINTS | SPLIT_GEOMCENTER;
    create.NoLeaf = true;
    create.Quantized = false;
    tree = xr_new<OPCODE_Model>();
    const bool success = tree && tree->Build(create);
    xr_free(temp_tris);
    if (cache && success) {
        const bool stored=key[0] && cform_cache::Write(cache->path,key,tree->GetNbNodes(),
            static_cast<const AABBNoLeafTree*>(tree->GetTree())->GetNodes(),cform_cache::Store);
        Msg("* [cform_cache] result=%s stored=%u nodes=%u elapsed_ms=%.3f level=%s key=%s",
            cache->source[0] ? "miss" : "disabled", unsigned(stored),tree->GetNbNodes(),
            double(CPU::QPC()-start)*1000.0/double(CPU::qpc_freq),level,key[0] ? key : "-");
    }
    return success;
}

u32 MODEL::memory()
{
    if (!ready()) return 0;
    const u32 V = verts_count * sizeof(Fvector);
    const u32 T = tris_count * sizeof(TRI);
    return tree->GetUsedBytes() + V + T + sizeof(*this) + sizeof(*tree);
}

// This is the constructor of a class that has been exported.
// see xrCDB.h for the class definition
COLLIDER::COLLIDER()
{ 
	ray_mode		= 0;
	box_mode		= 0;
	frustum_mode	= 0;
}

COLLIDER::~COLLIDER()
{
	r_free			();
}

RESULT& COLLIDER::r_add	()
{
	rd.push_back		(RESULT());
	return rd.back		();
}

void COLLIDER::r_free	()
{
	rd.clear_and_free	();
}
