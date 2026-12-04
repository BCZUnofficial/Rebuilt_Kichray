// Literal source CPU algorithms: checks/prepare_lights.py.
#include "stdafx.h"
#include "NativeSceneLights.h"
#include "IGame_Level.h"
#include "IGame_Persistent.h"
#include "Environment.h"
#include "xrLevel.h"
namespace
{
// Source Flight file layout, independent of D3D LIGHT declarations.
struct NativeSceneFileLight
{
    u32 type;Fcolor diffuse,specular,ambient;Fvector position,direction;
    float range,falloff,attenuation0,attenuation1,attenuation2,theta,phi;
};
static_assert(sizeof(NativeSceneFileLight)==104,"source Flight file size");
}
NativeSceneLight::NativeSceneLight(NativeSceneLightOwner& owner) : ISpatial(g_SpatialSpace),owner_(owner) {
    InvalidateShadow();shadow_state.frame_sleep=0;
	spatial.type	= STYPE_LIGHTSOURCE;
	flags.type		= POINT;
	is_static	= false;
	flags.bActive	= false;
	flags.bShadow	= false;
	position.set	(0,-1000,0);
	direction.set	(0,-1,0);
	right.set		(0,0,0);
	range			= 8.f;
	cone			= deg2rad(60.f);
	color.set		(1,1,1,1);

	frame_render	= 0;

	ZeroMemory		(omnipart,sizeof(omnipart));
	spot_texture=nullptr;
	point_texture=nullptr;

}

NativeSceneLight::~NativeSceneLight() {
	for (int f=0; f<6; f++)	xr_delete(omnipart[f]);

	set_active		(false);

	owner_.Destroyed(this);
}

void NativeSceneLight::set_active(bool a) {
    if(bool(flags.bActive)!=a)
        for(auto* part:omnipart)if(part)part->InvalidateLocalVisibility();
	if (a)
	{
		if (flags.bActive)					return;
		flags.bActive						= true;
		spatial_register					();
		spatial_move						();
		//Msg								("!!! L-register: %X",u32(this));

#ifdef DEBUG
		Fvector	zero = {0,-1000,0}			;
		if (position.similar(zero))			{
			Msg	("- Uninitialized light position.");
		}
#endif // DEBUG
	}
	else
	{
		if (!flags.bActive)					return;
		flags.bActive						= false;
		spatial_move						();
		spatial_unregister					();
		//Msg								("!!! L-unregister: %X",u32(this));
	}
}

void NativeSceneLight::set_position(const Fvector& P) {
	float	eps					=	EPS_L;	//_max	(range*0.001f,EPS_L);
	if (position.similar(P,eps))return	;
	position.set				(P);
	spatial_move				();
}

void NativeSceneLight::set_range(float R) {
	float	eps					=	_max	(range*0.1f,EPS_L);
	if (fsimilar(range,R,eps))	return	;
	range						= R		;
	spatial_move				();
}

void NativeSceneLight::set_cone(float angle) {
	if (fsimilar(cone,angle))	return	;
	VERIFY						(cone < deg2rad(121.f));	// 120 is hard limit for lights
	cone						= angle;
	spatial_move				();
}

void NativeSceneLight::set_rotation(const Fvector& D,const Fvector& R) { 
	Fvector	old_D		= direction;
	direction.normalize	(D);
	right.normalize(R);
	if (!fsimilar(1.f, old_D.dotproduct(D)))	spatial_move	();
}

void NativeSceneLight::spatial_move() {
    InvalidateLocalVisibility();
	switch(flags.type)	{
	case IRender_Light::REFLECTED	:	
	case IRender_Light::POINT		:	
		{
			spatial.sphere.set		(position, range);
		} 
		break;
	case IRender_Light::SPOT		:	
		{
			// minimal enclosing sphere around cone
			VERIFY2						(cone < deg2rad(121.f), "Too large light-cone angle. Maybe you have passed it in 'degrees'?");
			if (cone>=PI_DIV_2)			{
				// obtused-angled
				spatial.sphere.P.mad	(position,direction,range);
				spatial.sphere.R		= range * tanf(cone/2.f);
			} else {
				// acute-angled
				spatial.sphere.R		= range / (2.f * _sqr(_cos(cone/2.f)));
				spatial.sphere.P.mad	(position,direction,spatial.sphere.R);
			}
		}
		break;
	case IRender_Light::OMNIPART	:
		{
			// is it optimal? seems to be...
			spatial.sphere.P.mad		(position,direction,range);
			spatial.sphere.R			= range;
		}
		break;
	}

	// update spatial DB
	ISpatial::spatial_move			();

	if (flags.bActive) GenerateIndirect();
	InvalidateShadow();

}

vis_data& NativeSceneLight::get_homdata() {
	// commit vis-data
	hom.sphere.set	(spatial.sphere.P,spatial.sphere.R);
	hom.box.set		(spatial.sphere.P,spatial.sphere.P);
	hom.box.grow	(spatial.sphere.R);
	return			hom;
}

Fvector NativeSceneLight::spatial_sector_point() { 
	return position; 
}

void NativeSceneLight::xform_calc() {
	if	(Device.dwFrame == m_xform_frame)	return;
	m_xform_frame	= Device.dwFrame;

	// build final rotation / translation
	Fvector					L_dir,L_up,L_right;

	// dir
	L_dir.set				(direction);
	float l_dir_m			= L_dir.magnitude();
	if (_valid(l_dir_m) && l_dir_m>EPS_S)	L_dir.div(l_dir_m);
	else									L_dir.set(0,0,1);

	// R&N
	if (right.square_magnitude()>EPS)				{
		// use specified 'up' and 'right', just enshure ortho-normalization
		L_right.set					(right);				L_right.normalize	();
		L_up.crossproduct			(L_dir,L_right);		L_up.normalize		();
		L_right.crossproduct		(L_up,L_dir);			L_right.normalize	();
	} else {
		// auto find 'up' and 'right' vectors
		L_up.set					(0,1,0);				if (_abs(L_up.dotproduct(L_dir))>.99f)	L_up.set(0,0,1);
		L_right.crossproduct		(L_up,L_dir);			L_right.normalize	();
		L_up.crossproduct			(L_dir,L_right);		L_up.normalize		();
	}

	// matrix
	Fmatrix					mR;
	mR.i					= L_right;	mR._14	= 0;
	mR.j					= L_up;		mR._24	= 0;
	mR.k					= L_dir;	mR._34	= 0;
	mR.c					= position;	mR._44	= 1;

	// switch
	switch(flags.type)	{
	case IRender_Light::REFLECTED	:
	case IRender_Light::POINT		:
		{
			// scale of identity sphere
			float		L_R			= range;
			Fmatrix		mScale;		mScale.scale	(L_R,L_R,L_R);
			m_xform.mul_43			(mR,mScale);
		}
		break;
	case IRender_Light::SPOT		:
		{
			// scale to account range and angle
			float		s			= 2.f*range*tanf(cone/2.f);	
			Fmatrix		mScale;		mScale.scale(s,s,range);	// make range and radius
			m_xform.mul_43			(mR,mScale);
		}
		break;
	case IRender_Light::OMNIPART	:
		{
			float		L_R			= 2*range;		// volume is half-radius
			Fmatrix		mScale;		mScale.scale	(L_R,L_R,L_R);
			m_xform.mul_43			(mR,mScale);
		}
		break;
	default:
		m_xform.identity	();
		break;
	}
}

float NativeSceneLight::get_LOD() {
	if	(!flags.bShadow)	return 1;
	float	distSQ			= Device.vCameraPosition.distance_to_sqr(spatial.sphere.P)+EPS;
	float	ssa				= owner_.Settings().slight_fade * spatial.sphere.R/distSQ;
	float	lod				= _sqrt(clampr((ssa - owner_.Thresholds().visuals.glod_end)/(owner_.Thresholds().visuals.glod_start-owner_.Thresholds().visuals.glod_end),0.f,1.f));
	return	lod	;
}

static	Fvector cmNorm[6]	= {{0.f,1.f,0.f}, {0.f,1.f,0.f}, {0.f,0.f,-1.f},{0.f,0.f,1.f}, {0.f,1.f,0.f}, {0.f,1.f,0.f}};
static	Fvector cmDir[6]	= {{1.f,0.f,0.f}, {-1.f,0.f,0.f},{0.f,1.f,0.f}, {0.f,-1.f,0.f},{0.f,0.f,1.f}, {0.f,0.f,-1.f}};



void NativeSceneLight::Export(NativeSceneLightPackage& package) {
	if (flags.bShadow)			{
		switch (flags.type)	{
			case IRender_Light::POINT:
				{
					// tough: create/update 6 shadowed lights
					if (0==omnipart[0])	for (int f=0; f<6; f++)	omnipart[f] = new NativeSceneLight(owner_);
					for (int f=0; f<6; f++)	{
						NativeSceneLight*	L			= omnipart[f];
						Fvector				R;
						R.crossproduct		(cmNorm[f],cmDir[f]);
						L->set_type			(IRender_Light::OMNIPART);
						L->set_shadow		(true);
						L->set_position		(position);
						L->set_rotation		(cmDir[f],	R);
						L->set_cone			(PI_DIV_2);
						L->set_range		(range);
						L->set_color		(color);
						L->spatial.sector	= spatial.sector;	//. dangerous?
						L->spot_texture			= spot_texture	;
						L->point_texture			= point_texture	;
						package.v_shadowed.push_back	(L);
					}
				}
				break;
			case IRender_Light::SPOT:
				package.v_shadowed.push_back			(this);
				break;
		}
	}	else	{
		switch (flags.type)	{
			case IRender_Light::POINT:		package.v_point.push_back	(this);	break;
			case IRender_Light::SPOT:		package.v_spot.push_back	(this);	break;
		}
	}
}

void NativeSceneLightOwner::Load(IReader* fs) {
	IReader* F	= 0;

	// Lights itself
	sun_original		= NULL;
	sun_adapted			= NULL;
	{
		F				= fs->open_chunk		(fsL_LIGHT_DYNAMIC);

		u32 size		= F->length();
		u32 element		= sizeof(NativeSceneFileLight)+4;
		u32 count		= size/element;
		VERIFY			(count*element == size);
		static_lights_.reserve(count);
		for (u32 i=0; i<count; i++) 
		{
			NativeSceneFileLight		Ldata;
			NativeSceneLight*		L				= Create	();
			L->is_static			= true;
			L->set_type					(IRender_Light::POINT);

			L->set_shadow				(true);

			u32 controller				= 0;
			F->r						(&controller,4);
			F->r						(&Ldata,sizeof(NativeSceneFileLight));
			if (Ldata.type==3u)	{
				Fvector tmp_R;		tmp_R.set(1,0,0);

				// directional (base)
				sun_original		= L;
				L->set_type			(IRender_Light::DIRECT);
				L->set_shadow		(true);
				L->set_rotation		(Ldata.direction,tmp_R);
				
				// copy to env-sun
				sun_adapted			=	L		= Create();
				L->is_static	=	true;
				L->set_type			(IRender_Light::DIRECT);
				L->set_shadow		(true);
				L->set_rotation		(Ldata.direction,tmp_R);
			}
			else
			{
				Fvector tmp_D,tmp_R;
				tmp_D.set			(0,0,-1);	// forward
				tmp_R.set			(1,0,0);	// right

				// point
				static_lights_.push_back	(L);
				L->set_position		(Ldata.position		);
				L->set_rotation		(tmp_D, tmp_R		);
				L->set_range		(Ldata.range		);
				L->set_color		(Ldata.diffuse		);
				L->set_active		(true				);
//				R_ASSERT			(L->spatial.sector	);
			}
		}

		F->close			();
	}
	R_ASSERT2(sun_original && sun_adapted,"Where is sun?");

	// fake spot
	/*
	if (0)
	{
		Fvector	P;			P.set(-5.58f,	-0.00f + 2, -3.63f);
		Fvector	D;			D.set(0,-1,0);
		NativeSceneLight*	fake		= Create();
		fake->set_type		(IRender_Light::SPOT);
		fake->set_color		(1,1,1);
		fake->set_cone		(deg2rad(60.f));
		fake->set_direction	(D);
		fake->set_position	(P);
		fake->set_range		(3.f);
		fake->set_active	(true);
	}
	*/
}

void NativeSceneLightOwner::Unload() {
	static_lights_.clear			();
	sun_original.destroy	();
	sun_adapted.destroy		();
}

NativeSceneLight* NativeSceneLightOwner::Create() {
	NativeSceneLight*	L			= new NativeSceneLight(*this);
	L->is_static	= false;
	L->flags.bActive	= false;
	L->flags.bShadow	= true;
	return				L;
}

void NativeSceneLightOwner::AddLight(IRender_Light& source) { NativeSceneLight* L=&Checked(source);
	if (Device.dwFrame==L->frame_render)	return;
	L->frame_render							=	Device.dwFrame		;
	if (settings_.no_shadows)		L->flags.bShadow		= FALSE;
	if (L->is_static && !settings_.allow_static_lights)	return;
	L->Export								(package);
}

void NativeSceneLightOwner::UpdateLights() {
	// set sun params
	if (sun_original && sun_adapted)
	{
		NativeSceneLight*	_sun_original		= (NativeSceneLight*) sun_original._get();
		NativeSceneLight*	_sun_adapted		= (NativeSceneLight*) sun_adapted._get();
		CEnvDescriptor&	E			= g_pGamePersistent->Environment().CurrentEnv;
		VERIFY						(_valid(E.sun_dir));
#ifdef DEBUG
		if(E.sun_dir.y>=0)
		{
			Log("sect_name", E.sect_name.c_str());
			Log("E.sun_dir", E.sun_dir);
			Log("E.wind_direction",E.wind_direction);
			Log("E.wind_velocity",E.wind_velocity);
			Log("E.sun_color",E.sun_color);
			Log("E.rain_color",E.rain_color);
			Log("E.rain_density",E.rain_density);
			Log("E.fog_distance",E.fog_distance);
			Log("E.fog_density",E.fog_density);
			Log("E.fog_color",E.fog_color);
			Log("E.far_plane",E.far_plane);
			Log("E.sky_rotation",E.sky_rotation);
			Log("E.sky_color",E.sky_color);
		}
#endif
		VERIFY2						(E.sun_dir.y<0,"Invalid sun direction settings in evironment-config");
		Fvector						OD,OP,AD,AP;
		OD.set						(E.sun_dir).normalize			();
		OP.mad						(Device.vCameraPosition,OD,-500.f);
		AD.set(0,-.75f,0).add		(E.sun_dir);

		// for some reason E.sun_dir can point-up
		int		counter = 0;
		while	(AD.magnitude()<0.001 && counter<10)	{
			AD.add(E.sun_dir); counter++;
		}
		AD.normalize				();
		AP.mad						(Device.vCameraPosition,AD,-500.f);
		sun_original->set_rotation	(OD,_sun_original->right	);
		sun_original->set_position	(OP);
		sun_original->set_color		(E.sun_color.x,E.sun_color.y,E.sun_color.z);
		sun_original->set_range		(600.f);
		sun_adapted->set_rotation	(AD, _sun_adapted->right	);
		sun_adapted->set_position	(AP		);
		sun_adapted->set_color		(E.sun_color.x*settings_.sun_lumscale,E.sun_color.y*settings_.sun_lumscale,E.sun_color.z*settings_.sun_lumscale);
		sun_adapted->set_range		(600.f	);
	}

	// Clear selection
	package.clear	();
}

void NativeSceneLightPackage::clear() {
	v_point.clear		();
	v_spot.clear		();
	v_shadowed.clear	();
}

inline bool pred_light_cmp(NativeSceneLight* _1,NativeSceneLight* _2) {
	if	(_1->vis.pending)
	{
		if (_2->vis.pending)	return	_1->vis.query_order > _2->vis.query_order;	// q-order
		else					return	false;										// _2 should be first
	} else {
		if (_2->vis.pending)	return	true;										// _1 should be first 
		else					return	_1->range > _2->range;						// sort by range
	}
}

void NativeSceneLightPackage::sort() {
	// resort lights (pending -> at the end), maintain stable order
	std::stable_sort	(v_point.begin(),	v_point.end(),		pred_light_cmp);
	std::stable_sort	(v_spot.begin(),	v_spot.end(),		pred_light_cmp);
	std::stable_sort	(v_shadowed.begin(),v_shadowed.end(),	pred_light_cmp);
}

inline bool pred_LI(const NativeSceneIndirectLight& A,const NativeSceneIndirectLight& B) {
	return A.E > B.E;
}

void NativeSceneLight::GenerateIndirect() {
	indirect.clear		();
	indirect_photons	= owner_.Settings().gi_enabled?owner_.Settings().gi_photons:0;

	CRandom				random;
	random.seed			(0x12071980);

	xrXRC&		xrc		= owner_.indirect_xrc;
	CDB::MODEL*	model	= g_pGameLevel->ObjectSpace.GetStaticModel	();
	CDB::TRI*	tris	= g_pGameLevel->ObjectSpace.GetStaticTris	();
	Fvector*	verts	= g_pGameLevel->ObjectSpace.GetStaticVerts	();
	xrc.ray_options		(CDB::OPT_CULL|CDB::OPT_ONLYNEAREST);

	for (int it=0; it<int(indirect_photons*8); it++)	{
		Fvector	dir,idir;
		switch	(flags.type)		{
		case IRender_Light::POINT		:	dir.random_dir(random);					break;
		case IRender_Light::SPOT		:	dir.random_dir(direction,cone,random);	break;
		case IRender_Light::OMNIPART	:	dir.random_dir(direction,cone,random);	break;
		}
		dir.normalize		();
		xrc.ray_query		(model,position,dir,range);
		if (!xrc.r_count()) continue;
		CDB::RESULT *R		= owner_.indirect_xrc.r_begin	();
		CDB::TRI&	T		= tris[R->id];
		Fvector		Tv[3]	= { verts[T.verts[0]],verts[T.verts[1]],verts[T.verts[2]] };
		Fvector		TN;		TN.mknormal		(Tv[0],Tv[1],Tv[2]);
		float		dot		= TN.dotproduct	(idir.invert(dir));

		NativeSceneIndirectLight		LI;
		LI.P.mad			(position,dir,R->range);
		LI.D.reflect		(dir,TN);
		LI.E				= dot * (1-R->range/range);
		if (LI.E < owner_.Settings().gi_clip)				continue;
		LI.S				= spatial.sector;	//. BUG

		indirect.push_back	(LI);
	}

	// sort & clip
	std::sort				(indirect.begin(),indirect.end(), pred_LI);
	if (indirect.size()>indirect_photons)
		indirect.erase(indirect.begin()+indirect_photons,indirect.end());

	// normalize
	if (indirect.size())	{
		float	target_E		=	owner_.Settings().gi_reflectance;
		float	total_E			=	0;
		for (u32 it=0; it<indirect.size(); it++)
			total_E				+=	indirect[it].E;
		float	scale_E			=	target_E/total_E;
		for (u32 it=0; it<indirect.size(); it++)
			indirect[it].E		*=	scale_E;
	}
}
NativeSceneLight& NativeSceneLightOwner::Checked(IRender_Light& light)const
{auto* value=dynamic_cast<NativeSceneLight*>(&light);R_ASSERT2(value,"Light is not owned by the native scene");return *value;}
void NativeSceneLightOwner::Destroyed(NativeSceneLight* light)
{
    for(u32 i=0;i<last_frame.size();++i)if(last_frame[i]==light)last_frame[i]=nullptr;
    if(lifecycle_)lifecycle_->Retiring(*light);
}
void NativeSceneLightOwner::TextureChanged(NativeSceneLight& light)
{if(lifecycle_)lifecycle_->TextureChanged(light);}
void NativeSceneLight::InvalidateShadow()
{
    shadow_state.state=ShadowState::Counting;
    shadow_state.frame_sleep=Device.dwFrame+owner_.Settings().light_sleep_frames;
    shadow_state.invisible.clear();
}
void NativeSceneLight::set_texture(LPCSTR name)
{
    if(!name||!name[0]){spot_texture=nullptr;point_texture=nullptr;owner_.TextureChanged(*this);return;}
    // Preserve the source spot-only duplicate assignment as a CPU recipe. Its
    // native GPU material is created by the later local-light renderer.
    spot_texture=name;spot_texture=name;
    owner_.TextureChanged(*this);
}
