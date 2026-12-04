////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_storage_manager.cpp
//	Created 	: 25.12.2002
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife Simulator storage manager
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include <memory>
#include "xrMessages.h"
#include "alife_storage_manager.h"
#include "alife_simulator_header.h"
#include "alife_time_manager.h"
#include "alife_spawn_registry.h"
#include "alife_object_registry.h"
#include "alife_graph_registry.h"
#include "alife_group_registry.h"
#include "alife_registry_container.h"
#include "xrserver.h"
#include "level.h"
#include "../x_ray.h"
#include "saved_game_wrapper.h"
#include "string_table.h"
#include "../igame_persistent.h"
#include "../Environment.h"

using namespace ALife;

// Optional top-level save chunk. Legacy readers ignore it; old saves omit it.
static const u32 SURFACE_WETNESS_CHUNK = 0x31544557; // WET1
static const u32 OBJECT_WETNESS_CHUNK = 0x32544557; // WET2

extern string_path g_last_saved_game;

CALifeStorageManager::~CALifeStorageManager	()
{
}

bool CALifeStorageManager::save(LPCSTR save_name, bool update_name)
{
    string_path filename;
    string_path slot;
    if (save_name && *save_name) {
        if (xr_strlen(save_name) + sizeof(SAVE_EXTENSION) > sizeof(filename)) {
            Msg("! Save name is too long");
            return false;
        }
        strcpy_s(slot, save_name);
        strcpy_s(filename, slot);
        strcat_s(filename, SAVE_EXTENSION);
    } else {
        if (!*m_save_name) {
            Log("! There is no file name specified");
            return false;
        }
        strcpy_s(filename, m_save_name);
        strcpy_s(slot, filename);
        *strext(slot) = 0; // m_save_name always includes SAVE_EXTENSION.
    }

    // The VFS catalogue uses string256 keys, including the resolved directory.
    if (xr_strlen(FS.get_path("$game_saves$")->m_Path) + xr_strlen(filename) >= sizeof(string256)) {
        Msg("! Resolved path is too long to save '%s'", filename);
        return false;
    }
    string_path path;
    FS.update_path(path, "$game_saves$", filename);
    const u32 header_size = 3 * sizeof(u32);
    u32 source_count;
    u32 dest_count;
    std::unique_ptr<u8[]> record;
	{
		CMemoryWriter			stream;
		header().save			(stream);
		time_manager().save		(stream);
		spawns().save			(stream);
		objects().save			(stream);
		registry().save			(stream);

        stream.open_chunk(SURFACE_WETNESS_CHUNK);
        g_pGamePersistent->Environment().SaveSurfaceWetness(stream);
        stream.close_chunk();
        stream.open_chunk(OBJECT_WETNESS_CHUNK);
        g_pGamePersistent->Environment().SaveObjectSurfaceWetness(stream);
        stream.close_chunk();

		source_count			= stream.tell();
        const u32 capacity = rtc_csize(source_count);
        if (capacity < source_count || capacity > u32(-1) - header_size) {
            Msg("! Save is too large for '%s'", path);
            return false;
        }
        record.reset(new u8[header_size + capacity]);
        const u32 header[] = { u32(-1), ALIFE_VERSION, source_count };
        memcpy(record.get(), header, sizeof(header));
        dest_count = rtc_compress(record.get() + header_size, capacity, stream.pointer(), source_count);
        if (!dest_count || dest_count > capacity) {
            Msg("! Failed to compress saved game '%s'", path);
            return false;
        }
    }

    if (!FS.write_file_atomic(path, record.get(), header_size + dest_count)) {
        Msg("! Failed to write saved game '%s'", path);
        return false;
    }

    if (update_name)
        strcpy_s(m_save_name, filename);
    strcpy_s(g_last_saved_game, slot);
    ++m_published_saves;
#ifdef DEBUG
    Msg("* Game %s is successfully saved to file '%s' (%u bytes compressed to %u)", filename, path, source_count, header_size + dest_count);
#else
    Msg("* Game %s is successfully saved to file '%s'", filename, path);
#endif
    return true;
}

void CALifeStorageManager::load	(void *buffer, const u32 &buffer_size, LPCSTR file_name)
{
	IReader						source(buffer,buffer_size);
	header().load				(source);
	time_manager().load			(source);

    IReader* wetness = source.open_chunk(SURFACE_WETNESS_CHUNK);
    g_pGamePersistent->Environment().LoadSurfaceWetness(wetness);
    if (wetness) wetness->close();
    IReader* object_wetness = source.open_chunk(OBJECT_WETNESS_CHUNK);
    g_pGamePersistent->Environment().LoadObjectSurfaceWetness(object_wetness);
    if (object_wetness) object_wetness->close();
	spawns().load				(source,file_name);

#ifdef PRIQUEL
	graph().on_load				();
#endif // PRIQUEL

	objects().load				(source);

	VERIFY						(can_register_objects());
	can_register_objects		(false);
	CALifeObjectRegistry::OBJECT_REGISTRY::iterator	B = objects().objects().begin();
	CALifeObjectRegistry::OBJECT_REGISTRY::iterator	E = objects().objects().end();
	CALifeObjectRegistry::OBJECT_REGISTRY::iterator	I;
	for (I = B; I != E; ++I) {
		ALife::_OBJECT_ID		id = (*I).second->ID;
		(*I).second->ID			= server().PerformIDgen(id);
		VERIFY					(id == (*I).second->ID);
		register_object			((*I).second,false);
	}

	registry().load				(source);

	can_register_objects		(true);

	for (I = B; I != E; ++I)
		(*I).second->on_register();
}

bool CALifeStorageManager::load	(LPCSTR save_name)
{
	CTimer						timer;
	timer.Start					();
	string256					save;
	strcpy						(save,m_save_name);
	if (!save_name) {
		if (!xr_strlen(m_save_name))
			R_ASSERT2			(false,"There is no file name specified!");
	}
	else
		strconcat				(sizeof(m_save_name),m_save_name,save_name,SAVE_EXTENSION);
	string_path					file_name;
	FS.update_path				(file_name,"$game_saves$",m_save_name);

	IReader						*stream;
	stream						= FS.r_open(file_name);
	if (!stream) {
		Msg						("* Cannot find saved game %s",file_name);
		strcpy					(m_save_name,save);
		return					(false);
	}

	CHECK_OR_EXIT				(CSavedGameWrapper::valid_saved_game(*stream),make_string("%s\nSaved game version mismatch or saved game is corrupted",file_name));

	string512					temp;
	strconcat					(sizeof(temp),temp,CStringTable().translate("st_loading_saved_game").c_str()," \"",m_save_name,"\"");
	g_pGamePersistent->LoadTitle(temp);

	unload						();
	reload						(m_section);

	u32							source_count = stream->r_u32();
	void						*source_data = xr_malloc(source_count);
	rtc_decompress				(source_data,source_count,stream->pointer(),stream->length() - 3*sizeof(u32));
	FS.r_close					(stream);
	load						(source_data, source_count, file_name);
	xr_free						(source_data);

	groups().on_after_game_load	();

	VERIFY						(graph().actor());
	
	Msg							("* Game %s is successfully loaded from file '%s' (%.3fs)",m_save_name, file_name,timer.GetElapsed_sec());

	return						(true);
}

bool CALifeStorageManager::request_save(LPCSTR save_name, bool update_name) const
{
    // Single-player dispatches this packet to its local server synchronously.
    // A previous successful write to the same slot is not a receipt for this one.
    const u32 before = m_published_saves;
    NET_Packet packet;
    packet.w_begin(M_SAVE_GAME);
    packet.w_stringZ(save_name);
    packet.w_u8(update_name ? 1 : 0);
    Level().Send(packet, net_flags(TRUE));
    return m_published_saves != before && !xr_strcmp(g_last_saved_game, save_name);
}

void CALifeStorageManager::save	(NET_Packet &net_packet)
{
	prepare_objects_for_save	();

	shared_str					game_name;
	net_packet.r_stringZ		(game_name);
	save						(*game_name,!!net_packet.r_u8());
}

void CALifeStorageManager::prepare_objects_for_save	()
{
	Level().ClientSend			();
	Level().ClientSave			();
}
