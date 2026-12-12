#pragma once
// Kitsune X-Ray Engine: modding tools shared by the in-game editor (Shift+F10) and Kitsune X-Ray Studio.

namespace kitsune
{
// ---- Lua console ----
struct ConsoleLine
{
    xr_string text;
    u32 color; // ImGui color
};
// Runs Lua in the game (helpers of kxr_bridge.script if it is installed). Returns false on error.
bool lua_eval(const char* code, xr_string& result, xr_string& output);
xr_vector<ConsoleLine>& console_lines();
void console_print(const char* text, u32 color);

// ---- hot reload ----
struct HotReloadState
{
    bool scripts{true};
    bool configs{true};
    u32 reloads{};
    xr_vector<xr_string> log;
};
HotReloadState& hot_reload();
bool reload_script(const char* name, xr_string& msg); // re-executes gamedata\scripts\<name>.script in its namespace
void reload_configs(); // re-reads system.ltx (and everything it includes) into a new pSettings

// ---- Lua debugger ----
struct Breakpoint
{
    xr_string file; // script name without extension, lower case (e.g. "fw_war")
    int line{};
    bool enabled{true};
};
struct DebugFrame
{
    xr_string where; // file:line function
    xr_vector<std::pair<xr_string, xr_string>> locals;
};
struct DebuggerState
{
    xr_vector<Breakpoint> breakpoints;
    bool paused{};
    bool break_on_error{};
    xr_vector<DebugFrame> last_break; // snapshot of the last stop
    xr_string last_where;
    u32 hits{};
};
DebuggerState& debugger();
void debugger_apply(); // installs/removes the hook after the breakpoint list changed; saves dbg_bp.txt
void debugger_set_breakpoint(const char* file, int line, bool on);

// ---- shared ----
xr_string bridge_dir(); // <app data>\kxr\  (Studio exchange folder)
void tools_tick();     // called every frame from the game loop
} // namespace kitsune
