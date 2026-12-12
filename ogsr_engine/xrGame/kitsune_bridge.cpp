////////////////////////////////////////////////////////////////////////////
//  Kitsune X-Ray Engine: live bridge with Kitsune X-Ray Studio
//
//  * Calls kxr_bridge.engine_tick() every 100 ms from the game loop, in the
//    main menu as well as on a level, so Studio and Claude can run Lua in the
//    running game without any hook in bind_stalker.
//  * Console commands:
//      kxr_lua <code>        run Lua in the game (helpers from kxr_bridge)
//      kxr_reload <script>   reload a script module without restarting
//      kxr_status            print bridge state
//  * Sets the Lua global KITSUNE_ENGINE so scripts can detect this engine.
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "ai_space.h"
#include "script_engine.h"
#include "../xr_3da/xr_ioconsole.h"
#include "../xr_3da/xr_ioc_cmd.h"
#include "kitsune_tools.h"

#define KITSUNE_ENGINE_VERSION "1.0"

namespace kitsune
{
static bool s_checked = false;
static bool s_has_script = false;
static bool s_marked = false;
static u32 s_last_tick = 0;
static u32 s_errors = 0;

static bool bridge_script_present()
{
    if (!s_checked)
    {
        s_checked = true;
        s_has_script = !!FS.exist("$game_scripts$", "kxr_bridge.script");
        Msg("* [Kitsune] X-Ray Engine %s, bridge script: %s", KITSUNE_ENGINE_VERSION, s_has_script ? "kxr_bridge.script" : "not found");
    }
    return s_has_script;
}

static void mark_engine()
{
    if (s_marked)
        return;
    lua_State* L = ai().script_engine().lua();
    if (!L)
        return;
    lua_pushstring(L, KITSUNE_ENGINE_VERSION);
    lua_setfield(L, LUA_GLOBALSINDEX, "KITSUNE_ENGINE");
    s_marked = true;
}

// Calls kxr_bridge.<fn>(arg) through a protected Lua call, so that a broken
// bridge script can never take the game down.
static bool call_bridge(const char* fn, const char* arg)
{
    if (!bridge_script_present())
        return false;
    lua_State* L = ai().script_engine().lua();
    if (!L)
        return false;
    mark_engine();

    const int top = lua_gettop(L);
    // make sure the module is loaded (the engine loads modules on first access)
    luabind::object dummy;
    string128 full;
    xr_sprintf(full, "kxr_bridge.%s", fn);
    if (!ai().script_engine().function_object(full, dummy))
    {
        lua_settop(L, top);
        return false;
    }
    lua_getfield(L, LUA_GLOBALSINDEX, "kxr_bridge");
    if (!lua_istable(L, -1))
    {
        lua_settop(L, top);
        return false;
    }
    lua_getfield(L, -1, fn);
    if (!lua_isfunction(L, -1))
    {
        lua_settop(L, top);
        return false;
    }
    int nargs = 0;
    if (arg)
    {
        lua_pushstring(L, arg);
        nargs = 1;
    }
    if (lua_pcall(L, nargs, 0, 0) != 0)
    {
        if (s_errors++ < 20)
            Msg("! [Kitsune] kxr_bridge.%s: %s", fn, lua_tostring(L, -1) ? lua_tostring(L, -1) : "?");
    }
    lua_settop(L, top);
    return true;
}

void on_frame(bool loading)
{
    if (loading)
        return;
    tools_tick();
    if (Device.dwTimeGlobal - s_last_tick < 100)
        return;
    s_last_tick = Device.dwTimeGlobal;
    call_bridge("engine_tick", nullptr);
}

// Fallback when the bridge script is not installed: plain Lua in _G
static void run_plain(const char* code)
{
    lua_State* L = ai().script_engine().lua();
    const int top = lua_gettop(L);
    if (luaL_loadbuffer(L, code, xr_strlen(code), "=kxr_lua") != 0)
    {
        Msg("! [kxr_lua] %s", lua_tostring(L, -1));
        lua_settop(L, top);
        return;
    }
    if (lua_pcall(L, 0, LUA_MULTRET, 0) != 0)
    {
        Msg("! [kxr_lua] %s", lua_tostring(L, -1));
        lua_settop(L, top);
        return;
    }
    for (int i = top + 1; i <= lua_gettop(L); ++i)
    {
        const char* s = lua_tostring(L, i);
        Msg("~ [kxr_lua] %s", s ? s : lua_typename(L, lua_type(L, i)));
    }
    lua_settop(L, top);
}
} // namespace kitsune

struct CCC_KxrLua : public IConsole_Command
{
    CCC_KxrLua(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = false; }
    virtual void Execute(LPCSTR args)
    {
        if (!kitsune::call_bridge("console", args))
            kitsune::run_plain(args);
    }
    virtual void Info(TInfo& I) { xr_strcpy(I, "Lua code to run in the game (Kitsune bridge)"); }
};

struct CCC_KxrReload : public IConsole_Command
{
    CCC_KxrReload(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = false; }
    virtual void Execute(LPCSTR args)
    {
        string256 code;
        xr_sprintf(code, "return reload(\"%s\")", args);
        if (!kitsune::call_bridge("console", code))
            Msg("! [kxr_reload] kxr_bridge.script is not installed");
    }
    virtual void Info(TInfo& I) { xr_strcpy(I, "script name to reload in the running game"); }
};

struct CCC_KxrStatus : public IConsole_Command
{
    CCC_KxrStatus(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = true; }
    virtual void Execute(LPCSTR)
    {
        Msg("* [Kitsune] engine %s, bridge script %s, errors %u", KITSUNE_ENGINE_VERSION, kitsune::bridge_script_present() ? "found" : "missing",
            kitsune::s_errors);
    }
};

// Compatibility with mods made for the original engine: the multiplayer variable sv_fraglimit
// does not exist in OGSR, but SoC mods use it with bind_console to get their own hotkeys
// (for example quick slots on F1-F5 and the faction PDA on Home).
static int g_kxr_sv_fraglimit = 10;

void kitsune_register_console_commands()
{
    CMD4(CCC_Integer, "sv_fraglimit", &g_kxr_sv_fraglimit, 0, 100000);
    CMD1(CCC_KxrLua, "kxr_lua");
    CMD1(CCC_KxrReload, "kxr_reload");
    CMD1(CCC_KxrStatus, "kxr_status");
}
