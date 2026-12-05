#include "stdafx.h"
#pragma hdrstop

#include <msacm.h>

#include "soundrender_core.h"
#include "soundrender_source.h"
#include "SoundVoicePrefill.h"

//	SEEK_SET	0	File beginning
//	SEEK_CUR	1	Current file pointer position
//	SEEK_END	2	End-of-file
int ov_seek_func(void* datasource, s64 offset, int whence)
{
    IReader* reader = static_cast<IReader*>(datasource);
    int base;
    switch (whence) {
    case SEEK_SET: base = 0; break;
    case SEEK_CUR: base = reader->tell(); break;
    case SEEK_END: base = reader->length(); break;
    default: return -1;
    }
    if (offset < -s64(base) || offset > s64(reader->length() - base)) return -1;
    reader->seek(base + static_cast<int>(offset));
    return 0;
}
size_t ov_read_func(void* ptr, size_t size, size_t nmemb, void* datasource)
{
    IReader* reader = static_cast<IReader*>(datasource);
    if (!size) return 0;
    const size_t count = _min(static_cast<size_t>(reader->elapsed()) / size, nmemb);
    if (count) reader->r(ptr, static_cast<int>(count * size));
    return count;
}
int ov_close_func(void *datasource)									
{	
	return 0; 
}
long ov_tell_func(void *datasource)									
{	
	return ((IReader*)datasource)->tell(); 
}

void CSoundRender_Source::decompress		(u32 line, OggVorbis_File* ovf)
{
	VERIFY	(ovf);
	// decompression of one cache-line
	u32		line_size		= SoundRender->cache.get_linesize();
	char*	dest			= (char*)	SoundRender->cache.get_dataptr	(CAT,line);
	u32		buf_offs		= (psSoundFreq==sf_22K)?(line*line_size):(line*line_size)/2;
	u32		left_file		= dwBytesTotal - buf_offs;
	u32		left			= (u32)_min	(left_file,line_size);
	// seek
	u32	cur_pos				= u32	(ov_pcm_tell(ovf));
	if (cur_pos!=buf_offs){
		ov_pcm_seek			(ovf,buf_offs);
	}
	// decompress
	if (psSoundFreq==sf_22K)i_decompress_hr(ovf,dest,left);
	else					i_decompress_fr(ovf,dest,left);
}

void CSoundRender_Source::LoadWave	(LPCSTR pName)
{
	pname					= pName;

	// Load file into memory and parse WAV-format
	OggVorbis_File			ovf;
	ov_callbacks ovc		= {ov_read_func,ov_seek_func,ov_close_func,ov_tell_func};
	IReader* wave			= FS.r_open		(pname.c_str()); 
	R_ASSERT3				(wave&&wave->length(),"Can't open wave file:",pname.c_str());
	ov_open_callbacks		(wave,&ovf,NULL,0,ovc);

	vorbis_info* ovi		= ov_info(&ovf,-1);
	// verify
	R_ASSERT3				(ovi,"Invalid source info:",pName);
	R_ASSERT3				(ovi->channels==1,"Invalid source num channels:",pName);
	R_ASSERT3				(ovi->rate==44100,"Invalid source rate:",pName);

	WAVEFORMATEX wfxdest 	= SoundRender->wfm;
	wfxdest.nChannels		= u16(ovi->channels); 
	wfxdest.nBlockAlign		= wfxdest.nChannels * wfxdest.wBitsPerSample / 8;
	wfxdest.nAvgBytesPerSec = wfxdest.nSamplesPerSec * wfxdest.nBlockAlign;

	s64 pcm_total			= ov_pcm_total(&ovf,-1);
	if (psSoundFreq==sf_22K) pcm_total/=2;
	dwBytesTotal			= u32(pcm_total*wfxdest.nBlockAlign); 
	dwBytesPerMS			= wfxdest.nAvgBytesPerSec/1000;
//	dwBytesPerSec			= wfxdest.nAvgBytesPerSec;
	dwTimeTotal				= u32 ( sdef_source_footer + u64( (u64(dwBytesTotal)*u64(1000))/u64(wfxdest.nAvgBytesPerSec) ) );

	vorbis_comment*	ovm		= ov_comment(&ovf,-1);
	if (ovm->comments){
		IReader F			(ovm->user_comments[0],ovm->comment_lengths[0]);
		u32 vers			= F.r_u32	();
        if (vers==0x0001){
			m_fMinDist		= F.r_float	();
			m_fMaxDist		= F.r_float	();
	        m_fBaseVolume	= 1.f;
			m_uGameType		= F.r_u32	();
			m_fMaxAIDist	= m_fMaxDist;
		}else if (vers==0x0002){
			m_fMinDist		= F.r_float	();
			m_fMaxDist		= F.r_float	();
			m_fBaseVolume	= F.r_float	();
			m_uGameType		= F.r_u32	();
			m_fMaxAIDist	= m_fMaxDist;
		}else if (vers==OGG_COMMENT_VERSION){
			m_fMinDist		= F.r_float	();
			m_fMaxDist		= F.r_float	();
            m_fBaseVolume	= F.r_float	();
			m_uGameType		= F.r_u32	();
			m_fMaxAIDist	= F.r_float	();
		}else{
			Log				("! Invalid ogg-comment version, file: ",pName);
		}
	}else{
		Log					("! Missing ogg-comment, file: ",pName);
	}
	R_ASSERT3((m_fMaxAIDist>=0.1f)&&(m_fMaxDist>=0.1f),"Invalid max distance.",pName);

	ov_clear				(&ovf);
	FS.r_close				(wave);
}

void CSoundRender_Source::load(LPCSTR name)
{
	string_path			fn,N;
	strcpy				(N,name);
	strlwr				(N);
	if (strext(N))		*strext(N) = 0;

	fname				= N;
	profileVoice = strstr(Core.Params, "-profile_voice") && strstr(N, "characters_voice\\scenario\\") == N;

	strconcat			(sizeof(fn),fn,N,".ogg");
	if (!FS.exist("$level$",fn))	FS.update_path	(fn,"$game_sounds$",fn);


	if (!FS.exist(fn)){ 
		FS.update_path	(fn,"$game_sounds$","$no_sound.ogg");
    }

	LoadWave			(fn);		//.R_ASSERT(wave);
	SoundRender->cache.cat_create	(CAT, dwBytesTotal);

//	if (dwTimeTotal<100)					{
//		Msg	("! WARNING: Invalid wave length (must be at least 100ms), file: %s",fn);
//	}
}

void ref_sound::trace_voice_playback()
{
	CSoundRender_Source* source = static_cast<CSoundRender_Source*>(_handle());
	if (source && strstr(Core.Params, "-profile_voice"))
		source->profileVoice = true;
}

void ref_sound::prefetch_voice()
{
	CSoundRender_Source* source = static_cast<CSoundRender_Source*>(_handle());
	if (!source || !SoundRender || !SoundRender->bReady || SoundRender->i_locked())
		return;

	source->profileVoice = strstr(Core.Params, "-profile_voice") != NULL;
	if (strstr(Core.Params, "-no_voice_prefill") || SoundRender->wfm.wBitsPerSample != 16 || !sound_voice_prefill::CanQueue(source))
		return;

	// Open the resolved loose or archived asset while the loading thread owns the VFS.
	const int encodedBytes = FS.file_length(*source->pname);
	if (encodedBytes <= 0 || u32(encodedBytes) > sound_voice_prefill::MaxEncodedBytes)
		return;
	const u64 openStart = source->profileVoice ? CPU::QPC() : 0;
	IReader* ogg = FS.r_open(*source->pname);
	if (!ogg)
		return;
	const u64 openEnd = source->profileVoice ? CPU::QPC() : 0;
	const bool accepted = ogg->length() == encodedBytes && sound_voice_prefill::Submit(source, ogg->pointer(),
		u32(encodedBytes), source->dwBytesTotal, SoundRender->cache.get_linesize(), psSoundFreq == sf_22K);
	if (accepted) source->voicePrefetched = true;
	FS.r_close(ogg);
	if (source->profileVoice)
		Msg("* voice prefill name=%s open_us=%u submit_close_us=%u accepted=%u", *source->fname,
			u32((openEnd-openStart)*1000000/CPU::qpc_freq), u32((CPU::QPC()-openEnd)*1000000/CPU::qpc_freq),
			u32(accepted));
}

void CSoundRender_Source::unload()
{
	if (voicePrefetched) {
		sound_voice_prefill::Forget(this);
		voicePrefetched = false;
	}
	SoundRender->cache.cat_destroy	(CAT);
    dwTimeTotal						= 0;
    dwBytesTotal					= 0;
    dwBytesPerMS					= 0;
}

