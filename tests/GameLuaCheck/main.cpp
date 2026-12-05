#include "xrCore/xrCore.h"
#include <lua.hpp>
#include <luabind/luabind.hpp>
#include <luabind/functor.hpp>
#include <luabind/adopt_policy.hpp>
#include <luabind/out_value_policy.hpp>
#include <xr_luabind_string.h>
#include "script_storage.h"
#include "script_coroutine.h"
#include "doug_lea_memory_allocator.h"

class GameStorage : public CScriptStorage
{
public:
    using CScriptStorage::reinit;
};

namespace
{
int destroyed;
struct Token
{
    int number() const { return 73; }
    ~Token() { ++destroyed; }
};

Token* give_token() { return luabind::luabind_new<Token>(); }
Token* borrow_token() { static Token token; return &token; }
int invoke(luabind::functor<int> callback, int value) { return int(callback(value)) + 1; }
int test_time() { return 1000; }

xr_string take_string(const xr_string& input, xr_string& output)
{
    xr_string before = output;
    output = input;
    return before;
}

bool run(lua_State* L, const char* text)
{
    if (!luaL_dostring(L, text)) return true;
    fprintf(stderr, "%s\n", lua_tostring(L, -1));
    lua_pop(L, 1);
    return false;
}

bool load(GameStorage& storage, const char* file, const char* name)
{
    string_path path;
    FS.update_path(path, "$game_scripts$", file);
    if (storage.load_file_into_namespace(path, name) && storage.namespace_loaded(name))
        return true;
    fprintf(stderr, "game script load failed: %s (%s)\n", path, name);
    if (IReader* file = FS.r_open(path)) {
        const int top = lua_gettop(storage.lua());
        if (!storage.load_buffer(storage.lua(), static_cast<const char*>(file->pointer()), file->length(), path, name)
            || lua_pcall(storage.lua(), 0, 0, 0))
            fprintf(stderr, "%s\n", lua_tostring(storage.lua(), -1));
        lua_settop(storage.lua(), top);
        FS.r_close(file);
    }
    return false;
}

bool check_allocator(lua_State* L)
{
    void* context = nullptr;
    lua_Alloc allocate = lua_getallocf(L, &context);
    const size_t before = dlmallinfo().uordblks;
    const size_t size = 8192;
    void* block = allocate(context, nullptr, 0, size);
    if (!block) return false;
    memset(block, 0xa5, size);
    const size_t during = dlmallinfo().uordblks;
    allocate(context, block, size, 0);
    printf("game_allocator=dlmalloc size=%zu delta=%zu\n", size, during-before);
    return during >= before && during-before >= size && dlmallinfo().uordblks == before;
}

bool check_namespaces(GameStorage& storage, bool strict)
{
    lua_State* L = storage.lua();
    const int top = lua_gettop(L);
    // The production script uses _G explicitly and can run under both game headers.
    if (!load(storage, "news_manager.script", "game.news_manager") ||
        !storage.object("game.news_manager", "send_tip", LUA_TFUNCTION) ||
        !run(L, "assert(game.news_manager.send_tip(nil,nil)==false and rawget(_G,'send_tip')==nil)"))
        return false;
    const char* empty = "";
    if (!storage.load_buffer(L, empty, 0, "@empty", "empty_script") || lua_pcall(L, 0, 0, 0))
        return false;
    lua_getglobal(L, "empty_script");
    const bool inherits_globals = lua_getmetatable(L, -1) != 0;
    if (strict == inherits_globals) return false;
    lua_settop(L, top);
    string_path bad;
    FS.update_path(bad, "$game_scripts$", "test_error.script");
    if (storage.load_file_into_namespace(bad, "bad_script") || lua_gettop(L) != top)
        return false;
    FS.update_path(bad, "$game_scripts$", "test_syntax.script");
    return !storage.load_file_into_namespace(bad, "bad_syntax") && lua_gettop(L) == top;
}

bool check_script(GameStorage& storage, bool jit_on)
{
    lua_State* L = storage.lua();
    luabind::open(L);
    luabind::module(L)[
        luabind::class_<Token>("Token").def("number", &Token::number),
        luabind::def("give_token", give_token, luabind::adopt<0>()),
        luabind::def("borrow_token", borrow_token),
        luabind::def("time_global", test_time),
        luabind::def("take_string", take_string, luabind::out_value<2>()),
        luabind::def("invoke", invoke)
    ];
    if (!run(L, "assert(io==nil and os==nil and package==nil and type(coroutine.yield)=='function')"))
        return false;
    lua_getglobal(L, "jit");
    if (jit_on != !lua_isnil(L, -1)) return false;
    lua_pop(L, 1);
    // Access the already initialized jit library even when the game hides it with -nojit.
    lua_getfield(L, LUA_REGISTRYINDEX, "_LOADED");
    lua_getfield(L, -1, "jit");
    lua_setglobal(L, "probe_jit");
    lua_pop(L, 1);
    lua_getfield(L, LUA_REGISTRYINDEX, "_PRELOAD");
    lua_getfield(L, -1, "jit.util");
    if (lua_pcall(L, 0, 1, 0)) return false;
    lua_setglobal(L, "trace_util");
    lua_pop(L, 1);
    lua_pushboolean(L, jit_on);
    lua_setglobal(L, "expected_jit");
    if (!run(L, R"(
        assert(probe_jit.arch=='x64' and probe_jit.status()==expected_jit)
        level = {get_time_days=function() return 3 end, get_time_hours=function() return 7 end,
                 get_time_minutes=function() return 14 end}
    )")) return false;
    if (!load(storage, "news_main.script", "news_main") ||
        !load(storage, "news_main_data.script", "news_main_data")) return false;
    if (!run(L, R"(
        assert(news_main.game_minutes()==4754)
        assert(news_main_data.isIsolatedLevel("l04u_labx18"))
        assert(not news_main_data.isIsolatedLevel("l01_escape"))
        assert(rawget(_G, "game_minutes")==nil)
        local long = string.rep("u", 128) .. string.char(0, 255)
        local before, after = take_string(long, "seed")
        assert(before == "seed" and after == long)
        before, after = take_string("", long)
        assert(before == long and after == "")
        assert(invoke(function(n) return n + news_main.game_minutes() end, 5)==4760)
        local token = give_token()
        assert(token:number()==73)
        assert(borrow_token():number()==73)
        token = nil
        collectgarbage("collect")
        trace_sources = {}
        function record_trace(event, tr, fn)
            if event=="start" then trace_sources[tr]=trace_util.funcinfo(fn).source end
        end
        probe_jit.attach(record_trace, "trace")
        if expected_jit then probe_jit.opt.start("hotloop=2", "hotexit=2") end
    )")) return false;
    // A hot entry from C makes the trace start inside the unmodified game function.
    lua_getglobal(L, "news_main");
    lua_getfield(L, -1, "game_minutes");
    for (unsigned call = 0; call < 1200; ++call) {
        lua_pushvalue(L, -1);
        if (lua_pcall(L, 0, 1, 0) || lua_tointeger(L, -1) != 4754) return false;
        lua_pop(L, 1);
    }
    lua_pop(L, 2);
    if (!run(L, R"(
        probe_jit.attach(record_trace)
        materialized, all_traces = 0, 0
        for i=1,1000 do
            if not trace_util.traceinfo(i) then break end
            all_traces = all_traces+1
            if trace_sources[i] and string.find(trace_sources[i], "news_main.script", 1, true) then
                local code = trace_util.tracemc(i)
                assert(type(code)=="string" and #code>0)
                materialized = materialized+#code
            end
        end
        assert((expected_jit and materialized>0) or (not expected_jit and all_traces==0),
               "unexpected native code bytes "..materialized.." traces "..all_traces)
    )")) return false;
    lua_getglobal(L, "materialized");
    lua_getglobal(L, "all_traces");
    printf("game_function=news_main.game_minutes calls=1200 minutes=4754 jit=%d native_bytes=%d traces=%d\n",
           jit_on, int(lua_tointeger(L, -2)), int(lua_tointeger(L, -1)));
    lua_pop(L, 2);
    // Inspect the VM ABI without adding FFI to the set of gameplay libraries.
    lua_pushcfunction(L, luaopen_ffi);
    if (lua_pcall(L, 0, 1, 0)) return false;
    lua_getfield(L, -1, "abi");
    lua_pushliteral(L, "gc64");
    if (lua_pcall(L, 1, 1, 0) || !lua_toboolean(L, -1)) return false;
    lua_pop(L, 2);
    printf("gc64=1 lua_cpp_lua=4760 owned_and_borrowed=pass\n");
    return true;
}

bool check_threads(GameStorage& storage)
{
    lua_State* L = storage.lua();
    const int top = lua_gettop(L);
    if (!run(L, "weak_threads=setmetatable({}, {__mode='v'})")) return false;
    int reference = LUA_NOREF;
    lua_State* thread = game_lua::create_thread(L, reference);
    lua_getglobal(L, "weak_threads");
    lua_pushthread(thread);
    lua_xmove(thread, L, 1);
    lua_rawseti(L, -2, 1);
    lua_pop(L, 1);
    const char* body = "local v=5; coroutine.yield(); result=invoke(function(x) return x*3 end,v); coroutine.yield(); error('thread check')";
    if (!storage.load_buffer(thread, body, strlen(body), "@_thread_main")) return false;
    bool ok = lua_resume(thread, 0) == LUA_YIELD && lua_status(thread)==LUA_YIELD && lua_gettop(thread)==0;
    lua_gc(L, LUA_GCCOLLECT, 0);
    ok = ok && run(L, "assert(weak_threads[1])") && lua_resume(thread, 0)==LUA_YIELD &&
        run(L, "assert(result==16)") && lua_resume(thread, 0)==LUA_ERRRUN &&
        lua_isstring(thread, -1) && strstr(lua_tostring(thread, -1), "thread check");
    game_lua::release_thread(L, reference);
    lua_gc(L, LUA_GCCOLLECT, 0);
    ok = ok && reference == LUA_NOREF && run(L, "collectgarbage('collect'); assert(weak_threads[1]==nil)") && lua_gettop(L)==top;
    thread = game_lua::create_thread(L, reference);
    const char* finish = "coroutine.yield()";
    ok = ok && storage.load_buffer(thread, finish, strlen(finish), "@_thread_finish") &&
        lua_resume(thread, 0)==LUA_YIELD && lua_resume(thread, 0)==0 && lua_gettop(thread)==0;
    game_lua::release_thread(L, reference);
    if (ok) printf("threads=pass first_yields=2 second_yields=1 resumed_value=16 collected_after_release=1\n");
    return ok;
}
}

int main()
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    Core._initialize("game_lua_check", nullptr, TRUE, "fsgame.ltx");
    const bool jit_on = !strstr(Core.Params, "-nojit");
    bool ok = true;
    {
        GameStorage storage;
        for (int cycle = 1; cycle <= 2 && ok; ++cycle) {
            storage.reinit();
            if (!storage.lua()) { ok = false; break; }
            const int top = lua_gettop(storage.lua());
            const bool strict = strstr(Core.Params, "-_g") != nullptr;
            ok = top == 0 && check_allocator(storage.lua()) && check_namespaces(storage, strict);
            if (ok && !strict)
                ok = check_script(storage, jit_on) && destroyed == cycle && check_threads(storage);
            ok = ok && lua_gettop(storage.lua()) == top;
            printf("cycle=%d strict=%d ownership_destructors=%d complete=%d\n", cycle, strict, destroyed, ok);
        }
    }
    Core._destroy();
    return ok ? 0 : 1;
}
