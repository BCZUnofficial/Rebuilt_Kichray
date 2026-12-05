////////////////////////////////////////////////////////////////////////////
//	Module 		: pch_script.h
//	Created 	: 23.05.2007
//  Modified 	: 23.05.2007
//	Author		: Dmitriy Iassenev
//	Description : precompiled header for lua and luabind users
////////////////////////////////////////////////////////////////////////////

#ifndef PCH_SCRIPT_H
#define PCH_SCRIPT_H

#ifdef GAME_LUA_CORE_HOST
#include "xrCore/xrCore.h"
#else
#include "stdafx.h"
#endif

//#pragma warning(disable:4244)
//#pragma warning(disable:4995)
//#pragma warning(disable:4530)
//#pragma warning(disable:4267)

extern "C" {
	#include <lua.h>
	#include <lualib.h>
	#include <lauxlib.h>
	#include <luajit.h>
};

#pragma warning(push)
#pragma warning(disable:4995)
#include <luabind/luabind.hpp>
#pragma warning(pop)

#include <luabind/object.hpp>
#include <luabind/functor.hpp>
#include <luabind/operator.hpp>
#include <luabind/adopt_policy.hpp>
#include <luabind/return_reference_to_policy.hpp>
#include <luabind/out_value_policy.hpp>
#include <luabind/iterator_policy.hpp>

#ifdef _WIN64
#include <xr_luabind_string.h>
#endif

// Win32 Luabind takes a boost::arg, while the x64 binding takes a template index.
#ifndef _WIN64
namespace luabind
{
    template<int N> auto adopt() { return adopt(boost::arg<N>()); }
    template<int N> auto out_value() { return out_value(boost::arg<N>()); }
    template<int N> auto pure_out_value() { return pure_out_value(boost::arg<N>()); }
    template<int N> auto return_reference_to() { return return_reference_to(boost::arg<N>()); }
}
#endif

// The legacy class builder mutates in place. The x64 builder transfers ownership
// of the registration through enum_ and into module().
#ifdef _WIN64
template<typename T> T lua_registration(T& binding) { return std::move(binding); }
#define XR_LUA_EXTEND(binding) binding = lua_registration(binding)
#else
template<typename T> T& lua_registration(T& binding) { return binding; }
#define XR_LUA_EXTEND(binding) binding
#endif

#endif // PCH_SCRIPT_H