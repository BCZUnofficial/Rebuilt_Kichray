#pragma once

// SoC uses xalloc<char> for xr_string. It has Lua string semantics,
// independently of the allocator used by the Luabind DLL internally.
namespace luabind::detail
{
    struct xr_string_converter
    {
        template<typename Decorated>
        static int match(lua_State* state, Decorated, int index)
        {
            return lua_type(state, index) == LUA_TSTRING ? 0 : -1;
        }

        template<typename Decorated>
        xr_string apply(lua_State* state, Decorated, int index)
        {
            size_t length = 0;
            const char* text = lua_tolstring(state, index, &length);
            return text ? xr_string(text, length) : xr_string();
        }

        void apply(lua_State* state, const xr_string& text)
        {
            lua_pushlstring(state, text.data(), text.size());
        }

        template<typename Decorated>
        void converter_postcall(lua_State*, Decorated, int) {}
    };

    template<Direction Dir>
    struct default_policy::generate_converter<xr_string, Dir> { using type = xr_string_converter; };
    template<Direction Dir>
    struct default_policy::generate_converter<const xr_string, Dir> { using type = xr_string_converter; };
    template<Direction Dir>
    struct default_policy::generate_converter<const xr_string&, Dir> { using type = xr_string_converter; };
}
