////////////////////////////////////////////////////////////////////////////
//	Module 		: saved_game_wrapper.cpp
//	Created 	: 21.02.2006
//  Modified 	: 21.02.2006
//	Author		: Dmitriy Iassenev
//	Description : saved game wrapper class
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "saved_game_wrapper.h"
#include "alife_time_manager.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "ai_space.h"
#include "game_graph.h"
#include "alife_simulator_header.h"

extern LPCSTR alife_section;

LPCSTR CSavedGameWrapper::saved_game_full_name	(LPCSTR saved_game_name, string_path& result)
{
	string_path					temp;
	strconcat					(sizeof(temp),temp,saved_game_name,SAVE_EXTENSION);
	FS.update_path				(result,"$game_saves$",temp);
	return						(result);
}

bool CSavedGameWrapper::saved_game_exist		(LPCSTR saved_game_name)
{
	string_path					file_name;
	return						(!!FS.exist(saved_game_full_name(saved_game_name,file_name)));
}

bool CSavedGameWrapper::valid_saved_game		(IReader &stream)
{
	if (stream.length() < 8)
		return					(false);

	if (stream.r_u32() != u32(-1))
		return					(false);

	if (stream.r_u32() < 0x0002)
		return					(false);

	return						(true);
}

bool CSavedGameWrapper::valid_saved_game		(LPCSTR saved_game_name)
{
	string_path					file_name;
	if (!FS.exist(saved_game_full_name(saved_game_name,file_name)))
		return					(false);

	IReader						*stream = FS.r_open(file_name);
	bool						result = valid_saved_game(*stream);
	FS.r_close					(stream);
	return						(result);
}

namespace {
struct SaveRevision
{
	DWORD volume, indexHigh, indexLow;
	ULONGLONG bytes, written;
	LONGLONG changed;

	bool operator==(const SaveRevision& r) const
	{
		return volume == r.volume && indexHigh == r.indexHigh && indexLow == r.indexLow &&
			bytes == r.bytes && written == r.written && changed == r.changed;
	}
};

bool read_save_revision(LPCSTR path, SaveRevision& r)
{
	// xrGame still includes the XP-targeted SDK headers. Query Vista+ basic
	// information when available; older systems keep the ordinary VFS path.
	struct BasicInfo {
		LARGE_INTEGER creation, access, written, changed;
		DWORD attributes;
	};
	typedef BOOL (WINAPI *QueryInfo)(HANDLE, int, void*, DWORD);
	static const QueryInfo queryInfo = reinterpret_cast<QueryInfo>(
		GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetFileInformationByHandleEx"));
	if (!queryInfo) return false;
	HANDLE file = CreateFileA(path, FILE_READ_ATTRIBUTES,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0, OPEN_EXISTING, 0, 0);
	if (file == INVALID_HANDLE_VALUE) return false;
	BY_HANDLE_FILE_INFORMATION info;
	BasicInfo basic;
	const bool ok = GetFileInformationByHandle(file, &info) &&
		queryInfo(file, 0 /* FileBasicInfo */, &basic, sizeof(basic)) &&
		(info.nFileIndexHigh || info.nFileIndexLow) && basic.changed.QuadPart != 0;
	CloseHandle(file);
	if (!ok) return false;
	r.volume = info.dwVolumeSerialNumber;
	r.indexHigh = info.nFileIndexHigh;
	r.indexLow = info.nFileIndexLow;
	r.bytes = ULONGLONG(info.nFileSizeHigh) << 32 | info.nFileSizeLow;
	r.written = basic.written.QuadPart;
	r.changed = basic.changed.QuadPart;
	return true;
}

struct SaveCard
{
	SaveRevision revision;
	ALife::_TIME_ID time;
	GameGraph::_GRAPH_ID vertex;
	float health;
};

struct SaveCards
{
	enum { capacity = 64 };
	SaveCard cards[capacity];
	unsigned count, next;

	const SaveCard* find(const SaveRevision& revision) const
	{
		for (unsigned i = 0; i < count; ++i)
			if (cards[i].revision == revision) return &cards[i];
		return 0;
	}
	void store(const SaveCard& card)
	{
		cards[next] = card;
		next = (next + 1) % capacity;
		if (count < capacity) ++count;
	}
};
}

CSavedGameWrapper::CSavedGameWrapper		(LPCSTR saved_game_name)
{
	string_path					file_name;
	saved_game_full_name		(saved_game_name,file_name);
	// Only cache physical saves with a stable file identity. Archive entries
	// and filesystems without a revision use the original VFS reader.
	const CLocatorAPI::file* entry = FS.exist(file_name);
	static thread_local SaveCards cards = {};
	SaveRevision revision = {};
	const bool cacheable = entry && entry->vfs == u32(-1) &&
		!FS.m_Flags.test(CLocatorAPI::flCacheFiles | CLocatorAPI::flBuildCopy) &&
		read_save_revision(file_name, revision);
	if (cacheable) {
		if (const SaveCard* card = cards.find(revision)) {
			m_game_time = card->time;
			m_actor_health = card->health;
			m_level_id = ai().game_graph().vertex(card->vertex)->level_id();
			return;
		}
	}
	IReader* stream = entry ? FS.r_open(file_name) : 0;
	if (!stream || stream->length() < 3 * sizeof(u32) || !valid_saved_game(*stream)) {
		if (stream) FS.r_close(stream);
		CALifeTimeManager		time_manager(alife_section);
		m_game_time				= time_manager.game_time();
		m_actor_health			= 1.f;
		m_level_id				= ai().game_graph().header().levels().begin()->first;
		return;
	}

	u32							source_count = stream->r_u32();
	void						*source_data = xr_malloc(source_count);
	rtc_decompress				(source_data,source_count,stream->pointer(),stream->length() - 3*sizeof(u32));
	FS.r_close					(stream);

	IReader						reader(source_data,source_count);

	{
		CALifeTimeManager		time_manager(alife_section);
		time_manager.load		(reader);
		m_game_time				= time_manager.game_time();
	}

	{
		R_ASSERT2				(reader.find_chunk(OBJECT_CHUNK_DATA),"Can't find chunk OBJECT_CHUNK_DATA!");
		u32						count = reader.r_u32();
		VERIFY					(count > 0);
		CSE_ALifeDynamicObject	*object = CALifeObjectRegistry::get_object(reader);
		VERIFY					(object->ID == 0);
		CSE_ALifeCreatureActor	*actor = smart_cast<CSE_ALifeCreatureActor*>(object);
		VERIFY					(actor);

		m_actor_health			= actor->g_Health();
		m_level_id				= ai().game_graph().vertex(object->m_tGraphID)->level_id();

		if (cacheable) {
			SaveRevision current;
			if (read_save_revision(file_name, current) && current == revision)
				cards.store({revision, m_game_time, object->m_tGraphID, m_actor_health});
		}
		F_entity_Destroy		(object);
	}

	xr_free						(source_data);
}
