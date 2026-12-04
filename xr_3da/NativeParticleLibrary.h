//----------------------------------------------------
// file: PSLibrary.h
//----------------------------------------------------
#ifndef NativeParticleLibraryH
#define NativeParticleLibraryH

#include "NativeParticleEffect.h"
#include "NativeParticleGroup.h"

namespace NativePS {
class Library {
    INativeParticleServices& services_;
    NativePS::PEDVec			m_PEDs;
    NativePS::PGDVec			m_PGDs;

public:
    bool 				Load			(LPCSTR nm);
    bool				Save			(LPCSTR nm);
public:
						Library(INativeParticleServices& services):services_(services){}
    		 			~Library		(){;}

    void				OnCreate		();
    void				OnDestroy		();

    NativePS::CPEDef*			FindPED			(LPCSTR name);
    NativePS::PEDIt			FindPEDIt		(LPCSTR name);
    NativePS::CPGDef*			FindPGD			(LPCSTR name);
    NativePS::PGDIt			FindPGDIt		(LPCSTR name);

    // get object properties methods
    IC NativePS::PEDIt		FirstPED		()	{return m_PEDs.begin();}
    IC NativePS::PEDIt		LastPED			()	{return m_PEDs.end();}
    IC NativePS::PGDIt		FirstPGD		()	{return m_PGDs.begin();}
    IC NativePS::PGDIt		LastPGD			()	{return m_PGDs.end();}

    NativePS::CPEDef*			AppendPED		(NativePS::CPEDef* src=0);
    NativePS::CPGDef*			AppendPGD		(NativePS::CPGDef* src=0);
    void				Remove			(LPCSTR name);
    void				RenamePED		(NativePS::CPEDef* src, LPCSTR new_name);
    void				RenamePGD		(NativePS::CPGDef* src, LPCSTR new_name);

    void				Reload			();
    bool				Save			();
};
}

#define PSLIB_FILENAME 			"particles.xr"

#define PS_LIB_SIGN 			"PS_LIB"

#define PS_VERSION				0x0001
//----------------------------------------------------
#define PS_CHUNK_VERSION		0x0001
#define PS_CHUNK_FIRSTGEN		0x0002
#define PS_CHUNK_SECONDGEN		0x0003
#define PS_CHUNK_THIRDGEN		0x0004

#endif /*_INCDEF_PSLibrary_H_*/

