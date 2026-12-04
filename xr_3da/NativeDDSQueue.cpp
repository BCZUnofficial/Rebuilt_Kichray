#include "NativeCPUAllocation.h"
#include "NativeDDSQueue.h"
#include "../xrCore/xrCpuTasks.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <utility>

namespace native_dds
{
using Bytes=std::uint64_t;
using Clock=std::chrono::steady_clock;
using Key=std::pair<std::string,unsigned>;

static Key SourceKey(const std::string& path,unsigned lod)
{
    Key key(path,lod);
    for(char& c:key.first) {
        if(c=='/')c='\\';
        else if(c>='A' && c<='Z')c=char(c-'A'+'a');
    }
    return key;
}

// ParseDDS validates each source mip before allocating it. Opaque binary
// formats never expand, 24-bit RGB expands to RGBA and A8 expands 4:1.
// Using the available source bytes also bounds malformed/truncated inputs.
// The allowance covers a job and the growing vector of at most 90 mip records.
static Bytes Estimate(const unsigned char* data,std::size_t size,std::size_t pathLength)
{
    Bytes decoded=0,levels=0;
    if(size>=128 && native_resource_data::Read32(data)==0x20534444) {
        const Bytes payload=size-128;
        const auto flags=native_resource_data::Read32(data+80);
        const auto bits=native_resource_data::Read32(data+88);
        decoded=payload;
        if(!(flags&4)) {
            if(bits==8)decoded=payload*4;
            else if(bits==24)decoded=payload/3*4;
        }
        const auto count=native_resource_data::Read32(data+28);
        const unsigned faces=(native_resource_data::Read32(data+112)&0x200)?6:1;
        levels=faces*std::min(15u,std::max(1u,count));
    }
    return size+decoded+levels*(4*sizeof(native_resource_data::ImageLevel))+2*Bytes(pathLength)+512;
}

struct Account { std::atomic<Bytes> used{0}; };
class Reservation
{
    friend class Queue;
    std::shared_ptr<Account> account;
    Bytes amount;
public:
    Reservation(const std::shared_ptr<Account>& owner,Bytes n):account(owner),amount(n)
    { account->used.fetch_add(amount,std::memory_order_relaxed); }
    ~Reservation() { account->used.fetch_sub(amount,std::memory_order_relaxed); }
};

void Prepared::Swap(Prepared& other) noexcept
{
    reservation.swap(other.reservation);
    encoded.swap(other.encoded);
    std::swap(image,other.image);
    error.swap(other.error);
    std::swap(ok,other.ok);
    std::swap(parse_us,other.parse_us);
    std::swap(copied_bytes,other.copied_bytes);
    std::swap(level_generation,other.level_generation);
    std::swap(device_generation,other.device_generation);
}
Prepared& Prepared::operator=(Prepared&& other) noexcept
{
    if(this!=&other) {
        Prepared old(std::move(*this));
        Swap(other);
    }
    return *this;
}

class Queue::Impl
{
public:
    struct Job {
        Impl& queue;
        xr_cpu_tasks::Task task;
        Prepared result;
        const Key* key=nullptr; // Stable until the render owner retires this map entry.
        Job* previousReady=nullptr;
        Job* nextReady=nullptr;
        explicit Job(Impl& owner):queue(owner) {}
    };
    const Bytes limit;
    const bool detailed;
    std::shared_ptr<Account> account=std::make_shared<Account>();
    mutable std::mutex lock;
    std::map<Key,std::unique_ptr<Job>> jobs;
    Job* firstReady=nullptr;
    Job* lastReady=nullptr;
    std::atomic<bool> stopping{false};
    Stats stats;

    Impl(Bytes bytes,bool metrics):limit(bytes),detailed(metrics) {}
    static void CountCopy(void* user,Bytes n){static_cast<Prepared*>(user)->copied_bytes+=n;}
    static void __cdecl Parse(void* context)
    {
        auto& job=*static_cast<Job*>(context);
        Impl& queue=job.queue;
        if(queue.stopping.load())return;
        Prepared& r=job.result;
        const auto start=queue.detailed ? Clock::now() : Clock::time_point();
        try {
            native_resource_data::LoadMetrics metrics={&r,nullptr,CountCopy};
            r.ok=native_resource_data::ParseDDS(r.encoded.data(),r.encoded.size(),0,r.image,r.error,queue.detailed?&metrics:nullptr);
        } catch(const std::bad_alloc&) { r.error="DDS worker out of memory"; }
          catch(...) { r.error="DDS worker parse failed"; }
        if(queue.detailed)
            r.parse_us=std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-start).count();
        std::lock_guard<std::mutex> guard(queue.lock);
        if(queue.detailed)queue.stats.parse_us+=r.parse_us;
        // Publish failures too. No allocations and no render work on the worker.
        job.previousReady=queue.lastReady;
        if(queue.lastReady)queue.lastReady->nextReady=&job;
        else queue.firstReady=&job;
        queue.lastReady=&job;
    }
    void UnlinkReady(Job& job)
    {
        if(job.previousReady)job.previousReady->nextReady=job.nextReady;
        else firstReady=job.nextReady;
        if(job.nextReady)job.nextReady->previousReady=job.previousReady;
        else lastReady=job.previousReady;
    }
    void Cancel(bool level)
    {
        {
            std::lock_guard<std::mutex> guard(lock);
            if(level)++stats.level_generation; else ++stats.device_generation;
            stopping=true;
            stats.cancelled+=jobs.size();
        }
        // Only the render owner changes the registry. Release the metrics lock
        // during the barrier so an already running parser can record its time.
        for(auto& entry:jobs)xr_cpu_tasks::Cancel(entry.second->task);
        std::lock_guard<std::mutex> guard(lock);
        firstReady=lastReady=nullptr;
        jobs.clear();
        stopping=false;
    }
};

Queue::Queue(std::size_t bytes,bool detailed):impl(new Impl(bytes,detailed)) {}
Queue::~Queue(){impl->Cancel(true);}
bool Queue::Contains(const std::string& path,unsigned lod) const
{
    const auto key=SourceKey(path,lod);
    std::lock_guard<std::mutex> guard(impl->lock);
    return impl->jobs.find(key)!=impl->jobs.end();
}
SubmitStatus Queue::Submit(const std::string& path,unsigned lod,const unsigned char* bytes,std::size_t size)
{
    if(!bytes || path.empty())return SubmitStatus::Unavailable;
    try {
        auto key=SourceKey(path,lod);
        std::unique_lock<std::mutex> guard(impl->lock);
        if(impl->stopping)return SubmitStatus::Unavailable;
        if(impl->jobs.find(key)!=impl->jobs.end()){++impl->stats.duplicates;return SubmitStatus::Duplicate;}
        if(size>impl->limit || size>UINT32_MAX){++impl->stats.oversized;return SubmitStatus::Oversized;}
        const Bytes charge=Estimate(bytes,size,path.size());
        if(charge>impl->limit){++impl->stats.oversized;return SubmitStatus::Oversized;}
        const Bytes used=impl->account->used.load(std::memory_order_relaxed);
        if(used>impl->limit-charge){++impl->stats.busy;return SubmitStatus::Busy;}
        const auto level=impl->stats.level_generation,device=impl->stats.device_generation;
        auto reservation=std::make_shared<Reservation>(impl->account,charge);
        impl->stats.peak_reserved_bytes=std::max(impl->stats.peak_reserved_bytes,used+charge);
        guard.unlock();
        // The render owner is the sole submitter/canceller. Do not stall a
        // parsing worker's dequeue/completion on potentially cold mapped pages.
        auto job=std::make_unique<Impl::Job>(*impl);
        Prepared& r=job->result;
        r.reservation=std::move(reservation);
        r.error.reserve(96); // Also permits reporting a parse allocation failure.
        r.level_generation=level;
        r.device_generation=device;
        r.encoded.assign(bytes,bytes+size);
        if(impl->detailed)r.copied_bytes=size;
        guard.lock();
        Impl::Job* work=job.get();
        const auto pos=impl->jobs.emplace(std::move(key),std::move(job)).first;
        work->key=&pos->first;
        if(!xr_cpu_tasks::Submit(work->task,&Impl::Parse,work)) {
            impl->jobs.erase(pos);
            return SubmitStatus::Unavailable;
        }
        ++impl->stats.submitted;
        return SubmitStatus::Queued;
    } catch(...) { return SubmitStatus::Unavailable; }
}
bool Queue::FirstReady(std::string& path,unsigned& lod) const
{
    std::lock_guard<std::mutex> guard(impl->lock);
    if(!impl->firstReady)return false;
    const Key& key=*impl->firstReady->key;
    path=key.first;
    lod=key.second;
    return true;
}
bool Queue::Take(const std::string& path,unsigned lod,Prepared& out,bool wait)
{
    const auto key=SourceKey(path,lod);
    std::unique_lock<std::mutex> guard(impl->lock);
    auto it=impl->jobs.find(key);
    if(it==impl->jobs.end())return false;
    Impl::Job& job=*it->second;
    guard.unlock();
    if(!wait && !xr_cpu_tasks::Ready(job.task))return false;
    // Waiting on this particular ticket also makes progress in serial mode
    // or when a frame job is using the only worker.
    xr_cpu_tasks::Wait(job.task);
    guard.lock();
    impl->UnlinkReady(job);
    out=std::move(job.result);
    impl->jobs.erase(it);
    ++impl->stats.taken;
    return true;
}
bool Queue::IsCurrent(const Prepared& r) const
{
    std::lock_guard<std::mutex> guard(impl->lock);
    return r.reservation && r.reservation->account==impl->account &&
        r.level_generation==impl->stats.level_generation && r.device_generation==impl->stats.device_generation;
}
void Queue::CancelLevel(){impl->Cancel(true);}
void Queue::CancelDevice(){impl->Cancel(false);}
Stats Queue::GetStats() const
{
    std::lock_guard<std::mutex> guard(impl->lock);
    Stats value=impl->stats;
    value.reserved_bytes=impl->account->used.load(std::memory_order_relaxed);
    return value;
}
}
