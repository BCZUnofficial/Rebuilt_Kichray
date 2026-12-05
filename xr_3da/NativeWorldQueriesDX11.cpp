// Pure /EHsc translation unit; engine allocations remain canonical.
#include "NativeCPUAllocation.h"
#include "NativeWorldQueriesDX11.h"
#include "NativeDeviceDX11.h"
#include "NativeOcclusionPool.h"
#include <d3d11.h>
#include <dxgi.h>
#include <new>

namespace
{
struct QueryFailure {HRESULT hr;};
bool Lost(HRESULT hr){return hr==DXGI_ERROR_DEVICE_REMOVED||hr==DXGI_ERROR_DEVICE_RESET||hr==DXGI_ERROR_DEVICE_HUNG;}
}
struct NativeWorldQueriesDX11::Impl
{
    using Handle=ID3D11Query*;
    NativeDeviceDX11& device;
    native_lighting::OcclusionPool<Impl> pool,local_pool;
    bool local_growth_allowed=true,grew_locals_this_frame=false;
    ID3D11Query* sync[2]={};bool issued[2]={};std::uint32_t sync_index=0,wait_sleep=0;
    std::uint64_t polls=0,timeouts=0;LARGE_INTEGER frequency{},started{};
    HRESULT error=S_OK;const char* diagnostic="";
    explicit Impl(NativeDeviceDX11& d,bool enabled):device(d),pool(*this,enabled),local_pool(*this,enabled){QueryPerformanceFrequency(&frequency);}
    ~Impl(){Destroy();}
    void Require(bool valid,const char* message){if(!valid){diagnostic=message;throw QueryFailure{E_INVALIDARG};}}
    void Check(HRESULT hr,const char* message){if(FAILED(hr)){error=hr;diagnostic=message;throw QueryFailure{hr};}}
    bool Create(Handle& query)
    {
        D3D11_QUERY_DESC desc={D3D11_QUERY_OCCLUSION,0};
        const HRESULT hr=device.BorrowedView().device->CreateQuery(&desc,&query);
        if(Lost(hr))Check(hr,"device lost while creating occlusion query");
        return SUCCEEDED(hr);
    }
    void Release(Handle& query){if(query){query->Release();query=nullptr;}}
    void Begin(Handle query){device.BorrowedView().context->Begin(query);}
    void End(Handle query){device.BorrowedView().context->End(query);}
    native_lighting::QueryRead Read(Handle query,std::uint64_t& fragments,UINT flags=0)
    {
        ++polls;const HRESULT hr=device.BorrowedView().context->GetData(query,&fragments,sizeof(fragments),flags);
        if(hr==S_FALSE)return native_lighting::QueryRead::Pending;
        if(Lost(hr)){error=hr;diagnostic="device lost while reading occlusion query";return native_lighting::QueryRead::DeviceLost;}
        if(FAILED(hr)){error=hr;diagnostic="native occlusion GetData failed";return native_lighting::QueryRead::Failed;}
        return native_lighting::QueryRead::Ready;
    }
    native_lighting::QueryRead TryRead(Handle query,std::uint64_t& fragments)
    {return Read(query,fragments,D3D11_ASYNC_GETDATA_DONOTFLUSH);}
    void BeginWait(){QueryPerformanceCounter(&started);}
    void EndWait(){}
    void WaitStep(){if(!SwitchToThread())Sleep(wait_sleep);}
    std::uint32_t ElapsedMilliseconds()
    {
        LARGE_INTEGER current;QueryPerformanceCounter(&current);
        const auto elapsed=std::uint32_t((current.QuadPart-started.QuadPart)*1000/frequency.QuadPart);
        if(elapsed>500)++timeouts;return elapsed;
    }
    void Destroy(bool reset=false)
    {
        local_pool.Destroy();local_growth_allowed=true;grew_locals_this_frame=false;
        if(reset)pool.Destroy();
        Release(sync[1]);Release(sync[0]);issued[0]=issued[1]=false;
        if(!reset)pool.Destroy();
        // Source reset does not reset q_sync_count.
    }
    HRESULT CreateAll(std::uint32_t capacity,bool reset)
    {
        Require(!sync[0]&&!sync[1],"native queries already initialized");
        const auto view=device.BorrowedView();Require(view.device&&view.context,"native query device unavailable");
        if(!reset)pool.Create(capacity);
        const D3D11_QUERY_DESC desc={D3D11_QUERY_EVENT,0};
        Check(view.device->CreateQuery(&desc,&sync[0]),"create source sync event 0");
        Check(view.device->CreateQuery(&desc,&sync[1]),"create source sync event 1");
        if(reset)pool.Create(capacity);return S_OK;
    }
    HRESULT TryBeginLocal(std::uint32_t& id,std::uint32_t& order)
    {
        if(local_pool.TryBegin(id,order))return S_OK;
        const auto capacity=local_pool.Capacity();
        if(!local_growth_allowed||grew_locals_this_frame||capacity>=pool.Capacity())return S_FALSE;
        const auto increment=(std::min)(std::uint32_t(64),pool.Capacity()-capacity);
        grew_locals_this_frame=true;
        try{local_growth_allowed=local_pool.GrowEmpty(capacity+increment);}
        catch(const std::bad_alloc&){local_growth_allowed=false;return S_FALSE;}
        return local_pool.TryBegin(id,order)?S_OK:S_FALSE;
    }
    HRESULT TryGetFrom(native_lighting::OcclusionPool<Impl>& source,std::uint32_t& id,std::uint32_t& fragments)
    {
        const auto result=source.TryGet(id,fragments);
        if(result==native_lighting::QueryRead::Pending)return S_FALSE;
        return result==native_lighting::QueryRead::Ready?S_OK:error;
    }
    HRESULT WaitPrevious()
    {
        Require(sync[0]&&sync[1],"source frame events not initialized");
        // An unissued D3D9 event is already complete. A new D3D11 query has no
        // submitted event; preserve that initial no-wait state explicitly.
        if(issued[sync_index]){
            BOOL completed=FALSE;HRESULT hr;BeginWait();
            while((hr=device.BorrowedView().context->GetData(sync[sync_index],&completed,sizeof(completed),0))==S_FALSE){
                ++polls;WaitStep();if(ElapsedMilliseconds()>500){completed=FALSE;break;}
            }
            EndWait();if(FAILED(hr)){error=hr;diagnostic="native frame event GetData failed";return hr;}
        }
        return S_OK;
    }
    HRESULT IssueNext()
    {
        Require(sync[0]&&sync[1],"source frame events not initialized");
        grew_locals_this_frame=false;
        if(pool.ReclaimDiscarded()!=native_lighting::QueryRead::Ready)return error;
        if(local_pool.ReclaimDiscarded()!=native_lighting::QueryRead::Ready)return error;
        sync_index=(sync_index+1)%2;device.BorrowedView().context->End(sync[sync_index]);issued[sync_index]=true;return S_OK;
    }
};
NativeWorldQueriesDX11::NativeWorldQueriesDX11(NativeDeviceDX11& d,bool enabled):impl_(new Impl(d,enabled)){}
NativeWorldQueriesDX11::~NativeWorldQueriesDX11(){delete impl_;}
HRESULT NativeWorldQueriesDX11::Create(std::uint32_t capacity,bool source_reset)
{
    try{return impl_->CreateAll(capacity,source_reset);}catch(const QueryFailure& e){impl_->Destroy();return e.hr;}
    catch(const std::bad_alloc&){impl_->Destroy();return E_OUTOFMEMORY;}
}
void NativeWorldQueriesDX11::Destroy(bool source_reset){impl_->Destroy(source_reset);}
HRESULT NativeWorldQueriesDX11::Begin(std::uint32_t& id,std::uint32_t& order)
{try{order=impl_->pool.Begin(id);return S_OK;}catch(const QueryFailure& e){return e.hr;}catch(const std::bad_alloc&){return E_OUTOFMEMORY;}}
HRESULT NativeWorldQueriesDX11::TryBegin(std::uint32_t& id,std::uint32_t& order)
{try{return impl_->TryBeginLocal(id,order);}catch(const QueryFailure& e){return e.hr;}catch(const std::bad_alloc&){return E_OUTOFMEMORY;}}
HRESULT NativeWorldQueriesDX11::TryBeginCaster(std::uint32_t& id)
{
    try{
        std::uint32_t ticket=UINT32_MAX,order=0;
        if(!impl_->pool.TryBegin(ticket,order)||ticket==UINT32_MAX)return S_FALSE;
        id=ticket;
        return S_OK;
    }catch(const QueryFailure& e){return e.hr;}
}
HRESULT NativeWorldQueriesDX11::EndLocal(std::uint32_t& id)
{try{impl_->local_pool.End(id);return S_OK;}catch(const QueryFailure& e){return e.hr;}}
HRESULT NativeWorldQueriesDX11::End(std::uint32_t& id)
{try{impl_->pool.End(id);return S_OK;}catch(const QueryFailure& e){return e.hr;}}
HRESULT NativeWorldQueriesDX11::Get(std::uint32_t& id,std::uint32_t& fragments)
{try{impl_->error=S_OK;fragments=impl_->pool.Get(id);return impl_->error;}catch(const QueryFailure& e){return e.hr;}catch(const std::bad_alloc&){return E_OUTOFMEMORY;}}
HRESULT NativeWorldQueriesDX11::TryGet(std::uint32_t& id,std::uint32_t& fragments)
{try{return impl_->TryGetFrom(impl_->local_pool,id,fragments);}catch(const QueryFailure& e){return e.hr;}}
HRESULT NativeWorldQueriesDX11::TryGetCaster(std::uint32_t& id,std::uint32_t& fragments)
{try{return impl_->TryGetFrom(impl_->pool,id,fragments);}catch(const QueryFailure& e){return e.hr;}}
HRESULT NativeWorldQueriesDX11::DiscardCaster(std::uint32_t& id)
{try{impl_->pool.Discard(id);return S_OK;}catch(const QueryFailure& e){return e.hr;}}
HRESULT NativeWorldQueriesDX11::Discard(std::uint32_t& id)
{try{impl_->local_pool.Discard(id);return S_OK;}catch(const QueryFailure& e){return e.hr;}}
HRESULT NativeWorldQueriesDX11::SynchronizeFrame()
{const HRESULT hr=WaitPreviousFrame();return FAILED(hr)?hr:IssueNextFrameEvent();}
HRESULT NativeWorldQueriesDX11::WaitPreviousFrame()
{try{return impl_->WaitPrevious();}catch(const QueryFailure& e){return e.hr;}}
HRESULT NativeWorldQueriesDX11::IssueNextFrameEvent()
{try{return impl_->IssueNext();}catch(const QueryFailure& e){return e.hr;}}
void NativeWorldQueriesDX11::SetWaitSleep(std::uint32_t value){impl_->wait_sleep=value;}
NativeWorldQueriesDX11::Statistics NativeWorldQueriesDX11::ReadStatistics()const
{return {impl_->pool.queries+impl_->local_pool.queries,impl_->pool.culled+impl_->local_pool.culled,impl_->polls,impl_->timeouts};}
const char* NativeWorldQueriesDX11::LastDiagnostic()const{return impl_->diagnostic;}
