#pragma once

// Retained CPU material identity. Implementations own native recipes/resources;
// no legacy ref_shader or graphics-device object crosses this boundary.
class INativeWallmarkMaterial
{
public:
    virtual ~INativeWallmarkMaterial() {}
    virtual void AddRef()=0;
    virtual void Release()=0;
    // The source compares interned shader identity. Separate wrappers for the
    // same native shader must return the same retained canonical key.
    virtual const void* Identity() const=0;
};

class NativeWallmarkMaterialRef
{
    INativeWallmarkMaterial* value_;
public:
    NativeWallmarkMaterialRef():value_(0){}
    explicit NativeWallmarkMaterialRef(INativeWallmarkMaterial* value):value_(value){}
    NativeWallmarkMaterialRef(const NativeWallmarkMaterialRef& other):value_(other.value_)
    {if(value_)value_->AddRef();}
    ~NativeWallmarkMaterialRef(){if(value_)value_->Release();}
    NativeWallmarkMaterialRef& operator=(const NativeWallmarkMaterialRef& other)
    {INativeWallmarkMaterial* next=other.value_;if(next)next->AddRef();if(value_)value_->Release();value_=next;return *this;}
    INativeWallmarkMaterial* get() const{return value_;}
    const void* Identity()const{return value_?value_->Identity():0;}
    bool operator==(const NativeWallmarkMaterialRef& other)const{return Identity()==other.Identity();}
    explicit operator bool()const{return value_!=0;}
};
