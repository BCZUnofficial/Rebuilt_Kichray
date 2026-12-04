#include "stdafx.h"
#include "FrameTaskBarrier.h"
#include <typeinfo>
#include "../xrCore/xrCpuTasks.h"
#include "../xrCore/xrLoadMetrics.h"
#include "frustum.h"
#include "IRenderDeviceBackend.h"

#pragma warning(disable:4995)
// mmsystem.h
#define MMNOSOUND
#define MMNOMIDI
#define MMNOAUX
#define MMNOMIXER
#define MMNOJOY
#include <mmsystem.h>
// d3dx9.h
#include <d3dx9.h>
#pragma warning(default:4995)

#include "x_ray.h"
#include "render.h"

ENGINE_API CRenderDevice Device;
ENGINE_API BOOL g_bRendering = FALSE; 

BOOL		g_bLoaded = FALSE;
ref_light	precache_light = 0;

BOOL CRenderDevice::Begin	()
{
#ifndef DEDICATED_SERVER
    IRenderDeviceBackend& backend = GetRenderDeviceBackend();
    IRenderDeviceBackend::State state = backend.GetState();
    if (IRenderDeviceBackend::Lost == state)
    {
        Sleep(33);
        return FALSE;
    }
    if (IRenderDeviceBackend::NeedsReset == state)
        Reset();

    if (!backend.BeginFrame()) return FALSE;
    FPU::m24r();
    g_bRendering = TRUE;
#endif
    return TRUE;
}

void CRenderDevice::Clear	()
{
	GetRenderDeviceBackend().Clear();
}

extern void CheckPrivilegySlowdown();

void CRenderDevice::End		(void)
{
#ifndef DEDICATED_SERVER

	GetRenderDeviceBackend().PrepareFrameEnd();

	// 
	if (dwPrecacheFrame)
	{
		::Sound->set_master_volume	(0.f);
		dwPrecacheFrame	--;
		pApp->load_draw_internal	();
		if (0==dwPrecacheFrame)
		{
			GetRenderDeviceBackend().UpdateGamma();

			if(precache_light) precache_light->set_active	(false);
			if(precache_light) precache_light.destroy		();
			::Sound->set_master_volume						(1.f);
			pApp->destroy_loading_shaders					();
			GetRenderDeviceBackend().DestroyNecessaryTextures();
            xr_load_metrics::Snapshot("precache_end_enter");
            {
                xr_load_metrics::Scope measure(xr_load_metrics::Compact);
                Memory.mem_compact();
            }
            if (xr_load_metrics::Full()) {
                xr_load_metrics::Scope measure(xr_load_metrics::HeapWalk);
                Msg("* MEMORY USAGE: %d K", Memory.mem_usage()/1024);
            }
            xr_load_metrics::Snapshot("precache_end_exit");
			CheckPrivilegySlowdown							();
		}
	}

	g_bRendering		= FALSE;
	// end scene
	GetRenderDeviceBackend().EndFrameCache();
	Memory.dbg_check		();
	GetRenderDeviceBackend().EndFrame();
#endif
}



namespace
{
// Only the primary thread records these CPU spans. Query timestamps directly so
// tracing neither counts its own reads nor changes the game's pause/time scale.
class GameplayFrameTrace
{
    FILE* file = nullptr;
public:
    GameplayFrameTrace()
    {
        if (!strstr(Core.Params, "-frame_trace") || !FS.path_exist("$logs$")) return;
        string64 name;
        sprintf_s(name, "frame-trace-%lu-%I64u.csv", GetCurrentProcessId(), CPU::QPC());
        string_path path;
        FS.update_path(path, "$logs$", name);
        if (fopen_s(&file, path, "wb") != 0) {
            Msg("! [frame_trace] cannot open %s", path);
            return;
        }
        setvbuf(file, nullptr, _IOFBF, 32768);
        fprintf(file, "qpc_hz,%I64u\nframe,flags,start,after_update,before_end,after_end,before_wait,done\n", CPU::qpc_freq);
        Msg("* [frame_trace] %s", path);
    }

    ~GameplayFrameTrace() { if (file) fclose(file); }
    bool Enabled() const { return file != nullptr; }
    static long long Tick()
    {
        LARGE_INTEGER value;
        QueryPerformanceCounter(&value);
        return value.QuadPart;
    }
    void Record(u32 frame, unsigned flags, long long start, long long update, long long beforeEnd,
                long long afterEnd, long long wait, long long done)
    {
        if (fprintf(file, "%u,%u,%I64d,%I64d,%I64d,%I64d,%I64d,%I64d\n",
                frame, flags, start, update, beforeEnd, afterEnd, wait, done) < 0 ||
                (!(frame % 512) && fflush(file) != 0)) {
            fclose(file);
            file = nullptr;
            Msg("! [frame_trace] stopped after write error");
        }
    }
};

struct FrameTaskProfile
{
    bool enabled, reported_pool;
    DWORD owner;
    long long frequency;
    unsigned frames, worker_runs, owner_runs, parallel_calls;
    long long parallel_ticks, frame_mt_ticks, wait_ticks, largest_wait, owner_callback_ticks;

    void Start()
    {
        *this = FrameTaskProfile();
        enabled = strstr(Core.Params,"-cpu_task_metrics") != nullptr;
        if (enabled) {
            LARGE_INTEGER value;
            QueryPerformanceFrequency(&value);
            frequency = value.QuadPart;
            owner = GetCurrentThreadId();
        }
    }
    long long Tick() const
    {
        if (!enabled) return 0;
        LARGE_INTEGER value;
        QueryPerformanceCounter(&value);
        return value.QuadPart;
    }
    void Waited(long long start, long long local_work)
    {
        if (!enabled) return;
        const long long elapsed = Tick() - start - local_work;
        wait_ticks += elapsed;
        if (largest_wait < elapsed) largest_wait = elapsed;
    }
    double Micros(long long ticks) const { return double(ticks) * 1000000.0 / double(frequency); }
    void Flush()
    {
        if (!enabled || !frames) return;
        Msg("* [cpu_task_metrics] frame=%u frames=%u worker=%u owner=%u parallel_calls=%u parallel_us=%.1f frame_mt_us=%.1f wait_us=%.1f longest_wait_us=%.1f",
            Device.dwFrame,frames,worker_runs,owner_runs,parallel_calls,
            Micros(parallel_ticks),Micros(frame_mt_ticks),Micros(wait_ticks),Micros(largest_wait));
        frames=worker_runs=owner_runs=parallel_calls=0;
        parallel_ticks=frame_mt_ticks=wait_ticks=largest_wait=owner_callback_ticks=0;
    }
    void EndFrame()
    {
        if (enabled && ++frames==240) Flush();
    }
} frame_profile;

xr_cpu_tasks::Task* pending_frame_task=nullptr; // owned by CRenderDevice::Run
__declspec(thread) bool executing_frame_callbacks=false;

// Each lane is written only while its registry is running. The owner reads both
// after the frame-task barrier. Keep the most expensive callback of each lane.
struct SlowFrameCall
{
    const char* type;
    long long start, ticks;

    void Report(const char* lane)
    {
        if (!type) return;
        Msg("* [slow_frame_call] frame=%u lane=%s type=%s start_qpc=%I64d ms=%.3f",
            Device.dwFrame, lane, type, start, 1000. * double(ticks) / double(CPU::qpc_freq));
        type = nullptr;
        ticks = 0;
    }
};

SlowFrameCall slowMain = {}, slowMT = {};
RP_FUNC* frameCallback = rp_Frame;
long long slowThreshold;

void __fastcall ProfileFrameCall(void* object)
{
    // The callback can remove or destroy its target. Its module's static RTTI
    // descriptor is valid through this dispatch and the frame barrier.
    const char* type = typeid(*static_cast<pureFrame*>(object)).raw_name();
    const long long start = GameplayFrameTrace::Tick();
    rp_Frame(object);
    const long long ticks = GameplayFrameTrace::Tick() - start;
    SlowFrameCall& call = executing_frame_callbacks ? slowMT : slowMain;
    if (ticks >= slowThreshold && ticks > call.ticks) {
        call.type = type;
        call.start = start;
        call.ticks = ticks;
    }
}


void __cdecl ProcessFrameCallbacks(void*)
{
    executing_frame_callbacks=true;
    const long long start=frame_profile.Tick();
    u32 count=0;
    for (; count<Device.seqParallel.size(); ++count)
        Device.seqParallel[count]();
    Device.seqParallel.clear_not_free();
    const long long split=frame_profile.Tick();
    Device.seqFrameMT.Process(frameCallback);
    if (frame_profile.enabled) {
        frame_profile.parallel_ticks+=split-start;
        const long long end=frame_profile.Tick();
        frame_profile.frame_mt_ticks+=end-split;
        frame_profile.parallel_calls+=count;
        if (GetCurrentThreadId()==frame_profile.owner) {
            ++frame_profile.owner_runs;
            frame_profile.owner_callback_ticks+=end-start;
        }
        else ++frame_profile.worker_runs;
    }
    executing_frame_callbacks=false;
}

void StartFrameTasks(xr_cpu_tasks::Task& task)
{
    R_ASSERT(!pending_frame_task);
    pending_frame_task=&task;
    const bool queued=xr_cpu_tasks::Submit(task,ProcessFrameCallbacks,nullptr);
    R_ASSERT2(queued,"cannot submit frame task to the running CPU pool");
    if (frame_profile.enabled && !frame_profile.reported_pool) {
        Msg("* [cpu_task_pool] workers=%u",xr_cpu_tasks::WorkerCount());
        frame_profile.reported_pool=true;
    }
}
}

void WaitForFrameTasks()
{
    R_ASSERT2(!executing_frame_callbacks,"frame callback attempted to tear down its own owner");
    if (!pending_frame_task) return;
    const long long start=frame_profile.Tick();
    const long long previous=frame_profile.owner_callback_ticks;
    xr_cpu_tasks::Wait(*pending_frame_task);
    frame_profile.Waited(start,frame_profile.owner_callback_ticks-previous);
    pending_frame_task=nullptr;
}

#include "igame_level.h"
void CRenderDevice::PreCache	(u32 amount)
{
	if (GetRenderDeviceBackend().IsReferenceDevice())	amount=0;
#ifdef DEDICATED_SERVER
	amount = 0;
#endif
	// Msg			("* PCACHE: start for %d...",amount);
	dwPrecacheFrame	= dwPrecacheTotal = amount;
	if(amount && !precache_light && g_pGameLevel)
	{
		precache_light					= ::Render->light_create();
		precache_light->set_shadow		(false);
		precache_light->set_position	(vCameraPosition);
		precache_light->set_color		(255,255,255);
		precache_light->set_range		(5.0f);
		precache_light->set_active		(true);
	}
}


int g_svDedicateServerUpdateReate = 100;

ENGINE_API xr_list<LOADING_EVENT>			g_loading_events;

void CRenderDevice::Run			()
{
//	DUMP_PHASE;
	g_bLoaded		= FALSE;
	MSG				msg;
    BOOL			bGotMsg;
	Log				("Starting engine...");
	thread_name		("X-RAY Primary thread");

	// Startup timers and calculate timer delta
	dwTimeGlobal				= 0;
	Timer_MM_Delta				= 0;
	{
		u32 time_mm			= timeGetTime	();
		while (timeGetTime()==time_mm);			// wait for next tick
		u32 time_system		= timeGetTime	();
		u32 time_local		= TimerAsync	();
		Timer_MM_Delta		= time_system-time_local;
	}

	frame_profile.Start();
    GameplayFrameTrace trace;
    slowThreshold = static_cast<long long>(CPU::qpc_freq / 50); // 20 ms
    frameCallback = trace.Enabled() && strstr(Core.Params, "-slow_frame_callbacks")
        ? ProfileFrameCall : rp_Frame;
    bool traceGap = true;
    xr_cpu_tasks::Task frame_task;
    mt_bMustExit=FALSE; // Also observed by the debug slowdown threads.

	// Message cycle
    PeekMessage					( &msg, NULL, 0U, 0U, PM_NOREMOVE );

	seqAppStart.Process			(rp_AppStart);

	GetRenderDeviceBackend().ClearTarget();

	while( WM_QUIT != msg.message  )
    {
        bGotMsg = PeekMessage( &msg, NULL, 0U, 0U, PM_REMOVE );
        if( bGotMsg )
        {
              TranslateMessage	( &msg );
              DispatchMessage	( &msg );
         }
        else
        {
			if (b_is_Ready) {

#ifdef DEDICATED_SERVER
				u32 FrameStartTime = TimerGlobal.GetElapsed_ms();
#endif
				g_bEnableStatGather = psDeviceFlags.test(rsStatistic) ? TRUE : FALSE;
				CPU::SetQpcCounting(!!g_bEnableStatGather);
				if(g_loading_events.size())
				{
					traceGap = true;
					if( g_loading_events.front() () )
						g_loading_events.pop_front();
					
					pApp->LoadDraw				();
					continue;
                }
                const bool tracing = trace.Enabled();
                const long long traceStart = tracing ? trace.Tick() : 0;
                const u32 precache = dwPrecacheFrame;
                if (xr_load_metrics::WaitingForFrame() && !dwPrecacheFrame && b_is_Active &&
                    !Paused() && g_pGameLevel && g_pGameLevel->bReady && g_pGameLevel->CurrentEntity())
                    xr_load_metrics::FirstFrame(dwFrame + 1);
                FrameMove();

				// Precache
				if (dwPrecacheFrame)
				{
					float factor					= float(dwPrecacheFrame)/float(dwPrecacheTotal);
					float angle						= PI_MUL_2 * factor;
					vCameraDirection.set			(_sin(angle),0,_cos(angle));	vCameraDirection.normalize	();
					vCameraTop.set					(0,1,0);
					vCameraRight.crossproduct		(vCameraTop,vCameraDirection);

					mView.build_camera_dir			(vCameraPosition,vCameraDirection,vCameraTop);
				}

				// Matrices
				mFullTransform.mul			( mProject,mView	);
				GetRenderDeviceBackend().SetMatrices(mView, mProject);
				D3DXMatrixInverse			( (D3DXMATRIX*)&mInvFullTransform, 0, (D3DXMATRIX*)&mFullTransform);

                const long long traceUpdate = tracing ? trace.Tick() : 0;
                long long traceBeforeEnd = 0, traceAfterEnd = 0;
                StartFrameTasks(frame_task);

#ifndef DEDICATED_SERVER
				Statistic->RenderTOTAL_Real.FrameStart	();
				Statistic->RenderTOTAL_Real.Begin		();
				if (b_is_Active)							{
					if (Begin())				{

						seqRender.Process						(rp_Render);
						if (psDeviceFlags.test(rsCameraPos) || psDeviceFlags.test(rsStatistic) || Statistic->errors.size())	
							Statistic->Show						();
                        if (tracing) traceBeforeEnd = trace.Tick();
                        End();
                        if (tracing) traceAfterEnd = trace.Tick();
					}
				}
				Statistic->RenderTOTAL_Real.End			();
				Statistic->RenderTOTAL_Real.FrameEnd	();
				Statistic->RenderTOTAL.accum	= Statistic->RenderTOTAL_Real.accum;
#endif
                const long long traceWait = tracing ? trace.Tick() : 0;
                WaitForFrameTasks();
                if (tracing) {
                    // active, playable world, precache, paused, first after a loading gap, rendered
                    const unsigned flags = (b_is_Active ? 1u : 0u) |
                        (g_pGameLevel && g_pGameLevel->bReady && g_pGameLevel->CurrentEntity() ? 2u : 0u) |
                        (precache ? 4u : 0u) | (Paused() ? 8u : 0u) |
                        (traceGap ? 16u : 0u) | (traceBeforeEnd ? 32u : 0u);
                    trace.Record(dwFrame, flags, traceStart, traceUpdate, traceBeforeEnd, traceAfterEnd, traceWait, trace.Tick());
                    traceGap = false;
                }
                if (frameCallback == ProfileFrameCall) {
                    slowMain.Report("main");
                    slowMT.Report("frame_mt");
                }
                frame_profile.EndFrame();
#ifdef DEDICATED_SERVER
				u32 FrameEndTime = TimerGlobal.GetElapsed_ms();
				u32 FrameTime = (FrameEndTime - FrameStartTime);
				/*
				string1024 FPS_str = "";
				string64 tmp;
				strcat(FPS_str, "FPS Real - ");
				if (dwTimeDelta != 0)
					strcat(FPS_str, ltoa(1000/dwTimeDelta, tmp, 10));
				else
					strcat(FPS_str, "~~~");

				strcat(FPS_str, ", FPS Proj - ");
				if (FrameTime != 0)
					strcat(FPS_str, ltoa(1000/FrameTime, tmp, 10));
				else
					strcat(FPS_str, "~~~");
				
*/
				u32 DSUpdateDelta = 1000/g_svDedicateServerUpdateReate;
				if (FrameTime < DSUpdateDelta)
				{
					Sleep(DSUpdateDelta - FrameTime);
//					Msg("sleep for %d", DSUpdateDelta - FrameTime);
//					strcat(FPS_str, ", sleeped for ");
//					strcat(FPS_str, ltoa(DSUpdateDelta - FrameTime, tmp, 10));
				}

//				Msg(FPS_str);
#endif

			} else {
                traceGap = true;
				Sleep		(100);
			}
			if (!b_is_Active)	Sleep	(1);
        }
    }
	frame_profile.Flush();
    if (frame_profile.enabled) FlushLog();
	seqAppEnd.Process		(rp_AppEnd);

    mt_bMustExit=TRUE;

}

void ProcessLoading(RP_FUNC *f);
void CRenderDevice::FrameMove()
{
	dwFrame			++;

	dwTimeContinual	= TimerMM.GetElapsed_ms	();
	if (psDeviceFlags.test(rsConstantFPS))	{
		// 20ms = 50fps
		fTimeDelta		=	0.020f;			
		fTimeGlobal		+=	0.020f;
		dwTimeDelta		=	20;
		dwTimeGlobal	+=	20;
	} else {
		// Timer
		float fPreviousFrameTime = Timer.GetElapsed_sec(); Timer.Start();	// previous frame
		fTimeDelta = 0.1f * fTimeDelta + 0.9f*fPreviousFrameTime;			// smooth random system activity - worst case ~7% error
		if (fTimeDelta>.1f) fTimeDelta=.1f;									// limit to 15fps minimum

		if(Paused())		fTimeDelta = 0.0f;

//		u64	qTime		= TimerGlobal.GetElapsed_clk();
		fTimeGlobal		= TimerGlobal.GetElapsed_sec(); //float(qTime)*CPU::cycles2seconds;
		u32	_old_global	= dwTimeGlobal;
		dwTimeGlobal	= TimerGlobal.GetElapsed_ms	();	//u32((qTime*u64(1000))/CPU::cycles_per_second);
		dwTimeDelta		= dwTimeGlobal-_old_global;
	}

	// Frame move
	Statistic->EngineTOTAL.Begin	();
	if(!g_bLoaded) 
		ProcessLoading				(rp_Frame);
	else
		seqFrame.Process			(frameCallback);
	Statistic->EngineTOTAL.End	();
}

void ProcessLoading				(RP_FUNC *f)
{
	Device.seqFrame.Process				(frameCallback);
	g_bLoaded							= TRUE;
}

ENGINE_API BOOL bShowPauseString = TRUE;
#include "IGame_Persistent.h"

void CRenderDevice::Pause(BOOL bOn, BOOL bTimer, BOOL bSound, LPCSTR reason)
{
	static int snd_emitters_ = -1;

	if (g_bBenchmark)	return;


#ifdef DEBUG
	Msg("pause [%s] timer=[%s] sound=[%s] reason=%s",bOn?"ON":"OFF", bTimer?"ON":"OFF", bSound?"ON":"OFF", reason);
#endif // DEBUG

#ifndef DEDICATED_SERVER	

	if(bOn)
	{
		if(!Paused())						
			bShowPauseString				= TRUE;

		if( bTimer && g_pGamePersistent->CanBePaused() )
			g_pauseMngr.Pause				(TRUE);
	
		if(bSound){
			snd_emitters_ =					::Sound->pause_emitters(true);
#ifdef DEBUG
			Log("snd_emitters_[true]",snd_emitters_);
#endif // DEBUG
		}
	}else
	{
		if( bTimer && /*g_pGamePersistent->CanBePaused() &&*/ g_pauseMngr.Paused() )
			g_pauseMngr.Pause				(FALSE);
		
		if(bSound)
		{
			if(snd_emitters_>0) //avoid crash
			{
				snd_emitters_ =				::Sound->pause_emitters(false);
#ifdef DEBUG
				Log("snd_emitters_[false]",snd_emitters_);
#endif // DEBUG
			}else {
#ifdef DEBUG
				Log("Sound->pause_emitters underflow");
#endif // DEBUG
			}
		}
	}

#endif

}

BOOL CRenderDevice::Paused()
{
	return g_pauseMngr.Paused();
};

void CRenderDevice::OnWM_Activate(WPARAM wParam, LPARAM lParam)
{
	u16 fActive						= LOWORD(wParam);
	BOOL fMinimized					= (BOOL) HIWORD(wParam);
	BOOL bActive					= ((fActive!=WA_INACTIVE) && (!fMinimized))?TRUE:FALSE;

	if (bActive!=Device.b_is_Active)
	{
		Device.b_is_Active				= bActive;

		if (Device.b_is_Active)	
		{
			Device.seqAppActivate.Process(rp_AppActivate);
#ifndef DEDICATED_SERVER
				ShowCursor			(FALSE);
#endif
		}else	
		{
			Device.seqAppDeactivate.Process(rp_AppDeactivate);
			ShowCursor				(TRUE);
		}
	}
}