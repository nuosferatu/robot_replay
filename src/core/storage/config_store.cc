#include "core/storage/config_store.h"

#include <algorithm>
#include <fstream>
#include <sstream>

#include "core/api/json_value.h"
#include "core/storage/path_utf8.h"

namespace robot_replay {

namespace {

bool ReadFileToString(const std::filesystem::path& path, std::string& out_content) {
    std::ifstream in(path);
    if (!in.is_open()) {
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    out_content = ss.str();
    return true;
}

bool WriteStringToFile(const std::filesystem::path& path, const std::string& content) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) {
        return false;
    }

    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    out << content;
    return out.good();
}

int ClampInt(int val, int low, int high) {
    return std::max(low, std::min(val, high));
}

std::string NormalizeTracksGroupBy(const std::string& raw) {
    if (raw == "data_type" || raw == "none" || raw == "renderer") {
        return raw;
    }
    return "renderer";
}

SidebarLayoutState ParseSidebarLayout(const JsonValue* obj, int default_width, int min_w, int max_w) {
    SidebarLayoutState layout;
    layout.width = ClampInt(default_width, min_w, max_w);
    if (obj == nullptr || !obj->IsObject()) {
        return layout;
    }
    if (const auto* w = obj->FindField("width"); w && w->AsInt()) {
        layout.width = ClampInt(static_cast<int>(*w->AsInt()), min_w, max_w);
    }
    if (const auto* arr = obj->FindField("panels"); arr && arr->AsArray()) {
        for (const auto& entry : *arr->AsArray()) {
            if (entry.AsString() && !entry.AsString()->empty()) {
                layout.panels.push_back(SidebarPanelSlot{*entry.AsString(), 1.0});
            } else if (entry.IsObject()) {
                const auto* id_f = entry.FindField("id");
                if (id_f == nullptr || !id_f->AsString().has_value() || id_f->AsString()->empty()) {
                    continue;
                }
                double w_val = 1.0;
                if (const auto* wf = entry.FindField("weight"); wf && wf->AsDouble()) {
                    w_val = *wf->AsDouble();
                } else if (const auto* rf = entry.FindField("ratio"); rf && rf->AsDouble()) {
                    w_val = *rf->AsDouble();
                }
                layout.panels.push_back(
                    SidebarPanelSlot{*id_f->AsString(), SidebarPanelSlot::NormalizeWeight(w_val)});
            }
        }
    }
    return layout;
}

}  // namespace

void NormalizeWorkspaceSidebarLayouts(WorkspaceConfig& ws) {
    ws.left_panel_width = ClampInt(ws.left_panel_width, MIN_LEFT_PANEL_WIDTH, MAX_LEFT_PANEL_WIDTH);
    ws.right_panel_width =
        ClampInt(ws.right_panel_width, MIN_RIGHT_PANEL_WIDTH, MAX_RIGHT_PANEL_WIDTH);
    ws.left_sidebar.width = ws.left_panel_width;
    ws.right_sidebar.width = ws.right_panel_width;

    // 1. 规范化左侧边栏（固定包含 displays 与 selection，保留既有排序与高度权重）
    {
        std::vector<SidebarPanelSlot> normalized;
        auto has_id = [&normalized](const std::string& id) {
            return std::any_of(normalized.begin(), normalized.end(), [&](const SidebarPanelSlot& s) {
                return s.id == id;
            });
        };
        for (const auto& slot : ws.left_sidebar.panels) {
            if ((slot.id == "displays" || slot.id == "selection") && !has_id(slot.id)) {
                normalized.push_back(
                    SidebarPanelSlot{slot.id, SidebarPanelSlot::NormalizeWeight(slot.weight)});
            }
        }
        if (!has_id("displays")) {
            normalized.push_back(SidebarPanelSlot{"displays", 0.5});
        }
        if (!has_id("selection")) {
            normalized.push_back(SidebarPanelSlot{"selection", 0.5});
        }
        ws.left_sidebar.panels = std::move(normalized);
    }

    // 2. 规范化右侧边栏（details / images / logs / debug，保留既有顺序与权重；兼容迁移旧版 log:<id> 槽位）
    {
        auto is_valid_right = [](const std::string& id) {
            return id == "details" || id == "images" || id == "logs" || id == "debug";
        };

        std::vector<SidebarPanelSlot> normalized;
        auto has_id = [&normalized](const std::string& id) {
            return std::any_of(normalized.begin(), normalized.end(), [&](const SidebarPanelSlot& s) {
                return s.id == id;
            });
        };

        for (const auto& slot : ws.right_sidebar.panels) {
            std::string mapped_id = slot.id;
            if (mapped_id.rfind("log:", 0) == 0) {
                mapped_id = "logs";
            }
            if (is_valid_right(mapped_id) && !has_id(mapped_id)) {
                normalized.push_back(
                    SidebarPanelSlot{mapped_id, SidebarPanelSlot::NormalizeWeight(slot.weight)});
            }
        }

        auto insert_before_debug = [&normalized](const std::string& id, double weight) {
            auto it = std::find_if(normalized.begin(), normalized.end(), [](const SidebarPanelSlot& s) {
                return s.id == "debug";
            });
            normalized.insert(it, SidebarPanelSlot{id, weight});
        };

        if (!has_id("details")) {
            insert_before_debug("details", 1.0);
        }
        if (!has_id("images")) {
            insert_before_debug("images", 1.0);
        }
        if (!has_id("logs")) {
            insert_before_debug("logs", 1.0);
        }
        if (!has_id("debug")) {
            normalized.push_back(SidebarPanelSlot{"debug", 1.0});
        }
        ws.right_sidebar.panels = std::move(normalized);
    }
}

ConfigStore::ConfigStore(std::filesystem::path root_dir) : root_dir_(std::move(root_dir)) {}

std::filesystem::path ConfigStore::PreferencesPath() const {
    return root_dir_ / "preferences.json";
}

std::filesystem::path ConfigStore::WorkspacesDir() const {
    return root_dir_ / "workspaces";
}

std::filesystem::path ConfigStore::WorkspaceDir(const std::string& name) const {
    return WorkspacesDir() / PathFromUtf8(name);
}

std::filesystem::path ConfigStore::WorkspacePath(const std::string& name) const {
    return WorkspaceDir(name) / "layout.json";
}

std::filesystem::path ConfigStore::LegacyWorkspacePath(const std::string& name) const {
    return WorkspacesDir() / PathFromUtf8(name + ".json");
}

std::filesystem::path ConfigStore::WorkspaceParamsPath(const std::string& name) const {
    return WorkspaceDir(name) / "config.json";
}

bool ConfigStore::LoadPreferences(AppPreferences& out_prefs) const {
    if (!IsEnabled()) {
        return false;
    }

    std::string text;
    if (!ReadFileToString(PreferencesPath(), text)) {
        return false;
    }

    const auto parsed = JsonValue::Parse(text);
    if (!parsed.has_value() || !parsed->IsObject()) {
        return false;
    }

    if (const auto* v = parsed->FindField("theme"); v && v->AsString()) {
        ThemeMode mode = ThemeMode::Dark;
        if (TryParseThemeMode(*v->AsString(), mode)) {
            out_prefs.theme = mode;
        }
    }
    if (const auto* v = parsed->FindField("icon_style"); v && v->AsString()) {
        IconStyle style = IconStyle::Rounded;
        if (TryParseIconStyle(*v->AsString(), style)) {
            out_prefs.icon_style = style;
        }
    }
    if (const auto* v = parsed->FindField("layout_density"); v && v->AsString()) {
        LayoutDensity density = LayoutDensity::Compact;
        if (TryParseLayoutDensity(*v->AsString(), density)) {
            out_prefs.layout_density = density;
        }
    }
    if (const auto* v = parsed->FindField("ui_scale"); v && v->AsString()) {
        UiScale scale = UiScale::Scale100;
        if (TryParseUiScale(*v->AsString(), scale)) {
            out_prefs.ui_scale = scale;
        }
    }
    if (const auto* v = parsed->FindField("language"); v && v->AsString()) {
        UiLanguage lang = UiLanguage::En;
        if (TryParseUiLanguage(*v->AsString(), lang)) {
            out_prefs.language = lang;
        }
    }
    if (const auto* v = parsed->FindField("async_load_mode"); v && v->AsString()) {
        AsyncLoadMode load_mode = AsyncLoadMode::FullSpeed;
        if (TryParseAsyncLoadMode(*v->AsString(), load_mode)) {
            out_prefs.async_load_mode = load_mode;
        }
    }
    if (const auto* v = parsed->FindField("ui_font"); v && v->AsString()) {
        std::string font_id;
        if (TryParseUiFontId(*v->AsString(), font_id)) {
            out_prefs.ui_font = std::move(font_id);
        }
    }
    if (const auto* v = parsed->FindField("mono_font"); v && v->AsString()) {
        std::string font_id;
        if (TryParseMonoFontId(*v->AsString(), font_id)) {
            out_prefs.mono_font = std::move(font_id);
        }
    }
    if (const auto* v = parsed->FindField("ui_font_size"); v && v->AsInt()) {
        int font_size = DEFAULT_UI_FONT_SIZE;
        if (TryParseFontSize(static_cast<int>(*v->AsInt()), font_size)) {
            out_prefs.ui_font_size = font_size;
        }
    }
    if (const auto* v = parsed->FindField("mono_font_size"); v && v->AsInt()) {
        int font_size = DEFAULT_MONO_FONT_SIZE;
        if (TryParseFontSize(static_cast<int>(*v->AsInt()), font_size)) {
            out_prefs.mono_font_size = font_size;
        }
    }
    // 播放速度记忆：优先读取 normal_speed + max_speed_mode，兼容读取旧版 last_speed / last_normal_speed
    std::string legacy_last_speed;
    if (const auto* v = parsed->FindField("last_speed"); v && v->AsString()) {
        legacy_last_speed = *v->AsString();
    }
    if (const auto* v = parsed->FindField("normal_speed"); v && v->AsString() &&
        !v->AsString()->empty() && *v->AsString() != "MAX") {
        out_prefs.normal_speed = *v->AsString();
    } else if (const auto* v = parsed->FindField("last_normal_speed"); v && v->AsString() &&
               !v->AsString()->empty() && *v->AsString() != "MAX") {
        out_prefs.normal_speed = *v->AsString();
    } else if (!legacy_last_speed.empty() && legacy_last_speed != "MAX") {
        out_prefs.normal_speed = legacy_last_speed;
    }
    if (const auto* v = parsed->FindField("max_speed_mode"); v && v->AsBool()) {
        out_prefs.max_speed_mode = *v->AsBool();
    } else if (!legacy_last_speed.empty()) {
        out_prefs.max_speed_mode = (legacy_last_speed == "MAX");
    }

    if (const auto* v = parsed->FindField("last_workspace"); v && v->AsString() &&
        !v->AsString()->empty()) {
        out_prefs.last_workspace = *v->AsString();
    }
    if (const auto* v = parsed->FindField("confirm_unsaved_workspace"); v && v->AsBool()) {
        out_prefs.confirm_unsaved_workspace = *v->AsBool();
    }

    // 历史日志目录：首条即当前选中的日志目录（兼容读取旧版独立的 last_log_directory 并置顶去重）
    out_prefs.recent_log_directories.clear();
    if (const auto* arr = parsed->FindField("recent_log_directories"); arr && arr->AsArray()) {
        for (const auto& item : *arr->AsArray()) {
            if (const auto dir_opt = item.AsString(); dir_opt.has_value() && !dir_opt->empty()) {
                const std::string& dir = *dir_opt;
                if (std::find(out_prefs.recent_log_directories.begin(),
                              out_prefs.recent_log_directories.end(),
                              dir) == out_prefs.recent_log_directories.end()) {
                    out_prefs.recent_log_directories.push_back(dir);
                }
            }
        }
    }
    if (const auto* v = parsed->FindField("last_log_directory");
        v && v->AsString() && !v->AsString()->empty()) {
        const std::string legacy_dir = *v->AsString();
        if (out_prefs.recent_log_directories.empty() ||
            out_prefs.recent_log_directories.front() != legacy_dir) {
            out_prefs.recent_log_directories.erase(
                std::remove(out_prefs.recent_log_directories.begin(),
                            out_prefs.recent_log_directories.end(),
                            legacy_dir),
                out_prefs.recent_log_directories.end());
            out_prefs.recent_log_directories.insert(out_prefs.recent_log_directories.begin(),
                                                    legacy_dir);
        }
    }

    return true;
}

bool ConfigStore::SavePreferences(const AppPreferences& prefs) const {
    if (!IsEnabled()) {
        return false;
    }

    JsonValue root = JsonValue::MakeObject();
    root.SetField("theme", ThemeModeToString(prefs.theme));
    root.SetField("icon_style", IconStyleToString(prefs.icon_style));
    root.SetField("layout_density", LayoutDensityToString(prefs.layout_density));
    root.SetField("ui_scale", UiScaleToString(prefs.ui_scale));
    root.SetField("language", UiLanguageToString(prefs.language));
    root.SetField("async_load_mode", AsyncLoadModeToString(prefs.async_load_mode));
    root.SetField("ui_font", prefs.ui_font);
    root.SetField("mono_font", prefs.mono_font);
    root.SetField("ui_font_size", prefs.ui_font_size);
    root.SetField("mono_font_size", prefs.mono_font_size);
    root.SetField("confirm_unsaved_workspace", prefs.confirm_unsaved_workspace);
    root.SetField("last_workspace", prefs.last_workspace);
    root.SetField("normal_speed", prefs.normal_speed.empty() ? "1x" : prefs.normal_speed);
    root.SetField("max_speed_mode", prefs.max_speed_mode);

    JsonValue recent = JsonValue::MakeArray();
    for (const auto& dir : prefs.recent_log_directories) {
        if (!dir.empty()) {
            recent.PushBack(dir);
        }
    }
    root.SetField("recent_log_directories", std::move(recent));

    return WriteStringToFile(PreferencesPath(), root.ToJsonString(true, 4) + "\n");
}

std::vector<std::string> ConfigStore::ListWorkspaces() const {
    std::vector<std::string> names;
    if (!IsEnabled()) {
        return {"default"};
    }

    std::error_code ec;
    if (std::filesystem::exists(WorkspacesDir(), ec) &&
        std::filesystem::is_directory(WorkspacesDir(), ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(WorkspacesDir(), ec)) {
            if (entry.is_directory()) {
                names.push_back(PathToUtf8(entry.path().filename()));
            } else if (entry.is_regular_file() && entry.path().extension() == ".json") {
                names.push_back(PathToUtf8(entry.path().stem()));
            }
        }
    }

    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    if (names.empty()) {
        names.push_back("default");
    }
    return names;
}

bool ConfigStore::LoadWorkspace(const std::string& name, WorkspaceConfig& out_ws) const {
    if (!IsEnabled() || name.empty()) {
        return false;
    }

    // 优先读取 workspaces/<name>/layout.json，若不存在则兼容回退读取旧版 workspaces/<name>.json
    std::string text;
    if (!ReadFileToString(WorkspacePath(name), text) &&
        !ReadFileToString(LegacyWorkspacePath(name), text)) {
        return false;
    }

    const auto parsed = JsonValue::Parse(text);
    if (!parsed.has_value() || !parsed->IsObject()) {
        return false;
    }

    out_ws = WorkspaceConfig{};
    out_ws.name = name;

    if (const auto* v = parsed->FindField("coord_frame"); v && v->AsString()) {
        CoordFrame frame = CoordFrame::Map;
        if (TryParseCoordFrame(*v->AsString(), frame)) {
            out_ws.coord_frame = frame;
        }
    }

    if (const auto* cam = parsed->FindField("camera"); cam && cam->IsObject()) {
        if (const auto* t = cam->FindField("target"); t && t->IsObject()) {
            if (const auto* x = t->FindField("x"); x && x->AsDouble()) {
                out_ws.default_camera.target_x = *x->AsDouble();
            }
            if (const auto* y = t->FindField("y"); y && y->AsDouble()) {
                out_ws.default_camera.target_y = *y->AsDouble();
            }
            if (const auto* z = t->FindField("z"); z && z->AsDouble()) {
                out_ws.default_camera.target_z = *z->AsDouble();
            }
        }
        if (const auto* v = cam->FindField("yaw_deg"); v && v->AsDouble()) {
            out_ws.default_camera.yaw_deg = *v->AsDouble();
        }
        if (const auto* v = cam->FindField("pitch_deg"); v && v->AsDouble()) {
            out_ws.default_camera.pitch_deg = *v->AsDouble();
        }
        if (const auto* v = cam->FindField("distance"); v && v->AsDouble()) {
            out_ws.default_camera.distance = *v->AsDouble();
        }
        if (const auto* v = cam->FindField("fov_deg"); v && v->AsDouble()) {
            out_ws.default_camera.fov_deg = *v->AsDouble();
        }
        // 启动/加载工作区时始终保持默认透视投影，不从布局恢复俯视或侧视正交模式
        out_ws.default_camera.view_mode = CameraViewMode::Perspective;
    }

    if (const auto* v = parsed->FindField("camera_expanded"); v && v->AsBool()) {
        out_ws.camera_expanded = *v->AsBool();
    }
    if (const auto* v = parsed->FindField("left_panel_visible"); v && v->AsBool()) {
        out_ws.left_panel_visible = *v->AsBool();
    }
    if (const auto* v = parsed->FindField("left_panel_width"); v && v->AsInt()) {
        out_ws.left_panel_width = ClampInt(
            static_cast<int>(*v->AsInt()), MIN_LEFT_PANEL_WIDTH, MAX_LEFT_PANEL_WIDTH);
    }
    if (const auto* v = parsed->FindField("right_panel_width"); v && v->AsInt()) {
        out_ws.right_panel_width = ClampInt(
            static_cast<int>(*v->AsInt()), MIN_RIGHT_PANEL_WIDTH, MAX_RIGHT_PANEL_WIDTH);
    }
    if (const auto* v = parsed->FindField("debug_panel_visible"); v && v->AsBool()) {
        out_ws.debug_panel_visible = *v->AsBool();
    }
    if (const auto* v = parsed->FindField("selection_panel_visible"); v && v->AsBool()) {
        out_ws.selection_panel_visible = *v->AsBool();
    }
    if (const auto* v = parsed->FindField("details_panel_visible"); v && v->AsBool()) {
        out_ws.details_panel_visible = *v->AsBool();
    }
    if (const auto* v = parsed->FindField("images_panel_visible"); v && v->AsBool()) {
        out_ws.images_panel_visible = *v->AsBool();
    }
    if (const auto* v = parsed->FindField("logs_panel_visible"); v && v->AsBool()) {
        out_ws.logs_panel_visible = *v->AsBool();
    }
    if (const auto* v = parsed->FindField("tracks_window_open"); v && v->AsBool()) {
        out_ws.tracks_window_open = *v->AsBool();
    }
    if (const auto* v = parsed->FindField("tracks_group_by"); v && v->AsString()) {
        out_ws.tracks_group_by = NormalizeTracksGroupBy(*v->AsString());
    }
    if (const auto* v = parsed->FindField("details_decay_ms"); v && v->AsInt()) {
        out_ws.details_decay_ms = std::max<int64_t>(
            0, std::min<int64_t>(*v->AsInt(), RendererConfig::MAX_DECAY_MS));
    }
    if (const auto* v = parsed->FindField("images_decay_ms"); v && v->AsInt()) {
        out_ws.images_decay_ms = std::max<int64_t>(
            0, std::min<int64_t>(*v->AsInt(), RendererConfig::MAX_DECAY_MS));
    }

    if (const auto* sel_opts = parsed->FindField("selection_options");
        sel_opts && sel_opts->IsObject()) {
        if (const auto* v = sel_opts->FindField("granularity"); v && v->AsString()) {
            TryParseSelectionGranularity(*v->AsString(), out_ws.selection_options.granularity);
        }
        if (const auto* v = sel_opts->FindField("containment"); v && v->AsString()) {
            TryParseSelectionContainment(*v->AsString(), out_ws.selection_options.containment);
        }
        if (const auto* v = sel_opts->FindField("occlusion"); v && v->AsString()) {
            TryParseSelectionOcclusion(*v->AsString(), out_ws.selection_options.occlusion);
        }
        if (const auto* v = sel_opts->FindField("highlight_style"); v && v->AsString()) {
            TryParseSelectionHighlightStyle(*v->AsString(), out_ws.selection_options.highlight_style);
        }
    }

    if (const auto* panels = parsed->FindField("panels"); panels && panels->IsObject()) {
        if (const auto* p = panels->FindField("displays"); p && p->IsObject()) {
            out_ws.displays_panel = PanelWindowState::FromJson(*p);
        }
        if (const auto* p = panels->FindField("selection"); p && p->IsObject()) {
            out_ws.selection_panel = PanelWindowState::FromJson(*p);
        }
        if (const auto* p = panels->FindField("details"); p && p->IsObject()) {
            out_ws.details_panel = PanelWindowState::FromJson(*p);
        }
        if (const auto* p = panels->FindField("images"); p && p->IsObject()) {
            out_ws.images_panel = PanelWindowState::FromJson(*p);
        }
        if (const auto* p = panels->FindField("logs"); p && p->IsObject()) {
            out_ws.logs_panel = PanelWindowState::FromJson(*p);
        }
        if (const auto* p = panels->FindField("debug"); p && p->IsObject()) {
            out_ws.debug_panel = PanelWindowState::FromJson(*p);
        }
    }

    if (const auto* sidebars = parsed->FindField("sidebars"); sidebars && sidebars->IsObject()) {
        if (const auto* left_sb = sidebars->FindField("left"); left_sb && left_sb->IsObject()) {
            out_ws.left_sidebar = ParseSidebarLayout(
                left_sb, out_ws.left_panel_width, MIN_LEFT_PANEL_WIDTH, MAX_LEFT_PANEL_WIDTH);
            out_ws.left_panel_width = out_ws.left_sidebar.width;
        }
        if (const auto* right_sb = sidebars->FindField("right"); right_sb && right_sb->IsObject()) {
            out_ws.right_sidebar = ParseSidebarLayout(
                right_sb, out_ws.right_panel_width, MIN_RIGHT_PANEL_WIDTH, MAX_RIGHT_PANEL_WIDTH);
            out_ws.right_panel_width = out_ws.right_sidebar.width;
        }
    }

    out_ws.renderers.clear();
    if (const auto* arr = parsed->FindField("renderers"); arr && arr->AsArray()) {
        for (const auto& item : *arr->AsArray()) {
            if (RendererConfigPtr cfg = DeserializeRendererConfig(item)) {
                out_ws.renderers.push_back(std::move(cfg));
            }
        }
    }

    NormalizeWorkspaceSidebarLayouts(out_ws);
    return true;
}

JsonValue ConfigStore::SerializeWorkspace(const WorkspaceConfig& ws) {
    WorkspaceConfig normalized = ws;
    normalized.default_camera.view_mode = CameraViewMode::Perspective;
    normalized.tracks_group_by = NormalizeTracksGroupBy(normalized.tracks_group_by);
    NormalizeWorkspaceSidebarLayouts(normalized);

    JsonValue root = JsonValue::MakeObject();
    root.SetField("name", normalized.name);
    root.SetField("coord_frame", CoordFrameToString(normalized.coord_frame));
    root.SetField("camera", normalized.default_camera.ToJson());
    root.SetField("camera_expanded", normalized.camera_expanded);
    root.SetField("left_panel_visible", normalized.left_panel_visible);
    root.SetField("left_panel_width", normalized.left_panel_width);
    root.SetField("right_panel_width", normalized.right_panel_width);
    root.SetField("debug_panel_visible", normalized.debug_panel_visible);
    root.SetField("selection_panel_visible", normalized.selection_panel_visible);
    root.SetField("details_panel_visible", normalized.details_panel_visible);
    root.SetField("images_panel_visible", normalized.images_panel_visible);
    root.SetField("logs_panel_visible", normalized.logs_panel_visible);
    root.SetField("tracks_window_open", normalized.tracks_window_open);
    root.SetField("tracks_group_by", normalized.tracks_group_by);
    root.SetField("details_decay_ms", normalized.details_decay_ms);
    root.SetField("images_decay_ms", normalized.images_decay_ms);
    root.SetField("selection_options", normalized.selection_options.ToJson());

    JsonValue panels_obj = JsonValue::MakeObject();
    panels_obj.SetField("displays", normalized.displays_panel.ToJson());
    panels_obj.SetField("selection", normalized.selection_panel.ToJson());
    panels_obj.SetField("details", normalized.details_panel.ToJson());
    panels_obj.SetField("images", normalized.images_panel.ToJson());
    panels_obj.SetField("logs", normalized.logs_panel.ToJson());
    panels_obj.SetField("debug", normalized.debug_panel.ToJson());
    root.SetField("panels", std::move(panels_obj));

    JsonValue sidebars_obj = JsonValue::MakeObject();
    sidebars_obj.SetField("left", normalized.left_sidebar.ToJson());
    sidebars_obj.SetField("right", normalized.right_sidebar.ToJson());
    root.SetField("sidebars", std::move(sidebars_obj));

    JsonValue arr = JsonValue::MakeArray();
    for (const auto& r : normalized.renderers) {
        if (r) {
            arr.PushBack(r->ToLayoutJson());
        }
    }
    root.SetField("renderers", std::move(arr));
    return root;
}

bool ConfigStore::SaveWorkspace(const WorkspaceConfig& ws) const {
    if (!IsEnabled() || ws.name.empty()) {
        return false;
    }

    const JsonValue root = SerializeWorkspace(ws);
    return WriteStringToFile(WorkspacePath(ws.name), root.ToJsonString(true, 4) + "\n");
}

bool ConfigStore::LoadWorkspaceParams(const std::string& name, JsonValue& out_params) const {
    if (!IsEnabled() || name.empty()) {
        return false;
    }

    std::string text;
    if (!ReadFileToString(WorkspaceParamsPath(name), text)) {
        return false;
    }

    const auto parsed = JsonValue::Parse(text);
    if (!parsed.has_value() || !parsed->IsObject()) {
        return false;
    }

    out_params = *parsed;
    return true;
}

bool ConfigStore::SaveWorkspaceParams(const std::string& name, const JsonValue& params) const {
    if (!IsEnabled() || name.empty() || !params.IsObject()) {
        return false;
    }

    return WriteStringToFile(WorkspaceParamsPath(name), params.ToJsonString(true, 4) + "\n");
}

WorkspaceConfig ConfigStore::CreateDefaultWorkspaceConfig() {
    WorkspaceConfig ws;
    ws.name = "default";

    auto grid = std::make_shared<GridRendererConfig>();
    grid->id = "renderer_1";
    grid->name = "Grid";
    grid->enabled = true;
    grid->expanded = false;
    grid->color_name = "gray";
    grid->grid_resolution = 1.0;
    grid->grid_subdivisions = 5;
    grid->grid_major_cells = 8;
    ws.renderers.push_back(std::move(grid));

    auto axes = std::make_shared<AxesRendererConfig>();
    axes->id = "renderer_2";
    axes->name = "Axes";
    axes->enabled = true;
    axes->expanded = false;
    axes->shape_style = "flat";
    axes->axes_style = "rgb";
    axes->color_name = "cyan";
    axes->axis_x_color = "red";
    axes->axis_y_color = "green";
    axes->axis_z_color = "blue";
    axes->axis_length = 2.5f;
    axes->line_radius = 0.03f;
    axes->head_ratio = 0.2f;
    axes->head_radius = 0.08f;
    ws.renderers.push_back(std::move(axes));

    auto cloud = std::make_shared<PointCloudRendererConfig>();
    cloud->id = "renderer_3";
    cloud->name = "Point Cloud";
    cloud->enabled = true;
    cloud->expanded = false;
    cloud->topic = "/input/lidar/front_ground";
    cloud->sync_pose_type = "pose_3d";
    cloud->sync_pose_topic = "/input/localization/pose";
    cloud->color_mode = "solid";
    cloud->color_name = "cyan";
    cloud->color_channel = "intensity";
    cloud->colormap = "jet";
    cloud->min_value = 0.0f;
    cloud->max_value = 1.0f;
    cloud->point_size = 3.0f;
    ws.renderers.push_back(std::move(cloud));

    auto pose = std::make_shared<Pose3DRendererConfig>();
    pose->id = "renderer_4";
    pose->name = "Pose 3D";
    pose->enabled = true;
    pose->expanded = false;
    pose->topic = "/input/localization/pose";
    pose->pose_style = "arrow";
    pose->color_name = "amber";
    pose->length = 1.2f;
    pose->line_radius = 0.04f;
    pose->head_ratio = 0.25f;
    pose->head_radius = 0.12f;
    pose->origin_radius = 0.12f;
    pose->robot_color = "blue";
    pose->robot_radius = 0.35f;
    pose->robot_height = 0.5f;
    ws.renderers.push_back(std::move(pose));

    auto log_view = std::make_shared<LogViewRendererConfig>();
    log_view->id = "renderer_5";
    log_view->name = "Runtime Log";
    log_view->enabled = false;
    log_view->expanded = false;
    log_view->topic = "/input/system/log";
    ws.renderers.push_back(std::move(log_view));

    NormalizeWorkspaceSidebarLayouts(ws);
    return ws;
}

WorkspaceConfig ConfigStore::CreateDefaultWorkspaceConfigFor(const std::string& name) {
    if (name != "tof_dynamic_obstacle") {
        WorkspaceConfig ws = CreateDefaultWorkspaceConfig();
        if (!name.empty()) {
            ws.name = name;
        }
        return ws;
    }

    WorkspaceConfig ws;
    ws.name = "tof_dynamic_obstacle";

    auto grid = std::make_shared<GridRendererConfig>();
    grid->id = "renderer_1";
    grid->name = "Grid";
    grid->enabled = true;
    grid->expanded = false;
    grid->color_name = "gray";
    grid->grid_resolution = 1.0;
    grid->grid_subdivisions = 5;
    grid->grid_major_cells = 8;
    ws.renderers.push_back(std::move(grid));

    auto axes = std::make_shared<AxesRendererConfig>();
    axes->id = "renderer_2";
    axes->name = "Axes";
    axes->enabled = true;
    axes->expanded = false;
    axes->shape_style = "flat";
    axes->axes_style = "rgb";
    axes->color_name = "cyan";
    axes->axis_x_color = "red";
    axes->axis_y_color = "green";
    axes->axis_z_color = "blue";
    axes->axis_length = 1.0f;
    axes->line_radius = 0.02f;
    axes->head_ratio = 0.2f;
    axes->head_radius = 0.05f;
    ws.renderers.push_back(std::move(axes));

    auto multi_tof = std::make_shared<MultiTofPointsRendererConfig>();
    multi_tof->id = "renderer_3";
    multi_tof->name = "Multi ToF Points";
    multi_tof->enabled = true;
    multi_tof->expanded = false;
    multi_tof->topic = "/input/tof/multi_points";
    multi_tof->sync_pose_type = "pose_3d";
    multi_tof->sync_pose_topic = "/input/localization/slam_pose_3d";
    multi_tof->top_color = "cyan";
    multi_tof->rear_color = "amber";
    multi_tof->bottom_color = "green";
    multi_tof->point_size = 3.0f;
    ws.renderers.push_back(std::move(multi_tof));

    auto slam_pose = std::make_shared<Pose3DRendererConfig>();
    slam_pose->id = "renderer_4";
    slam_pose->name = "SLAM Pose 3D";
    slam_pose->enabled = true;
    slam_pose->expanded = false;
    slam_pose->topic = "/input/localization/slam_pose_3d";
    slam_pose->pose_style = "robot";
    slam_pose->color_name = "amber";
    slam_pose->length = 0.4f;
    slam_pose->line_radius = 0.015f;
    slam_pose->head_ratio = 0.3f;
    slam_pose->head_radius = 0.04f;
    slam_pose->robot_color = "blue";
    slam_pose->robot_radius = 0.17f;
    slam_pose->robot_height = 0.15f;
    ws.renderers.push_back(std::move(slam_pose));

    auto make_split_cloud = [](const std::string& id,
                               const std::string& label,
                               const std::string& topic,
                               const std::string& color) {
        auto pc = std::make_shared<PointCloudRendererConfig>();
        pc->id = id;
        pc->name = label;
        pc->enabled = false;
        pc->expanded = false;
        pc->topic = topic;
        pc->sync_pose_type = "pose_3d";
        pc->sync_pose_topic = "/input/localization/slam_pose_3d";
        pc->color_mode = "solid";
        pc->color_name = color;
        pc->point_size = 3.0f;
        return pc;
    };
    ws.renderers.push_back(make_split_cloud("renderer_5", "ToF Top", "/sim/tof/top", "cyan"));
    ws.renderers.push_back(make_split_cloud("renderer_6", "ToF Rear", "/sim/tof/rear", "amber"));
    ws.renderers.push_back(make_split_cloud("renderer_7", "ToF Bottom", "/sim/tof/bottom", "green"));

    auto perceptor_log = std::make_shared<LogViewRendererConfig>();
    perceptor_log->id = "renderer_8";
    perceptor_log->name = "Perceptor Log";
    perceptor_log->enabled = false;
    perceptor_log->expanded = false;
    perceptor_log->topic = "/input/perceptor/log";
    ws.renderers.push_back(std::move(perceptor_log));

    NormalizeWorkspaceSidebarLayouts(ws);
    return ws;
}

}  // namespace robot_replay
