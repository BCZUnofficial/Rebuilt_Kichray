
#include "common.h"

struct 	a2v
{
	float4 P:	 	POSITION;	// Object-space position
 	float4 tc0:		TEXCOORD0;	// Texture coordinates
};

//////////////////////////////////////////////////////////////////////////////////////////
// Vertex
v_shadow_direct_aref 	main	( v_static  	I )
{
	v_shadow_direct_aref 		O;

	// Match the static G-buffer transform when this program fills camera depth.
	float3 Pe = mul(m_WV, I.P);
	O.hpos = mul(m_P, float4(Pe, 1.0));
	O.tc0 	= unpack_tc_base	(I.tc,I.T.w,I.B.w	);	// copy tc
#ifndef USE_HWSMAP
	O.depth = O.hpos.z;
#endif
 	return	O;
}

