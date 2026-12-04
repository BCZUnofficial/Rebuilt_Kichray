// CPU algorithm adapted literally from frozen SoC R2. See checks/prepare_visibility.py.
#include "stdafx.h"
#include "NativeSceneVisibility.h"
namespace native_scene_visibility {
void Hom::SyncRaster(void* context) { static_cast<Hom*>(context)->MT_SYNC(); }
Hom::Hom(VisibilityHost& host) : host_(host), m_pModel(0), m_pTris(0), bEnabled(FALSE), MT_frame_rendered(0), Raster(SyncRaster,this) {}
Hom::~Hom() { Unload(); }
void Hom::MT_SYNC() { if(host_.MainMenuActive())return; MT_RENDER(); }
void Hom::MT_RENDER()
{
    MT.Enter();
    bool b_main_menu_is_active=host_.MainMenuActive();
    if(MT_frame_rendered!=host_.Frame() && !b_main_menu_is_active)
    {
        CFrustum ViewBase;
        ViewBase.CreateFromMatrix(host_.FullTransform(),FRUSTUM_P_LRTB+FRUSTUM_P_FAR);
        Enable(); Render(ViewBase);
    }
    MT.Leave();
}
#pragma pack(push,4)
struct HOM_poly			
{
	Fvector	v1,v2,v3;
	u32		flags;
};
#pragma pack(pop)

IC float	Area		(Fvector& v0, Fvector& v1, Fvector& v2)
{
	float	e1 = v0.distance_to(v1);
	float	e2 = v0.distance_to(v2);
	float	e3 = v1.distance_to(v2);
	
	float	p  = (e1+e2+e3)/2.f;
	return	_sqrt( p*(p-e1)*(p-e2)*(p-e3) );
}

void Hom::Load			()
{
	// Find and open file
	string_path		fName;
	FS.update_path	(fName,"$level$","level.hom");
	if (!FS.exist(fName))
	{
		Msg		(" WARNING: Occlusion map '%s' not found.",fName);
		return;
	}
	Msg	("* Loading HOM: %s",fName);
	
	IReader* fs				= FS.r_open(fName);
	IReader* S				= fs->open_chunk(1);

	// Load tris and merge them
	CDB::Collector		CL;
	while (!S->eof())
	{
		HOM_poly				P;
		S->r					(&P,sizeof(P));
		CL.add_face_packed_D	(P.v1,P.v2,P.v3,P.flags,0.01f);
	}
	
	// Determine adjacency
	xr_vector<u32>		adjacency;
	CL.calc_adjacency	(adjacency);

	// Create RASTER-triangles
	m_pTris				= xr_alloc<occTri>	(u32(CL.getTS()));
	for (u32 it=0; it<CL.getTS(); it++)
	{
		CDB::TRI&	clT = CL.getT()[it];
		occTri&		rT	= m_pTris[it];
		Fvector&	v0	= CL.getV()[clT.verts[0]];
		Fvector&	v1	= CL.getV()[clT.verts[1]];
		Fvector&	v2	= CL.getV()[clT.verts[2]];
		rT.adjacent[0]	= (0xffffffff==adjacency[3*it+0])?((occTri*) (-1)):(m_pTris+adjacency[3*it+0]);
		rT.adjacent[1]	= (0xffffffff==adjacency[3*it+1])?((occTri*) (-1)):(m_pTris+adjacency[3*it+1]);
		rT.adjacent[2]	= (0xffffffff==adjacency[3*it+2])?((occTri*) (-1)):(m_pTris+adjacency[3*it+2]);
		rT.flags		= clT.dummy;
		rT.area			= Area	(v0,v1,v2);
		if (rT.area<EPS_L)	{
			Msg	("! Invalid HOM triangle (%f,%f,%f)-(%f,%f,%f)-(%f,%f,%f)",VPUSH(v0),VPUSH(v1),VPUSH(v2));
		}
		rT.plane.build	(v0,v1,v2);
		rT.skip			= 0;
		rT.center.add(v0,v1).add(v2).div(3.f);
	}

	// Create AABB-tree
	m_pModel			= xr_new<CDB::MODEL> ();
	m_pModel->build		(CL.getV(),int(CL.getVS()),CL.getT(),int(CL.getTS()));
	bEnabled			= TRUE;
	S->close			();
	FS.r_close			(fs);
}

void Hom::Unload		()
{
	xr_delete			(m_pModel);
	xr_free				(m_pTris);
	bEnabled			= FALSE;
}

class	pred_fb	{
public:
	occTri*		m_pTris	;
    VisibilityHost& host_;
	Fvector		camera	;
public:
	pred_fb(occTri* _t, VisibilityHost& host) : m_pTris(_t), host_(host) {}
	pred_fb(occTri* _t, Fvector& _c, VisibilityHost& host) : m_pTris(_t), camera(_c), host_(host) {}
	ICF bool	operator()		(const CDB::RESULT& _1, const CDB::RESULT& _2) const {
		occTri&	t0	= m_pTris	[_1.id];
		occTri&	t1	= m_pTris	[_2.id];
		return	camera.distance_to_sqr(t0.center) < camera.distance_to_sqr(t1.center);
	}
	ICF bool	operator()		(const CDB::RESULT& _1)	const {
		occTri&	T	= m_pTris	[_1.id];
		return	T.skip>host_.Frame();
	}
};

void Hom::Render_DB			(CFrustum& base)
{
	// Query DB
	xrc.frustum_options			(0);
	xrc.frustum_query			(m_pModel,base);
	if (0==xrc.r_count())		return;

	// Prepare
	CDB::RESULT*	it			= xrc.r_begin	();
	CDB::RESULT*	end			= xrc.r_end		();
	
	Fvector			COP			= host_.Camera();
	end				= std::remove_if	(it,end,pred_fb(m_pTris,host_));
	std::sort		(it,end,pred_fb(m_pTris,COP,host_));

	float			view_dim	= occ_dim_0;
	Fmatrix			m_viewport		= {
		view_dim/2.f,			0.0f,					0.0f,		0.0f,
		0.0f,					-view_dim/2.f,			0.0f,		0.0f,
		0.0f,					0.0f,					1.0f,		0.0f,
		view_dim/2.f + 0 + 0,	view_dim/2.f + 0 + 0,	0.0f,		1.0f
	};
	Fmatrix			m_viewport_01	= {
		1.f/2.f,			0.0f,				0.0f,		0.0f,
		0.0f,				-1.f/2.f,			0.0f,		0.0f,
		0.0f,				0.0f,				1.0f,		0.0f,
		1.f/2.f + 0 + 0,	1.f/2.f + 0 + 0,	0.0f,		1.0f
	};
	m_xform.mul					(m_viewport,	host_.FullTransform());
	m_xform_01.mul				(m_viewport_01,	host_.FullTransform());

	// Build frustum with near plane only
	CFrustum					clip;
	clip.CreateFromMatrix		(host_.FullTransform(),FRUSTUM_P_NEAR);
	sPoly						src,dst;
	u32		_frame				= host_.Frame()	;
#ifdef DEBUG
	tris_in_frame				= xrc.r_count();
	tris_in_frame_visible		= 0;
#endif

	// Perfrom selection, sorting, culling
	for (; it!=end; it++)
	{
		// Control skipping
		occTri& T			= m_pTris	[it->id];
		u32	next			= _frame + host_.Random(3,10);

		// Test for good occluder - should be improved :)
		if (!(T.flags || (T.plane.classify(COP)>0)))	
		{ T.skip=next; continue; }

		// Access to triangle vertices
		CDB::TRI& t		= m_pModel->get_tris()	[it->id];
		Fvector*  v		= m_pModel->get_verts();
		src.clear		();	dst.clear	();
		src.push_back	(v[t.verts[0]]);
		src.push_back	(v[t.verts[1]]);
		src.push_back	(v[t.verts[2]]);
		sPoly* P =		clip.ClipPoly	(src,dst);
		if (0==P)		{ T.skip=next; continue; }

		// XForm and Rasterize
#ifdef DEBUG
		tris_in_frame_visible	++;
#endif
		u32		pixels			= 0;
		int		limit			= int(P->size())-1;
		for (int v=1; v<limit; v++)	{
			m_xform.transform	(T.raster[0],(*P)[0]);
			m_xform.transform	(T.raster[1],(*P)[v+0]);
			m_xform.transform	(T.raster[2],(*P)[v+1]);
			pixels	+=			Raster.rasterize(&T);
		}
		if (0==pixels)	{ T.skip=next; continue; }
	}
}

void Hom::Render		(CFrustum& base)
{
	if (!bEnabled)		return;
	
	host_.BeginHOM();
	Raster.clear		();
	Render_DB			(base);
	Raster.propagade	();
	MT_frame_rendered	= host_.Frame();
	host_.EndHOM();
}

ICF	BOOL	xform_b0	(Fvector2& min, Fvector2& max, float& minz, Fmatrix& X, float _x, float _y, float _z)
{
	float z		= _x*X._13 + _y*X._23 + _z*X._33 + X._43;			if (z<EPS) return TRUE;
	float iw	= 1.f/(_x*X._14 + _y*X._24 + _z*X._34 + X._44);		
	min.x=max.x	= (_x*X._11 + _y*X._21 + _z*X._31 + X._41)*iw;
	min.y=max.y	= (_x*X._12 + _y*X._22 + _z*X._32 + X._42)*iw;	
	minz		= 0.f+z*iw;
	return FALSE;
}
ICF	BOOL	xform_b1	(Fvector2& min, Fvector2& max, float& minz, Fmatrix& X, float _x, float _y, float _z)
{
	float t;
	float z		= _x*X._13 + _y*X._23 + _z*X._33 + X._43;		if (z<EPS)	return TRUE;
	float iw	= 1.f/(_x*X._14 + _y*X._24 + _z*X._34 + X._44);
	t 			= (_x*X._11 + _y*X._21 + _z*X._31 + X._41)*iw;	if (t<min.x) min.x=t; else if (t>max.x) max.x=t;
	t			= (_x*X._12 + _y*X._22 + _z*X._32 + X._42)*iw;	if (t<min.y) min.y=t; else if (t>max.y) max.y=t;
	t			= 0.f+z*iw;										if (t<minz)	 minz =t;
	return FALSE;
}
IC	BOOL	_visible(Fbox& B, Fmatrix& m_xform_01, occRasterizer& Raster)
{
	// Find min/max points of xformed-box
	Fvector2	min,max;
	float		z;
	if (xform_b0(min,max,z,m_xform_01,B.min.x, B.min.y, B.min.z)) return TRUE;
	if (xform_b1(min,max,z,m_xform_01,B.min.x, B.min.y, B.max.z)) return TRUE;
	if (xform_b1(min,max,z,m_xform_01,B.max.x, B.min.y, B.max.z)) return TRUE;
	if (xform_b1(min,max,z,m_xform_01,B.max.x, B.min.y, B.min.z)) return TRUE;
	if (xform_b1(min,max,z,m_xform_01,B.min.x, B.max.y, B.min.z)) return TRUE;
	if (xform_b1(min,max,z,m_xform_01,B.min.x, B.max.y, B.max.z)) return TRUE;
	if (xform_b1(min,max,z,m_xform_01,B.max.x, B.max.y, B.max.z)) return TRUE;
	if (xform_b1(min,max,z,m_xform_01,B.max.x, B.max.y, B.min.z)) return TRUE;
	return Raster.test	(min.x,min.y,max.x,max.y,z);
}

BOOL Hom::visible		(Fbox3& B)
{
	if (!bEnabled)							return TRUE;
	if (B.contains(host_.Camera()))	return TRUE;
	return _visible(B,m_xform_01,Raster)		;
}

BOOL Hom::visible		(Fbox2& B, float depth)
{
	if (!bEnabled)		return TRUE;
	return Raster.test	(B.min.x,B.min.y,B.max.x,B.max.y,depth);
}

BOOL Hom::visible		(vis_data& vis)
{
	if (host_.Frame()<vis.hom_frame)	return TRUE;				// not at this time :)
	if (!bEnabled)						return TRUE;				// return - everything visible
	
	// Now, the test time comes
	// 0. The object was hidden, and we must prove that each frame	- test		| frame-old, tested-new, hom_res = false;
	// 1. The object was visible, but we must to re-check it		- test		| frame-new, tested-???, hom_res = true;
	// 2. New object slides into view								- delay test| frame-old, tested-old, hom_res = ???;
	u32 frame_current	= host_.Frame();
	// u32	frame_prev		= frame_current-1;

#ifdef DEBUG
	host_.BeginHOM();
#endif
	BOOL result			= _visible(vis.box,m_xform_01,Raster);
	u32  delay			= 1;
	if (result)
	{
		// visible	- delay next test
		delay			= host_.Random	(5*2,5*5);
	} else {
		// hidden	- shedule to next frame
	}
	vis.hom_frame			= frame_current + delay;
	vis.hom_tested			= frame_current	;
#ifdef DEBUG
	host_.EndHOM();
#endif

	return result;
}

BOOL Hom::visible		(sPoly& P)
{
	if (!bEnabled)		return TRUE;

	// Find min/max points of xformed-box
	Fvector2	min,max;
	float		z;
	
	if (xform_b0(min,max,z,m_xform_01,P.front().x,P.front().y,P.front().z)) return TRUE;
	for (u32 it=1; it<P.size(); it++)
		if (xform_b1(min,max,z,m_xform_01,P[it].x,P[it].y,P[it].z)) return TRUE;
	return Raster.test	(min.x,min.y,max.x,max.y,z);
}

void Hom::Disable		()
{
	bEnabled			= FALSE;
}

void Hom::Enable		()
{
	bEnabled			= m_pModel?TRUE:FALSE;
}

}
