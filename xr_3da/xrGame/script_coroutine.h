#pragma once

#include <lua.hpp>

namespace game_lua
{
inline lua_State* create_thread(lua_State* owner, int& reference)
{
    // Luabind maintains its own numeric registry slots. Lua references in this
    // private table have an independent free list.
    lua_getfield(owner, LUA_REGISTRYINDEX, "xrGame.script_threads");
    if (lua_isnil(owner, -1)) {
        lua_pop(owner, 1);
        lua_newtable(owner);
        lua_pushvalue(owner, -1);
        lua_setfield(owner, LUA_REGISTRYINDEX, "xrGame.script_threads");
    }
    lua_State* thread = lua_newthread(owner);
    reference = luaL_ref(owner, -2);
    lua_pop(owner, 1);
    return thread;
}

inline void release_thread(lua_State* owner, int& reference)
{
    if (reference == LUA_NOREF) return;
    lua_getfield(owner, LUA_REGISTRYINDEX, "xrGame.script_threads");
    luaL_unref(owner, -1, reference);
    lua_pop(owner, 1);
    reference = LUA_NOREF;
}
}
