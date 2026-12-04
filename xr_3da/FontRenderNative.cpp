#include "stdafx.h"
#include "FontRenderNative.h"
#include "GameFont.h"
#include "NativeRenderResourcesDX11.h"

extern ENGINE_API Fvector2 g_current_font_scale;

FontRenderNative::FontRenderNative() : pShader(0), pGeom(0) {}

FontRenderNative::~FontRenderNative()
{
    NativeResourcesDX11().ReleaseMaterial(pShader);
    NativeResourcesDX11().ReleaseGeometry(pGeom);
}

void FontRenderNative::Initialize(LPCSTR cShader, LPCSTR cTexture)
{
    NativeRenderResourcesDX11& core = NativeResourcesDX11();
    NativeMaterialDX11* shader = core.AcquireMaterial(cShader, cTexture);
    core.ReleaseMaterial(pShader);
    pShader = shader;
    NativeUIGeometryDX11* geometry = core.AcquireGeometry(UITextureQuadVertices);
    core.ReleaseGeometry(pGeom);
    pGeom = geometry;
}

void FontRenderNative::OnRender(CGameFont& owner)
{
    NativeRenderResourcesDX11& core = NativeResourcesDX11();
	if (pShader)		core.BindMaterial(*pShader);

	if (!(owner.uFlags&CGameFont::fsValid)){
		NativeTextureDX11* T = core.ActiveTexture(0);
        const NativeTextureDescDX11 texture = core.DescribeTexture(*T);
		owner.vTS.set			((int)texture.width,(int)texture.height);
		owner.fTCHeight		= owner.fHeight/float(owner.vTS.y);
		owner.uFlags			|= CGameFont::fsValid;
	}

	for (u32 i=0; i<owner.strings.size(); ){
		// calculate first-fit
		int		count	=	1;

		int length = owner.smart_strlen( owner.strings[ i ].string );

		while	((i+count)<owner.strings.size()) {
			int L = owner.smart_strlen( owner.strings[ i + count ].string );

			if ((L+length)<MAX_MB_CHARS){
				count	++;
				length	+=	L;
			}
			else		break;
		}

		// lock AGP memory
		u32	vOffset;
		UIVertex* v		= (UIVertex*)core.LockVertices	(length*4,core.GeometryStride(*pGeom),vOffset);
		UIVertex* start	= v;

		// fill vertices
		u32 last		= i+count;
		for (; i<last; i++) {
			CGameFont::String		&PS	= owner.strings[i];
			wide_char wsStr[ MAX_MB_CHARS ];

			int	len	= owner.IsMultibyte() ? 
				mbhMulti2Wide( wsStr , NULL , MAX_MB_CHARS , PS.string ) :
				xr_strlen( PS.string );

			if (len) {
				float	X	= float(iFloor(PS.x));
				float	Y	= float(iFloor(PS.y));
				float	S	= PS.height*g_current_font_scale.y;
				float	Y2	= Y+S;
				float fSize = 0;

				if ( PS.align )
					fSize = owner.IsMultibyte() ? owner.SizeOf_( wsStr ) : owner.SizeOf_( PS.string );

				switch ( PS.align )
				{
				case CGameFont::alCenter:	
						X	-= ( iFloor( fSize * 0.5f ) ) * g_current_font_scale.x;	
						break;
				case CGameFont::alRight:	
						X	-=	iFloor( fSize );
						break;
				}

				u32	clr,clr2;
				clr2 = clr	= PS.c;
				if (owner.uFlags&CGameFont::fsGradient){
					u32	_R	= color_get_R	(clr)/2;
					u32	_G	= color_get_G	(clr)/2;
					u32	_B	= color_get_B	(clr)/2;
					u32	_A	= color_get_A	(clr);
					clr2	= color_rgba	(_R,_G,_B,_A);
				}

				float	tu,tv;
				for (int j=0; j<len; j++)
				{
					Fvector l;

					l = owner.IsMultibyte() ? owner.GetCharTC( wsStr[ 1 + j ] ) : owner.GetCharTC( ( u16 ) ( u8 ) PS.string[j] );

					float scw		= l.z * g_current_font_scale.x;

					float fTCWidth	= l.z/owner.vTS.x;

					if (!fis_zero(l.z))
					{
						tu			= ( l.x / owner.vTS.x ) + ( 0.5f / owner.vTS.x );
						tv			= ( l.y / owner.vTS.y ) + ( 0.5f / owner.vTS.y );

						v->set( X , Y2 , clr2 , tu , tv + owner.fTCHeight );						v++;
						v->set( X ,	Y , clr , tu , tv );									v++;
						v->set( X + scw , Y2 , clr2 , tu + fTCWidth , tv + owner.fTCHeight );		v++;
						v->set( X + scw , Y , clr , tu + fTCWidth , tv );					v++;
					}
					X += scw * owner.vInterval.x;
					if ( owner.IsMultibyte() ) {
						X -= 2;
						if ( IsNeedSpaceCharacter( wsStr[ 1 + j ] ) )
							X += owner.fXStep;
					}
				}
			}
		}

		// Unlock and draw
		u32 vCount = (u32)(v-start);
		core.UnlockVertices		(vCount,core.GeometryStride(*pGeom));
		if (vCount){
			core.BindGeometry(*pGeom);
			core.DrawIndexed			(IUIRender::TriangleList,vOffset,0,vCount,0,vCount/2);
		}
	}
}
