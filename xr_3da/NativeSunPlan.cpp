// Independent native sun CPU calculations. Donor: SoC r2_R_sun.cpp.
// Uses shared CPU math only; no legacy renderer/device/resource ownership.
#include "stdafx.h"
#include "NativeSunPlan.h"
#include "Frustum.h"
#include <d3dx9math.h>
#include <cstring>
namespace native_sun { namespace detail {
using std::swap;
const	float	tweak_COP_initial_offs			= 1200.f	;
const	float	tweak_ortho_xform_initial_offs	= 1000.f	;	//. ?
const	float	tweak_guaranteed_range			= 20.f		;	//. ?

float			OLES_SUN_LIMIT_27_01_07			= 180.f		;

//////////////////////////////////////////////////////////////////////////
// tables to calculate view-frustum bounds in world space
// note: D3D uses [0..1] range for Z
static Fvector3		corners [8]			= {
	{ -1, -1,  0 },		{ -1, -1, +1},
	{ -1, +1, +1 },		{ -1, +1,  0},
	{ +1, +1, +1 },		{ +1, +1,  0},
	{ +1, -1, +1},		{ +1, -1,  0}
};
static int			facetable[6][4]		= {
	{ 0, 3, 5, 7 },		{ 1, 2, 3, 0 },
	{ 6, 7, 5, 4 },		{ 4, 2, 1, 6 },
	{ 3, 2, 4, 5 },		{ 1, 0, 7, 6 },
};
//////////////////////////////////////////////////////////////////////////
#define DW_AS_FLT(DW) (*(FLOAT*)&(DW))
#define FLT_AS_DW(F) (*(DWORD*)&(F))
#define FLT_SIGN(F) ((FLT_AS_DW(F) & 0x80000000L))
#define ALMOST_ZERO(F) ((FLT_AS_DW(F) & 0x7f800000L)==0)
#define IS_SPECIAL(F) ((FLT_AS_DW(F) & 0x7f800000L)==0x7f800000L)

//////////////////////////////////////////////////////////////////////////
struct Frustum
{
	Frustum		();
	Frustum		( const D3DXMATRIX* matrix );

	D3DXPLANE	camPlanes	[6];
	int			nVertexLUT	[6];
	D3DXVECTOR3 pntList		[8];
};
struct BoundingBox
{
	D3DXVECTOR3 minPt;
	D3DXVECTOR3 maxPt;

	BoundingBox(): minPt(1e33f, 1e33f, 1e33f), maxPt(-1e33f, -1e33f, -1e33f) { }
	BoundingBox( const BoundingBox& other ): minPt(other.minPt), maxPt(other.maxPt) { }

	explicit BoundingBox( const D3DXVECTOR3* points, UINT n ): minPt(1e33f, 1e33f, 1e33f), maxPt(-1e33f, -1e33f, -1e33f)
	{
		for ( unsigned int i=0; i<n; i++ )
			Merge( &points[i] );
	}

	explicit BoundingBox( const std::vector<D3DXVECTOR3>* points): minPt(1e33f, 1e33f, 1e33f), maxPt(-1e33f, -1e33f, -1e33f)
	{
		for ( unsigned int i=0; i<points->size(); i++ )
			Merge( &(*points)[i] );
	}
	explicit BoundingBox( const std::vector<BoundingBox>* boxes ): minPt(1e33f, 1e33f, 1e33f), maxPt(-1e33f, -1e33f, -1e33f) 
	{
		for (unsigned int i=0; i<boxes->size(); i++) 
		{
			Merge( &(*boxes)[i].maxPt );
			Merge( &(*boxes)[i].minPt );
		}
	}
	void Centroid( D3DXVECTOR3* vec) const { *vec = 0.5f*(minPt+maxPt); }
	void Merge( const D3DXVECTOR3* vec )
	{
		minPt.x = _min(minPt.x, vec->x);
		minPt.y = _min(minPt.y, vec->y);
		minPt.z = _min(minPt.z, vec->z);
		maxPt.x = _max(maxPt.x, vec->x);
		maxPt.y = _max(maxPt.y, vec->y);
		maxPt.z = _max(maxPt.z, vec->z);
	}
	D3DXVECTOR3 Point(int i) const { return D3DXVECTOR3( (i&1)?minPt.x:maxPt.x, (i&2)?minPt.y:maxPt.y, (i&4)?minPt.z:maxPt.z );  }
};

///////////////////////////////////////////////////////////////////////////
BOOL LineIntersection2D( D3DXVECTOR2* result, const D3DXVECTOR2* lineA, const D3DXVECTOR2* lineB )
{
	//  if the lines are parallel, the lines will not intersect in a point
	//  NOTE: assumes the rays are already normalized!!!!
	VERIFY		( _abs(D3DXVec2Dot(&lineA[1], &lineB[1]))<1.f );

	float x[2]	= { lineA[0].x, lineB[0].x };
	float y[2]	= { lineA[0].y, lineB[0].y };
	float dx[2] = { lineA[1].x, lineB[1].x };
	float dy[2] = { lineA[1].y, lineB[1].y };

	float x_diff = x[0] - x[1];
	float y_diff = y[0] - y[1];

	float s		= (x_diff - (dx[1]/dy[1])*y_diff) / ((dx[1]*dy[0]/dy[1])-dx[0]);
	// float t	= (x_diff + s*dx[0]) / dx[1];

	*result		= lineA[0] + s*lineA[1];
	return		TRUE;
}
///////////////////////////////////////////////////////////////////////////
//  PlaneIntersection
//    computes the point where three planes intersect
//    returns whether or not the point exists.
static inline BOOL PlaneIntersection( D3DXVECTOR3* intersectPt, const D3DXPLANE* p0, const D3DXPLANE* p1, const D3DXPLANE* p2 )
{
	D3DXVECTOR3 n0( p0->a, p0->b, p0->c );
	D3DXVECTOR3 n1( p1->a, p1->b, p1->c );
	D3DXVECTOR3 n2( p2->a, p2->b, p2->c );

	D3DXVECTOR3 n1_n2, n2_n0, n0_n1;  

	D3DXVec3Cross( &n1_n2, &n1, &n2 );
	D3DXVec3Cross( &n2_n0, &n2, &n0 );
	D3DXVec3Cross( &n0_n1, &n0, &n1 );

	float cosTheta = D3DXVec3Dot( &n0, &n1_n2 );

	if ( ALMOST_ZERO(cosTheta) || IS_SPECIAL(cosTheta) )
		return FALSE;

	float secTheta = 1.f / cosTheta;

	n1_n2 = n1_n2 * p0->d;
	n2_n0 = n2_n0 * p1->d;
	n0_n1 = n0_n1 * p2->d;

	*intersectPt = -(n1_n2 + n2_n0 + n0_n1) * secTheta;
	return TRUE;
}

Frustum::Frustum() 
{
	for (int i=0; i<6; i++)
		camPlanes[i] = D3DXPLANE(0.f, 0.f, 0.f, 0.f);
}

//  build a frustum from a camera (projection, or viewProjection) matrix
Frustum::Frustum(const D3DXMATRIX* matrix)
{
	//  build a view frustum based on the current view & projection matrices...
	D3DXVECTOR4 column4( matrix->_14, matrix->_24, matrix->_34, matrix->_44 );
	D3DXVECTOR4 column1( matrix->_11, matrix->_21, matrix->_31, matrix->_41 );
	D3DXVECTOR4 column2( matrix->_12, matrix->_22, matrix->_32, matrix->_42 );
	D3DXVECTOR4 column3( matrix->_13, matrix->_23, matrix->_33, matrix->_43 );

	D3DXVECTOR4 planes[6];
	planes[0] = column4 - column1;  // left
	planes[1] = column4 + column1;  // right
	planes[2] = column4 - column2;  // bottom
	planes[3] = column4 + column2;  // top
	planes[4] = column4 - column3;  // near
	planes[5] = column4 + column3;  // far
	// ignore near & far plane

	int p;

	for (p=0; p<6; p++)  // normalize the planes
	{
		float dot = planes[p].x*planes[p].x + planes[p].y*planes[p].y + planes[p].z*planes[p].z;
		dot = 1.f / _sqrt(dot);
		planes[p] = planes[p] * dot;
	}

	for (p=0; p<6; p++)
		camPlanes[p] = D3DXPLANE( planes[p].x, planes[p].y, planes[p].z, planes[p].w );

	//  build a bit-field that will tell us the indices for the nearest and farthest vertices from each plane...
	for (int i=0; i<6; i++)
		nVertexLUT[i] = ((planes[i].x<0.f)?1:0) | ((planes[i].y<0.f)?2:0) | ((planes[i].z<0.f)?4:0);

	for (int i=0; i<8; i++)  // compute extrema
	{
		const D3DXPLANE& p0 = (i&1)?camPlanes[4] : camPlanes[5];
		const D3DXPLANE& p1 = (i&2)?camPlanes[3] : camPlanes[2];
		const D3DXPLANE& p2 = (i&4)?camPlanes[0] : camPlanes[1];
		PlaneIntersection( &pntList[i], &p0, &p1, &p2 );
	}
}

//////////////////////////////////////////////////////////////////////////
// OLES: naive builder of infinite volume expanded from base frustum towards 
//		 light source. really slow, but it works for our simple usage :)
// note: normals points to 'outside'
//////////////////////////////////////////////////////////////////////////
template <bool _debug>
class	DumbConvexVolume
{
public:
	struct	_poly
	{
		xr_vector<int>	points;
		Fvector3		planeN;
		float			planeD;
		float			classify	(Fvector3& p)	{	return planeN.dotproduct(p)+planeD; 	}
	};
	struct	_edge
	{
		int				p0,p1;
		int				counter;
						_edge		(int _p0, int _p1, int m) : p0(_p0), p1(_p1), counter(m){ if (p0>p1)	swap(p0,p1); 	}
		bool			equal		(_edge& E)												{ return p0==E.p0 && p1==E.p1;	}
	};
public:
	xr_vector<Fvector3>		points;
	xr_vector<_poly>		polys;
	xr_vector<_edge>		edges;
public:
	void				compute_planes	()
	{
		for (int it=0; it<int(polys.size()); it++)
		{
			_poly&			P	=	polys[it];
			Fvector3		t1,t2;
			t1.sub					(points[P.points[0]], points[P.points[1]]);
			t2.sub					(points[P.points[0]], points[P.points[2]]);
			P.planeN.crossproduct	(t1,t2).normalize();
			P.planeD			= -	P.planeN.dotproduct(points[P.points[0]]);

			// verify
			
		}
	}
	void				compute_caster_model	(xr_vector<Fplane>& dest, Fvector3 direction)
	{
		

		// COG
		Fvector3	cog	= {0,0,0};
		for			(int it=0; it<int(points.size()); it++)	cog.add	(points[it]);
		cog.div		(float(points.size()));

		// planes
		compute_planes	();
		for (int it=0; it<int(polys.size()); it++)
		{
			_poly&	base				= polys	[it];
			if (base.classify(cog)>0)	std::reverse(base.points.begin(),base.points.end());
		}

		// remove faceforward polys, build list of edges -> find open ones
		compute_planes	();
		for (int it=0; it<int(polys.size()); it++)
		{
			_poly&	base		= polys	[it];
			VERIFY	(base.classify(cog)<0);								// debug

			int		marker		= (base.planeN.dotproduct(direction)<=0)?-1:1;

			// register edges
			xr_vector<int>&	plist		= polys[it].points;
			for (int p=0; p<int(plist.size()); p++)	{
				_edge	E		(plist[p],plist[ (p+1)%plist.size() ], marker);
				bool	found	= false;
				for (int e=0; e<int(edges.size()); e++)	
					if (edges[e].equal(E))	{ edges[e].counter += marker; found=true; break; }
				if		(!found)	{
					edges.push_back	(E);
					
				}
			}

			// remove if unused
			if (marker<0)	{
				polys.erase	(polys.begin()+it);
				it--;
			}
		}

		// Extend model to infinity, the volume is not capped, so this is indeed up to infinity
		for (int e=0; e<int(edges.size()); e++)
		{
			if	(edges[e].counter != 0)	continue;
			_edge&		E		= edges[e];
			
			Fvector3	point;
			points.push_back	(point.sub(points[E.p0],direction));
			points.push_back	(point.sub(points[E.p1],direction));
			polys.push_back		(_poly());
			_poly&		P		= polys.back();	
			int			pend	= int(points.size());
			P.points.push_back	(E.p0);
			P.points.push_back	(E.p1);
			P.points.push_back	(pend-1);	//p1 mod
			P.points.push_back	(pend-2);	//p0 mod
			
			
		}

		// Reorient planes (try to write more inefficient code :)
		compute_planes	();
		for (int it=0; it<int(polys.size()); it++)
		{
			_poly&	base				= polys	[it];
			if (base.classify(cog)>0)	std::reverse(base.points.begin(),base.points.end());
		}

		// Export
		compute_planes	();
		for (int it=0; it<int(polys.size()); it++)
		{
			_poly&			P	= polys[it];
			Fplane			pp	= {P.planeN,P.planeD};
			dest.push_back	(pp);
		}
	}
};

//////////////////////////////////////////////////////////////////////////
Fvector3		wform	(const Fmatrix& m, const Fvector3& v)
{
	Fvector4	r;
	r.x			= v.x*m._11 + v.y*m._21 + v.z*m._31 + m._41;
	r.y			= v.x*m._12 + v.y*m._22 + v.z*m._32 + m._42;
	r.z			= v.x*m._13 + v.y*m._23 + v.z*m._33 + m._43;
	r.w			= v.x*m._14 + v.y*m._24 + v.z*m._34 + m._44;
	// VERIFY		(r.w>0.f);
	Fvector3	r3 = { r.x/r.w, r.y/r.w, r.z/r.w };
	return		r3;
}

//////////////////////////////////////////////////////////////////////////
// OLES: naive 3D clipper - roubustness around 0, but works for this sample
// note: normals points to 'outside'
//////////////////////////////////////////////////////////////////////////
const	float	_eps	= 0.000001f;
struct	DumbClipper
{
	CFrustum				frustum;
	xr_vector<D3DXPLANE>	planes;
	BOOL					clip	(D3DXVECTOR3& p0, D3DXVECTOR3& p1)		// returns TRUE if result meaningfull
	{
		float		denum;
		D3DXVECTOR3	D;
		for (int it=0; it<int(planes.size()); it++)
		{
			D3DXPLANE&	P		= planes			[it];
			float		cls0	= D3DXPlaneDotCoord	(&P,&p0);
			float		cls1	= D3DXPlaneDotCoord	(&P,&p1);
			if (cls0>0 && cls1>0)	return			false;	// fully outside

			if (cls0>0)	{
				// clip p0
				D			= p1-p0;
				denum		= D3DXPlaneDotNormal(&P,&D);
				if (denum!=0) p0 += - D * cls0 / denum;
			}
			if (cls1>0)	{
				// clip p1
				D			= p0-p1;
				denum		= D3DXPlaneDotNormal(&P,&D);
				if (denum!=0) p1 += - D * cls1 / denum;
			}
		}
		return	true;
	}
	D3DXVECTOR3			point		(Fbox& bb, int i) const { return D3DXVECTOR3( (i&1)?bb.min.x:bb.max.x, (i&2)?bb.min.y:bb.max.y, (i&4)?bb.min.z:bb.max.z );  }
	Fbox				clipped_AABB(xr_vector<Fbox>& src, Fmatrix& xf)
	{
		Fbox3		result;		result.invalidate		();
		for (int it=0; it<int(src.size()); it++)		{
			Fbox&			bb		= src	[it];
			u32				mask	= frustum.getMask	();
			EFC_Visible		res		= frustum.testAABB	(&bb.min.x,mask);
			switch	(res)	
			{
			case fcvNone:	continue;
			case fcvFully:	
				for (int c=0; c<8; c++)
				{
					D3DXVECTOR3		p0	= point		(bb,c);
					Fvector			x0	= wform		(xf,*((Fvector*)(&p0)));
					result.modify	(x0	);
				}
				break;
			case fcvPartial:
				for (int c0=0; c0<8; c0++)
				{
					for (int c1=0; c1<8; c1++)
					{
						if (c0==c1)			continue;
						D3DXVECTOR3		p0	= point	(bb,c0);
						D3DXVECTOR3		p1	= point	(bb,c1);
						if (!clip(p0,p1))	continue;
						Fvector			x0	= wform	(xf,*((Fvector*)(&p0)));
						Fvector			x1	= wform	(xf,*((Fvector*)(&p1)));
						result.modify	(x0	);
						result.modify	(x1	);
					}
				}
				break;
			};
		}
		return			result;
	}
};

template <class _Tp>
inline const _Tp& min(const _Tp& __a, const _Tp& __b) {
	return __b < __a ? __b : __a;
}
template <class _Tp>
inline const _Tp& max(const _Tp& __a, const _Tp& __b) {
	return  __a < __b ? __b : __a;
}


struct SourceInput {
 Fmatrix view; Fvector camera,sun_position,sun_direction;
 float fov,aspect,environment_far,near_distance,near_border,tsm_projection;
 u32 map_size,sector; bool tsm,focus;
};
struct SourcePlan {Fmatrix projection,full,inverse,cull,combine;Fvector cop;
 xr_vector<Fplane> planes;u32 sector=UINT32_MAX;int minX=0,minY=0,maxX=0,maxY=0;};

// Six texels on each side cover the largest installed sun PCF footprint
// (3.4 texels), linear comparison, and the half-texel address adjustment.
constexpr int surface_guard = 6;

float SnapSurfaceAxis(float translation, float half_map, const Vec3& axis,
    const Fvector& anchor, SurfaceGrid::Axis* history)
{
    if (!history)
        return floorf(translation * half_map + .5f) / half_map;
    const double phase = history->AdvancePhase(axis, {anchor.x, anchor.y, anchor.z});
    return float((std::floor(double(translation) * half_map - phase + .5) + phase) / half_map);
}

void SurfaceOrtho(const Fmatrix& light_view, const Fbox& box, float width,
    const SourceInput& input, Fmatrix& result, SurfaceGrid* grid)
{
    // A symmetric window keeps XY scale independent of camera translation.
    // Retain the original Z reach for off-screen casters.
    Fmatrix projection;
    const float half_width = width * .5f;
    D3DXMatrixOrthoOffCenterLH((D3DXMATRIX*)&projection, -half_width, half_width,
        -half_width, half_width, box.min.z - tweak_ortho_xform_initial_offs, box.max.z);
    result.mul(projection, light_view);
    result._41 -= (box.min.x + box.max.x) * .5f * projection._11;
    result._42 -= (box.min.y + box.max.y) * .5f * projection._22;

    const float half_map = .5f * float(input.map_size);
    const Vec3 x = {result._11*half_map, result._21*half_map, result._31*half_map};
    const Vec3 y = {result._12*half_map, result._22*half_map, result._32*half_map};
    result._41 = SnapSurfaceAxis(result._41, half_map, x, input.camera, grid ? &grid->x : nullptr);
    result._42 = SnapSurfaceAxis(result._42, half_map, y, input.camera, grid ? &grid->y : nullptr);
}

SourcePlan BuildNear(const SourceInput& input,bool stable_surface=false,SurfaceGrid* grid=nullptr){SourcePlan out;
// calculate view-frustum bounds in world space
	Fmatrix& ex_project=out.projection;Fmatrix& ex_full=out.full;Fmatrix& ex_full_inverse=out.inverse;
	{
		ex_project.build_projection	(deg2rad(input.fov/* *input.aspect*/),input.aspect,VIEWPORT_NEAR,input.near_distance); 
		ex_full.mul					(ex_project,input.view);
		D3DXMatrixInverse			((D3DXMATRIX*)&ex_full_inverse,0,(D3DXMATRIX*)&ex_full);
	}

	FPU::m64r					();
		// Lets begin from base frustum
		Fmatrix		fullxform_inv	= ex_full_inverse;
typedef		DumbConvexVolume<false>	t_volume;

		t_volume					hull;
		{
			hull.points.reserve		(9);
			for	(int p=0; p<8; p++)	{
				Fvector3				xf	= wform		(fullxform_inv,corners[p]);
				hull.points.push_back	(xf);
			}
			for (int plane=0; plane<6; plane++)	{
				hull.polys.push_back(t_volume::_poly());
				for (int pt=0; pt<4; pt++)	
					hull.polys.back().points.push_back(facetable[plane][pt]);
			}
		}
		hull.compute_caster_model	(out.planes,input.sun_direction);


		out.sector=input.sector;
// COP - 100 km away
		out.cop.mad				(input.camera, input.sun_direction, -tweak_COP_initial_offs	);

		// Create approximate ortho-xform
		// view: auto find 'up' and 'right' vectors
		Fmatrix						mdir_View, mdir_Project;
		Fvector						L_dir,L_up,L_right,L_pos;
		L_pos.set					(input.sun_position);
		L_dir.set					(input.sun_direction).normalize	();
		L_right.set					(1,0,0);					if (_abs(L_right.dotproduct(L_dir))>.99f)	L_right.set(0,0,1);
		L_up.crossproduct			(L_dir,L_right).normalize	();
		L_right.crossproduct		(L_up,L_dir).normalize		();
		mdir_View.build_camera_dir	(L_pos,L_dir,L_up);

		// projection: box
		float	_D					= input.near_distance;
		float	a0					= deg2rad(input.fov*input.aspect)/2.f;
		float	a1					= deg2rad(input.fov)/2.f;
		float	c0					= _D/_cos(a0);
		float	c1					= _D/_cos(a1);
		float	k0					= 2.f*c0*_sin(a0);
		float	k1					= 2.f*c1*_sin(a1);
		float	borderalpha			= (input.fov-10) / (90-10);
									
		float	nearborder			= 1*borderalpha + 1.136363636364f*(1-borderalpha);
		float	spherical_range		= input.near_border * nearborder * _max(_max(c0,c1), _max(k0,k1)*1.414213562373f );
        // Preserve the old size, but cover the actual camera frustum at every light orientation.
        const float half_x = _D/ex_project._11;
        const float half_y = _D/ex_project._22;
        const float diagonal2 = half_x*half_x + half_y*half_y;
        const float diameter = _sqrt(_max(_D*_D + diagonal2, 4.f*diagonal2));
        // Four texels per edge cover the shadow filter footprint and pixel-floor snapping.
        const float map_size = float(input.map_size);
        const float padding = stable_surface ? 2.f*surface_guard : 8.f;
        spherical_range = _max(spherical_range, diameter*map_size/(map_size-padding));
		Fbox	frustum_bb;			frustum_bb.invalidate	();
		hull.points.push_back		(input.camera);
		for (int it=0; it<9; it++)	{
			Fvector	xf	= wform		(mdir_View,hull.points[it]);
			frustum_bb.modify		(xf);
		}
		// build viewport xform
		float	view_dim			= float(input.map_size);
		Fmatrix	m_viewport			= {
			view_dim/2.f,	0.0f,				0.0f,		0.0f,
			0.0f,			-view_dim/2.f,		0.0f,		0.0f,
			0.0f,			0.0f,				1.0f,		0.0f,
			view_dim/2.f,	view_dim/2.f,		0.0f,		1.0f
		};
        if (stable_surface) {
            SurfaceOrtho(mdir_View, frustum_bb, spherical_range, input, out.cull, grid);
        } else {
		float	size_x				= frustum_bb.max.x - frustum_bb.min.x;
		float	size_y				= frustum_bb.max.y - frustum_bb.min.y;
		float	diff_x				= (spherical_range - size_x)/2.f;	//VERIFY(diff_x>=0);
		float	diff_y				= (spherical_range - size_y)/2.f;	//VERIFY(diff_y>=0);
		frustum_bb.min.x -= diff_x; frustum_bb.max.x += diff_x;
		frustum_bb.min.y -= diff_y; frustum_bb.max.y += diff_y;
		Fbox&	bb					= frustum_bb;
		D3DXMatrixOrthoOffCenterLH	((D3DXMATRIX*)&mdir_Project,bb.min.x,bb.max.x,  bb.min.y,bb.max.y,  bb.min.z-tweak_ortho_xform_initial_offs,bb.max.z);

		Fmatrix				m_viewport_inv;
		D3DXMatrixInverse	((D3DXMATRIX*)&m_viewport_inv,0,(D3DXMATRIX*)&m_viewport);

		// snap view-position to pixel
		out.cull.mul		(mdir_Project,mdir_View	);
		Fvector cam_proj	= wform		(out.cull,input.camera	);
		Fvector	cam_pixel	= wform		(m_viewport,cam_proj				);
		cam_pixel.x			= floorf	(cam_pixel.x);
		cam_pixel.y			= floorf	(cam_pixel.y);
		Fvector cam_snapped	= wform		(m_viewport_inv,cam_pixel);
		Fvector diff;		diff.sub	(cam_snapped,cam_proj				);
		Fmatrix adjust;		adjust.translate(diff);
		out.cull.mulA_44	(adjust);

        }
		// calculate scissor
		Fbox		scissor				;	scissor.invalidate();
		Fmatrix		scissor_xf			;
					scissor_xf.mul		(m_viewport,out.cull);
		for (int it=0; it<9; it++)	{
			Fvector	xf	= wform		(scissor_xf,hull.points[it]);
			scissor.modify			(xf);
		}
		s32		limit					= input.map_size;
		// Rect max is exclusive; include the two-texel jitter and linear filter footprint.
		const s32 clear_guard = stable_surface ? surface_guard : 3;
		out.minX			= clampr	(iFloor	(scissor.min.x) - clear_guard, 0, limit);
		out.maxX			= clampr	(iCeil	(scissor.max.x) + clear_guard, 0, limit);
		out.minY			= clampr	(iFloor	(scissor.min.y) - clear_guard, 0, limit);
		out.maxY			= clampr	(iCeil	(scissor.max.y) + clear_guard, 0, limit);

		// full-xform
		FPU::m24r			();
out.combine=out.cull;return out;}

SourcePlan BuildFar(const SourceInput& input,bool stable_surface=false,SurfaceGrid* grid=nullptr){SourcePlan out;
// calculate view-frustum bounds in world space
	Fmatrix& ex_project=out.projection;Fmatrix& ex_full=out.full;Fmatrix& ex_full_inverse=out.inverse;
	{
		float _far_	= min(OLES_SUN_LIMIT_27_01_07, input.environment_far);
		ex_project.build_projection	(deg2rad(input.fov/* *input.aspect*/),input.aspect,input.near_distance,_far_);
		ex_full.mul					(ex_project,input.view);
		D3DXMatrixInverse			((D3DXMATRIX*)&ex_full_inverse,0,(D3DXMATRIX*)&ex_full);
	}

	FPU::m64r					();
		// Lets begin from base frustum
		Fmatrix		fullxform_inv	= ex_full_inverse;
		DumbConvexVolume<false>		hull;
		{
			hull.points.reserve		(8);
			for						(int p=0; p<8; p++)	{
				Fvector3				xf	= wform		(fullxform_inv,corners[p]);
				hull.points.push_back	(xf);
			}
			for (int plane=0; plane<6; plane++)	{
				hull.polys.push_back(DumbConvexVolume<false>::_poly());
				for (int pt=0; pt<4; pt++)	
					hull.polys.back().points.push_back(facetable[plane][pt]);
			}
		}
		hull.compute_caster_model	(out.planes,input.sun_direction);

		out.sector=input.sector;
// COP - 100 km away
		out.cop.mad				(input.camera, input.sun_direction, -tweak_COP_initial_offs	);

		// Create approximate ortho-xform
		// view: auto find 'up' and 'right' vectors
		Fmatrix						mdir_View, mdir_Project;
		Fvector						L_dir,L_up,L_right,L_pos;
		L_pos.set					(input.sun_position);
		L_dir.set					(input.sun_direction).normalize	();
		L_up.set					(0,1,0);					if (_abs(L_up.dotproduct(L_dir))>.99f)	L_up.set(0,0,1);
		L_right.crossproduct		(L_up,L_dir).normalize		();
		L_up.crossproduct			(L_dir,L_right).normalize	();
		mdir_View.build_camera_dir	(L_pos,L_dir,L_up);

		// projection: box
		Fbox	frustum_bb;			frustum_bb.invalidate();
		for (int it=0; it<8; it++)	{
			Fvector	xf	= wform		(mdir_View,hull.points[it]);
			frustum_bb.modify		(xf);
		}
		Fbox&	bb					= frustum_bb;
				bb.grow				(EPS);
        if (stable_surface) {
            const float far_depth = min(OLES_SUN_LIMIT_27_01_07, input.environment_far);
            const float near_depth = input.near_distance;
            const float slope_x = 1.f / ex_project._11;
            const float slope_y = 1.f / ex_project._22;
            const float diagonal2 = slope_x*slope_x + slope_y*slope_y;
            // Sphere enclosing the near and far rectangles of this slice. Its
            // radius depends only on the lens and depth interval, never on yaw.
            const float centre = min(far_depth, .5f * (near_depth+far_depth) * (1.f+diagonal2));
            const float dz = far_depth-centre;
            const float diameter = 2.f * _sqrt(dz*dz + far_depth*far_depth*diagonal2);
            const float map = float(input.map_size);
            SurfaceOrtho(mdir_View, bb, diameter*map/(map-2.f*surface_guard), input, out.cull, grid);
        } else {
		D3DXMatrixOrthoOffCenterLH	((D3DXMATRIX*)&mdir_Project,bb.min.x,bb.max.x,  bb.min.y,bb.max.y,  bb.min.z-tweak_ortho_xform_initial_offs,bb.max.z);

		// full-xform
		out.cull.mul				(mdir_Project,mdir_View);
        }
		FPU::m24r					();
out.combine=out.cull;return out;}

D3DXVECTOR2 CasterDepth(D3DXMATRIX& lightSpaceBasis,const SourceInput& input,const xr_vector<Fbox>& s_casters){
	float		min_z = 1e32f,	max_z=-1e32f;
	D3DXMATRIX	minmax_xf;
	D3DXMatrixMultiply	(&minmax_xf,(D3DXMATRIX*)&input.view,&lightSpaceBasis);
	Fmatrix&	minmax_xform = *((Fmatrix*)&minmax_xf);
	for		(u32 c=0; c<s_casters.size(); c++)
	{
		Fvector3	pt;
		for			(int e=0; e<8; e++)	{
			s_casters[c].getpoint	(e,pt);
			pt		= wform			(minmax_xform, pt);
			min_z	= _min			( min_z, pt.z );
			max_z	= _max			( max_z, pt.z );
		}
	}
	return D3DXVECTOR2(min_z,max_z);
}

void Finalize(const SourceInput& input,SourcePlan& out,xr_vector<Fbox>& s_casters,xr_vector<Fbox>& s_receivers){
 Fmatrix& ex_project=out.projection;Fmatrix& ex_full=out.full;Fmatrix& cull_xform=out.cull;
 D3DXMATRIX m_LightViewProj;
//	Prepare to interact with D3DX code
	const D3DXMATRIX&	m_View			= *((D3DXMATRIX*)(&input.view));
	const D3DXMATRIX&	m_Projection	= *((D3DXMATRIX*)(&ex_project));
	const D3DXVECTOR3	m_lightDir		= -D3DXVECTOR3(input.sun_direction.x,input.sun_direction.y,input.sun_direction.z);

	//  these are the limits specified by the physical camera
	//  gamma is the "tilt angle" between the light and the view direction.
	float m_fCosGamma = m_lightDir.x * m_View._13	+
						m_lightDir.y * m_View._23	+
						m_lightDir.z * m_View._33	;
	float m_fTSM_Delta= input.tsm_projection;

	// Compute REAL sheared xform based on receivers/casters information
	FPU::m64r			();
	if	( _abs(m_fCosGamma) < 0.99f && input.tsm)
	{
		//  get the near and the far plane (points) in eye space.
		D3DXVECTOR3 frustumPnts[8];

		Frustum eyeFrustum	( &m_Projection );  // autocomputes all the extrema points

		for ( int i=0; i<4; i++ )
		{
			frustumPnts[i]   = eyeFrustum.pntList[(i<<1)];       // far plane
			frustumPnts[i+4] = eyeFrustum.pntList[(i<<1) | 0x1]; // near plane
		}

		//   we need to transform the eye into the light's post-projective space.
		//   however, the sun is a directional light, so we first need to find an appropriate
		//   rotate/translate matrix, before constructing an ortho projection.
		//   this matrix is a variant of "light space" from LSPSMs, with the Y and Z axes permuted

		D3DXVECTOR3			leftVector, upVector, viewVector;
		const D3DXVECTOR3	eyeVector( 0.f, 0.f, -1.f );  //  eye is always -Z in eye space

		//  code copied straight from BuildLSPSMProjectionMatrix
		D3DXVec3TransformNormal( &upVector, &m_lightDir, &m_View );  // lightDir is defined in eye space, so xform it
		D3DXVec3Cross( &leftVector, &upVector, &eyeVector );
		D3DXVec3Normalize( &leftVector, &leftVector );
		D3DXVec3Cross( &viewVector, &upVector, &leftVector );

		D3DXMATRIX lightSpaceBasis;  
		lightSpaceBasis._11 = leftVector.x; lightSpaceBasis._12 = viewVector.x; lightSpaceBasis._13 = -upVector.x; lightSpaceBasis._14 = 0.f;
		lightSpaceBasis._21 = leftVector.y; lightSpaceBasis._22 = viewVector.y; lightSpaceBasis._23 = -upVector.y; lightSpaceBasis._24 = 0.f;
		lightSpaceBasis._31 = leftVector.z; lightSpaceBasis._32 = viewVector.z; lightSpaceBasis._33 = -upVector.z; lightSpaceBasis._34 = 0.f;
		lightSpaceBasis._41 = 0.f;          lightSpaceBasis._42 = 0.f;          lightSpaceBasis._43 = 0.f;        lightSpaceBasis._44 = 1.f;

		//  rotate the view frustum into light space
		D3DXVec3TransformCoordArray( frustumPnts, sizeof(D3DXVECTOR3), frustumPnts, sizeof(D3DXVECTOR3), &lightSpaceBasis, sizeof(frustumPnts)/sizeof(D3DXVECTOR3) );

		//  build an off-center ortho projection that translates and scales the eye frustum's 3D AABB to the unit cube
		BoundingBox frustumBox	( frustumPnts, sizeof(frustumPnts) / sizeof(D3DXVECTOR3) );

		//  also - transform the shadow caster bounding boxes into light projective space.  we want to translate along the Z axis so that
		//  all shadow casters are in front of the near plane.
		D3DXVECTOR2	depthbounds = CasterDepth(lightSpaceBasis,input,s_casters);

		float min_z = min( depthbounds.x, frustumBox.minPt.z );
		float max_z = max( depthbounds.y, frustumBox.maxPt.z );

		if ( min_z <= 1.f )	//?
		{
			D3DXMATRIX lightSpaceTranslate;
			D3DXMatrixTranslation( &lightSpaceTranslate, 0.f, 0.f, -min_z + 1.f );
			max_z = -min_z + max_z + 1.f;
			min_z = 1.f;
			D3DXMatrixMultiply ( &lightSpaceBasis, &lightSpaceBasis, &lightSpaceTranslate );
			D3DXVec3TransformCoordArray( frustumPnts, sizeof(D3DXVECTOR3), frustumPnts, sizeof(D3DXVECTOR3), &lightSpaceTranslate, sizeof(frustumPnts)/sizeof(D3DXVECTOR3) );
			frustumBox = BoundingBox( frustumPnts, sizeof(frustumPnts)/sizeof(D3DXVECTOR3) );
		}

		D3DXMATRIX lightSpaceOrtho;
		D3DXMatrixOrthoOffCenterLH( &lightSpaceOrtho, frustumBox.minPt.x, frustumBox.maxPt.x, frustumBox.minPt.y, frustumBox.maxPt.y, min_z, max_z );

		//  transform the view frustum by the new matrix
		D3DXVec3TransformCoordArray( frustumPnts, sizeof(D3DXVECTOR3), frustumPnts, sizeof(D3DXVECTOR3), &lightSpaceOrtho, sizeof(frustumPnts)/sizeof(D3DXVECTOR3) );

		D3DXVECTOR2 centerPts	[2];
		//  near plane
		centerPts[0].x = 0.25f * (frustumPnts[4].x + frustumPnts[5].x + frustumPnts[6].x + frustumPnts[7].x);
		centerPts[0].y = 0.25f * (frustumPnts[4].y + frustumPnts[5].y + frustumPnts[6].y + frustumPnts[7].y);
		//  far plane
		centerPts[1].x = 0.25f * (frustumPnts[0].x + frustumPnts[1].x + frustumPnts[2].x + frustumPnts[3].x);
		centerPts[1].y = 0.25f * (frustumPnts[0].y + frustumPnts[1].y + frustumPnts[2].y + frustumPnts[3].y);

		D3DXVECTOR2 centerOrig = (centerPts[0] + centerPts[1])*0.5f;

		D3DXMATRIX trapezoid_space;

		D3DXMATRIX xlate_center(           1.f,           0.f, 0.f, 0.f,
			0.f,           1.f, 0.f, 0.f,
			0.f,           0.f, 1.f, 0.f,
			-centerOrig.x, -centerOrig.y, 0.f, 1.f );

		D3DXVECTOR2	center_dirl	= D3DXVECTOR2(centerPts[1] - centerOrig);
		float half_center_len = D3DXVec2Length( &center_dirl);
		float x_len = centerPts[1].x - centerOrig.x;
		float y_len = centerPts[1].y - centerOrig.y;

		float cos_theta = x_len / half_center_len;
		float sin_theta = y_len / half_center_len;

		D3DXMATRIX rot_center( cos_theta, -sin_theta, 0.f, 0.f,
			sin_theta,  cos_theta, 0.f, 0.f,
			0.f,        0.f, 1.f, 0.f,
			0.f,        0.f, 0.f, 1.f );

		//  this matrix transforms the center line to y=0.
		//  since Top and Base are orthogonal to Center, we can skip computing the convex hull, and instead
		//  just find the view frustum X-axis extrema.  The most negative is Top, the most positive is Base
		//  Point Q (trapezoid projection point) will be a point on the y=0 line.
		D3DXMatrixMultiply( &trapezoid_space, &xlate_center, &rot_center );
		D3DXVec3TransformCoordArray( frustumPnts, sizeof(D3DXVECTOR3), frustumPnts, sizeof(D3DXVECTOR3), &trapezoid_space, sizeof(frustumPnts)/sizeof(D3DXVECTOR3) );

		BoundingBox frustumAABB2D( frustumPnts, sizeof(frustumPnts)/sizeof(D3DXVECTOR3) );

		float x_scale = max( _abs(frustumAABB2D.maxPt.x), _abs(frustumAABB2D.minPt.x) );
		float y_scale = max( _abs(frustumAABB2D.maxPt.y), _abs(frustumAABB2D.minPt.y) );
		x_scale = 1.f/x_scale;
		y_scale = 1.f/y_scale;

		//  maximize the area occupied by the bounding box
		D3DXMATRIX scale_center( x_scale, 0.f,		0.f, 0.f,
			0.f, y_scale,	0.f, 0.f,
			0.f,     0.f,	1.f, 0.f,
			0.f,     0.f,	0.f, 1.f );

		D3DXMatrixMultiply( &trapezoid_space, &trapezoid_space, &scale_center );

		//  scale the frustum AABB up by these amounts (keep all values in the same space)
		frustumAABB2D.minPt.x *= x_scale;
		frustumAABB2D.maxPt.x *= x_scale;
		frustumAABB2D.minPt.y *= y_scale;
		frustumAABB2D.maxPt.y *= y_scale;

		//  compute eta.
		float lambda		= frustumAABB2D.maxPt.x - frustumAABB2D.minPt.x;
		float delta_proj	= m_fTSM_Delta * lambda;	//focusPt.x - frustumAABB2D.minPt.x;
		const float xi		= -0.6f;					// - 0.6f;  // 80% line
		float		eta		= (lambda*delta_proj*(1.f+xi)) / (lambda*(1.f-xi)-2.f*delta_proj);

		//  compute the projection point a distance eta from the top line.  this point is on the center line, y=0
		D3DXVECTOR2 projectionPtQ( frustumAABB2D.maxPt.x + eta, 0.f );

		//  find the maximum slope from the projection point to any point in the frustum.  this will be the
		//  projection field-of-view
		float max_slope = -1e32f;
		float min_slope =  1e32f;

		for ( int i=0; i < sizeof(frustumPnts)/sizeof(D3DXVECTOR3); i++ )
		{
			D3DXVECTOR2 tmp( frustumPnts[i].x*x_scale, frustumPnts[i].y*y_scale );
			float x_dist = tmp.x - projectionPtQ.x;
			if ( !(ALMOST_ZERO(tmp.y) || ALMOST_ZERO(x_dist)))
			{
				max_slope = max(max_slope, tmp.y/x_dist);
				min_slope = min(min_slope, tmp.y/x_dist);
			}
		}

		float xn = eta;
		float xf = lambda + eta;

		D3DXMATRIX ptQ_xlate(-1.f, 0.f, 0.f, 0.f,
			0.f, 1.f, 0.f, 0.f,
			0.f, 0.f, 1.f, 0.f,
			projectionPtQ.x, 0.f, 0.f, 1.f );
		D3DXMatrixMultiply( &trapezoid_space, &trapezoid_space, &ptQ_xlate );

		//  this shear balances the "trapezoid" around the y=0 axis (no change to the projection pt position)
		//  since we are redistributing the trapezoid, this affects the projection field of view (shear_amt)
		float shear_amt = (max_slope + _abs(min_slope))*0.5f - max_slope;
		max_slope = max_slope + shear_amt;

		D3DXMATRIX trapezoid_shear( 1.f, shear_amt, 0.f, 0.f,
			0.f,       1.f, 0.f, 0.f,
			0.f,       0.f, 1.f, 0.f,
			0.f,       0.f, 0.f, 1.f );

		D3DXMatrixMultiply( &trapezoid_space, &trapezoid_space, &trapezoid_shear );


		float z_aspect = (frustumBox.maxPt.z-frustumBox.minPt.z) / (frustumAABB2D.maxPt.y-frustumAABB2D.minPt.y);

		//  perform a 2DH projection to 'unsqueeze' the top line.
		D3DXMATRIX trapezoid_projection(  xf/(xf-xn),          0.f, 0.f, 1.f,
			0.f, 1.f/max_slope, 0.f, 0.f,
			0.f,           0.f, 1.f/(z_aspect*max_slope), 0.f,
			-xn*xf/(xf-xn),           0.f, 0.f, 0.f );

		D3DXMatrixMultiply( &trapezoid_space, &trapezoid_space, &trapezoid_projection );

		//  the x axis is compressed to [0..1] as a result of the projection, so expand it to [-1,1]
		D3DXMATRIX biasedScaleX(	2.f, 0.f, 0.f, 0.f,
			0.f, 1.f, 0.f, 0.f,
			0.f, 0.f, 1.f, 0.f,
			-1.f, 0.f, 0.f, 1.f );
		D3DXMatrixMultiply	( &trapezoid_space, &trapezoid_space, &biasedScaleX		);

		D3DXMatrixMultiply	( &m_LightViewProj, &m_View,		  &lightSpaceBasis	);
		D3DXMatrixMultiply	( &m_LightViewProj, &m_LightViewProj, &lightSpaceOrtho	);
		D3DXMatrixMultiply	( &m_LightViewProj, &m_LightViewProj, &trapezoid_space	);
	} else {
		m_LightViewProj				= *((D3DXMATRIX*)(&cull_xform));
	}
	FPU::m24r				();

	// perform "refit" or "focusing" on relevant
	if	(input.focus)
	{
		FPU::m64r				();

		// create clipper
		DumbClipper	view_clipper;
		Fmatrix&	xform		= *((Fmatrix*)&m_LightViewProj);
		view_clipper.frustum.CreateFromMatrix(ex_full,FRUSTUM_P_ALL);
		for		(int p=0; p<view_clipper.frustum.p_count; p++)
		{
			Fplane&		P	= view_clipper.frustum.planes	[p];
			view_clipper.planes.push_back(D3DXPLANE(P.n.x,P.n.y,P.n.z,P.d));
		}

		// 
		Fbox3		b_casters, b_receivers;
		Fvector3	pt			;

		// casters
		b_casters.invalidate	();
		for		(u32 c=0; c<s_casters.size(); c++)		{
			for		(int e=0; e<8; e++)
			{
				s_casters[c].getpoint	(e,pt);
				pt				= wform	(xform,pt);
				b_casters.modify		(pt);
			}
		}

		// receivers
		b_receivers.invalidate	();
		b_receivers		= view_clipper.clipped_AABB	(s_receivers,xform);
		Fmatrix	x_project, x_full, x_full_inverse;
		{
			x_project.build_projection	(deg2rad(input.fov/* *input.aspect*/),input.aspect,input.near_distance,input.near_distance+tweak_guaranteed_range);
			x_full.mul					(x_project,input.view);
			D3DXMatrixInverse			((D3DXMATRIX*)&x_full_inverse,0,(D3DXMATRIX*)&x_full);
		}
		for		(int e=0; e<8; e++)
		{
			pt				= wform	(x_full_inverse,corners[e]);	// world space
			pt				= wform	(xform,pt);						// trapezoid space
			b_receivers.modify		(pt);
		}

		// some tweaking
		b_casters.grow				(EPS);
		b_receivers.grow			(EPS);

		// because caster points are from coarse representation only allow to "shrink" box, not grow
		// that is the same as if we first clip casters by frustum
		if (b_receivers.min.x<-1)	b_receivers.min.x	=-1;
		if (b_receivers.min.y<-1)	b_receivers.min.y	=-1;
		if (b_casters.min.z<0)		b_casters.min.z		=0;
		if (b_receivers.max.x>+1)	b_receivers.max.x	=+1;
		if (b_receivers.max.y>+1)	b_receivers.max.y	=+1;
		if (b_casters.max.z>+1)		b_casters.max.z		=+1;

		// refit?
		/*
		const float EPS				= 0.001f;
		D3DXMATRIX					refit;
		D3DXMatrixOrthoOffCenterLH	( &refit, b_receivers.min.x, b_receivers.max.x, b_receivers.min.y, b_receivers.max.y, b_casters.min.z-EPS, b_casters.max.z+EPS );
		D3DXMatrixMultiply			( &m_LightViewProj, &m_LightViewProj, &refit);
		*/

		float boxWidth  = b_receivers.max.x - b_receivers.min.x;
		float boxHeight = b_receivers.max.y - b_receivers.min.y;
		//  the divide by two's cancel out in the translation, but included for clarity
		float boxX		= (b_receivers.max.x+b_receivers.min.x) / 2.f;
		float boxY		= (b_receivers.max.y+b_receivers.min.y) / 2.f;
		D3DXMATRIX trapezoidUnitCube	( 2.f/boxWidth,			0.f,					0.f, 0.f,
													0.f,		2.f/boxHeight,			0.f, 0.f,
													0.f,		0.f,					1.f, 0.f,
										-2.f*boxX/boxWidth,		-2.f*boxY/boxHeight,	0.f, 1.f );
		D3DXMatrixMultiply			( &m_LightViewProj, &m_LightViewProj, &trapezoidUnitCube);
		//D3DXMatrixMultiply( &trapezoid_space, &trapezoid_space, &trapezoidUnitCube );
		FPU::m24r					();
	}

	memcpy(&out.combine,&m_LightViewProj,64);
}
SourceInput Read(const Input& v){SourceInput s;
 memcpy(&s.view,&v.view,64);memcpy(&s.camera,&v.camera,12);
 memcpy(&s.sun_position,&v.sun_position,12);memcpy(&s.sun_direction,&v.sun_direction,12);
 s.fov=v.fov;s.aspect=v.aspect;s.environment_far=v.environment_far;s.near_distance=v.near_distance;
 s.near_border=v.near_border;s.tsm_projection=v.tsm_projection;s.map_size=v.map_size;s.tsm=v.tsm;s.focus=v.focus;s.sector=v.sector;
 return s;
}
void Store(const SourcePlan& s,Plan& out){
 memcpy(&out.projection,&s.projection,64);memcpy(&out.full,&s.full,64);memcpy(&out.inverse,&s.inverse,64);
 memcpy(&out.cull,&s.cull,64);memcpy(&out.combine,&s.combine,64);memcpy(&out.cull_cop,&s.cop,12);
 out.planes.resize(s.planes.size());for(size_t i=0;i<s.planes.size();++i)memcpy(&out.planes[i],&s.planes[i],16);
 out.min_x=s.minX;out.min_y=s.minY;out.max_x=s.maxX;out.max_y=s.maxY;out.sector=s.sector;
}
} // detail

double SurfaceGrid::Axis::AdvancePhase(const Vec3& nextBasis, const Vec3& anchor)
{
    // Keep the grid aligned near the visible scene as the sun turns. Camera
    // translation alone contributes zero while the light basis is unchanged.
    if (valid) {
        phase += (double(basis.x) - nextBasis.x) * anchor.x
               + (double(basis.y) - nextBasis.y) * anchor.y
               + (double(basis.z) - nextBasis.z) * anchor.z;
        phase -= std::floor(phase + .5);
    }
    basis = nextBasis;
    valid = true;
    return phase;
}

void BuildPreliminary(const Input& input,Cascade cascade,Plan& out){
 const detail::SourceInput src=detail::Read(input);
 detail::SourcePlan plan=cascade==Cascade::Near?detail::BuildNear(src):detail::BuildFar(src);
 detail::Store(plan,out);
}
SurfaceSplit SurfaceBlendRange(float near_distance,float environment_far)
{
    const float far_limit = _min(environment_far,detail::OLES_SUN_LIMIT_27_01_07);
    const float half_width = clampr(_min(near_distance-VIEWPORT_NEAR,far_limit-near_distance),0.f,1.5f);
    return {near_distance-half_width,near_distance+half_width};
}

SurfaceSplit SurfaceMiddleBlendRange(float near_distance,float environment_far)
{
    constexpr float middle_distance = 75.f;
    const SurfaceSplit first = SurfaceBlendRange(near_distance,environment_far);
    const SurfaceSplit middle = SurfaceBlendRange(middle_distance,environment_far);
    if (first.end >= middle.begin || middle.end <= middle.begin ||
        middle.end >= _min(environment_far,detail::OLES_SUN_LIMIT_27_01_07))
        return {};
    return middle;
}

void BuildSurface(const Input& input,Cascade cascade,SurfaceSplit split,Plan& out,SurfaceSplit middle,SurfaceGrid* grid)
{
    detail::SourceInput src = detail::Read(input);
    float far_limit = _max(VIEWPORT_NEAR + .1f,
        _min(src.environment_far,detail::OLES_SUN_LIMIT_27_01_07));
    if (middle.end > middle.begin) {
        if (cascade == Cascade::Middle)
            far_limit = _min(far_limit,middle.end);
        else if (cascade == Cascade::Far)
            split = middle;
    }
    src.environment_far = far_limit;
    if (cascade == Cascade::Near) {
        src.near_distance = _min(split.end,far_limit);
        detail::Store(detail::BuildNear(src,true,grid),out);
    } else {
        // Weather may clip the entire Far interval. Its empty screen coverage
        // still follows the ordinary clear/submit path, which needs a valid frustum.
        src.near_distance = far_limit-split.begin < .1f ? VIEWPORT_NEAR : split.begin;
        detail::Store(detail::BuildFar(src,true,grid),out);
    }

    // The filter can sample a caster just outside the visible receiver hull.
    // The atlas and Near clear already reserve this border; keep those casters
    // in the submission frustum without changing the map's texel density.
    const float* m = out.cull.m;
    const float clipPerMetre = _sqrt(m[0]*m[0] + m[4]*m[4] + m[8]*m[8]);
    const float casterGuard = (2.f*detail::surface_guard) / (input.map_size*clipPerMetre);
    for (Plane& plane : out.planes)
        plane.distance -= casterGuard;
}
void FinalizeFar(const Input& input,const native_scene::Span<Box>& casters,const native_scene::Span<Box>& receivers,Plan& out){
 detail::SourcePlan plan;memcpy(&plan.projection,&out.projection,64);memcpy(&plan.full,&out.full,64);memcpy(&plan.cull,&out.cull,64);
 xr_vector<Fbox> source_casters(casters.size),source_receivers(receivers.size);
 for(size_t i=0;i<casters.size;++i)memcpy(&source_casters[i],casters.data+i,24);
 for(size_t i=0;i<receivers.size;++i)memcpy(&source_receivers[i],receivers.data+i,24);
 detail::Finalize(detail::Read(input),plan,source_casters,source_receivers);
 memcpy(&out.combine,&plan.combine,64);
}
std::uint32_t LargestSector(native_scene::Span<Box> sectors){
 std::uint32_t selected=UINT32_MAX;float largest_volume=0;
 for(std::size_t i=0;i<sectors.size;++i){const Box& b=sectors.data[i];
  const float volume=(b.maximum.x-b.minimum.x)*(b.maximum.y-b.minimum.y)*(b.maximum.z-b.minimum.z);
  if(volume>largest_volume){largest_volume=volume;selected=static_cast<std::uint32_t>(i);}}
 return selected;
}
} // native_sun
