////////////////////////////////////////////////////////////////////////////
//  Kitsune X-Ray Engine: modding tools
//    * Lua console (used by the in-game editor and by Studio)
//    * hot reload of scripts (gamedata\scripts\*.script) and configs (*.ltx)
//    * Lua debugger: breakpoints, step into/over/out, locals, eval.
//      While stopped the game waits for commands from Kitsune X-Ray Studio
//      (files dbg_*.txt in <app data>\kxr\).
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "kitsune_tools.h"
#include "ai_space.h"
#include "script_engine.h"
#include "../xr_3da/xr_ioconsole.h"
#include "luajit.h"

#include <fstream>
#include <sstream>

namespace kitsune
{
////////////////////////////////////////////////////////////////////////////
// helpers
////////////////////////////////////////////////////////////////////////////
xr_string bridge_dir()
{
    string_path p;
    FS.update_path(p, "$app_data_root$", "kxr\\");
    CreateDirectoryA(p, nullptr);
    return p;
}

static bool read_text(const xr_string& path, xr_string& out)
{
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f)
        return false;
    std::stringstream ss;
    ss << f.rdbuf();
    out = ss.str().c_str();
    return true;
}

static void write_text(const xr_string& path, const xr_string& text)
{
    const xr_string tmp = path + ".tmp";
    {
        std::ofstream f(tmp.c_str(), std::ios::binary | std::ios::trunc);
        if (!f)
            return;
        f.write(text.data(), text.size());
    }
    if (!MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
    {
        std::ofstream f(path.c_str(), std::ios::binary | std::ios::trunc);
        f.write(text.data(), text.size());
    }
}

static xr_string lower(xr_string s)
{
    for (auto& c : s)
        c = (char)tolower((unsigned char)c);
    return s;
}

// "@f:\games\stalker\gamedata\scripts\fw_war.script" -> "fw_war"
static xr_string script_name_from_source(const char* src)
{
    if (!src)
        return "";
    const char* s = src;
    if (*s == '@' || *s == '=')
        s++;
    const char* b = s;
    for (const char* p = s; *p; p++)
        if (*p == '\\' || *p == '/')
            b = p + 1;
    xr_string n = b;
    const auto dot = n.rfind('.');
    if (dot != xr_string::npos)
        n.resize(dot);
    return lower(n);
}

static lua_State* L_() { return ai().script_engine().lua(); }

// short text form of the value on top of the stack (does not pop)
static xr_string value_text(lua_State* L, int idx, int depth = 0)
{
    idx = idx < 0 ? lua_gettop(L) + idx + 1 : idx;
    char buf[256];
    switch (lua_type(L, idx))
    {
    case LUA_TNIL: return "nil";
    case LUA_TBOOLEAN: return lua_toboolean(L, idx) ? "true" : "false";
    case LUA_TNUMBER:
        xr_sprintf(buf, "%.14g", lua_tonumber(L, idx));
        return buf;
    case LUA_TSTRING: {
        size_t n = 0;
        const char* s = lua_tolstring(L, idx, &n);
        xr_string r = "\"";
        r.append(s, n > 200 ? 200 : n);
        if (n > 200)
            r += "...";
        return r + "\"";
    }
    case LUA_TTABLE: {
        if (depth >= 1)
        {
            xr_sprintf(buf, "table: %p", lua_topointer(L, idx));
            return buf;
        }
        xr_string r = "{";
        int n = 0;
        lua_pushnil(L);
        while (lua_next(L, idx) != 0)
        {
            if (n++ >= 12)
            {
                r += " ...";
                lua_pop(L, 2);
                break;
            }
            r += n > 1 ? ", " : "";
            if (lua_type(L, -2) == LUA_TSTRING)
                r += lua_tostring(L, -2);
            else
                r += "[" + value_text(L, -2, depth + 1) + "]";
            r += "=" + value_text(L, -1, depth + 1);
            lua_pop(L, 1);
        }
        return r + "}";
    }
    default: {
        if (luaL_callmeta(L, idx, "__tostring"))
        {
            xr_string r = lua_tostring(L, -1) ? lua_tostring(L, -1) : "?";
            lua_pop(L, 1);
            return r;
        }
        xr_sprintf(buf, "%s: %p", lua_typename(L, lua_type(L, idx)), lua_topointer(L, idx));
        return buf;
    }
    }
}

////////////////////////////////////////////////////////////////////////////
// Lua console
////////////////////////////////////////////////////////////////////////////
xr_vector<ConsoleLine>& console_lines()
{
    static xr_vector<ConsoleLine> lines;
    return lines;
}

void console_print(const char* text, u32 color)
{
    auto& l = console_lines();
    l.push_back({text, color});
    if (l.size() > 500)
        l.erase(l.begin(), l.begin() + 100);
}

static bool bridge_function(lua_State* L, const char* fn)
{
    if (!FS.exist("$game_scripts$", "kxr_bridge.script"))
        return false;
    luabind::object dummy;
    string128 full;
    xr_sprintf(full, "kxr_bridge.%s", fn);
    if (!ai().script_engine().function_object(full, dummy))
        return false;
    lua_getfield(L, LUA_GLOBALSINDEX, "kxr_bridge");
    if (!lua_istable(L, -1))
    {
        lua_pop(L, 1);
        return false;
    }
    lua_getfield(L, -1, fn);
    lua_remove(L, -2);
    if (!lua_isfunction(L, -1))
    {
        lua_pop(L, 1);
        return false;
    }
    return true;
}

bool lua_eval(const char* code, xr_string& result, xr_string& output)
{
    lua_State* L = L_();
    if (!L)
    {
        result = "Lua is not running";
        return false;
    }
    const int top = lua_gettop(L);
    bool ok = false;
    // kxr_bridge.console_eval(code) -> ok, result, output (helpers pos(), spawn() ... available)
    if (bridge_function(L, "console_eval"))
    {
        lua_pushstring(L, code);
        if (lua_pcall(L, 1, 3, 0) == 0)
        {
            ok = !!lua_toboolean(L, -3);
            result = lua_tostring(L, -2) ? lua_tostring(L, -2) : "";
            output = lua_tostring(L, -1) ? lua_tostring(L, -1) : "";
        }
        else
            result = lua_tostring(L, -1) ? lua_tostring(L, -1) : "error";
        lua_settop(L, top);
        return ok;
    }
    // plain Lua
    xr_string src = xr_string("return ") + code;
    if (luaL_loadbuffer(L, src.c_str(), src.size(), "=console") != 0)
    {
        lua_settop(L, top);
        if (luaL_loadbuffer(L, code, xr_strlen(code), "=console") != 0)
        {
            result = lua_tostring(L, -1);
            lua_settop(L, top);
            return false;
        }
    }
    if (lua_pcall(L, 0, LUA_MULTRET, 0) != 0)
    {
        result = lua_tostring(L, -1) ? lua_tostring(L, -1) : "error";
        lua_settop(L, top);
        return false;
    }
    for (int i = top + 1; i <= lua_gettop(L); i++)
        result += (i > top + 1 ? "\n" : "") + value_text(L, i);
    lua_settop(L, top);
    return true;
}

////////////////////////////////////////////////////////////////////////////
// hot reload
////////////////////////////////////////////////////////////////////////////
HotReloadState& hot_reload()
{
    static HotReloadState s;
    return s;
}

static void hr_log(const char* fmt, ...)
{
    char buf[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf(buf, sizeof(buf), fmt, a);
    va_end(a);
    Msg("~ [Kitsune] %s", buf);
    auto& l = hot_reload().log;
    l.push_back(buf);
    if (l.size() > 60)
        l.erase(l.begin());
}

static void rescan(LPCSTR alias)
{
    if (!FS.path_exist(alias))
        return;
    FS.get_path(alias)->m_Flags.set(FS_Path::flNeedRescan, TRUE);
    FS.rescan_physical_pathes();
}

bool reload_script(const char* name, xr_string& msg)
{
    rescan("$game_scripts$");
    lua_State* L = L_();
    const int top = lua_gettop(L);
    lua_getfield(L, LUA_GLOBALSINDEX, name);
    const bool loaded = lua_istable(L, -1);
    lua_settop(L, top);
    if (!loaded)
    {
        msg = xr_string(name) + ": not loaded yet, it will be read when first used";
        return true;
    }
    const bool ok = ai().script_engine().process_file(name, true);
    msg = xr_string(name) + (ok ? ": reloaded" : ": reload FAILED (see log)");
    return ok;
}

void reload_configs()
{
    rescan("$game_config$");
    string_path fname;
    FS.update_path(fname, "$game_config$", "system.ltx");
    // the old instance stays alive: objects may still reference its sections
    pSettings = xr_new<CInifile>(fname, TRUE);
    hr_log("configs: system.ltx re-read (applies to objects spawned from now on)");
}

struct FileStamp
{
    u64 time;
    u64 size;
};

static void scan_dir(const xr_string& dir, const char* mask, bool recursive, xr_map<xr_string, FileStamp>& out, const xr_string& prefix = "")
{
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do
    {
        if (fd.cFileName[0] == '.')
            continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            if (recursive)
                scan_dir(dir + fd.cFileName + "\\", mask, true, out, prefix + fd.cFileName + "\\");
            continue;
        }
        xr_string n = lower(fd.cFileName);
        if (n.size() < strlen(mask) || n.compare(n.size() - strlen(mask), strlen(mask), mask) != 0)
            continue;
        out[prefix + n] = {(u64(fd.ftLastWriteTime.dwHighDateTime) << 32) | fd.ftLastWriteTime.dwLowDateTime,
                           (u64(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow};
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

static void hot_reload_tick()
{
    static u32 next = 0;
    if (Device.dwTimeGlobal < next)
        return;
    next = Device.dwTimeGlobal + 1000;

    auto& st = hot_reload();
    static xr_map<xr_string, FileStamp> scripts, configs;
    static bool first = true;

    if (st.scripts && FS.path_exist("$game_scripts$"))
    {
        xr_map<xr_string, FileStamp> now;
        scan_dir(FS.get_path("$game_scripts$")->m_Path, ".script", false, now);
        if (!first)
            for (const auto& [n, s] : now)
            {
                auto it = scripts.find(n);
                if (it != scripts.end() && (it->second.time != s.time || it->second.size != s.size))
                {
                    xr_string name = n.substr(0, n.size() - 7), msg;
                    reload_script(name.c_str(), msg);
                    st.reloads++;
                    hr_log("script %s", msg.c_str());
                }
            }
        scripts = std::move(now);
    }
    if (st.configs && FS.path_exist("$game_config$"))
    {
        xr_map<xr_string, FileStamp> now;
        scan_dir(FS.get_path("$game_config$")->m_Path, ".ltx", true, now);
        bool changed = false;
        if (!first)
            for (const auto& [n, s] : now)
            {
                auto it = configs.find(n);
                if (it == configs.end() || it->second.time != s.time || it->second.size != s.size)
                {
                    hr_log("config changed: %s", n.c_str());
                    changed = true;
                }
            }
        configs = std::move(now);
        if (changed)
        {
            reload_configs();
            st.reloads++;
        }
    }
    first = false;
}

////////////////////////////////////////////////////////////////////////////
// Lua debugger
////////////////////////////////////////////////////////////////////////////
DebuggerState& debugger()
{
    static DebuggerState s;
    return s;
}

enum class StepMode
{
    None,
    Into,
    Over,
    Out
};
static StepMode s_step = StepMode::None;
static int s_step_depth = 0;
static bool s_hook_installed = false;
static xr_unordered_map<const void*, xr_string> s_source_names;

static int stack_depth(lua_State* L)
{
    lua_Debug ar;
    int d = 0;
    while (lua_getstack(L, d, &ar))
        d++;
    return d;
}

static void build_snapshot(lua_State* L, xr_vector<DebugFrame>& frames)
{
    frames.clear();
    lua_Debug ar;
    for (int level = 0; level < 12 && lua_getstack(L, level, &ar); level++)
    {
        lua_getinfo(L, "Snl", &ar);
        DebugFrame f;
        char buf[512];
        xr_sprintf(buf, "%s:%d %s", script_name_from_source(ar.source).c_str(), ar.currentline, ar.name ? ar.name : (ar.what ? ar.what : ""));
        f.where = buf;
        if (level < 3)
            for (int i = 1; i < 60; i++)
            {
                const char* name = lua_getlocal(L, &ar, i);
                if (!name)
                    break;
                if (name[0] != '(')
                    f.locals.push_back({name, value_text(L, -1)});
                lua_pop(L, 1);
            }
        frames.push_back(std::move(f));
    }
}

static xr_string snapshot_text(bool paused)
{
    auto& d = debugger();
    xr_string t = xr_string("paused=") + (paused ? "1" : "0") + "\r\nwhere=" + d.last_where + "\r\n";
    for (const auto& f : d.last_break)
    {
        t += "--frame-- " + f.where + "\r\n";
        for (const auto& [n, v] : f.locals)
            t += "  " + n + " = " + v + "\r\n";
    }
    return t;
}

// evaluates an expression in the scope of the stopped function (locals, upvalues, its environment)
static xr_string eval_in_frame(lua_State* L, const xr_string& expr)
{
    lua_Debug ar;
    if (!lua_getstack(L, 0, &ar))
        return "no frame";
    const int top = lua_gettop(L);
    lua_newtable(L); // env
    const int env = lua_gettop(L);
    lua_getinfo(L, "f", &ar); // function
    const int fn = lua_gettop(L);
    for (int i = 1;; i++) // upvalues
    {
        const char* name = lua_getupvalue(L, fn, i);
        if (!name)
            break;
        if (*name)
            lua_setfield(L, env, name);
        else
            lua_pop(L, 1);
    }
    for (int i = 1;; i++) // locals (override upvalues)
    {
        const char* name = lua_getlocal(L, &ar, i);
        if (!name)
            break;
        if (name[0] != '(')
            lua_setfield(L, env, name);
        else
            lua_pop(L, 1);
    }
    lua_newtable(L); // metatable: fall back to the function's environment
    lua_getfenv(L, fn);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, env);

    xr_string src = "return " + expr;
    if (luaL_loadbuffer(L, src.c_str(), src.size(), "=eval") != 0)
    {
        lua_pop(L, 1);
        if (luaL_loadbuffer(L, expr.c_str(), expr.size(), "=eval") != 0)
        {
            xr_string e = lua_tostring(L, -1);
            lua_settop(L, top);
            return "error: " + e;
        }
    }
    lua_pushvalue(L, env);
    lua_setfenv(L, -2);
    const int base = lua_gettop(L) - 1;
    // no hook while evaluating
    lua_Hook h = lua_gethook(L);
    const int mask = lua_gethookmask(L), count = lua_gethookcount(L);
    lua_sethook(L, nullptr, 0, 0);
    xr_string res;
    if (lua_pcall(L, 0, LUA_MULTRET, 0) != 0)
        res = xr_string("error: ") + (lua_tostring(L, -1) ? lua_tostring(L, -1) : "?");
    else
        for (int i = base + 1; i <= lua_gettop(L); i++)
            res += (i > base + 1 ? ", " : "") + value_text(L, i);
    lua_sethook(L, h, mask, count);
    lua_settop(L, top);
    return res.empty() ? "nil" : res;
}

static void debugger_pause(lua_State* L, const char* why)
{
    auto& d = debugger();
    d.hits++;
    build_snapshot(L, d.last_break);
    d.last_where = d.last_break.empty() ? why : d.last_break.front().where;
    Msg("~ [Kitsune debugger] stop: %s (%s)", d.last_where.c_str(), why);

    const xr_string dir = bridge_dir();
    write_text(dir + "dbg_state.txt", snapshot_text(true));
    DeleteFileA((dir + "dbg_cmd.txt").c_str());
    d.paused = true;
    s_step = StepMode::None;

    // the game waits here; Kitsune X-Ray Studio sends commands through dbg_cmd.txt
    const u32 started = GetTickCount();
    xr_string last_id;
    while (d.paused)
    {
        Sleep(30);
        MSG msg;
        while (PeekMessage(&msg, nullptr, WM_PAINT, WM_PAINT, PM_REMOVE)) // keep the window painted
            DispatchMessage(&msg);
        xr_string cmd;
        if (!read_text(dir + "dbg_cmd.txt", cmd) || cmd.empty())
        {
            if (GetTickCount() - started > 30 * 60 * 1000) // safety: 30 minutes
                break;
            continue;
        }
        // "id:<n>\r\n<command> [argument]"
        xr_string id = cmd.substr(0, cmd.find('\n'));
        if (id == last_id)
            continue;
        last_id = id;
        xr_string body = cmd.find('\n') != xr_string::npos ? cmd.substr(cmd.find('\n') + 1) : "";
        while (!body.empty() && (body.back() == '\r' || body.back() == '\n'))
            body.pop_back();
        xr_string verb = body.substr(0, body.find(' ')), arg = body.find(' ') != xr_string::npos ? body.substr(body.find(' ') + 1) : "";
        xr_string reply;
        if (verb == "continue")
            d.paused = false;
        else if (verb == "step_into")
            s_step = StepMode::Into, d.paused = false;
        else if (verb == "step_over")
            s_step = StepMode::Over, s_step_depth = stack_depth(L), d.paused = false;
        else if (verb == "step_out")
            s_step = StepMode::Out, s_step_depth = stack_depth(L), d.paused = false;
        else if (verb == "eval")
            reply = eval_in_frame(L, arg);
        write_text(dir + "dbg_reply.txt", id + "\r\n" + reply);
    }
    d.paused = false;
    write_text(dir + "dbg_state.txt", snapshot_text(false));
    // do not let the long stop count as frame time
    Device.dwTimeDelta = 0;
}

static void debug_hook(lua_State* L, lua_Debug* ar)
{
    if (ar->event != LUA_HOOKLINE)
        return;
    auto& d = debugger();
    if (s_step != StepMode::None)
    {
        const int depth = stack_depth(L);
        if (s_step == StepMode::Into || (s_step == StepMode::Over && depth <= s_step_depth) || (s_step == StepMode::Out && depth < s_step_depth))
        {
            debugger_pause(L, "step");
            return;
        }
    }
    bool any = false;
    for (const auto& b : d.breakpoints)
        if (b.enabled && b.line == ar->currentline)
        {
            any = true;
            break;
        }
    if (!any)
        return;
    lua_getinfo(L, "S", ar);
    auto it = s_source_names.find(ar->source);
    if (it == s_source_names.end())
        it = s_source_names.emplace(ar->source, script_name_from_source(ar->source)).first;
    for (const auto& b : d.breakpoints)
        if (b.enabled && b.line == ar->currentline && b.file == it->second)
        {
            debugger_pause(L, "breakpoint");
            return;
        }
}

static void save_breakpoints()
{
    xr_string t;
    for (const auto& b : debugger().breakpoints)
    {
        char buf[300];
        xr_sprintf(buf, "%s%s:%d\r\n", b.enabled ? "" : "-", b.file.c_str(), b.line);
        t += buf;
    }
    write_text(bridge_dir() + "dbg_bp.txt", t);
}

void debugger_apply()
{
    lua_State* L = L_();
    if (!L)
        return;
    bool any = false;
    for (const auto& b : debugger().breakpoints)
        any |= b.enabled;
    if (any && !s_hook_installed)
    {
        // JIT-compiled code does not call hooks: interpreter only while debugging
        luaJIT_setmode(L, 0, LUAJIT_MODE_ENGINE | LUAJIT_MODE_FLUSH);
        luaJIT_setmode(L, 0, LUAJIT_MODE_ENGINE | LUAJIT_MODE_OFF);
        lua_sethook(L, debug_hook, LUA_MASKLINE, 0);
        s_hook_installed = true;
        Msg("~ [Kitsune debugger] on (JIT off)");
    }
    else if (!any && s_hook_installed)
    {
        lua_sethook(L, nullptr, 0, 0);
        luaJIT_setmode(L, 0, LUAJIT_MODE_ENGINE | LUAJIT_MODE_ON);
        s_hook_installed = false;
        Msg("~ [Kitsune debugger] off (JIT on)");
    }
    save_breakpoints();
}

void debugger_set_breakpoint(const char* file, int line, bool on)
{
    auto& bps = debugger().breakpoints;
    const xr_string f = script_name_from_source(file);
    for (auto it = bps.begin(); it != bps.end(); ++it)
        if (it->file == f && it->line == line)
        {
            if (!on)
                bps.erase(it);
            else
                it->enabled = true;
            debugger_apply();
            return;
        }
    if (on)
        bps.push_back({f, line, true});
    debugger_apply();
}

// Studio writes dbg_bp.txt: one "file:line" per line ("-file:line" = disabled)
static void debugger_poll_file()
{
    static u32 next = 0;
    static FILETIME last{};
    if (Device.dwTimeGlobal < next)
        return;
    next = Device.dwTimeGlobal + 500;
    const xr_string path = bridge_dir() + "dbg_bp.txt";
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &fa))
        return;
    if (CompareFileTime(&fa.ftLastWriteTime, &last) == 0)
        return;
    last = fa.ftLastWriteTime;
    xr_string text;
    if (!read_text(path, text))
        return;
    xr_vector<Breakpoint> bps;
    std::istringstream in(text.c_str());
    std::string line;
    while (std::getline(in, line))
    {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        bool en = true;
        if (!line.empty() && line[0] == '-')
            en = false, line.erase(0, 1);
        const auto c = line.rfind(':');
        if (c == std::string::npos)
            continue;
        bps.push_back({script_name_from_source(line.substr(0, c).c_str()), atoi(line.c_str() + c + 1), en});
    }
    debugger().breakpoints = bps;
    debugger_apply();
    // dbg_bp.txt was just rewritten by debugger_apply: remember its new time
    if (GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &fa))
        last = fa.ftLastWriteTime;
}

////////////////////////////////////////////////////////////////////////////
void tools_tick()
{
    if (!g_pGameLevel && !ai().get_alife())
    {
        // main menu: only breakpoints file, no reload of scripts that are not loaded
    }
    hot_reload_tick();
    debugger_poll_file();
}
} // namespace kitsune
