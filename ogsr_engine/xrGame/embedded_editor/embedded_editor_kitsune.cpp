////////////////////////////////////////////////////////////////////////////
//  Kitsune X-Ray Engine: in-game editor windows (Shift+F10)
//    Lua Console, Inspector (online objects and A-Life), Level Editor
//    (spawn/move/delete, patrol paths and A-Life objects drawn over the game),
//    Lua Debugger (breakpoints), Hot Reload.
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"

#include "imgui.h"

#include "../Level.h"
#include "../Actor.h"
#include "../ai_space.h"
#include "../alife_simulator.h"
#include "../alife_object_registry.h"
#include "../../COMMON_AI/xrServer_Objects_ALife.h"
#include "../../COMMON_AI/PATH/patrol_path_storage.h"
#include "../../COMMON_AI/PATH/patrol_path.h"
#include "../../COMMON_AI/PATH/patrol_point.h"
#include "../../COMMON_AI/GRAPH/level_graph.h"
#include "../../COMMON_AI/GRAPH/game_level_cross_table.h"
#include "../../COMMON_AI/GRAPH/game_graph.h"
#include "../../xr_3da/xr_object_list.h"
#include "../../xr_3da/xr_ioconsole.h"

#include "../kitsune_tools.h"
#include "embedded_editor_main.h"
#include "embedded_editor_kitsune.h"

#include <fstream>

u16 g_kxr_selected = u16(-1);
Fvector2 g_kxr_game_rect_min{}, g_kxr_game_rect_max{};
bool g_kxr_game_rect_valid = false;

static constexpr u32 COL_OK = IM_COL32(127, 200, 105, 255);
static constexpr u32 COL_ERR = IM_COL32(230, 100, 90, 255);
static constexpr u32 COL_CMD = IM_COL32(240, 196, 106, 255);
static constexpr u32 COL_TEXT = IM_COL32(214, 211, 203, 255);

////////////////////////////////////////////////////////////////////////////
// helpers
////////////////////////////////////////////////////////////////////////////
static bool level_ready() { return g_pGameLevel && ai().get_level_graph() && ai().get_alife(); }

static CALifeSimulator& alife_rw() { return const_cast<CALifeSimulator&>(ai().alife()); }

static bool crosshair_point(Fvector& out)
{
    if (!g_pGameLevel)
        return false;
    collide::rq_result R;
    const CObject* ignore = Actor();
    if (Level().ObjectSpace.RayPick(Device.vCameraPosition, Device.vCameraDirection, 300.f, collide::rqtBoth, R, ignore))
    {
        out.mad(Device.vCameraPosition, Device.vCameraDirection, R.range);
        return true;
    }
    out.mad(Device.vCameraPosition, Device.vCameraDirection, 5.f);
    return false;
}

static bool vertices_at(const Fvector& p, u32& lvid, GameGraph::_GRAPH_ID& gvid)
{
    if (!ai().get_level_graph() || !ai().get_cross_table())
        return false;
    lvid = ai().level_graph().valid_vertex_position(p) ? ai().level_graph().vertex_id(p) : u32(-1);
    if (!ai().level_graph().valid_vertex_id(lvid))
        lvid = ai().level_graph().nearest_vertex_id(p);
    if (!ai().level_graph().valid_vertex_id(lvid))
        return false;
    gvid = ai().cross_table().vertex(lvid).game_vertex_id();
    return true;
}

static bool on_current_level(const CSE_ALifeDynamicObject* o)
{
    if (!ai().get_game_graph() || !ai().get_level_graph())
        return false;
    return ai().game_graph().vertex(o->m_tGraphID)->level_id() == ai().level_graph().level_id();
}

static void get_rect(ImVec2& mn, ImVec2& mx)
{
    if (g_kxr_game_rect_valid && CImGuiEditor::Get().IsEditorActive())
    {
        mn = {g_kxr_game_rect_min.x, g_kxr_game_rect_min.y};
        mx = {g_kxr_game_rect_max.x, g_kxr_game_rect_max.y};
    }
    else
    {
        mn = {0, 0};
        mx = ImGui::GetIO().DisplaySize;
    }
}

static bool project(const Fvector& p, ImVec2& out)
{
    const Fvector d = Fvector().sub(p, Device.vCameraPosition);
    if (d.dotproduct(Device.vCameraDirection) <= 0.2f)
        return false;
    Fvector4 v;
    Device.mFullTransform.transform(v, p);
    if (v.w <= 0.f || v.x < -1.3f || v.x > 1.3f || v.y < -1.3f || v.y > 1.3f)
        return false;
    ImVec2 mn, mx;
    get_rect(mn, mx);
    out.x = mn.x + (v.x + 1.f) * 0.5f * (mx.x - mn.x);
    out.y = mn.y + (1.f - v.y) * 0.5f * (mx.y - mn.y);
    return true;
}

static void lua_run_print(const char* code)
{
    xr_string res, out;
    const bool ok = kitsune::lua_eval(code, res, out);
    kitsune::console_print((xr_string("> ") + code).c_str(), COL_CMD);
    if (!out.empty())
        kitsune::console_print(out.c_str(), COL_TEXT);
    kitsune::console_print(res.empty() ? (ok ? "ok" : "error") : res.c_str(), ok ? COL_OK : COL_ERR);
}

////////////////////////////////////////////////////////////////////////////
// Lua console
////////////////////////////////////////////////////////////////////////////
void CImGuiKxrConsoleWnd::Run()
{
    if (!m_Input[0])
        return;
    m_History.push_back(m_Input);
    m_HistoryPos = -1;
    lua_run_print(m_Input);
    m_Input[0] = 0;
    m_ScrollToEnd = true;
}

void CImGuiKxrConsoleWnd::Render()
{
    if (!RenderBegin())
    {
        RenderEnd();
        return;
    }
    ImGui::TextDisabled("Lua in the game. Helpers: pos() tp(x,y,z) spawn(sec) give(sec) money(n) near(r) obj(name) reload(script)");
    const float input_h = ImGui::GetTextLineHeightWithSpacing() * 4;
    if (ImGui::BeginChild("##out", ImVec2(0, -input_h - 8), true))
    {
        for (const auto& l : kitsune::console_lines())
        {
            ImGui::PushStyleColor(ImGuiCol_Text, l.color);
            ImGui::TextWrapped("%s", l.text.c_str());
            ImGui::PopStyleColor();
        }
        if (m_ScrollToEnd)
            ImGui::SetScrollHereY(1.f);
        m_ScrollToEnd = false;
    }
    ImGui::EndChild();
    ImGui::InputTextMultiline("##in", m_Input, sizeof(m_Input), ImVec2(-90, input_h), ImGuiInputTextFlags_AllowTabInput);
    const bool ctrl_enter = ImGui::IsItemFocused() && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Enter);
    ImGui::SameLine();
    ImGui::BeginGroup();
    if (ImGui::Button("Run", ImVec2(80, 0)) || ctrl_enter)
        Run();
    if (ImGui::Button("Prev", ImVec2(80, 0)) && !m_History.empty())
    {
        m_HistoryPos = m_HistoryPos < 0 ? (int)m_History.size() - 1 : std::max(0, m_HistoryPos - 1);
        xr_strcpy(m_Input, m_History[m_HistoryPos].c_str());
    }
    if (ImGui::Button("Clear", ImVec2(80, 0)))
        kitsune::console_lines().clear();
    ImGui::EndGroup();
    RenderEnd();
}

////////////////////////////////////////////////////////////////////////////
// Inspector
////////////////////////////////////////////////////////////////////////////
static void object_details(u16 id)
{
    CObject* o = g_pGameLevel ? Level().Objects.net_Find(id) : nullptr;
    CSE_ALifeDynamicObject* se = ai().get_alife() ? ai().alife().objects().object(id, true) : nullptr;
    if (!o && !se)
    {
        ImGui::TextDisabled("Object %d is gone", id);
        return;
    }
    ImGui::Text("id %d", id);
    if (se)
    {
        ImGui::Text("name: %s", se->name_replace());
        ImGui::Text("section: %s", se->s_name.c_str());
        ImGui::Text("online: %s   parent: %d", se->m_bOnline ? "yes" : "no", se->ID_Parent);
        ImGui::Text("position: %.2f, %.2f, %.2f", se->o_Position.x, se->o_Position.y, se->o_Position.z);
        ImGui::Text("game vertex %d, level vertex %u", se->m_tGraphID, se->m_tNodeID);
    }
    if (o)
    {
        ImGui::Text("visual: %s", o->cNameVisual().c_str());
        ImGui::Text("distance: %.1f m", o->Position().distance_to(Device.vCameraPosition));
    }
    const Fvector p = o ? o->Position() : se->o_Position;
    if (ImGui::Button("Teleport to"))
    {
        string256 code;
        xr_sprintf(code, "return tp(%.3f, %.3f, %.3f)", p.x, p.y + 0.5f, p.z);
        lua_run_print(code);
    }
    ImGui::SameLine();
    if (ImGui::Button("Copy position"))
    {
        string256 s;
        xr_sprintf(s, "%.3f, %.3f, %.3f", p.x, p.y, p.z);
        ImGui::SetClipboardText(s);
    }
    ImGui::SameLine();
    if (se && ImGui::Button("Delete") && se->ID != 0)
    {
        alife_rw().release(se, true);
        g_kxr_selected = u16(-1);
    }
}

void CImGuiKxrInspectorWnd::Render()
{
    if (!RenderBegin())
    {
        RenderEnd();
        return;
    }
    if (!level_ready())
    {
        ImGui::TextDisabled("Load a level to inspect objects.");
        RenderEnd();
        return;
    }
    ImGui::InputText("filter", m_Filter, sizeof(m_Filter));
    ImGui::SliderFloat("radius", &m_Radius, 5.f, 2000.f, "%.0f m");
    if (ImGui::BeginTabBar("##insp"))
    {
        if (ImGui::BeginTabItem("Online"))
        {
            if (ImGui::BeginTable("##on", 4, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable, ImVec2(0, 260)))
            {
                ImGui::TableSetupColumn("id");
                ImGui::TableSetupColumn("name");
                ImGui::TableSetupColumn("section");
                ImGui::TableSetupColumn("dist");
                ImGui::TableHeadersRow();
                for (u32 i = 0; i < Level().Objects.o_count(); i++)
                {
                    CObject* o = Level().Objects.o_get_by_iterator(i);
                    if (!o)
                        continue;
                    const float d = o->Position().distance_to(Device.vCameraPosition);
                    if (d > m_Radius)
                        continue;
                    if (m_Filter[0] && !strstr(o->cName().c_str(), m_Filter) && !strstr(o->cNameSect_str(), m_Filter))
                        continue;
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    char lbl[32];
                    xr_sprintf(lbl, "%d", o->ID());
                    if (ImGui::Selectable(lbl, g_kxr_selected == o->ID(), ImGuiSelectableFlags_SpanAllColumns))
                        g_kxr_selected = o->ID();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(o->cName().c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(o->cNameSect_str());
                    ImGui::TableNextColumn();
                    ImGui::Text("%.0f", d);
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("A-Life"))
        {
            ImGui::Checkbox("this level only", &m_OnlyCurrentLevel);
            if (ImGui::BeginTable("##al", 4, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable, ImVec2(0, 260)))
            {
                ImGui::TableSetupColumn("id");
                ImGui::TableSetupColumn("name");
                ImGui::TableSetupColumn("section");
                ImGui::TableSetupColumn("on");
                ImGui::TableHeadersRow();
                int shown = 0;
                for (const auto& [id, se] : ai().alife().objects().objects())
                {
                    if (se->ID_Parent != u16(-1))
                        continue;
                    if (m_OnlyCurrentLevel && !on_current_level(se))
                        continue;
                    if (m_OnlyCurrentLevel && se->o_Position.distance_to(Device.vCameraPosition) > m_Radius)
                        continue;
                    if (m_Filter[0] && !strstr(se->name_replace(), m_Filter) && !strstr(se->s_name.c_str(), m_Filter))
                        continue;
                    if (++shown > 1500)
                        break;
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    char lbl[32];
                    xr_sprintf(lbl, "%d##a", id);
                    if (ImGui::Selectable(lbl, g_kxr_selected == id, ImGuiSelectableFlags_SpanAllColumns))
                        g_kxr_selected = id;
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(se->name_replace());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(se->s_name.c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(se->m_bOnline ? "on" : "");
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::Separator();
    if (g_kxr_selected != u16(-1))
        object_details(g_kxr_selected);
    else
        ImGui::TextDisabled("Select an object in the list (or aim at it in Level Editor).");
    RenderEnd();
}

////////////////////////////////////////////////////////////////////////////
// Level editor
////////////////////////////////////////////////////////////////////////////
void CImGuiKxrLevelEditorWnd::CollectSections()
{
    m_Sections.clear();
    for (const auto& [name, sect] : pSettings->sections())
    {
        if (!sect->line_exist("class"))
            continue;
        m_Sections.push_back(name);
    }
    std::sort(m_Sections.begin(), m_Sections.end(), [](const shared_str& a, const shared_str& b) { return xr_strcmp(a, b) < 0; });
}

void CImGuiKxrLevelEditorWnd::SaveLayout()
{
    // placed objects of this session -> <app data>\kxr\layout_<level>.ltx (for Studio / all.spawn)
    string_path path;
    FS.update_path(path, "$app_data_root$", "kxr\\");
    xr_strcat(path, "layout_");
    xr_strcat(path, Level().name().c_str());
    xr_strcat(path, ".ltx");
    std::ofstream f(path, std::ios::app);
    for (u16 id : m_Placed)
    {
        CSE_ALifeDynamicObject* se = ai().alife().objects().object(id, true);
        if (!se)
            continue;
        f << "[" << se->name_replace() << "]\n";
        f << "section = " << se->s_name.c_str() << "\n";
        f << "position = " << se->o_Position.x << ", " << se->o_Position.y << ", " << se->o_Position.z << "\n";
        f << "game_vertex_id = " << se->m_tGraphID << "\nlevel_vertex_id = " << se->m_tNodeID << "\n\n";
    }
    kitsune::console_print((xr_string("layout saved: ") + path).c_str(), COL_OK);
}

void CImGuiKxrLevelEditorWnd::Render()
{
    if (!RenderBegin())
    {
        RenderEnd();
        return;
    }
    if (!level_ready())
    {
        ImGui::TextDisabled("Load a level to edit it.");
        RenderEnd();
        return;
    }
    Fvector hit;
    const bool got = crosshair_point(hit);
    ImGui::Text("Crosshair: %.2f, %.2f, %.2f %s", hit.x, hit.y, hit.z, got ? "" : "(nothing hit)");

    if (ImGui::CollapsingHeader("Spawn", ImGuiTreeNodeFlags_DefaultOpen))
    {
        if (m_Sections.empty())
            CollectSections();
        ImGui::InputText("section filter", m_SectionFilter, sizeof(m_SectionFilter));
        if (ImGui::BeginListBox("##sections", ImVec2(-1, 160)))
        {
            for (int i = 0; i < (int)m_Sections.size(); i++)
            {
                if (m_SectionFilter[0] && !strstr(m_Sections[i].c_str(), m_SectionFilter))
                    continue;
                if (ImGui::Selectable(m_Sections[i].c_str(), m_Section == i))
                    m_Section = i;
            }
            ImGui::EndListBox();
        }
        ImGui::SliderInt("count", &m_Count, 1, 20);
        const bool has = m_Section >= 0 && m_Section < (int)m_Sections.size();
        if (!has)
            ImGui::BeginDisabled();
        if (ImGui::Button("Spawn at crosshair"))
        {
            u32 lvid;
            GameGraph::_GRAPH_ID gvid;
            if (vertices_at(hit, lvid, gvid))
                for (int i = 0; i < m_Count; i++)
                {
                    Fvector p = hit;
                    p.x += (i % 5) * 0.6f;
                    p.z += (i / 5) * 0.6f;
                    p.y += 0.2f;
                    if (CSE_Abstract* e = alife_rw().spawn_item(m_Sections[m_Section].c_str(), p, lvid, gvid, u16(-1)))
                    {
                        m_Placed.push_back(e->ID);
                        g_kxr_selected = e->ID;
                    }
                }
            else
                kitsune::console_print("no AI node near the crosshair", COL_ERR);
        }
        ImGui::SameLine();
        if (ImGui::Button("Give to player"))
        {
            string256 code;
            xr_sprintf(code, "return give(\"%s\", %d)", m_Sections[m_Section].c_str(), m_Count);
            lua_run_print(code);
        }
        if (!has)
            ImGui::EndDisabled();
    }

    if (ImGui::CollapsingHeader("Selected object", ImGuiTreeNodeFlags_DefaultOpen))
    {
        CSE_ALifeDynamicObject* se = g_kxr_selected != u16(-1) ? ai().alife().objects().object(g_kxr_selected, true) : nullptr;
        if (ImGui::Button("Select at crosshair"))
        {
            collide::rq_result R;
            if (Level().ObjectSpace.RayPick(Device.vCameraPosition, Device.vCameraDirection, 300.f, collide::rqtObject, R, Actor()) && R.O)
                g_kxr_selected = R.O->ID();
        }
        if (se)
        {
            ImGui::SameLine();
            ImGui::Text("%s [%s]", se->name_replace(), se->s_name.c_str());
            if (ImGui::Button("Move to crosshair"))
            {
                // the object is re-created at the new place (same section)
                u32 lvid;
                GameGraph::_GRAPH_ID gvid;
                if (se->ID != 0 && vertices_at(hit, lvid, gvid))
                {
                    const shared_str sec = se->s_name;
                    alife_rw().release(se, true);
                    if (CSE_Abstract* e = alife_rw().spawn_item(sec.c_str(), Fvector(hit).add(Fvector().set(0, 0.2f, 0)), lvid, gvid, u16(-1)))
                    {
                        m_Placed.push_back(e->ID);
                        g_kxr_selected = e->ID;
                    }
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Delete") && se->ID != 0)
            {
                alife_rw().release(se, true);
                g_kxr_selected = u16(-1);
            }
        }
        else
            ImGui::TextDisabled("nothing selected");
        ImGui::Text("Placed in this session: %u", (u32)m_Placed.size());
        if (ImGui::Button("Save layout (kxr\\layout_<level>.ltx)"))
            SaveLayout();
    }

    if (ImGui::CollapsingHeader("Overlay", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::Checkbox("patrol paths", &m_ShowPaths);
        ImGui::SameLine();
        ImGui::Checkbox("A-Life objects", &m_ShowAlife);
        ImGui::SameLine();
        ImGui::Checkbox("names", &m_ShowNames);
        ImGui::SliderFloat("distance", &m_DrawDistance, 20.f, 600.f, "%.0f m");
    }
    RenderEnd();
}

void CImGuiKxrLevelEditorWnd::DrawOverlay()
{
    if (!level_ready() || !m_Opened)
        return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 mn, mx;
    get_rect(mn, mx);
    dl->PushClipRect(mn, mx, true);
    const float maxd = m_DrawDistance;

    if (m_ShowPaths)
    {
        for (const auto& [pname, path] : ai().patrol_paths().patrol_paths())
        {
            bool label = false;
            for (const auto& [vid, vtx] : path->vertices())
            {
                const Fvector& p = vtx->data().position();
                if (p.distance_to(Device.vCameraPosition) > maxd)
                    continue;
                ImVec2 a;
                if (!project(p, a))
                    continue;
                dl->AddCircleFilled(a, 3.5f, IM_COL32(90, 170, 255, 220));
                for (const auto& e : vtx->edges())
                {
                    const auto* to = path->vertex(e.vertex_id());
                    ImVec2 b;
                    if (to && project(to->data().position(), b))
                        dl->AddLine(a, b, IM_COL32(90, 170, 255, 160), 1.5f);
                }
                if (m_ShowNames && !label)
                {
                    dl->AddText(ImVec2(a.x + 5, a.y - 7), IM_COL32(150, 200, 255, 230), pname.c_str());
                    label = true;
                }
            }
        }
    }
    if (m_ShowAlife)
    {
        for (const auto& [id, se] : ai().alife().objects().objects())
        {
            if (se->ID_Parent != u16(-1) || !on_current_level(se))
                continue;
            if (se->o_Position.distance_to(Device.vCameraPosition) > maxd)
                continue;
            ImVec2 a;
            if (!project(se->o_Position, a))
                continue;
            const bool sel = id == g_kxr_selected;
            const u32 col = sel ? IM_COL32(255, 220, 80, 255) : (se->m_bOnline ? IM_COL32(127, 210, 105, 200) : IM_COL32(200, 120, 220, 200));
            dl->AddRect(ImVec2(a.x - 4, a.y - 4), ImVec2(a.x + 4, a.y + 4), col, 0, 0, sel ? 2.5f : 1.f);
            if (m_ShowNames && (sel || se->o_Position.distance_to(Device.vCameraPosition) < maxd * 0.3f))
                dl->AddText(ImVec2(a.x + 6, a.y - 6), col, se->name_replace());
        }
    }
    // crosshair marker
    Fvector hit;
    crosshair_point(hit);
    ImVec2 c;
    if (project(hit, c))
    {
        dl->AddLine(ImVec2(c.x - 8, c.y), ImVec2(c.x + 8, c.y), IM_COL32(255, 90, 60, 255), 1.5f);
        dl->AddLine(ImVec2(c.x, c.y - 8), ImVec2(c.x, c.y + 8), IM_COL32(255, 90, 60, 255), 1.5f);
    }
    dl->PopClipRect();
}

////////////////////////////////////////////////////////////////////////////
// Lua debugger
////////////////////////////////////////////////////////////////////////////
void CImGuiKxrDebuggerWnd::Render()
{
    if (!RenderBegin())
    {
        RenderEnd();
        return;
    }
    auto& d = kitsune::debugger();
    ImGui::TextWrapped("Breakpoints in game scripts. When a breakpoint is hit the game stops and waits: "
                       "continue, step and inspect variables in Kitsune X-Ray Studio (tab Game -> Debugger).");
    ImGui::InputText("script", m_File, sizeof(m_File));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    ImGui::InputInt("line", &m_Line);
    ImGui::SameLine();
    if (ImGui::Button("Add") && m_File[0] && m_Line > 0)
        kitsune::debugger_set_breakpoint(m_File, m_Line, true);
    bool changed = false;
    for (size_t i = 0; i < d.breakpoints.size(); i++)
    {
        auto& b = d.breakpoints[i];
        ImGui::PushID((int)i);
        changed |= ImGui::Checkbox("##en", &b.enabled);
        ImGui::SameLine();
        ImGui::Text("%s:%d", b.file.c_str(), b.line);
        ImGui::SameLine();
        if (ImGui::SmallButton("x"))
        {
            d.breakpoints.erase(d.breakpoints.begin() + i);
            changed = true;
            ImGui::PopID();
            break;
        }
        ImGui::PopID();
    }
    if (changed)
        kitsune::debugger_apply();
    ImGui::Separator();
    ImGui::Text("Hits: %u   Last stop: %s", d.hits, d.last_where.empty() ? "-" : d.last_where.c_str());
    for (const auto& f : d.last_break)
        if (ImGui::TreeNode(f.where.c_str()))
        {
            for (const auto& [n, v] : f.locals)
                ImGui::Text("%s = %s", n.c_str(), v.c_str());
            ImGui::TreePop();
        }
    RenderEnd();
}

////////////////////////////////////////////////////////////////////////////
// Hot reload
////////////////////////////////////////////////////////////////////////////
void CImGuiKxrHotReloadWnd::Render()
{
    if (!RenderBegin())
    {
        RenderEnd();
        return;
    }
    auto& h = kitsune::hot_reload();
    ImGui::Checkbox("scripts (*.script)", &h.scripts);
    ImGui::SameLine();
    ImGui::Checkbox("configs (*.ltx)", &h.configs);
    ImGui::TextDisabled("Changed files are reloaded automatically once a second.");
    ImGui::InputText("##script", m_Script, sizeof(m_Script));
    ImGui::SameLine();
    if (ImGui::Button("Reload script") && m_Script[0])
    {
        xr_string msg;
        kitsune::reload_script(m_Script, msg);
        h.log.push_back(msg);
    }
    if (ImGui::Button("Reload configs"))
        kitsune::reload_configs();
    ImGui::SameLine();
    if (ImGui::Button("Reload textures (restart renderer)"))
        Console->Execute("vid_restart");
    ImGui::Separator();
    ImGui::Text("Reloads: %u", h.reloads);
    if (ImGui::BeginChild("##hrlog", ImVec2(0, 0), true))
        for (const auto& s : h.log)
            ImGui::TextUnformatted(s.c_str());
    ImGui::EndChild();
    RenderEnd();
}
