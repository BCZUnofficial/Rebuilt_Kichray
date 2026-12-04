// CPU algorithm adapted literally from frozen SoC R2. See checks/prepare_visibility.py.
#include "stdafx.h"
#include "xrLevel.h"
#include "NativeSceneVisibility.h"
namespace native_scene_visibility {
#pragma pack(push,4)
const u32 XR_MAX_PORTAL_VERTS=6;
struct b_portal {
	u16					sector_front;
	u16					sector_back;
	svector<Fvector,XR_MAX_PORTAL_VERTS>	vertices;
};
#pragma pack(pop)
static_assert(sizeof(b_portal)==80,"source portal file layout");
void Sector::load(IReader& fs,PortalScene& scene,bool dedicated) {
	// Assign portal polygons
	u32 size			= fs.find_chunk(fsP_Portals); R_ASSERT(0==(size&1));
	u32 count			= size/2;
	portals.reserve	(count);
	while (count) {
		u16 ID		= fs.r_u16();
		Portal* P	= (Portal*)scene.getPortal	(ID);
		portals.push_back(P);
		count--;
	}

	if	(dedicated)	visual	= native_scene::NoVisual;
	else {
		// Assign visual
		size	= fs.find_chunk(fsP_Root);	R_ASSERT(size==4);
		visual	= fs.r_u32();
	}
}
void PortalScene::Load(IReader* fs,const CDB::MODEL* static_model,const CDB::TRI* static_tris,bool dedicated) {
    static_model_=static_model; static_tris_=static_tris;
	// allocate memory for portals
	u32 size = fs->find_chunk(fsL_PORTALS); 
	R_ASSERT(0==size%sizeof(b_portal));
	u32 count = size/sizeof(b_portal);
	Portals.resize	(count);
	for (u32 c=0; c<count; c++)
		Portals[c]	= xr_new<Portal> ();

	// load sectors
	IReader* S = fs->open_chunk(fsL_SECTORS);
	for (u32 i=0; ; i++)
	{
		IReader* P = S->open_chunk(i);
		if (0==P) break;

		Sector* __S		= xr_new<Sector> ();
		__S->load(*P,*this,dedicated);
		__S->id=i; Sectors.push_back(__S);

		P->close();
	}
	S->close();

	// load portals
	if (count) 
	{
		CDB::Collector	CL;
		fs->find_chunk	(fsL_PORTALS);
		for (i=0; i<count; i++)
		{
			b_portal	P;
			fs->r		(&P,sizeof(P));
			Portal*	__P	= (Portal*)Portals[i];
			__P->Setup	(P.vertices.begin(),P.vertices.size(),
				(Sector*)getSector(P.sector_front),
				(Sector*)getSector(P.sector_back));
			for (u32 j=2; j<P.vertices.size(); j++)
				CL.add_face_packed_D(
				P.vertices[0],P.vertices[j-1],P.vertices[j],
				u32(i)
				);
		}
		if (CL.getTS()<2)
		{
			Fvector					v1,v2,v3;
			v1.set					(-20000.f,-20000.f,-20000.f);
			v2.set					(-20001.f,-20001.f,-20001.f);
			v3.set					(-20002.f,-20002.f,-20002.f);
			CL.add_face_packed_D	(v1,v2,v3,0);
		}

		// build portal model
		rmPortals = xr_new<CDB::MODEL> ();
		rmPortals->build	(CL.getV(),int(CL.getVS()),CL.getT(),int(CL.getTS()));
	} else {
		rmPortals = 0;
	}

	// debug
	//	for (int d=0; d<Sectors.size(); d++)
	//		Sectors[d]->DebugDump	();

	pLastSector = 0;
}

Sector* PortalScene::detectSector(const Fvector& P)
{
	Sector*	S	= NULL;	
	Fvector			dir; 
	Sectors_xrc.ray_options		(CDB::OPT_ONLYNEAREST);

	dir.set				(0,-1,0);
	S					= detectSector(P,dir);
	if (NULL==S)		
	{
		dir.set				(0,1,0);
		S					= detectSector(P,dir);
	}
	return S;
}

Sector* PortalScene::detectSector(const Fvector& P, Fvector& dir)
{
	// Portals model
	int		id1		= -1;
	float	range1	= 500.f;
	if (rmPortals)	
	{
		Sectors_xrc.ray_query	(rmPortals,P,dir,range1);
		if (Sectors_xrc.r_count()) {
			CDB::RESULT *RP1 = Sectors_xrc.r_begin();
			id1 = RP1->id; range1 = RP1->range; 
		}
	}

	// Geometry model
	int		id2		= -1;
	float	range2	= range1;
	Sectors_xrc.ray_query	(static_model_,P,dir,range2);
	if (Sectors_xrc.r_count()) {
		CDB::RESULT *RP2 = Sectors_xrc.r_begin();
		id2 = RP2->id; range2 = RP2->range;
	}

	// Select ID
	int ID;
	if (id1>=0) {
		if (id2>=0) ID = (range1<=range2+EPS)?id1:id2;	// both was found
		else ID = id1;									// only id1 found
	} else if (id2>=0) ID = id2;						// only id2 found
	else return 0;

	if (ID==id1) {
		// Take sector, facing to our point from portal
		const CDB::TRI*	pTri	= rmPortals->get_tris() + ID;
		Portal*	pPortal	= (Portal*) Portals[pTri->dummy];
		return pPortal->getSectorFacing(P);
	} else {
		// Take triangle at ID and use it's Sector
		const CDB::TRI*	pTri	= static_tris_+ID;
		return getSector(pTri->sector);
	}
}

}
