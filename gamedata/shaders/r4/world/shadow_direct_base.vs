
#include "common.h"

struct 	a2v
{
	float4 P:	 	POSITION;	// Object-space position
 	float4 tc0:		TEXCOORD0;	// Texture coordinates
};

//////////////////////////////////////////////////////////////////////////////////////////
// Vertex
v_shadow_direct 	main	( a2v  	I )
{
	v_shadow_direct	O;

	// Match the static G-buffer transform when this program fills camera depth.
	float3 Pe = mul(m_WV, I.P);
	O.hpos = mul(m_P, float4(Pe, 1.0));
#ifndef USE_HWSMAP
	O.depth = O.hpos.z;
#endif
 	return	O;
}

