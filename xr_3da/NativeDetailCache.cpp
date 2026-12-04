#include "stdafx.h"
#include "NativeDetailManager.h"

namespace {
const int dm_size=NativeDetailManager::size;
const int dm_cache1_count=NativeDetailManager::cache1_count;
const int dm_cache1_line=NativeDetailManager::cache1_line;
const int dm_obj_in_slot=NativeDetailManager::obj_in_slot;
const int dm_cache_line=NativeDetailManager::cache_line;
const int dm_cache_size=NativeDetailManager::cache_size;
const int dm_max_decompress=NativeDetailManager::max_decompress;
const float dm_fade=float(2*dm_size)-.5f;
const float dm_slot_size=DETAIL_SLOT_SIZE;
}


void NativeDetailManager::cache_Initialize	()
{
	// Centroid
	cache_cx			= 0;
	cache_cz			= 0;

	// Initialize cache-grid
	Slot*	slt 		= cache_pool;
	for (u32 i=0; i<dm_cache_line; i++)
		for (u32 j=0; j<dm_cache_line; j++, slt++){
			cache			[i][j]	= slt;
			cache_Task		(j,i,slt);
		}
	VERIFY	(cache_Validate());

    for (int _mz1=0; _mz1<dm_cache1_line; _mz1++){
    	for (int _mx1=0; _mx1<dm_cache1_line; _mx1++){
		    CacheSlot1& MS 	= cache_level1[_mz1][_mx1];
			for (int _z=0; _z<dm_cache1_count; _z++)
				for (int _x=0; _x<dm_cache1_count; _x++)
					MS.slots[_z*dm_cache1_count+_x] = &cache[_mz1*dm_cache1_count+_z][_mx1*dm_cache1_count+_x];
        }
    }
}

NativeDetailManager::Slot*	NativeDetailManager::cache_Query	(int r_x, int r_z)
{
	int			gx		= w2cg_X(r_x + cache_cx);	VERIFY	(gx>=0 && gx<dm_cache_line);
	int			gz		= w2cg_Z(r_z + cache_cz);	VERIFY	(gz>=0 && gz<dm_cache_line);
	return		cache	[gz][gx];
}

void NativeDetailManager::AssignSlot(Slot& slot,int sx,int sz)
{
    DetailSlot& data=QueryDB(sx,sz);
    slot.sx=sx;
    slot.sz=sz;
    slot.empty=true;
    slot.frame=0;
    slot.type=stPending;
    slot.vis.clear();
    slot.vis.box.min.set(sx*dm_slot_size,data.r_ybase(),sz*dm_slot_size);
    slot.vis.box.max.set(slot.vis.box.min.x+dm_slot_size,data.r_ybase()+data.r_yheight(),slot.vis.box.min.z+dm_slot_size);
    slot.vis.box.grow(EPS_L);
    for (unsigned i=0;i<dm_obj_in_slot;++i){
        slot.G[i].id=data.r_id(i);
        if (slot.G[i].id!=DetailSlot::ID_Empty) slot.empty=false;
    }
}

void NativeDetailManager::cache_Task(int gx,int gz,Slot* D)
{
    const u32 old_type=D->type;
    for (auto& part:D->G){
        for (auto*& item:part.items) poolSI.destroy(item);
        part.items.clear_not_free();
        for (auto& list:part.r_items) list.clear_not_free();
    }
    AssignSlot(*D,cg2w_X(gx),cg2w_Z(gz));

	if (old_type != stPending)
	{
		VERIFY		(stPending == D->type);
		cache_task.push_back(D);
	}
}


BOOL	NativeDetailManager::cache_Validate	()
{
	for (int z=0; z<dm_cache_line; z++)
	{
		for (int x=0; x<dm_cache_line; x++)
		{
			int		w_x		= cg2w_X(x);
			int		w_z		= cg2w_Z(z);
			Slot*	D		= cache[z][x];

			if (D->sx	!= w_x)	return FALSE;
			if (D->sz	!= w_z)	return FALSE;
		}
	}
	return TRUE;
}

void	NativeDetailManager::cache_Update	(int v_x, int v_z, Fvector& view, int limit)
{
	bool bNeedMegaUpdate	= (cache_cx!=v_x)||(cache_cz!=v_z);
	// *****	Cache shift
	while (cache_cx!=v_x)
	{
		if (v_x>cache_cx)	{
			// shift matrix to left
			cache_cx ++;
			for (int z=0; z<dm_cache_line; z++)
			{
				Slot*	S	= cache[z][0];
				for			(int x=1; x<dm_cache_line; x++)		cache[z][x-1] = cache[z][x];
				cache		[z][dm_cache_line-1] = S;
				cache_Task	(dm_cache_line-1, z, S);
			}
			// R_ASSERT	(cache_Validate());
		} else {
			// shift matrix to right
			cache_cx --;
			for (int z=0; z<dm_cache_line; z++)
			{
				Slot*	S	= cache[z][dm_cache_line-1];
				for			(int x=dm_cache_line-1; x>0; x--)	cache[z][x] = cache[z][x-1];
				cache		[z][0]	= S;
				cache_Task	(0,z,S);
			}
			// R_ASSERT	(cache_Validate());
		}
	}
	while (cache_cz!=v_z)
	{
		if (v_z>cache_cz)	{
			// shift matrix down a bit
			cache_cz ++;
			for (int x=0; x<dm_cache_line; x++)
			{
				Slot*	S	= cache[dm_cache_line-1][x];
				for			(int z=dm_cache_line-1; z>0; z--)	cache[z][x] = cache[z-1][x];
				cache		[0][x]	= S;
				cache_Task	(x,0,S);
			}
			// R_ASSERT	(cache_Validate());
		} else {
			// shift matrix up
			cache_cz --;
			for (int x=0; x<dm_cache_line; x++)
			{
				Slot*	S	= cache[0][x];
				for			(int z=1; z<dm_cache_line; z++)		cache[z-1][x] = cache[z][x];
				cache		[dm_cache_line-1][x]	= S;
				cache_Task	(x,dm_cache_line-1,S);
			}
			// R_ASSERT	(cache_Validate());
		}
	}

	// Task performer
	const bool didUnpack = !cache_task.empty();
	BOOL	bFullUnpack		= FALSE;
	if (cache_task.size() == dm_cache_size)	{ limit = dm_cache_size; bFullUnpack=TRUE; }

	for (int iteration=0; cache_task.size() && (iteration<limit); iteration++){
		u32		best_id		= 0;
		float	best_dist	= flt_max;

		if (bFullUnpack){
			best_id			= cache_task.size()-1;
		} else {
			for (u32 entry=0; entry<cache_task.size(); entry++){
				// Gain access to data
				Slot*		S	= cache_task[entry];
				VERIFY		(stPending == S->type);

				// Estimate
				Fvector		C;
				S->vis.box.getcenter	(C);
				float		D	= view.distance_to_sqr	(C);

				// Select
				if (D<best_dist)
				{
					best_dist	= D;
					best_id		= entry;
				}
			}
		}

		// Decompress and remove task
		cache_Decompress	(cache_task[best_id]);
		cache_task.erase	(best_id);
	}

    if (bNeedMegaUpdate || didUnpack){
        for (int _mz1=0; _mz1<dm_cache1_line; _mz1++){
            for (int _mx1=0; _mx1<dm_cache1_line; _mx1++){
                CacheSlot1& MS 	= cache_level1[_mz1][_mx1];
				MS.empty		= TRUE;
                MS.vis.clear	();
                for (int _i=0; _i<dm_cache1_count*dm_cache1_count; _i++){
                    Slot*	PS		= *MS.slots[_i];
                    Slot& 	S 		= *PS;
                    if (S.empty) continue;
                    MS.vis.box.merge(S.vis.box);
                    MS.empty=FALSE;
                }
                if (!MS.empty) MS.vis.box.getsphere(MS.vis.sphere.P,MS.vis.sphere.R);
            }
        }
    }
}

DetailSlot&	NativeDetailManager::QueryDB(int sx, int sz)
{
	int db_x = sx+dtH.offs_x;
	int db_z = sz+dtH.offs_z;
	if ((db_x>=0) && (db_x<int(dtH.size_x)) && (db_z>=0) && (db_z<int(dtH.size_z)))
	{
		u32 linear_id				= db_z*dtH.size_x + db_x;
		return dtSlots				[linear_id];
	} else {
		// Empty slot
		DS_empty.w_id				(0,DetailSlot::ID_Empty);
		DS_empty.w_id				(1,DetailSlot::ID_Empty);
		DS_empty.w_id				(2,DetailSlot::ID_Empty);
		DS_empty.w_id				(3,DetailSlot::ID_Empty);
		return DS_empty;
	}
}
