#pragma once
#include "embedded_editor_window.h"

// Kitsune X-Ray Engine: windows of the in-game editor (Shift+F10)

class CImGuiKxrConsoleWnd : public CImGuiEditorWnd
{
public:
    CImGuiKxrConsoleWnd() : CImGuiEditorWnd("Lua Console###KxrConsole") {}
    void Render() override;

private:
    char m_Input[4096]{};
    xr_vector<xr_string> m_History;
    int m_HistoryPos{-1};
    bool m_ScrollToEnd{};
    void Run();
};

class CImGuiKxrInspectorWnd : public CImGuiEditorWnd
{
public:
    CImGuiKxrInspectorWnd() : CImGuiEditorWnd("Inspector###KxrInspector") {}
    void Render() override;

private:
    char m_Filter[128]{};
    float m_Radius{100.f};
    bool m_OnlyCurrentLevel{true};
};

class CImGuiKxrLevelEditorWnd : public CImGuiEditorWnd
{
public:
    CImGuiKxrLevelEditorWnd() : CImGuiEditorWnd("Level Editor###KxrLevelEditor") {}
    void Render() override;
    void DrawOverlay(); // called every editor frame, also when the window is closed

    bool m_ShowPaths{true};
    bool m_ShowAlife{true};
    bool m_ShowNames{true};
    float m_DrawDistance{150.f};

private:
    char m_SectionFilter[128]{};
    xr_vector<shared_str> m_Sections;
    int m_Section{-1};
    int m_Count{1};
    xr_vector<u16> m_Placed; // ids spawned in this session
    void CollectSections();
    void SaveLayout();
};

class CImGuiKxrDebuggerWnd : public CImGuiEditorWnd
{
public:
    CImGuiKxrDebuggerWnd() : CImGuiEditorWnd("Lua Debugger###KxrDebugger") {}
    void Render() override;

private:
    char m_File[128]{};
    int m_Line{1};
};

class CImGuiKxrHotReloadWnd : public CImGuiEditorWnd
{
public:
    CImGuiKxrHotReloadWnd() : CImGuiEditorWnd("Hot Reload###KxrHotReload") {}
    void Render() override;

private:
    char m_Script[128]{};
};

// selected object, shared by inspector and level editor (id of a server/online object)
extern u16 g_kxr_selected;
// rectangle of the game picture inside the editor (for 3D overlays)
extern Fvector2 g_kxr_game_rect_min, g_kxr_game_rect_max;
extern bool g_kxr_game_rect_valid;
