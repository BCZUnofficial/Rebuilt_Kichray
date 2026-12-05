#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace native_lighting
{
enum class QueryRead { Ready, Pending, DeviceLost, Failed };
// Source pool/ID/wait ordering from SoC R_occlusion. Backend owns native query
// objects and timing. No visibility policy or GPU rendering is hidden here.
template<class Backend> class OcclusionPool
{
    using Handle=typename Backend::Handle;
    struct Entry {std::uint32_t order;Handle query;bool ended=false;};
    Backend& backend_;
    bool enabled_;
    std::vector<Entry> pool_,used_,discarded_;
    std::vector<std::uint32_t> free_ids_;
    void ReturnToPool(const Entry& entry)
    {
        int i=int(pool_.size())-1;
        while(i>=0&&pool_[i].order<entry.order)--i;
        pool_.insert(pool_.begin()+i+1,entry);
    }
    void FreeId(std::uint32_t id)
    {
        used_[id].query={};
        free_ids_.push_back(id);
    }
public:
    std::uint64_t queries=0,culled=0;
    explicit OcclusionPool(Backend& b,bool enabled):backend_(b),enabled_(enabled){}
    ~OcclusionPool(){Destroy();}
    OcclusionPool(const OcclusionPool&)=delete;
    OcclusionPool& operator=(const OcclusionPool&)=delete;
    void Create(std::uint32_t limit)
    {
        backend_.Require(pool_.empty()&&used_.empty(),"query pool already exists");
        GrowEmpty(limit);
    }
    // New query orders follow the existing physical capacity. Growth is only
    // requested when every old handle is either owned or awaiting retirement.
    bool GrowEmpty(std::uint32_t target)
    {
        backend_.Require(pool_.empty(),"growing a nonempty occlusion query pool");
        pool_.reserve(target);used_.reserve(target);free_ids_.reserve(target);discarded_.reserve(target);
        std::uint32_t order=Capacity();
        for(;order<target;++order){
            Entry entry={order,{}};if(!backend_.Create(entry.query))break;
            pool_.push_back(entry);
        }
        std::reverse(pool_.begin(),pool_.end());
        return order==target;
    }
    void Destroy()
    {
        while(!used_.empty()){backend_.Release(used_.back().query);used_.pop_back();}
        while(!pool_.empty()){backend_.Release(pool_.back().query);pool_.pop_back();}
        for(auto& entry:discarded_)backend_.Release(entry.query);
        discarded_.clear();free_ids_.clear();
    }
    std::uint32_t Capacity()const{return std::uint32_t(pool_.size()+used_.size()+discarded_.size()-free_ids_.size());}
    std::uint32_t Begin(std::uint32_t& id)
    {
        if(!enabled_)return 0;
        ++queries;backend_.Require(!pool_.empty(),"source occlusion query pool exhausted");
        if(!free_ids_.empty()){
            id=free_ids_.back();free_ids_.pop_back();used_[id]=pool_.back();
        }else{id=std::uint32_t(used_.size());used_.push_back(pool_.back());}
        pool_.pop_back();used_[id].ended=false;backend_.Begin(used_[id].query);return used_[id].order;
    }
    bool TryBegin(std::uint32_t& id,std::uint32_t& order)
    {
        if(enabled_ && pool_.empty())return false;
        order=Begin(id);
        return true;
    }
    void End(std::uint32_t& id)
    {
        if(!enabled_)return;
        backend_.Require(id<used_.size()&&used_[id].query&&!used_[id].ended,"invalid or already ended occlusion query");
        backend_.End(used_[id].query);used_[id].ended=true;
    }
    std::uint32_t Get(std::uint32_t& id)
    {
        if(!enabled_)return 0xffffffffu;
        backend_.Require(id<used_.size()&&used_[id].query,"invalid occlusion query id");
        std::uint64_t count=0;QueryRead result;
        backend_.BeginWait();
        while((result=backend_.Read(used_[id].query,count))==QueryRead::Pending){
            backend_.WaitStep();
            if(backend_.ElapsedMilliseconds()>500){count=0xffffffffu;break;}
        }
        backend_.EndWait();
        if(result==QueryRead::DeviceLost)count=0xffffffffu;
        // D3D9's result is a DWORD. Keep the original public result width.
        const auto fragments=static_cast<std::uint32_t>(count);
        if(!fragments)++culled;
        ReturnToPool(used_[id]);FreeId(id);id=0;
        return fragments;
    }

    QueryRead TryGet(std::uint32_t& id,std::uint32_t& fragments)
    {
        if(!enabled_){fragments=0xffffffffu;return QueryRead::Ready;}
        backend_.Require(id<used_.size()&&used_[id].query&&used_[id].ended,"invalid ended occlusion query");
        std::uint64_t count=0;
        const QueryRead result=backend_.TryRead(used_[id].query,count);
        if(result==QueryRead::Ready){
            fragments=static_cast<std::uint32_t>(count);
            if(!fragments)++culled;
            ReturnToPool(used_[id]);FreeId(id);id=0xffffffffu;
        }
        return result;
    }
    void Discard(std::uint32_t& id)
    {
        if(!enabled_)return;
        backend_.Require(id<used_.size()&&used_[id].query&&used_[id].ended,"invalid discarded occlusion query");
        // Release ownership now. A different light cannot issue the physical
        // query again until its previous End has completed on the GPU.
        discarded_.push_back(used_[id]);FreeId(id);id=0xffffffffu;
    }
    QueryRead ReclaimDiscarded()
    {
        for(auto i=discarded_.size();i!=0;--i){
            Entry& entry=discarded_[i-1];
            std::uint64_t ignored=0;
            const QueryRead result=backend_.TryRead(entry.query,ignored);
            if(result==QueryRead::Pending)continue;
            if(result!=QueryRead::Ready)return result;
            ReturnToPool(entry);
            entry=discarded_.back();discarded_.pop_back();
        }
        return QueryRead::Ready;
    }
};
}
