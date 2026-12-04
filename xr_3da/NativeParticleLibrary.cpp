//----------------------------------------------------
// file: PSLibrary.cpp
//----------------------------------------------------
#include "stdafx.h"
#pragma hdrstop

#include "NativeParticleLibrary.h"
#include "NativeParticleEffect.h"

#define _game_data_			"$game_data$"

bool native_ped_sort_pred	(const NativePS::CPEDef* a, 	const NativePS::CPEDef* b)	{	return xr_strcmp(a->Name(),b->Name())<0;}
bool native_pgd_sort_pred	(const NativePS::CPGDef* a, 	const NativePS::CPGDef* b)	{	return xr_strcmp(a->m_Name,b->m_Name)<0;}

bool native_ped_find_pred	(const NativePS::CPEDef* a, 	LPCSTR b)				{	return xr_strcmp(a->Name(),b)<0;}
bool native_pgd_find_pred	(const NativePS::CPGDef* a, 	LPCSTR b)				{	return xr_strcmp(a->m_Name,b)<0;}
//----------------------------------------------------
void NativePS::Library::OnCreate()
{
	string_path fn;
    FS.update_path(fn,_game_data_,PSLIB_FILENAME);
	if (FS.exist(fn)){
    	if (!Load(fn)) Msg("PS Library: Unsupported version.");
    }else{
    	Msg("Can't find file: '%s'",fn);
    }
	for (NativePS::PEDIt e_it = m_PEDs.begin(); e_it!=m_PEDs.end(); e_it++)
    	(*e_it)->CreateShader();
}
 
void NativePS::Library::OnDestroy()
{
	for (NativePS::PEDIt e_it = m_PEDs.begin(); e_it!=m_PEDs.end(); e_it++)
    	(*e_it)->DestroyShader();

	for (e_it = m_PEDs.begin(); e_it!=m_PEDs.end(); e_it++)
		xr_delete	(*e_it);
	m_PEDs.clear	();

	for (NativePS::PGDIt g_it = m_PGDs.begin(); g_it!=m_PGDs.end(); g_it++)
		xr_delete	(*g_it);
	m_PGDs.clear	();
}
//----------------------------------------------------
NativePS::PEDIt NativePS::Library::FindPEDIt(LPCSTR Name)
{
	if (!Name) return m_PEDs.end();
	NativePS::PEDIt I = std::lower_bound(m_PEDs.begin(),m_PEDs.end(),Name,native_ped_find_pred);
	if (I==m_PEDs.end() || (0!=xr_strcmp((*I)->m_Name,Name)))	return m_PEDs.end();
	else														return I;
}

NativePS::CPEDef* NativePS::Library::FindPED(LPCSTR Name)
{
	NativePS::PEDIt it = FindPEDIt(Name);
    return (it==m_PEDs.end())?0:*it;
}

NativePS::PGDIt NativePS::Library::FindPGDIt(LPCSTR Name)
{
	if (!Name) return m_PGDs.end();
	NativePS::PGDIt I = std::lower_bound(m_PGDs.begin(),m_PGDs.end(),Name,native_pgd_find_pred);
	if (I==m_PGDs.end() || (0!=xr_strcmp((*I)->m_Name,Name)))	return m_PGDs.end();
	else														return I;
}

NativePS::CPGDef* NativePS::Library::FindPGD(LPCSTR Name)
{
	NativePS::PGDIt it = FindPGDIt(Name);
    return (it==m_PGDs.end())?0:*it;
}

void NativePS::Library::RenamePED(NativePS::CPEDef* src, LPCSTR new_name)
{
	R_ASSERT(src&&new_name&&new_name[0]);
	src->SetName(new_name);
}

void NativePS::Library::RenamePGD(NativePS::CPGDef* src, LPCSTR new_name)
{
	R_ASSERT(src&&new_name&&new_name[0]);
	src->SetName(new_name);
}

void NativePS::Library::Remove(const char* nm)
{
	NativePS::PEDIt it = FindPEDIt(nm);
	if (it!=m_PEDs.end()){
		(*it)->DestroyShader();
		xr_delete		(*it);
		m_PEDs.erase	(it);
	}else{
		NativePS::PGDIt it = FindPGDIt(nm);
		if (it!=m_PGDs.end()){
			xr_delete	(*it);
			m_PGDs.erase(it);
		}
	}
}
//----------------------------------------------------

bool NativePS::Library::Load(const char* nm)
{
	IReader*	F			= FS.r_open(nm);
	bool bRes 				= true;
    R_ASSERT(F->find_chunk(PS_CHUNK_VERSION));
    u16 ver					= F->r_u16();
    if (ver!=PS_VERSION) return false;
    // second generation
    IReader* OBJ;
    OBJ			 			= F->open_chunk(PS_CHUNK_SECONDGEN);
    if (OBJ){
        IReader* O   		= OBJ->open_chunk(0);
        for (int count=1; O; count++) {
            NativePS::CPEDef*	def	= new NativePS::CPEDef(services_);
            if (def->Load(*O)) m_PEDs.push_back(def);
            else{ bRes = false; xr_delete(def); }
            O->close();
            if (!bRes)	break;
            O 			= OBJ->open_chunk(count);
        }
        OBJ->close();
    }
    // second generation
    OBJ 					= F->open_chunk(PS_CHUNK_THIRDGEN);
    if (OBJ){
        IReader* O   		= OBJ->open_chunk(0);
        for (int count=1; O; count++) {
            NativePS::CPGDef*	def	= xr_new<NativePS::CPGDef>();
            if (def->Load(*O)) m_PGDs.push_back(def);
            else{ bRes = false; xr_delete(def); }
            O->close();
            if (!bRes) break;
            O 			= OBJ->open_chunk(count);
        }
        OBJ->close();
    }

    // final
	FS.r_close			(F);

	std::sort			(m_PEDs.begin(),m_PEDs.end(),native_ped_sort_pred);
	std::sort			(m_PGDs.begin(),m_PGDs.end(),native_pgd_sort_pred);
   
    return bRes;
}
//----------------------------------------------------
void NativePS::Library::Reload()
{
	OnDestroy();
    OnCreate();
	Msg( "PS Library was succesfully reloaded." );
}
//----------------------------------------------------

