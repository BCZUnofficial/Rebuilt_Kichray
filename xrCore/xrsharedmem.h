#ifndef xrsharedmemH	
#define xrsharedmemH
#pragma once

#pragma pack(push,4)
//////////////////////////////////////////////////////////////////////////
#pragma warning(disable : 4200)
struct		XRCORE_API	smem_value
{
	LONG					dwReference		;
	u32					dwCRC			;
	u32					dwLength		;
	u32					_align_16		;
	u8					value		[]	;

	LONG reference_count() { return InterlockedCompareExchange(&dwReference, 0, 0); }
};
// generic predicate for "less"
IC bool					smem_sort		(const smem_value* A, const smem_value* B)	{
	if (A->dwCRC < B->dwCRC)			return		true;
	if (A->dwCRC > B->dwCRC)			return		false;
	if (A->dwLength < B->dwLength)		return		true;
	if (A->dwLength > B->dwLength)		return		false;
	return	memcmp(A->value,B->value,A->dwLength)<0;
};

// predicate for insertion - just a quick estimate
IC bool					smem_search		(const smem_value* A, const smem_value* B)	{
	if (A->dwCRC < B->dwCRC)			return		true;
	if (A->dwCRC > B->dwCRC)			return		false;
	return	A->dwLength < B->dwLength;
};

// predicate for exact (byte level) comparition
IC bool					smem_equal		(const smem_value* A, u32 dwCRC, u32 dwLength, u8* ptr)
{
	if (A->dwCRC !=		dwCRC)			return		false;
	if (A->dwLength !=	dwLength)		return		false;
	return	0==memcmp(A->value,ptr,dwLength);
};
#pragma warning(default : 4200)

//////////////////////////////////////////////////////////////////////////
class		XRCORE_API	smem_container
{
private:
	typedef xr_vector<smem_value*>		cdb;
	xrCriticalSection					cs;
	cdb									container;
	smem_value* find_or_insert(u32 dwCRC, u32 dwLength, void* ptr, bool retain);
public:
	// dock is the legacy, unretained API. New handles use acquire.
	smem_value* dock(u32 dwCRC, u32 dwLength, void* ptr);
	smem_value* acquire(u32 dwCRC, u32 dwLength, void* ptr);
	void				clean			();
	void				dump			();
	u32					stat_economy	();
#ifdef PROFILE_CRITICAL_SECTIONS
						smem_container	():cs(MUTEX_PROFILE_ID(smem_container)){}
#endif // PROFILE_CRITICAL_SECTIONS
						~smem_container	();
};
XRCORE_API	extern		smem_container*	g_pSharedMemoryContainer;

//////////////////////////////////////////////////////////////////////////
template <class T>
class					ref_smem
{
private:
	smem_value*			p_;
protected:
	// ref-counting
	void _dec()
	{
		smem_value* previous = p_;
		p_ = 0;
		if (previous) InterlockedDecrement(&previous->dwReference);
	}
public:
	void _set(ref_smem const& rhs)
	{
		smem_value* retained = rhs.p_;
		if (retained) InterlockedIncrement(&retained->dwReference);
		_dec();
		p_ = retained;
	}
	const smem_value*	_get		()	const						{	return p_;																					}
public:
	// construction
	ref_smem			()											{	p_ = 0;														}
	ref_smem			(ref_smem<T> const &rhs)					{	p_ = 0;	_set(rhs);											}
	~ref_smem			()											{	_dec();														}

	void				create		(u32 dwCRC, u32 dwLength, T* ptr)
	{
		smem_value* retained = g_pSharedMemoryContainer->acquire(dwCRC, dwLength*sizeof(T), ptr);
		_dec();
		p_ = retained;
	}

	// assignment & accessors
	ref_smem<T>&		operator=	(ref_smem<T> const &rhs)		{	_set(rhs);	return (ref_smem<T>&)*this;						}
	T*					operator*	() const						{	return p_?(T*)p_->value:0;									}
	bool				operator!	() const						{	return p_ == 0;												}
	T&					operator[]	(size_t id)						{	return ((T*)(p_->value))[id];								}
const T&				operator[]	(size_t id)	const				{	return ((T*)(p_->value))[id];								}
	// misc func
	u32					size		()								{	if (0==p_) return 0; else return p_->dwLength/sizeof(T);	}
	void				swap		(ref_smem<T> & rhs)				{	smem_value* tmp = p_; p_ = rhs.p_; rhs.p_ = tmp;			}
	bool				equal		(ref_smem<T> & rhs)				{	return p_ == rhs.p_;										}
	u32					ref_count	()								{	if (0==p_) return 0; else return p_->reference_count();			}
};

// res_ptr == res_ptr
// res_ptr != res_ptr
// const res_ptr == ptr
// const res_ptr != ptr
// ptr == const res_ptr
// ptr != const res_ptr
// res_ptr < res_ptr
// res_ptr > res_ptr
template<class T>
IC bool operator	==	(ref_smem<T> const & a, ref_smem<T> const & b)	{ return a._get() == b._get();	}
template<class T>
IC bool operator	!=	(ref_smem<T> const & a, ref_smem<T> const & b)	{ return a._get() != b._get();	}
template<class T>
IC bool operator	<	(ref_smem<T> const & a, ref_smem<T> const & b)	{ return a._get() <  b._get();	}
template<class T>
IC bool operator	>	(ref_smem<T> const & a, ref_smem<T> const & b)	{ return a._get() >  b._get();	}

// externally visible standart functionality
template<class T>
IC void swap			(ref_smem<T> & lhs, ref_smem<T> & rhs)			{ lhs.swap(rhs);				}

#pragma pack(pop)

#endif
