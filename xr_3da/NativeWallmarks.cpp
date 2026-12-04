#include "stdafx.h"
#include "NativeWallmarks.h"
#include "SkeletonCustom.h"

// WallmarksEngine.cpp: implementation of the NativeWallmarks class.
//
//////////////////////////////////////////////////////////////////////





namespace NativeWallmarksData {
	struct Slot
	{
		typedef NativeWallmarks::StaticWMVec	StaticWMVec;
		NativeWallmarkMaterialRef		shader;
		StaticWMVec		static_items;
		xr_vector< intrusive_ptr<CSkeletonWallmark> > skeleton_items;
						Slot		(NativeWallmarkMaterialRef sh)	{shader=sh;static_items.reserve(256);skeleton_items.reserve(256);}
	};
}

// #include "xr_effsun.h"

const float W_DIST_FADE		= 15.f;
const float	W_DIST_FADE_SQR	= W_DIST_FADE*W_DIST_FADE;
const float I_DIST_FADE_SQR	= 1.f/W_DIST_FADE_SQR;
const int	MAX_TRIS		= 1024;

IC bool operator == (const NativeWallmarks::wm_slot* slot, const NativeWallmarkMaterialRef& shader){return slot->shader==shader;}
NativeWallmarks::wm_slot* NativeWallmarks::FindSlot	(NativeWallmarkMaterialRef shader)
{
	WMSlotVecIt it				= std::find(marks.begin(),marks.end(),shader);
	return						(it!=marks.end())?*it:0;
}
NativeWallmarks::wm_slot* NativeWallmarks::AppendSlot	(NativeWallmarkMaterialRef shader)
{
	marks.push_back				(xr_new<wm_slot>(shader));
	return marks.back			();
}

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

NativeWallmarks::NativeWallmarks(INativeWallmarkHost& host,INativeWallmarkRender& render)
    :host_(host),render_(render)
{
	static_pool.reserve		(256);
	marks.reserve			(256);
	render_.Create();
}

NativeWallmarks::~NativeWallmarks	()
{
	clear			();
	render_.Destroy();
}

void NativeWallmarks::clear()
{
	{
		for (WMSlotVecIt p_it=marks.begin(); p_it!=marks.end(); p_it++){
			for (StaticWMVecIt m_it=(*p_it)->static_items.begin(); m_it!=(*p_it)->static_items.end(); m_it++)
				static_wm_destroy	(*m_it);
			xr_delete		(*p_it);
		}
		marks.clear	();
	}
	{
		for (u32 it=0; it<static_pool.size(); it++)
			xr_delete		(static_pool[it]);
		static_pool.clear	();
	}
}

// allocate
NativeWallmarks::static_wallmark*	NativeWallmarks::static_wm_allocate		()
{
	static_wallmark*	W = 0;
	if (static_pool.empty())  W = xr_new<static_wallmark> ();
	else					{ W = static_pool.back(); static_pool.pop_back(); }

	W->ttl				= host_.TTL();
	W->verts.clear		();
	return W;
}
// destroy
void		NativeWallmarks::static_wm_destroy		(NativeWallmarks::static_wallmark*	W	)
{
	static_pool.push_back	(W);
}
// render
void		NativeWallmarks::static_wm_render		(NativeWallmarks::static_wallmark*	W, FVF::LIT* &V)
{
	float		a		= 1-(W->ttl/host_.TTL());
	int			aC		= iFloor	( a * 255.f);	clamp	(aC,0,255);
	u32			C		= color_rgba(128,128,128,aC);
	FVF::LIT*	S		= &*W->verts.begin	();
	FVF::LIT*	E		= &*W->verts.end	();
	for (; S!=E; S++, V++){
		V->p.set		(S->p);
		V->color		= C;
		V->t.set		(S->t);
	}
}
//--------------------------------------------------------------------------------
void NativeWallmarks::RecurseTri(u32 t, Fmatrix &mView, NativeWallmarks::static_wallmark	&W)
{
	CDB::TRI*	T			= sml_collector.getT()+t;
	if (T->dummy)			return;
	T->dummy				= 0xffffffff;
	
	// Some vars
	u32*		v_ids		= T->verts;
	Fvector*	v_data		= sml_collector.getV();
	sml_poly_src.clear		();
	sml_poly_src.push_back	(v_data[v_ids[0]]);
	sml_poly_src.push_back	(v_data[v_ids[1]]);
	sml_poly_src.push_back	(v_data[v_ids[2]]);
	sml_poly_dest.clear		();
	
	sPoly* P = sml_clipper.ClipPoly	(sml_poly_src, sml_poly_dest);
	
	//. todo
	// uv_gen = mView * []
	// UV = pos*uv_gen

	if (P) {
		// Create vertices and triangulate poly (tri-fan style triangulation)
		FVF::LIT			V0,V1,V2;
		Fvector				UV;

		mView.transform_tiny(UV, (*P)[0]);
		V0.set				((*P)[0],0,(1+UV.x)*.5f,(1-UV.y)*.5f);
		mView.transform_tiny(UV, (*P)[1]);
		V1.set				((*P)[1],0,(1+UV.x)*.5f,(1-UV.y)*.5f);

		for (u32 i=2; i<P->size(); i++)
		{
			mView.transform_tiny(UV, (*P)[i]);
			V2.set				((*P)[i],0,(1+UV.x)*.5f,(1-UV.y)*.5f);
			W.verts.push_back	(V0);
			W.verts.push_back	(V1);
			W.verts.push_back	(V2);
			V1					= V2;
		}
		
		// recurse
		for (i=0; i<3; i++)
		{
			u32 adj					= sml_adjacency[3*t+i];
			if (0xffffffff==adj)	continue;
			CDB::TRI*	SML			= sml_collector.getT() + adj;
			v_ids					= SML->verts;

			Fvector test_normal;
			test_normal.mknormal	(v_data[v_ids[0]],v_data[v_ids[1]],v_data[v_ids[2]]);
			float cosa				= test_normal.dotproduct(sml_normal);
			if (cosa<0.034899f)		continue;	// cos(88)
			RecurseTri				(adj,mView,W);
		}
	}
}

void NativeWallmarks::BuildMatrix	(Fmatrix &mView, float invsz, const Fvector& from)
{
	// build projection
	Fmatrix				mScale;
    Fvector				at,up,right,y;
	at.sub				(from,sml_normal);
	y.set				(0,1,0);
	if (_abs(sml_normal.y)>.99f) y.set(1,0,0);
	right.crossproduct	(y,sml_normal);
	up.crossproduct		(sml_normal,right);
	mView.build_camera	(from,at,up);
	mScale.scale		(invsz,invsz,invsz);
	mView.mulA_43		(mScale);
}

void NativeWallmarks::AddWallmark_internal	(CDB::TRI* pTri, const Fvector* pVerts, const Fvector &contact_point, NativeWallmarkMaterialRef hShader, float sz)
{
	// query for polygons in bounding box
	// calculate adjacency
	{
		Fbox				bb_query;
		Fvector				bbc,bbd;
		bb_query.set		(contact_point,contact_point);
		bb_query.grow		(sz*2.5f);
		bb_query.get_CD		(bbc,bbd);
		xrc.box_options		(CDB::OPT_FULL_TEST);
		xrc.box_query		(host_.CollisionModel(),bbc,bbd);
		u32	triCount		= xrc.r_count	();
		if (0==triCount)	return;
		CDB::TRI* tris		= host_.CollisionTris();
		sml_collector.clear	();
		sml_collector.add_face_packed_D	(pVerts[pTri->verts[0]],pVerts[pTri->verts[1]],pVerts[pTri->verts[2]],0);
		for (u32 t=0; t<triCount; t++)	{
			CDB::TRI*	T	= tris+xrc.r_begin()[t].id;
			if (T==pTri)	continue;
			sml_collector.add_face_packed_D		(pVerts[T->verts[0]],pVerts[T->verts[1]],pVerts[T->verts[2]],0);
		}
		sml_collector.calc_adjacency	(sml_adjacency);
	}

	// calc face normal
	Fvector	N;
	N.mknormal			(pVerts[pTri->verts[0]],pVerts[pTri->verts[1]],pVerts[pTri->verts[2]]);
	sml_normal.set		(N);

	// build 3D ortho-frustum
	Fmatrix				mView,mRot;
	BuildMatrix			(mView,1/sz,contact_point);
	mRot.rotateZ		(host_.Random(deg2rad(-20.f),deg2rad(20.f)));
	mView.mulA_43		(mRot);
	sml_clipper.CreateFromMatrix	(mView,FRUSTUM_P_LRTB);

	// create wallmark
	static_wallmark* W	= static_wm_allocate();
	RecurseTri			(0,mView,*W);

	// calc sphere
	if (W->verts.size()<3) { static_wm_destroy(W); return; }
	else {
		Fbox bb;	bb.invalidate();

		FVF::LIT* I=&*W->verts.begin	();
		FVF::LIT* E=&*W->verts.end		();
		for (; I!=E; I++)	bb.modify	(I->p);
		bb.getsphere					(W->bounds.P,W->bounds.R);
	}

	if (W->bounds.R < 1.f)	
	{
		// search if similar wallmark exists
		wm_slot* slot			= FindSlot	(hShader);
		if (slot){
			StaticWMVecIt it	=	slot->static_items.begin	();
			StaticWMVecIt end	=	slot->static_items.end	();
			for (; it!=end; it++)	{
				static_wallmark* wm		=	*it;
				if (wm->bounds.P.similar(W->bounds.P,0.02f)){ // replace
					static_wm_destroy	(wm);
					*it					=	W;
					return;
				}
			}
		} else {
			slot		= AppendSlot(hShader);
		}

		// no similar - register _new_
		slot->static_items.push_back(W);
	}
}

void NativeWallmarks::AddStaticWallmark	(CDB::TRI* pTri, const Fvector* pVerts, const Fvector &contact_point, NativeWallmarkMaterialRef hShader, float sz)
{
	// optimization cheat: don't allow wallmarks more than 50 m from viewer/actor
	if (contact_point.distance_to_sqr(host_.CameraPosition()) > _sqr(100.f))	return;

	// Physics may add wallmarks in parallel with rendering
	lock.Enter				();
	AddWallmark_internal	(pTri,pVerts,contact_point,hShader,sz);
	lock.Leave				();
}

void NativeWallmarks::AddSkeletonWallmark	(const Fmatrix* xf, CKinematics* obj, NativeWallmarkMaterialRef& sh, const Fvector& start, const Fvector& dir, float size)
{	
	if( !host_.Enabled() || !host_.NormalPhase())				return;
	// optimization cheat: don't allow wallmarks more than 50 m from viewer/actor
	if (xf->c.distance_to_sqr(host_.CameraPosition()) > _sqr(50.f))				return;

	VERIFY					(obj&&xf&&(size>EPS_L));
	lock.Enter				();
	host_.AddSkeleton(*obj,xf,start,dir,sh,size);
	lock.Leave				();
}

void NativeWallmarks::AddSkeletonWallmark(intrusive_ptr<CSkeletonWallmark> wm)
{
	if(!host_.Enabled() || !host_.NormalPhase()) return;

	if (!host_.HUD())
	{
		lock.Enter			();
		// search if similar wallmark exists
		wm_slot* slot		= FindSlot	(host_.SkeletonMaterial(*wm));
		if (0==slot) slot	= AppendSlot(host_.SkeletonMaterial(*wm));
		// no similar - register _new_
		slot->skeleton_items.push_back(wm);
#ifdef	DEBUG
		wm->used_in_render	= host_.Frame();
#endif
		lock.Leave			();
	}
}


void NativeWallmarks::BeginStream(u32& w_offset,FVF::LIT*& w_verts,FVF::LIT*& w_start)
{
    w_offset=0;
    w_verts=render_.Lock(MAX_TRIS*3,w_offset);
    w_start=w_verts;
}
void NativeWallmarks::FlushStream(NativeWallmarkMaterialRef shader,u32& w_offset,
    FVF::LIT*& w_verts,FVF::LIT*& w_start,BOOL bSuppressCull)
{
    u32 w_count=u32(w_verts-w_start);
    render_.Unlock(w_count);
    if(w_count){
        render_.Draw(shader,w_offset,w_count/3,bSuppressCull!=FALSE);
        host_.TriangleCount()+=w_count/3;
    }
}

void NativeWallmarks::Render()
{
//	if (marks.empty())			return;
	// Projection and xform
	float	_43					= host_.Projection()._43;
	host_.Projection()._43			-= host_.ProjectionShift(); 
	render_.World		(Fidentity);
	render_.Projection	(host_.Projection());

	Fmatrix	mSavedView			= host_.View();
	Fvector	mViewPos			;
			mViewPos.mad		(host_.CameraPosition(), host_.CameraDirection(),host_.ViewShift());
	host_.View().build_camera_dir	(mViewPos,host_.CameraDirection(),host_.CameraTop());
	render_.View		(host_.View());

	host_.BeginStats	();
	host_.StaticCount()	= 0;
	host_.DynamicCount()	= 0;
	host_.TriangleCount()	= 0;

	float	ssaCLIP				= host_.DiscardSSA()/4;

	lock.Enter		();			// Physics may add wallmarks in parallel with rendering

	for (WMSlotVecIt slot_it=marks.begin(); slot_it!=marks.end(); slot_it++){
		u32			w_offset;
		FVF::LIT	*w_verts, *w_start;
		BeginStream(w_offset,w_verts,w_start);
		wm_slot* slot			= *slot_it;	
		// static wallmarks
		for (StaticWMVecIt w_it=slot->static_items.begin(); w_it!=slot->static_items.end(); ){
			static_wallmark* W	= *w_it;
			if (host_.SphereVisible(W->bounds.P,W->bounds.R)){
				host_.StaticCount()++;
				float dst	= host_.CameraPosition().distance_to_sqr(W->bounds.P);
				float ssa	= W->bounds.R * W->bounds.R / dst;
				if (ssa>=ssaCLIP)	{
					u32 w_count		= u32(w_verts-w_start);
					if ((w_count+W->verts.size())>=(MAX_TRIS*3)){
						FlushStream(slot->shader,w_offset,w_verts,w_start,FALSE);
						BeginStream(w_offset,w_verts,w_start);
					}
					static_wm_render	(W,w_verts);
				}
				W->ttl	-= 0.1f*host_.TimeDelta();	// visible wallmarks fade much slower
			} else {
				W->ttl	-= host_.TimeDelta();
			}
			if (W->ttl<=EPS){	
				static_wm_destroy	(W);
				*w_it				= slot->static_items.back();
				slot->static_items.pop_back();
			}else{
				w_it++;
			}
		}
		// Flush stream
		FlushStream(slot->shader,w_offset,w_verts,w_start,FALSE);	//. remove line if !(suppress cull needed)
		BeginStream(w_offset,w_verts,w_start);

		// dynamic wallmarks
		for (xr_vector<intrusive_ptr<CSkeletonWallmark> >::iterator w_it=slot->skeleton_items.begin(); w_it!=slot->skeleton_items.end(); w_it++){
			intrusive_ptr<CSkeletonWallmark> W	= *w_it;
			if (!W){
				continue	;
			}

#ifdef DEBUG
			if(W->used_in_render != host_.Frame())			
			{
				Log("W->used_in_render",W->used_in_render);
				Log("host_.Frame()",host_.Frame());
				VERIFY(W->used_in_render == host_.Frame());
			}
#endif

			float dst	= host_.CameraPosition().distance_to_sqr(W->m_Bounds.P);
			float ssa	= W->m_Bounds.R * W->m_Bounds.R / dst;
			if (ssa>=ssaCLIP){
				host_.DynamicCount()++;
				u32 w_count		= u32(w_verts-w_start);
				if ((w_count+W->VCount())>=(MAX_TRIS*3)){
					FlushStream(slot->shader,w_offset,w_verts,w_start,TRUE);
					BeginStream(w_offset,w_verts,w_start);
				}

				FVF::LIT	*w_save = w_verts;
				try {
					W->Parent()->RenderWallmark	(W,w_verts);
				} catch (...)
				{
					Msg		("! Failed to render dynamic wallmark");
					w_verts = w_save;
				}
			}
			#ifdef	DEBUG
			 W->used_in_render	= u32(-1);
			#endif
		}
		slot->skeleton_items.clear();
		// Flush stream
		FlushStream(slot->shader,w_offset,w_verts,w_start,TRUE);
	}

	lock.Leave();				// Physics may add wallmarks in parallel with rendering

	// Level-wmarks
	host_.RenderLevelWallmarks	();
	host_.EndStats		();

	// Projection
	host_.View()				= mSavedView;
	host_.Projection()._43			= _43;
	render_.View		(host_.View());
	render_.Projection	(host_.Projection());
}
