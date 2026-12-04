// ModelPool.h: interface for the NativeModelPool class.
//////////////////////////////////////////////////////////////////////
#ifndef NativeModelPoolH
#define NativeModelPoolH
#pragma once

#include "NativeModelData.h"
#include "NativeVisual.h"

// refs
class ENGINE_API IRender_Visual;
namespace PS	{ 
	struct ENGINE_API SEmitter; 
};

// defs
class NativeModelPool
{
private:
	friend class CRender;

	struct str_pred : public std::binary_function<const shared_str&, const shared_str&, bool> 
	{	
		IC bool operator()(const shared_str& x, const shared_str& y) const
		{	return xr_strcmp(x,y)<0;}
	};
	struct ModelDef
	{
		shared_str			name;
		IRender_Visual*		model;
        u32					refs;
        ModelDef()			{ refs=0;model=0; }
	};

	typedef xr_multimap<shared_str,IRender_Visual*,str_pred>	POOL;
	typedef POOL::iterator										POOL_IT;
	typedef xr_map<IRender_Visual*,shared_str>					REGISTRY;
	typedef REGISTRY::iterator									REGISTRY_IT;
private:
	xr_vector<ModelDef>			Models;				// Reference / Base
	xr_vector<IRender_Visual*>	ModelsToDelete;		// 
	REGISTRY					Registry;			// Just pairing of pointer / Name
	POOL						Pool;				// Unused / Inactive
	BOOL						bLogging;
    BOOL						bForceDiscard;
    BOOL						bAllowChildrenDuplicate;

	void						Destroy	();
public:
                            NativeModelPool(INativeModelRender& render);
	virtual 				~NativeModelPool();
	IRender_Visual*			Instance_Create		(u32 Type);
	IRender_Visual*			Instance_Duplicate	(IRender_Visual* V);
	IRender_Visual*			Instance_Load		(LPCSTR N, BOOL allow_register);
	IRender_Visual*			Instance_Load		(LPCSTR N, IReader* data, BOOL allow_register);
	void					Instance_Register	(LPCSTR N, IRender_Visual* V);
	IRender_Visual*			Instance_Find		(LPCSTR N);



	IRender_Visual*			Create				(LPCSTR name, IReader* data=0);
	IRender_Visual*			CreateChild			(LPCSTR name, IReader* data);
	void					Delete				(IRender_Visual* &V, BOOL bDiscard=FALSE);
	void					Discard				(IRender_Visual* &V, BOOL b_complete);
	void					DeleteInternal		(IRender_Visual* &V, BOOL bDiscard=FALSE);
	void					DeleteQueue			();

	void					Logging				(BOOL bEnable)	{ bLogging=bEnable; }
	
	void					Prefetch(void (*prepare)(IRender_Visual&,void*),void* owner);
	void					ClearPool			( BOOL b_complete );

	void					dump 				();
#ifdef _EDITOR    
	void					OnDeviceDestroy		();
	void 					Render				(IRender_Visual* m_pVisual, const Fmatrix& mTransform, int priority, bool strictB2F, float m_fLOD);
	void 					RenderSingle		(IRender_Visual* m_pVisual, const Fmatrix& mTransform, float m_fLOD);
#endif
    INativeModelRender& Renderer() const { return render_; }
    void SetGeometry(std::shared_ptr<const native_model::GeometryBank> normal,
                     std::shared_ptr<const native_model::GeometryBank> alternative);
    void SetLevelVisuals(const xr_vector<IRender_Visual*>* visuals) { level_visuals_ = visuals; }
    IRender_Visual* LevelVisual(u32 id) const;
    std::shared_ptr<const native_model::VisualData> Decode(IReader*);
    IRender_Visual* CreateChildDecoded(LPCSTR, IReader*, std::shared_ptr<const native_model::VisualData>);
    IRender_Visual* LoadDecoded(LPCSTR, IReader*, std::shared_ptr<const native_model::VisualData>);
    native_model::DecodeOptions& DecodeProfile() { return decode_options_; }
    native_model::DecodeOptions DecodingOptions() const;
private:
    INativeModelRender& render_;
    native_model::DecodeOptions decode_options_;
    std::shared_ptr<const native_model::GeometryBank> normal_, alternative_;
    const xr_vector<IRender_Visual*>* level_visuals_ = nullptr;
    IReader* pending_reader_ = nullptr;
    std::shared_ptr<const native_model::VisualData> pending_data_;

};
#endif //NativeModelPoolH
