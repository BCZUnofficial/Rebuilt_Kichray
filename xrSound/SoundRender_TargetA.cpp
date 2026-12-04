#include "stdafx.h"
#pragma hdrstop

#include "soundrender_TargetA.h"
#include "soundrender_emitter.h"
#include "soundrender_source.h"

xr_vector<u8> g_target_temp_data;

CSoundRender_TargetA::CSoundRender_TargetA():CSoundRender_Target()
{
    cache_gain			= 0.f;
    cache_pitch			= 1.f;
    pSource				= 0;
}

CSoundRender_TargetA::~CSoundRender_TargetA()
{
}

BOOL	CSoundRender_TargetA::_initialize		()
{
	inherited::_initialize();
    // initialize buffer
	A_CHK(alGenBuffers	(sdef_target_count, pBuffers));	
    alGenSources		(1, &pSource);
    ALenum error		= alGetError();
    if (AL_NO_ERROR==error){
        A_CHK(alSourcei	(pSource, AL_LOOPING, AL_FALSE));
        A_CHK(alSourcef	(pSource, AL_MIN_GAIN, 0.f));
        A_CHK(alSourcef	(pSource, AL_MAX_GAIN, 1.f));
        A_CHK(alSourcef	(pSource, AL_GAIN, 	cache_gain));
        A_CHK(alSourcef	(pSource, AL_PITCH,	cache_pitch));
        return			TRUE;
    }else{
    	Msg				("! sound: OpenAL: Can't create source. Error: %s.",(LPCSTR)alGetString(error));
        return 			FALSE;
    }
}

void	CSoundRender_TargetA::_destroy		()
{
	// clean up target
	if (alIsSource(pSource))	alDeleteSources	(1, &pSource);
	A_CHK(alDeleteBuffers		(sdef_target_count, pBuffers));
}

void	CSoundRender_TargetA::start			(CSoundRender_Emitter* E)
{
    inherited::start(E);

	// Calc storage
	buf_block		= sdef_target_block*wfx.nAvgBytesPerSec/1000;
    g_target_temp_data.resize(buf_block);
}

namespace {
u32 voice_time_us(u64 ticks)
{
	return u32(ticks * 1000000 / CPU::qpc_freq);
}
}

void CSoundRender_TargetA::log_voice_stats(LPCSTR phase, u64 playTick, u64 queueTicks) const
{
	const u64 request = pEmitter->voiceRequestTick;
	Msg("* voice %s name=%s tick_ms=%u request_qpc=%I64u first_upload_us=%u request_to_al_play_us=%u "
		"file_open_us=%u decoder_open_us=%u decode_us=%u al_upload_us=%u al_queue_play_us=%u "
		"cached=%u prepared=%u fallback=%u starved=%u restarts=%u",
		phase, *pEmitter->source->fname, GetTickCount(), request,
		voiceStats.firstUploadTick >= request ? voice_time_us(voiceStats.firstUploadTick-request) : 0,
		playTick ? voice_time_us(playTick-request) : 0,
		voice_time_us(voiceStats.fileOpenTicks), voice_time_us(voiceStats.decoderOpenTicks),
		voice_time_us(voiceStats.decodeTicks), voice_time_us(voiceStats.uploadTicks), voice_time_us(queueTicks),
		voiceStats.cachedLines, voiceStats.preparedLines, voiceStats.fallbackLines, voiceStats.starved, voiceStats.restarts);
}

void CSoundRender_TargetA::prime_and_play()
{
	for (u32 i=0; i<sdef_target_count; ++i)
		fill_block(pBuffers[i]);

	const u64 beforeQueue = pEmitter->voiceRequestTick ? CPU::QPC() : 0;
	A_CHK(alSourceQueueBuffers(pSource, sdef_target_count, pBuffers));
	A_CHK(alSourcePlay(pSource));
	if (beforeQueue) {
		const u64 playTick = CPU::QPC();
		log_voice_stats("al_start", playTick, playTick-beforeQueue);
	}
}

void	CSoundRender_TargetA::render			()
{
	prime_and_play();
	inherited::render();
}

void	CSoundRender_TargetA::stop			()
{
	if (rendering)
	{
		if (pEmitter->voiceRequestTick)
			log_voice_stats("al_stop", 0, 0);
		A_CHK		(alSourceStop(pSource));
		A_CHK		(alSourcei	(pSource, AL_BUFFER,   NULL));
		A_CHK		(alSourcei	(pSource, AL_SOURCE_RELATIVE,	TRUE));
	}
    inherited::stop	();
}

void	CSoundRender_TargetA::rewind			()
{
	inherited::rewind();

	A_CHK			(alSourceStop(pSource));
	A_CHK			(alSourcei	(pSource, AL_BUFFER,   NULL));
	prime_and_play();
}

void	CSoundRender_TargetA::update			()
{
	inherited::update();

	ALint			processed;
    // Get status
    A_CHK			(alGetSourcei(pSource, AL_BUFFERS_PROCESSED, &processed));

	if (pEmitter->voiceRequestTick && processed == sdef_target_count) {
		ALint state;
		A_CHK(alGetSourcei(pSource, AL_SOURCE_STATE, &state));
		if (state == AL_STOPPED) ++voiceStats.starved;
	}
    if (processed > 0){
        while (processed){
			ALuint	BufferID;
            A_CHK	(alSourceUnqueueBuffers(pSource, 1, &BufferID));
            fill_block(BufferID);
            A_CHK	(alSourceQueueBuffers(pSource, 1, &BufferID));
            processed--;
        }
    }else{ 
    	// processed == 0
        // check play status -- if stopped then queue is not being filled fast enough
        ALint state;
	    A_CHK		(alGetSourcei(pSource, AL_SOURCE_STATE, &state));
        if (state != AL_PLAYING){
			if (pEmitter->voiceRequestTick) ++voiceStats.restarts;
//			Log		("Queuing underrun detected.");
			A_CHK	(alSourcePlay(pSource));
        }
    }
}

void	CSoundRender_TargetA::fill_parameters()
{
	CSoundRender_Emitter* SE = pEmitter; VERIFY(SE);

	inherited::fill_parameters();

    // 3D params
	VERIFY2(pEmitter,SE->source->file_name());
    A_CHK(alSourcef	(pSource, AL_REFERENCE_DISTANCE, 	pEmitter->p_source.min_distance));

	VERIFY2(pEmitter,SE->source->file_name());
    A_CHK(alSourcef	(pSource, AL_MAX_DISTANCE, 			pEmitter->p_source.max_distance));

	VERIFY2(pEmitter,SE->source->file_name                                       ());
	A_CHK(alSource3f(pSource, AL_POSITION,	 			pEmitter->p_source.position.x,pEmitter->p_source.position.y,-pEmitter->p_source.position.z));

	VERIFY2(pEmitter,SE->source->file_name());
    A_CHK(alSourcei	(pSource, AL_SOURCE_RELATIVE,		pEmitter->b2D));

	A_CHK(alSourcef	(pSource, AL_ROLLOFF_FACTOR,		psSoundRolloff));

	VERIFY2(pEmitter,SE->source->file_name());
    float	_gain	= pEmitter->smooth_volume;			clamp	(_gain,EPS_S,1.f);
    if (!fsimilar(_gain,cache_gain)){
        cache_gain	= _gain;
        A_CHK(alSourcef	(pSource, AL_GAIN,				_gain));
    }

	VERIFY2(pEmitter,SE->source->file_name());
    float	_pitch	= pEmitter->p_source.freq;			clamp	(_pitch,EPS_L,2.f);
    if (!fsimilar(_pitch,cache_pitch)){
        cache_pitch	= _pitch;
        A_CHK(alSourcef	(pSource, AL_PITCH,				_pitch));
    }
	VERIFY2(pEmitter,SE->source->file_name());
}

void	CSoundRender_TargetA::fill_block	(ALuint BufferID)
{
#pragma todo("check why pEmitter is NULL")
	if (0==pEmitter)	return;

	pEmitter->fill_block(&g_target_temp_data.front(),buf_block);

	ALuint format 		= (wfx.nChannels==1)?AL_FORMAT_MONO16:AL_FORMAT_STEREO16;
	const u64 uploadStart = pEmitter->voiceRequestTick ? CPU::QPC() : 0;
	A_CHK(alBufferData(BufferID, format, &g_target_temp_data.front(), buf_block, wfx.nSamplesPerSec));
	if (uploadStart) {
		const u64 end = CPU::QPC();
		voiceStats.uploadTicks += end - uploadStart;
		if (!voiceStats.firstUploadTick) voiceStats.firstUploadTick = end;
	}
}
