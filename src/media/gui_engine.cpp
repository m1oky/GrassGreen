#include "media/gui_engine.h"
#include "runtime/GrassHardware.h"
#include "media/GrassAudio.h"
#include "baremetal/GrassHAL.h"
#include "baremetal/GrassMMIO.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

#if defined(__SSE2__) || defined(_M_X64) || defined(__x86_64__)
#include <emmintrin.h>
#define GRASS_GUI_HAS_SSE2 1
#else
#define GRASS_GUI_HAS_SSE2 0
#endif

#if defined(_WIN32)
#include <commctrl.h>
#include <urlmon.h>
#include <gdiplus.h>
#include <mmsystem.h>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "urlmon.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "gdi32.lib")

using namespace Gdiplus;
#else
#include <cstdlib>
#include <cwchar>
#include <ctime>
#include <chrono>
#include <thread>
#include <unordered_map>
#if defined(__linux__)
#include <dlfcn.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <unistd.h>
#endif
namespace Gdiplus {
    typedef void Image;
    typedef void Bitmap;
}
#endif

using namespace std;

extern map<string, wstring> variables_cache;

namespace GrassGUI {

    SurfaceMode current_surface_mode = SurfaceMode::Auto;
    uint64_t freestanding_fb_addr = 0xE0000000;
    int freestanding_fb_pitch = 800 * 4;

    bool vd_plus_mode = true;
    GuiRendererKind requested_renderer_kind = GuiRendererKind::Auto;
    GlassBlurParams window_blur;
    uint8_t window_bg_alpha = 255;
    vector<int> container_stack;
    vector<Scene3DData> g_scenes3d;
    map<string, MeshData3D> g_mesh_cache;
    int current_scene3d_idx = -1;
    int current_s3d_submode = 0; // 0=scene, 1=camera, 2=sun, 3=light, 4=obj
    int current_s3d_light_idx = -1;
    int current_s3d_obj_idx = -1;
    int g_last_mouse_x = 0;
    int g_last_mouse_y = 0;
    bool g_orbit_dragging = false;
    int g_orbit_drag_mode = 0; // 1=orbit, 2=pan
    int g_orbit_scene_idx = -1;
    int g_orbit_last_x = 0;
    int g_orbit_last_y = 0;
    static inline uint64_t grass_get_ticks_ms() {
#if defined(_WIN32)
        return (uint64_t)GetTickCount64();
#else
        return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
    }

    static void request_redraw();

    uint64_t g_last_spin_tick = 0;
    double g_anim_time_sec = 0.0;
    CpuLegacyRenderer g_cpu_legacy_renderer;
    GpuVdppRenderer g_gpu_vdpp_renderer;
    IGuiRenderer* g_current_renderer = nullptr;
    bool g_gpu_fallback_logged = false;
    int focused_elem_idx = -1;
    float caret_pulse_phase = 0.0f; // Плавная дыхательная анимация каретки

    bool g_auto_size_display = false;
    bool g_dpi_awareness_initialized = false;
    int app_border_radius = 0;

    // Шапка окна (VD+ Header System)
    HeaderStyle current_header_style = HeaderStyle::Modern;
    bool user_specified_header_style = false;
    COLORREF header_bg_color = RGB(15, 23, 42); // Slate 900
    bool has_custom_header_color = false;
    COLORREF header_txt_color = RGB(244, 244, 245);
    int header_bar_height = 38;
    string header_buttons_mode = "all";
    string header_buttons_pos = "auto"; // "auto", "left", "right", "center"
    int header_buttons_offset = 0;      // Смещение кнопок по горизонтали в px
    string header_title_align = "auto"; // "auto", "left", "center", "right"
    bool is_dragging_header_buttons = false;
    int drag_buttons_start_x = 0;
    int drag_buttons_initial_offset = 0;

    struct HeaderLayout {
        string resolved_pos; // "left" or "right" or "center"
        int btn_start_x = 0;
        int btn_w = 48;
        int btn_h = 12;
        int btn_y = 12;

        // Для Dots:
        int dot_red_x = 0;
        int dot_yel_x = 0;
        int dot_grn_x = 0;

        // Для Modern/Glass/Emerald:
        int min_btn_x = 0;
        int max_btn_x = 0;
        int cls_btn_x = 0;
        int btn_size_w = 36;

        // Для заголовка:
        float title_x = 18.0f;
    };

    HeaderLayout compute_header_layout(int cw, float measured_title_w = 0.0f) {
        HeaderLayout hl;
        bool isDots = (current_header_style == HeaderStyle::Dots || current_header_style == HeaderStyle::Minimal);

        if (header_buttons_pos == "auto") {
            hl.resolved_pos = isDots ? "left" : "right";
        } else {
            hl.resolved_pos = header_buttons_pos;
        }

        hl.btn_y = (header_bar_height - 12) / 2;
        hl.btn_h = 12;

        if (isDots) {
            hl.btn_w = 48; // 3 точки по 12px с шагом 18px
            if (hl.resolved_pos == "right") {
                hl.btn_start_x = cw - 65 + header_buttons_offset;
            } else if (hl.resolved_pos == "center") {
                hl.btn_start_x = (cw - hl.btn_w) / 2 + header_buttons_offset;
            } else {
                hl.btn_start_x = 15 + header_buttons_offset;
            }
            hl.dot_red_x = hl.btn_start_x;
            hl.dot_yel_x = hl.btn_start_x + 18;
            hl.dot_grn_x = hl.btn_start_x + 36;
        } else {
            hl.btn_size_w = 36;
            hl.btn_w = 112; // 3 кнопки: min, max, close
            hl.btn_y = 4;
            hl.btn_h = header_bar_height - 8;
            if (hl.resolved_pos == "left") {
                hl.cls_btn_x = 10 + header_buttons_offset;
                hl.max_btn_x = 10 + 38 + header_buttons_offset;
                hl.min_btn_x = 10 + 76 + header_buttons_offset;
                hl.btn_start_x = 10 + header_buttons_offset;
            } else if (hl.resolved_pos == "center") {
                hl.btn_start_x = (cw - hl.btn_w) / 2 + header_buttons_offset;
                hl.min_btn_x = hl.btn_start_x;
                hl.max_btn_x = hl.btn_start_x + 38;
                hl.cls_btn_x = hl.btn_start_x + 76;
            } else {
                hl.btn_start_x = cw - 118 + header_buttons_offset;
                hl.min_btn_x = hl.btn_start_x;
                hl.max_btn_x = hl.btn_start_x + 38;
                hl.cls_btn_x = hl.btn_start_x + 76;
            }
        }

        // Позиция заголовка окна
        if (header_title_align == "center") {
            hl.title_x = max(10.0f, (cw - measured_title_w) / 2.0f);
        } else if (header_title_align == "right") {
            hl.title_x = max(10.0f, (float)(cw - measured_title_w - 20));
        } else if (header_title_align == "left") {
            if (hl.resolved_pos == "left") {
                hl.title_x = (float)(hl.btn_start_x + hl.btn_w + 14);
            } else {
                hl.title_x = isDots ? 18.0f : 34.0f;
            }
        } else {
            // "auto"
            if (hl.resolved_pos == "left") {
                hl.title_x = (float)(hl.btn_start_x + hl.btn_w + 14);
            } else {
                hl.title_x = isDots ? 18.0f : 34.0f;
            }
        }

        return hl;
    }

    // Вкладки (Tabs System)
    string current_active_tab = "main";
    string current_parsing_tab = ""; // По умолчанию пустая вкладка — постоянный каркас интерфейса

    // Реактивная интеграция с виртуальной машиной и таймеры
    VMCallbackRunner g_vm_callback_runner = nullptr;
    vector<TimerEntry> g_window_timers;
    struct GuiPoint { int x = 0; int y = 0; };
    wstring g_hovered_tooltip = L"";
    GuiPoint g_hovered_tooltip_pt = { 0, 0 };

    inline bool is_elem_visible(const UIElement& elem) {
        if (!elem.is_visible) return false;
        if (elem.tab_name.empty() || elem.tab_name == "all" || elem.tab_name == "global" || elem.tab_name == "__global__") {
            return true;
        }
        return elem.tab_name == current_active_tab;
    }

    // Частицы (Particle Engine)
    bool particles_active = false;
    vector<Particle> g_particles;
    COLORREF particle_color = RGB(34, 197, 94);
    float particle_speed_mult = 1.0f;
    int base_particle_count = 35;

    // Режим полного экрана
    bool start_in_fullscreen = false;

    // Автоматическое центрирование элементов окна
    bool window_auto_center_elements = false;

    // Z-Index и слои окон (Z-Order)
    bool window_is_topmost = false;
    int window_z_index = 0;
#if defined(_WIN32)
    HWND g_hwnd_main = NULL;

    void set_window_topmost(bool topmost) {
        window_is_topmost = topmost;
        if (g_hwnd_main && IsWindow(g_hwnd_main)) {
            SetWindowPos(g_hwnd_main, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        }
    }

    bool is_window_topmost() {
        return window_is_topmost;
    }

    void set_window_z_index(int z) {
        window_z_index = z;
        set_window_topmost(z > 0);
    }

    int get_window_z_index() {
        return window_z_index;
    }

    void bring_window_to_front() {
        if (g_hwnd_main && IsWindow(g_hwnd_main)) {
            BringWindowToTop(g_hwnd_main);
            SetForegroundWindow(g_hwnd_main);
            SetWindowPos(g_hwnd_main, (window_is_topmost || window_z_index > 0) ? HWND_TOPMOST : HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        }
    }
#else
    void set_window_topmost(bool topmost);
    bool is_window_topmost() { return window_is_topmost; }
    void set_window_z_index(int z) { window_z_index = z; set_window_topmost(z > 0); }
    int get_window_z_index() { return window_z_index; }
    void bring_window_to_front();
#endif

    // Рамка окна
    int win_border_width = 0;
    COLORREF win_border_color = RGB(39, 39, 42);

    wstring window_title = L"GrassGreen UI";
    int win_w = 640, win_h = 480;
    COLORREF bg_color = RGB(9, 9, 11);
    bool window_is_glass = false;

    wstring bg_image_path = L"";
    wstring app_icon_path = L"";
    Gdiplus::Image* pBgImage = NULL;

    vector<UIElement> elements;
    map<string, string> input_values_utf8;

    int last_idx = -1;
    bool trigger_show = false;
    string pending_switch_file = "";

    // Звуки кнопок по умолчанию (bind_synth / bind_sound "all" / "buttons")
    static bool g_default_btn_has_synth = false;
    static string g_default_btn_synth_wave = "sine";
    static double g_default_btn_synth_freq = 440.0;
    static int g_default_btn_synth_dur = 100;
    static double g_default_btn_synth_vol = 80.0;

    static bool g_default_btn_has_sound_file = false;
    static string g_default_btn_sound_file = "";

    // --- Вспомогательные функции ---

    wstring utf8_to_wstring(const string& str);
    string wstring_to_utf8(const wstring& wstr);

    string trim(const string& s);

    void cleanParentheses(string& str) {
        string res;
        for (char c : str) if (c != '(' && c != ')') res += c;
        str = res;
    }

    vector<string> split_csv_args(const string& raw) {
        vector<string> res;
        string cur;
        bool in_quotes = false;
        char quote_char = 0;
        for (char c : raw) {
            if ((c == '"' || c == '\'') && !in_quotes) {
                in_quotes = true;
                quote_char = c;
            } else if (c == quote_char && in_quotes) {
                in_quotes = false;
                quote_char = 0;
            } else if (c == ',' && !in_quotes) {
                res.push_back(trim(cur));
                cur.clear();
            } else if ((c == '(' || c == ')') && !in_quotes) {
                // пропускаем внешние скобки
            } else {
                cur += c;
            }
        }
        if (!cur.empty()) res.push_back(trim(cur));
        return res;
    }

    void cleanCarriageReturn(string& str) {
        if (!str.empty() && str.back() == '\r') str.pop_back();
    }

    string trim(const string& s) {
        size_t start = s.find_first_not_of(" \t\r\n");
        if (start == string::npos) return "";
        size_t end = s.find_last_not_of(" \t\r\n");
        return s.substr(start, end - start + 1);
    }

    string stripQuotes(string val) {
        val = trim(val);
        if (val.length() >= 4 && val.substr(0, 2) == "!!" && val.substr(val.length() - 2) == "!!") {
            return val.substr(2, val.length() - 4);
        }
        if (val.length() >= 2 && ((val.front() == '"' && val.back() == '"') || (val.front() == '\'' && val.back() == '\''))) {
            return val.substr(1, val.length() - 2);
        }
        return val;
    }

    static wstring format_time_parts(int year, int month, int day, int hour, int minute, int second, const string& fmt) {
        string f = fmt.empty() ? "HH:mm:ss" : fmt;
        char buf[128];
        if (f == "HH:mm:ss" || f == "time") {
            snprintf(buf, sizeof(buf), "%02d:%02d:%02d", hour, minute, second);
            return utf8_to_wstring(buf);
        } else if (f == "HH:mm") {
            snprintf(buf, sizeof(buf), "%02d:%02d", hour, minute);
            return utf8_to_wstring(buf);
        } else if (f == "date" || f == "DD.MM.YYYY") {
            snprintf(buf, sizeof(buf), "%02d.%02d.%04d", day, month, year);
            return utf8_to_wstring(buf);
        } else if (f == "datetime") {
            snprintf(buf, sizeof(buf), "%02d.%02d.%04d %02d:%02d:%02d", day, month, year, hour, minute, second);
            return utf8_to_wstring(buf);
        } else {
            string res = f;
            auto replace_all = [](string& str, const string& from, const string& to) {
                size_t pos = 0;
                while ((pos = str.find(from, pos)) != string::npos) {
                    str.replace(pos, from.length(), to);
                    pos += to.length();
                }
            };
            char h_buf[8], m_buf[8], s_buf[8], y_buf[8], mo_buf[8], d_buf[8];
            snprintf(h_buf, sizeof(h_buf), "%02d", hour);
            snprintf(m_buf, sizeof(m_buf), "%02d", minute);
            snprintf(s_buf, sizeof(s_buf), "%02d", second);
            snprintf(y_buf, sizeof(y_buf), "%04d", year);
            snprintf(mo_buf, sizeof(mo_buf), "%02d", month);
            snprintf(d_buf, sizeof(d_buf), "%02d", day);
            replace_all(res, "YYYY", y_buf);
            replace_all(res, "MM", mo_buf);
            replace_all(res, "DD", d_buf);
            replace_all(res, "HH", h_buf);
            replace_all(res, "mm", m_buf);
            replace_all(res, "ss", s_buf);
            return utf8_to_wstring(res);
        }
    }

#if defined(_WIN32)
    wstring format_current_time(const SYSTEMTIME& st, const string& fmt) {
        return format_time_parts(st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, fmt);
    }
#else
    wstring format_current_time_now(const string& fmt) {
        std::time_t t = std::time(nullptr);
        std::tm tm_now = {};
#if defined(__linux__)
        localtime_r(&t, &tm_now);
#else
        if (std::tm* p = std::localtime(&t)) tm_now = *p;
#endif
        return format_time_parts(tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
                                 tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec, fmt);
    }
#endif

    void set_surface_mode(SurfaceMode mode) {
        current_surface_mode = mode;
    }

    void set_surface_mode(const string& raw_mode) {
        string m = trim(raw_mode);
        cleanParentheses(m);
        m = stripQuotes(m);
        for (char& c : m) c = (char)::tolower(c);
        if (m == "auto") current_surface_mode = SurfaceMode::Auto;
        else if (m == "windowed" || m == "window") current_surface_mode = SurfaceMode::Windowed;
        else if (m == "freestanding" || m == "baremetal") current_surface_mode = SurfaceMode::Freestanding;
        else if (m == "borderless" || m == "overlay") current_surface_mode = SurfaceMode::Borderless;
    }

    SurfaceMode get_surface_mode() {
        return current_surface_mode;
    }

    SurfaceMode resolve_active_mode() {
        if (current_surface_mode == SurfaceMode::Auto) {
            if (GrassHAL::is_freestanding()) return SurfaceMode::Freestanding;
            return SurfaceMode::Windowed;
        }
        return current_surface_mode;
    }

    string get_surface_mode_name() {
        switch (resolve_active_mode()) {
            case SurfaceMode::Windowed: return "windowed";
            case SurfaceMode::Freestanding: return "freestanding";
            case SurfaceMode::Borderless: return "borderless";
            default: return "auto";
        }
    }

    void set_header_style(HeaderStyle style) {
        current_header_style = style;
        user_specified_header_style = true;
    }

    void set_header_style(const string& raw_style) {
        string s = trim(raw_style);
        cleanParentheses(s);
        s = stripQuotes(s);
        for (char& c : s) c = (char)::tolower(c);
        user_specified_header_style = true;
        if (s == "dots" || s == "mac" || s == "minimal" || s == "apple") {
            current_header_style = HeaderStyle::Dots;
        } else if (s == "modern" || s == "dark" || s == "win11" || s == "figma") {
            current_header_style = HeaderStyle::Modern;
        } else if (s == "glass" || s == "acrylic") {
            current_header_style = HeaderStyle::Glass;
        } else if (s == "emerald" || s == "grass") {
            current_header_style = HeaderStyle::Emerald;
        } else if (s == "none" || s == "off" || s == "0") {
            current_header_style = HeaderStyle::None;
        } else if (s == "native" || s == "os" || s == "win32") {
            current_header_style = HeaderStyle::Native;
        } else {
            current_header_style = HeaderStyle::Modern;
        }
    }

    HeaderStyle get_header_style() {
        return current_header_style;
    }

    void set_header_color(COLORREF col) {
        header_bg_color = col;
        has_custom_header_color = true;
    }

    void set_header_text_color(COLORREF col) {
        header_txt_color = col;
    }

    void set_header_height(int h) {
        header_bar_height = max(24, min(80, h));
    }

    void set_header_buttons(const string& mode) {
        string m = stripQuotes(mode);
        for (char& c : m) c = (char)::tolower(c);
        if (m == "left" || m == "right" || m == "center") {
            header_buttons_pos = m;
        } else {
            header_buttons_mode = m;
        }
    }

    void set_header_buttons_pos(const string& pos) {
        string p = stripQuotes(pos);
        for (char& c : p) c = (char)::tolower(c);
        header_buttons_pos = p;
    }

    string get_header_buttons_pos() {
        return header_buttons_pos;
    }

    void set_header_buttons_offset(int offset) {
        header_buttons_offset = offset;
    }

    int get_header_buttons_offset() {
        return header_buttons_offset;
    }

    void set_header_title_align(const string& align) {
        string a = stripQuotes(align);
        for (char& c : a) c = (char)::tolower(c);
        header_title_align = a;
    }

    string get_header_title_align() {
        return header_title_align;
    }

    void set_window_border(int width, COLORREF col) {
        win_border_width = max(0, width);
        win_border_color = col;
    }

    void set_current_tab(const string& tab_name) {
        current_active_tab = stripQuotes(tab_name);
    }

    string get_current_tab() {
        return current_active_tab;
    }

#if defined(_WIN32)
    static void sync_render_timer(HWND hwnd);
#endif

    void switch_tab(const string& tab_name) {
        current_active_tab = stripQuotes(tab_name);
        // Запуск анимации появления элементов для новой вкладки
        for (auto& elem : elements) {
            if (elem.tab_name == current_active_tab && elem.animated) {
                if (elem.anim_type == "pulse" || elem.anim_type == "glow") {
                    elem.alpha = 255;
                    elem.anim_progress = 1.0f;
                } else {
                    elem.alpha = 0;
                    elem.anim_progress = 0.0f;
                    if (elem.anim_type == "slide-up") elem.y = elem.orig_y + 15;
                }
            }
        }
        request_redraw();
#if defined(_WIN32)
        if (g_hwnd_main && IsWindow(g_hwnd_main)) {
            sync_render_timer(g_hwnd_main);
        }
#endif
    }

    void enable_particles(int count, COLORREF col, float speed) {
        particles_active = true;
        particle_color = col;
        particle_speed_mult = speed;
        base_particle_count = max(15, count);
        int target = (int)((float)base_particle_count * (float)(win_w * win_h) / (720.0f * 560.0f));
        target = max(base_particle_count, min(250, target));
        g_particles.clear();
        g_particles.resize(target);
        for (size_t i = 0; i < g_particles.size(); ++i) {
            auto& p = g_particles[i];
            p.x = (float)(rand() % max(100, win_w));
            p.y = (float)(rand() % max(100, win_h));
            p.vx = ((float)(rand() % 100 - 50) / 100.0f) * speed * 0.8f;
            p.vy = ((float)(rand() % 100 - 50) / 100.0f) * speed * 0.8f;
            p.size = (float)(rand() % 4 + 2);
            p.base_alpha = (float)(rand() % 90 + 50);
            p.alpha = p.base_alpha;
            p.pulse_speed = (float)(rand() % 40 + 20) / 1000.0f;
            p.pulse_t = (float)(rand() % 314) / 100.0f;
        }
    }

    void update_particles_for_size(int new_w, int new_h) {
        if (!particles_active) return;
        int target = (int)((float)base_particle_count * (float)(new_w * new_h) / (720.0f * 560.0f));
        target = max(base_particle_count, min(250, target));

        // Если размер окна существенно увеличился (например развернули на 2K/4K экран),
        // масштабируем координаты существующих частиц, чтобы они не скапливались в левом верхнем углу
        if (win_w > 100 && win_h > 100 && (new_w > win_w * 1.15f || new_h > win_h * 1.15f)) {
            float scale_x = (float)new_w / (float)win_w;
            float scale_y = (float)new_h / (float)win_h;
            for (auto& p : g_particles) {
                p.x = fmodf(p.x * scale_x, (float)new_w);
                p.y = fmodf(p.y * scale_y, (float)new_h);
            }
        }

        size_t old_sz = g_particles.size();
        if ((int)old_sz < target) {
            g_particles.resize(target);
            for (size_t i = old_sz; i < g_particles.size(); ++i) {
                auto& p = g_particles[i];
                p.x = (float)(rand() % max(100, new_w));
                p.y = (float)(rand() % max(100, new_h));
                p.vx = ((float)(rand() % 100 - 50) / 100.0f) * particle_speed_mult * 0.8f;
                p.vy = ((float)(rand() % 100 - 50) / 100.0f) * particle_speed_mult * 0.8f;
                p.size = (float)(rand() % 4 + 2);
                p.base_alpha = (float)(rand() % 90 + 50);
                p.alpha = p.base_alpha;
                p.pulse_speed = (float)(rand() % 40 + 20) / 1000.0f;
                p.pulse_t = (float)(rand() % 314) / 100.0f;
            }
        }
    }

    void set_fullscreen(bool enable) {
        start_in_fullscreen = enable;
    }

    bool is_fullscreen() {
        return start_in_fullscreen;
    }

    void set_auto_center_elements(bool enable) {
        window_auto_center_elements = enable;
    }

    bool is_auto_center_enabled() {
        return window_auto_center_elements;
    }

    bool are_particles_enabled() {
        return particles_active;
    }

    void set_vd_plus(bool enable) {
        vd_plus_mode = enable;
    }

    bool is_vd_plus_enabled() {
        return vd_plus_mode;
    }

    void set_renderer_kind(GuiRendererKind kind) {
        requested_renderer_kind = kind;
    }

    void set_renderer_kind(const string& engine_name) {
        string s = trim(engine_name);
        cleanParentheses(s);
        s = stripQuotes(s);
        for (char& c : s) c = (char)::tolower((unsigned char)c);
        if (s == "vd++" || s == "vdpp" || s == "gpu" || s == "d3d11" || s == "gl") {
            requested_renderer_kind = GuiRendererKind::GpuVdpp;
        } else if (s == "vd+" || s == "vdplus" || s == "cpu" || s == "legacy" || s == "interface") {
            requested_renderer_kind = GuiRendererKind::CpuLegacy;
        } else {
            requested_renderer_kind = GuiRendererKind::Auto;
        }
    }

    GuiRendererKind get_renderer_kind() {
        return requested_renderer_kind;
    }

    string get_active_renderer_name() {
        if (g_current_renderer) return g_current_renderer->name();
        if (GrassHAL::is_freestanding() || resolve_active_mode() == SurfaceMode::Freestanding ||
            requested_renderer_kind == GuiRendererKind::CpuLegacy) {
            return g_cpu_legacy_renderer.name();
        }
        return (requested_renderer_kind == GuiRendererKind::GpuVdpp) ? g_gpu_vdpp_renderer.name() : g_cpu_legacy_renderer.name();
    }

    bool is_gpu_renderer_active() {
        return g_current_renderer && g_current_renderer->is_gpu_accelerated();
    }

    static bool hex_to_rgba(string hex, uint8_t& r, uint8_t& g, uint8_t& b, uint8_t& a, bool& has_alpha) {
        cleanParentheses(hex);
        hex = stripQuotes(hex);
        has_alpha = false;
        r = 255; g = 255; b = 255; a = 255;
        if (hex.empty()) return false;
        if (hex[0] == '#') hex = hex.substr(1);
        if (hex.length() == 3) {
            string expanded;
            for (char c : hex) { expanded += c; expanded += c; }
            hex = expanded;
        } else if (hex.length() == 4) {
            string expanded;
            for (char c : hex) { expanded += c; expanded += c; }
            hex = expanded;
        }
        if (hex.length() < 6) return false;
        try {
            r = (uint8_t)std::stoul(hex.substr(0, 2), nullptr, 16);
            g = (uint8_t)std::stoul(hex.substr(2, 2), nullptr, 16);
            b = (uint8_t)std::stoul(hex.substr(4, 2), nullptr, 16);
            if (hex.length() >= 8) {
                a = (uint8_t)std::stoul(hex.substr(6, 2), nullptr, 16);
                has_alpha = true;
            }
            return true;
        } catch (...) {
            return false;
        }
    }

    static void parse_tint_args(const string& raw, uint8_t& r, uint8_t& g, uint8_t& b, uint8_t& a) {
        vector<string> parts = split_csv_args(raw);
        r = 13; g = 17; b = 23; a = 153;
        if (parts.empty()) return;
        bool has_a = false;
        hex_to_rgba(parts[0], r, g, b, a, has_a);
        if (parts.size() >= 2) {
            try {
                float av = std::stof(stripQuotes(parts[1]));
                if (av <= 1.0f) a = (uint8_t)max(0, min(255, (int)std::lround(av * 255.0f)));
                else a = (uint8_t)max(0, min(255, (int)std::lround(av)));
            } catch (...) {}
        } else if (!has_a) {
            a = 153;
        }
    }

    void set_window_blur(float radius) {
        window_blur.blur_radius = max(0.0f, min(128.0f, radius));
    }

    void set_window_blur_passes(int passes) {
        window_blur.blur_passes = max(1, min(6, passes));
    }

    void set_window_blur_noise(float amount) {
        window_blur.blur_noise = max(0.0f, min(1.0f, amount));
    }

    void set_window_blur_vibrancy(float factor) {
        window_blur.blur_vibrancy = max(0.5f, min(2.0f, factor));
    }

    void set_window_blur_tint(const string& rgba_or_args) {
        parse_tint_args(rgba_or_args, window_blur.tint_r, window_blur.tint_g, window_blur.tint_b, window_blur.tint_a);
        window_blur.has_tint = true;
    }

    GlassBlurParams get_window_blur_params() {
        return window_blur;
    }

    bool is_element_visible_in_state(const UIElement& elem, const string& active_tab) {
        if (!elem.is_visible) return false;
        if (elem.tab_name.empty() || elem.tab_name == "all" || elem.tab_name == "global" || elem.tab_name == "__global__") {
            return true;
        }
        return elem.tab_name == active_tab;
    }

    void set_freestanding_framebuffer(uint64_t physical_addr, int width, int height, int pitch) {
        freestanding_fb_addr = physical_addr;
        if (width > 0) win_w = width;
        if (height > 0) win_h = height;
        if (pitch > 0) freestanding_fb_pitch = pitch;
    }

    uint64_t get_freestanding_framebuffer_addr() {
        return freestanding_fb_addr;
    }

    void enable_high_dpi_awareness() {
        if (g_dpi_awareness_initialized) return;
        g_dpi_awareness_initialized = true;
#if defined(_WIN32)
        HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
        if (hUser32) {
            typedef BOOL(WINAPI* SetProcessDpiAwarenessContextProc)(HANDLE);
            SetProcessDpiAwarenessContextProc pSetContext = 
                (SetProcessDpiAwarenessContextProc)GetProcAddress(hUser32, "SetProcessDpiAwarenessContext");
            if (pSetContext) {
                pSetContext((HANDLE)-4);
                return;
            }
        }
        HMODULE hShcore = LoadLibraryW(L"shcore.dll");
        if (hShcore) {
            typedef HRESULT(WINAPI* SetProcessDpiAwarenessProc)(int);
            SetProcessDpiAwarenessProc pSetAwareness = 
                (SetProcessDpiAwarenessProc)GetProcAddress(hShcore, "SetProcessDpiAwareness");
            if (pSetAwareness) {
                pSetAwareness(2);
                FreeLibrary(hShcore);
                return;
            }
            FreeLibrary(hShcore);
        }
        SetProcessDPIAware();
#endif
    }

    float get_dpi_scale() {
        enable_high_dpi_awareness();
#if defined(_WIN32)
        HDC hdc = GetDC(NULL);
        if (!hdc) return 1.0f;
        int dpiX = GetDeviceCaps(hdc, LOGPIXELSX);
        ReleaseDC(NULL, hdc);
        float scale = 1.0f;
        if (dpiX > 0) scale = (float)dpiX / 96.0f;
        if (scale <= 1.05f) {
            int screenW = GetSystemMetrics(SM_CXSCREEN);
            if (screenW >= 3840) scale = 2.0f;
            else if (screenW >= 2560) scale = 1.25f;
        }
        return scale;
#else
        if (const char* s = getenv("GDK_SCALE")) {
            float v = (float)atof(s);
            if (v >= 1.0f && v <= 4.0f) return v;
        }
        if (const char* s = getenv("QT_SCALE_FACTOR")) {
            float v = (float)atof(s);
            if (v >= 1.0f && v <= 4.0f) return v;
        }
        return 1.0f;
#endif
    }

    void auto_size_display(bool enable) {
        g_auto_size_display = enable;
        if (enable) enable_high_dpi_awareness();
    }

    bool is_auto_size_display_enabled() {
        return g_auto_size_display;
    }

    void set_app_border_radius(int radius) {
        app_border_radius = max(0, radius);
    }

    int get_app_border_radius() {
        return app_border_radius;
    }

    wstring utf8_to_wstring(const string& str) {
        if (str.empty()) return L"";
#if defined(_WIN32)
        int len = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, NULL, 0);
        if (len <= 0) return L"";
        wstring wstr(len, 0);
        MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, &wstr[0], len);
        if (!wstr.empty() && wstr.back() == L'\0') wstr.pop_back();
        return wstr;
#else
        size_t len = mbstowcs(nullptr, str.c_str(), 0);
        if (len == (size_t)-1) return L"";
        wstring wstr(len, 0);
        mbstowcs(&wstr[0], str.c_str(), len);
        return wstr;
#endif

using namespace std;
    }

    string wstring_to_utf8(const wstring& wstr) {
        if (wstr.empty()) return "";
#if defined(_WIN32)
        int len = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, NULL, 0, NULL, NULL);
        if (len <= 0) return "";
        string str(len, 0);
        WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, &str[0], len, NULL, NULL);
        if (!str.empty() && str.back() == '\0') str.pop_back();
        return str;
#else
        size_t len = wcstombs(nullptr, wstr.c_str(), 0);
        if (len == (size_t)-1) return "";
        string str(len, 0);
        wcstombs(&str[0], wstr.c_str(), len);
        return str;
#endif

using namespace std;
    }

    void unpack_cached_vars(wstring& text) {
        size_t start = text.find(L"{");
        while (start != wstring::npos) {
            size_t end = text.find(L"}", start);
            if (end != wstring::npos) {
                wstring var_name = text.substr(start + 1, end - start - 1);
                string utf8_var = wstring_to_utf8(var_name);
                string clean_var = utf8_var;
                if (clean_var.size() > 2 && clean_var.substr(clean_var.size() - 2) == "()") {
                    clean_var = clean_var.substr(0, clean_var.size() - 2);
                }
                if (clean_var == "to_str" || clean_var == "to_string" || clean_var == "to_num") {
                    text.replace(start, (end - start) + 1, L"");
                    start = text.find(L"{", start);
                } else if (variables_cache.count(utf8_var)) {
                    wstring val = variables_cache[utf8_var];
                    text.replace(start, (end - start) + 1, val);
                    start = text.find(L"{", start + val.length());
                } else if (variables_cache.count(clean_var)) {
                    wstring val = variables_cache[clean_var];
                    text.replace(start, (end - start) + 1, val);
                    start = text.find(L"{", start + val.length());
                } else {
                    string hw_val = "";
                    if (clean_var == "hw_cpu_brand" || clean_var == "cpu_brand" || clean_var == "cpu_name") hw_val = GrassHardware::cpu_brand();
                    else if (clean_var == "hw_cpu_vendor" || clean_var == "cpu_vendor") hw_val = GrassHardware::cpu_vendor();
                    else if (clean_var == "hw_cpu_cores" || clean_var == "cpu_cores") hw_val = to_string(GrassHardware::cpu_cores());
                    else if (clean_var == "hw_cpu_threads" || clean_var == "cpu_threads") hw_val = to_string(GrassHardware::cpu_threads());
                    else if (clean_var == "hw_cpu_freq" || clean_var == "cpu_freq") hw_val = to_string(GrassHardware::cpu_freq_mhz());
                    else if (clean_var == "hw_cpu_temp" || clean_var == "cpu_temp") hw_val = to_string(GrassHardware::cpu_temp());
                    else if (clean_var == "hw_cpu_virt" || clean_var == "cpu_virt") hw_val = GrassHardware::cpu_virt();
                    else if (clean_var == "hw_ram_total" || clean_var == "ram_total") hw_val = to_string(GrassHardware::ram_total_mb());
                    else if (clean_var == "hw_ram_used" || clean_var == "ram_used" || clean_var == "proc_mem") hw_val = to_string(GrassHardware::ram_used_mb());
                    else if (clean_var == "hw_ram_free" || clean_var == "ram_free") hw_val = to_string(GrassHardware::ram_free_mb());
                    else if (clean_var == "hw_ram_cached" || clean_var == "ram_cached") hw_val = to_string(GrassHardware::ram_cached_mb());
                    else if (clean_var == "hw_ram_speed" || clean_var == "ram_speed") hw_val = to_string(GrassHardware::ram_speed_mhz());
                    else if (clean_var == "hw_ram_form" || clean_var == "ram_form") hw_val = GrassHardware::ram_form();
                    else if (clean_var == "hw_disk_model" || clean_var == "disk_model") hw_val = GrassHardware::disk_model();
                    else if (clean_var == "hw_disk_size" || clean_var == "disk_size") hw_val = to_string(GrassHardware::disk_size_gb());
                    else if (clean_var == "hw_disk_free" || clean_var == "disk_free") hw_val = to_string(GrassHardware::disk_free_gb());
                    else if (clean_var == "hw_disk_type" || clean_var == "disk_type") hw_val = GrassHardware::disk_type();
                    else if (clean_var == "hw_net_adapter" || clean_var == "net_adapter") hw_val = GrassHardware::net_adapter();
                    else if (clean_var == "hw_net_ipv4" || clean_var == "net_ipv4" || clean_var == "net_ip") hw_val = GrassHardware::net_ipv4();
                    else if (clean_var == "hw_net_ipv6" || clean_var == "net_ipv6") hw_val = GrassHardware::net_ipv6();
                    else if (clean_var == "hw_gpu_name" || clean_var == "gpu_name") hw_val = GrassHardware::gpu_name();
                    else if (clean_var == "hw_gpu_vram_total" || clean_var == "gpu_vram") hw_val = to_string(GrassHardware::gpu_vram_total_mb());
                    else if (clean_var == "hw_gpu_temp" || clean_var == "gpu_temp") hw_val = to_string(GrassHardware::gpu_temp());
                    else if (clean_var == "hw_uptime_str" || clean_var == "uptime_str") hw_val = GrassHardware::uptime_str();
                    else if (clean_var == "hw_uptime_sec" || clean_var == "uptime_sec") hw_val = to_string(GrassHardware::uptime_sec());
                    else if (clean_var == "hw_board_vendor" || clean_var == "board_vendor") hw_val = GrassHardware::board_vendor();
                    else if (clean_var == "hw_board_model" || clean_var == "board_model") hw_val = GrassHardware::board_model();
                    else if (clean_var == "hw_bios_vendor" || clean_var == "bios_vendor") hw_val = GrassHardware::bios_vendor();
                    else if (clean_var == "hw_bios_date" || clean_var == "bios_date") hw_val = GrassHardware::bios_date();
                    else if (clean_var == "hw_bios_version" || clean_var == "bios_version") hw_val = GrassHardware::bios_version();
                    else if (clean_var == "hw_pci_count" || clean_var == "pci_count") hw_val = to_string(GrassHardware::pci_count());

                    if (!hw_val.empty()) {
                        wstring val = utf8_to_wstring(hw_val);
                        text.replace(start, (end - start) + 1, val);
                        start = text.find(L"{", start + val.length());
                    } else {
                        start = text.find(L"{", end + 1);
                    }
                }
            } else {
                break;
            }
        }
        string full_u8 = wstring_to_utf8(text);
        if (variables_cache.count(full_u8)) {
            text = variables_cache[full_u8];
        }
    }

    COLORREF hex_to_rgb(string hex) {
        cleanParentheses(hex);
        hex = stripQuotes(hex);
        if (hex.empty()) return RGB(255, 255, 255);
        if (hex[0] == '#') hex = hex.substr(1);
        if (hex.length() == 3) {
            string expanded = "";
            for (char c : hex) { expanded += c; expanded += c; }
            hex = expanded;
        }
        if (hex.length() < 6) return RGB(255, 255, 255);
        try {
            unsigned int r = 0, g = 0, b = 0;
            stringstream ss;
            ss << std::hex << hex.substr(0, 2); ss >> r; ss.clear();
            ss << std::hex << hex.substr(2, 2); ss >> g; ss.clear();
            ss << std::hex << hex.substr(4, 2); ss >> b;
            return RGB(r, g, b);
        } catch (...) {
            return RGB(255, 255, 255);
        }
    }

    void parse_two_args_fixed(string str, int& a1, int& a2) {
        cleanParentheses(str);
        for (char& c : str) if (c == ',') c = ' ';
        stringstream ss(str);
        ss >> a1 >> a2;
    }

    int find_target_index(string arg) {
        cleanParentheses(arg);
        arg = stripQuotes(arg);
        if (arg.empty()) return last_idx;
        for (size_t i = 0; i < elements.size(); i++) {
            if (elements[i].id == arg) return (int)i;
        }
        return last_idx;
    }

#if defined(_WIN32)
    void MakeRoundedRectPath(GraphicsPath& path, REAL x, REAL y, REAL w, REAL h, REAL radius) {
        path.Reset();
        if (radius <= 0.5f || w <= 0.0f || h <= 0.0f) {
            path.AddRectangle(RectF(x, y, w, h));
            return;
        }
        REAL max_r = (w < h ? w : h) / 2.0f;
        if (radius > max_r) radius = max_r;
        REAL dia = radius * 2.0f;
        REAL right = x + w;
        REAL bottom = y + h;

        path.AddArc(x, y, dia, dia, 180.0f, 90.0f);
        path.AddLine(x + radius, y, right - radius, y);
        path.AddArc(right - dia, y, dia, dia, 270.0f, 90.0f);
        path.AddLine(right, y + radius, right, bottom - radius);
        path.AddArc(right - dia, bottom - dia, dia, dia, 0.0f, 90.0f);
        path.AddLine(right - radius, bottom, x + radius, bottom);
        path.AddArc(x, bottom - dia, dia, dia, 90.0f, 90.0f);
        path.AddLine(x, bottom - radius, x, y + radius);
        path.CloseFigure();
    }

    void DrawSmoothRoundedBorder(Graphics& g, REAL x, REAL y, REAL w, REAL h, REAL radius, REAL strokeW, Color color) {
        if (strokeW <= 0.0f || w <= 0.0f || h <= 0.0f) return;
        REAL half = strokeW * 0.5f;
        GraphicsPath sPath;
        MakeRoundedRectPath(sPath, x + half, y + half, w - strokeW, h - strokeW, max(0.0f, radius - half));
        Pen pen(color, strokeW);
        g.DrawPath(&pen, &sPath);
    }

    void DrawVDSoftShadow(Graphics& g, REAL x, REAL y, REAL w, REAL h, REAL radius, int blur, COLORREF col = RGB(0,0,0)) {
        if (w <= 0 || h <= 0) return;
        BYTE cr = GetRValue(col), cg = GetGValue(col), cb = GetBValue(col);
        int steps = 4;
        REAL step_expand = (REAL)max(4, blur) / (REAL)steps;
        BYTE base_alpha = 20;

        for (int s = steps; s >= 1; --s) {
            REAL exp = step_expand * s;
            REAL sx = x - exp * 0.5f;
            REAL sy = y + (exp * 0.45f);
            REAL sw = w + exp;
            REAL sh = h + exp;
            REAL sr = radius + exp * 0.5f;

            BYTE alpha = (BYTE)(base_alpha * (steps - s + 1) / steps);
            GraphicsPath sPath;
            MakeRoundedRectPath(sPath, sx, sy, sw, sh, sr);
            SolidBrush sBrush(Color(alpha, cr, cg, cb));
            g.FillPath(&sBrush, &sPath);
        }
    }

    void DrawVDGlow(Graphics& g, REAL x, REAL y, REAL w, REAL h, REAL radius, int glow_rad, COLORREF col) {
        if (glow_rad <= 0 || w <= 0 || h <= 0) return;
        BYTE cr = GetRValue(col), cg = GetGValue(col), cb = GetBValue(col);
        int steps = 3;
        for (int i = steps; i >= 1; --i) {
            REAL exp = (REAL)glow_rad * ((REAL)i / (REAL)steps);
            BYTE alpha = (BYTE)(60 / i);
            GraphicsPath gPath;
            MakeRoundedRectPath(gPath, x - exp, y - exp, w + exp * 2.0f, h + exp * 2.0f, radius + exp);
            SolidBrush gBrush(Color(alpha, cr, cg, cb));
            g.FillPath(&gBrush, &gPath);
        }
    }

    // ── Векторный рендерер SVG ──
    static string getSvgAttr(const string& tag, const string& attr) {
        string pattern = attr + "=\"";
        size_t p = tag.find(pattern);
        if (p == string::npos) {
            pattern = attr + "='";
            p = tag.find(pattern);
            if (p == string::npos) return "";
        }
        size_t start = p + pattern.length();
        size_t end = tag.find(tag[start - 1], start);
        if (end == string::npos) return "";
        return tag.substr(start, end - start);
    }

    static Color parseSvgColor(const string& val, const map<string, pair<Color, Color>>& grads, bool& is_grad, pair<Color, Color>& grad_pair) {
        is_grad = false;
        string v = trim(val);
        if (v.empty() || v == "none") return Color(0, 0, 0, 0);
        if (v.find("url(#") == 0) {
            size_t end = v.find(')');
            if (end != string::npos) {
                string gid = v.substr(5, end - 5);
                if (grads.count(gid)) {
                    is_grad = true;
                    grad_pair = grads.at(gid);
                    return grad_pair.first;
                }
            }
        }
        if (v[0] == '#') {
            COLORREF rgb = hex_to_rgb(v);
            return Color(255, GetRValue(rgb), GetGValue(rgb), GetBValue(rgb));
        }
        if (v == "white") return Color(255, 255, 255, 255);
        if (v == "black") return Color(255, 0, 0, 0);
        if (v == "red") return Color(255, 239, 68, 68);
        if (v == "green") return Color(255, 34, 197, 94);
        if (v == "blue") return Color(255, 59, 130, 246);
        return Color(255, 244, 244, 245);
    }

    void RenderSVG(Graphics& g, const wstring& svg_path, REAL targetX, REAL targetY, REAL targetW, REAL targetH) {
        string path_utf8 = wstring_to_utf8(svg_path);
        ifstream in(path_utf8);
        if (!in.is_open()) return;
        string content((istreambuf_iterator<char>(in)), istreambuf_iterator<char>());
        in.close();

        REAL vbX = 0, vbY = 0, vbW = 100, vbH = 100;
        size_t svgTagPos = content.find("<svg");
        if (svgTagPos != string::npos) {
            size_t svgTagEnd = content.find('>', svgTagPos);
            if (svgTagEnd != string::npos) {
                string svgHeader = content.substr(svgTagPos, svgTagEnd - svgTagPos);
                string vb = getSvgAttr(svgHeader, "viewBox");
                if (!vb.empty()) {
                    for (char& c : vb) if (c == ',') c = ' ';
                    stringstream ss(vb);
                    ss >> vbX >> vbY >> vbW >> vbH;
                } else {
                    string sw = getSvgAttr(svgHeader, "width");
                    string sh = getSvgAttr(svgHeader, "height");
                    try { if (!sw.empty()) vbW = stof(sw); } catch(...) {}
                    try { if (!sh.empty()) vbH = stof(sh); } catch(...) {}
                }
            }
        }
        if (vbW <= 0) vbW = 100;
        if (vbH <= 0) vbH = 100;

        auto mapX = [&](REAL x) -> REAL { return targetX + (x - vbX) * (targetW / vbW); };
        auto mapY = [&](REAL y) -> REAL { return targetY + (y - vbY) * (targetH / vbH); };
        auto mapD = [&](REAL d) -> REAL { return d * (targetW / vbW); };

        map<string, pair<Color, Color>> gradients;
        size_t gradPos = 0;
        while ((gradPos = content.find("<linearGradient", gradPos)) != string::npos) {
            size_t gradEnd = content.find("</linearGradient>", gradPos);
            if (gradEnd == string::npos) break;
            string gBlock = content.substr(gradPos, gradEnd - gradPos);
            string gid = getSvgAttr(gBlock, "id");
            Color c1(255, 0, 179, 89), c2(255, 0, 255, 204);
            size_t s1 = gBlock.find("<stop");
            if (s1 != string::npos) {
                string col1 = getSvgAttr(gBlock.substr(s1), "stop-color");
                if (!col1.empty()) {
                    COLORREF r = hex_to_rgb(col1);
                    c1 = Color(255, GetRValue(r), GetGValue(r), GetBValue(r));
                }
                size_t s2 = gBlock.find("<stop", s1 + 5);
                if (s2 != string::npos) {
                    string col2 = getSvgAttr(gBlock.substr(s2), "stop-color");
                    if (!col2.empty()) {
                        COLORREF r = hex_to_rgb(col2);
                        c2 = Color(255, GetRValue(r), GetGValue(r), GetBValue(r));
                    }
                }
            }
            if (!gid.empty()) gradients[gid] = { c1, c2 };
            gradPos = gradEnd + 17;
        }

        RectF tRect(targetX, targetY, targetW, targetH);
        auto makeBrush = [&](const string& fillStr) -> Brush* {
            bool isG = false; pair<Color, Color> gp;
            Color c = parseSvgColor(fillStr, gradients, isG, gp);
            if (c.GetAlpha() == 0) return NULL;
            if (isG) return new LinearGradientBrush(tRect, gp.first, gp.second, 45.0f);
            return new SolidBrush(c);
        };

        auto makePen = [&](const string& strokeStr, REAL sw, const string& cap) -> Pen* {
            if (strokeStr.empty() || strokeStr == "none") return NULL;
            bool isG = false; pair<Color, Color> gp;
            Color c = parseSvgColor(strokeStr, gradients, isG, gp);
            REAL realW = max(1.0f, mapD(sw));
            Pen* p = NULL;
            if (isG) {
                LinearGradientBrush lgb(tRect, gp.first, gp.second, 45.0f);
                p = new Pen(&lgb, realW);
            } else {
                p = new Pen(c, realW);
            }
            if (cap == "round") {
                p->SetStartCap(LineCapRound);
                p->SetEndCap(LineCapRound);
                p->SetLineJoin(LineJoinRound);
            }
            return p;
        };

        size_t tagPos = 0;
        while ((tagPos = content.find('<', tagPos)) != string::npos) {
            size_t tagEnd = content.find('>', tagPos);
            if (tagEnd == string::npos) break;
            string tag = content.substr(tagPos, tagEnd - tagPos + 1);
            tagPos = tagEnd + 1;

            if (tag.find("<rect") == 0) {
                REAL rx = 0, ry = 0, rw = 0, rh = 0, rrad = 0;
                try {
                    string sx = getSvgAttr(tag, "x"); if (!sx.empty()) rx = stof(sx);
                    string sy = getSvgAttr(tag, "y"); if (!sy.empty()) ry = stof(sy);
                    string sw = getSvgAttr(tag, "width"); if (!sw.empty()) rw = stof(sw);
                    string sh = getSvgAttr(tag, "height"); if (!sh.empty()) rh = stof(sh);
                    string sr = getSvgAttr(tag, "rx"); if (!sr.empty()) rrad = stof(sr);
                } catch(...) {}

                Brush* br = makeBrush(getSvgAttr(tag, "fill"));
                REAL sw = 1.0f;
                try { string s = getSvgAttr(tag, "stroke-width"); if (!s.empty()) sw = stof(s); } catch(...) {}
                Pen* pen = makePen(getSvgAttr(tag, "stroke"), sw, getSvgAttr(tag, "stroke-linecap"));

                GraphicsPath rPath;
                MakeRoundedRectPath(rPath, mapX(rx), mapY(ry), mapD(rw), mapD(rh), mapD(rrad));
                if (br) { g.FillPath(br, &rPath); delete br; }
                if (pen) { g.DrawPath(pen, &rPath); delete pen; }
            }
            else if (tag.find("<circle") == 0) {
                REAL cx = 0, cy = 0, cr = 0;
                try {
                    string scx = getSvgAttr(tag, "cx"); if (!scx.empty()) cx = stof(scx);
                    string scy = getSvgAttr(tag, "cy"); if (!scy.empty()) cy = stof(scy);
                    string scr = getSvgAttr(tag, "r"); if (!scr.empty()) cr = stof(scr);
                } catch(...) {}

                Brush* br = makeBrush(getSvgAttr(tag, "fill"));
                REAL sw = 1.0f;
                try { string s = getSvgAttr(tag, "stroke-width"); if (!s.empty()) sw = stof(s); } catch(...) {}
                Pen* pen = makePen(getSvgAttr(tag, "stroke"), sw, getSvgAttr(tag, "stroke-linecap"));

                REAL ex = mapX(cx - cr), ey = mapY(cy - cr), ed = mapD(cr * 2.0f);
                if (br) { g.FillEllipse(br, ex, ey, ed, ed); delete br; }
                if (pen) { g.DrawEllipse(pen, ex, ey, ed, ed); delete pen; }
            }
            else if (tag.find("<ellipse") == 0) {
                REAL cx = 0, cy = 0, rx = 0, ry = 0;
                try {
                    string scx = getSvgAttr(tag, "cx"); if (!scx.empty()) cx = stof(scx);
                    string scy = getSvgAttr(tag, "cy"); if (!scy.empty()) cy = stof(scy);
                    string srx = getSvgAttr(tag, "rx"); if (!srx.empty()) rx = stof(srx);
                    string sry = getSvgAttr(tag, "ry"); if (!sry.empty()) ry = stof(sry);
                } catch(...) {}

                Brush* br = makeBrush(getSvgAttr(tag, "fill"));
                REAL sw = 1.0f;
                try { string s = getSvgAttr(tag, "stroke-width"); if (!s.empty()) sw = stof(s); } catch(...) {}
                Pen* pen = makePen(getSvgAttr(tag, "stroke"), sw, getSvgAttr(tag, "stroke-linecap"));

                REAL ex = mapX(cx - rx), ey = mapY(cy - ry), ew = mapD(rx * 2.0f), eh = mapD(ry * 2.0f);
                if (br) { g.FillEllipse(br, ex, ey, ew, eh); delete br; }
                if (pen) { g.DrawEllipse(pen, ex, ey, ew, eh); delete pen; }
            }
            else if (tag.find("<path") == 0) {
                string d = getSvgAttr(tag, "d");
                if (!d.empty()) {
                    GraphicsPath pPath;
                    for (char& c : d) if (c == ',') c = ' ';
                    stringstream ss(d);
                    char cmd = 0;
                    REAL curX = 0, curY = 0;

                    while (ss >> cmd) {
                        if (isalpha(cmd)) {
                            if (cmd == 'M' || cmd == 'm') {
                                REAL px = 0, py = 0;
                                if (ss >> px >> py) {
                                    if (cmd == 'm') { curX += px; curY += py; }
                                    else { curX = px; curY = py; }
                                    pPath.StartFigure();
                                }
                            }
                            else if (cmd == 'L' || cmd == 'l') {
                                REAL px = 0, py = 0;
                                while (ss >> px >> py) {
                                    REAL nextX = (cmd == 'l') ? curX + px : px;
                                    REAL nextY = (cmd == 'l') ? curY + py : py;
                                    pPath.AddLine(mapX(curX), mapY(curY), mapX(nextX), mapY(nextY));
                                    curX = nextX; curY = nextY;
                                    if (ss.peek() == EOF || isalpha(ss.peek())) break;
                                }
                            }
                            else if (cmd == 'H' || cmd == 'h') {
                                REAL px = 0;
                                if (ss >> px) {
                                    REAL nextX = (cmd == 'h') ? curX + px : px;
                                    pPath.AddLine(mapX(curX), mapY(curY), mapX(nextX), mapY(curY));
                                    curX = nextX;
                                }
                            }
                            else if (cmd == 'V' || cmd == 'v') {
                                REAL py = 0;
                                if (ss >> py) {
                                    REAL nextY = (cmd == 'v') ? curY + py : py;
                                    pPath.AddLine(mapX(curX), mapY(curY), mapX(curX), mapY(nextY));
                                    curY = nextY;
                                }
                            }
                            else if (cmd == 'C' || cmd == 'c') {
                                REAL x1, y1, x2, y2, x, y;
                                while (ss >> x1 >> y1 >> x2 >> y2 >> x >> y) {
                                    REAL p1x = (cmd == 'c') ? curX + x1 : x1;
                                    REAL p1y = (cmd == 'c') ? curY + y1 : y1;
                                    REAL p2x = (cmd == 'c') ? curX + x2 : x2;
                                    REAL p2y = (cmd == 'c') ? curY + y2 : y2;
                                    REAL ex = (cmd == 'c') ? curX + x : x;
                                    REAL ey = (cmd == 'c') ? curY + y : y;
                                    pPath.AddBezier(mapX(curX), mapY(curY), mapX(p1x), mapY(p1y), mapX(p2x), mapY(p2y), mapX(ex), mapY(ey));
                                    curX = ex; curY = ey;
                                    if (ss.peek() == EOF || isalpha(ss.peek())) break;
                                }
                            }
                            else if (cmd == 'Z' || cmd == 'z') {
                                pPath.CloseFigure();
                            }
                        }
                    }

                    Brush* br = makeBrush(getSvgAttr(tag, "fill"));
                    REAL sw = 1.0f;
                    try { string s = getSvgAttr(tag, "stroke-width"); if (!s.empty()) sw = stof(s); } catch(...) {}
                    Pen* pen = makePen(getSvgAttr(tag, "stroke"), sw, getSvgAttr(tag, "stroke-linecap"));

                    if (br) { g.FillPath(br, &pPath); delete br; }
                    if (pen) { g.DrawPath(pen, &pPath); delete pen; }
                }
            }
        }
    }
#endif // _WIN32 (GDI+ helpers)

    int base_design_w = 640;
    int base_design_h = 480;

    void apply_responsive_scaling(int new_w, int new_h) {
        if (new_w <= 0 || new_h <= 0) return;
        if (base_design_w <= 0 || base_design_h <= 0) return;

        float scale_x = (float)new_w / (float)base_design_w;
        float scale_y = (float)new_h / (float)base_design_h;
        float scale_uniform = min(scale_x, scale_y);

        int content_offset_x = max(0, (int)((new_w - (base_design_w * scale_uniform)) / 2.0f));
        int content_offset_y = max(0, (int)((new_h - (base_design_h * scale_uniform)) / 2.0f));
        bool is_desktop_demo = (base_design_w == 1140 && base_design_h == 760);

        for (auto& elem : elements) {
            if (elem.orig_design_x < 0) elem.orig_design_x = elem.x;
            if (elem.orig_design_y < 0) elem.orig_design_y = elem.y;
            if (elem.orig_design_w < 0) elem.orig_design_w = elem.w;
            if (elem.orig_design_h < 0) elem.orig_design_h = elem.h;
            if (elem.orig_design_f_size < 0) elem.orig_design_f_size = elem.f_size;
            if (elem.orig_design_radius < 0) elem.orig_design_radius = elem.radius;

            if (is_desktop_demo) {
                // 1. Full-width bars (e.g. top status bar)
                if (elem.orig_design_w >= base_design_w - 30) {
                    elem.x = 0;
                    elem.w = new_w;
                    elem.y = 0;
                    elem.h = max(34, (int)(elem.orig_design_h * scale_uniform));
                    continue;
                }

                // 2. Right-anchored status elements in top bar (wifi, volume, battery, user, clock)
                if (elem.orig_design_y < 45 && elem.orig_design_x > base_design_w - 450) {
                    int dist_from_right = base_design_w - elem.orig_design_x;
                    elem.x = new_w - (int)(dist_from_right * scale_uniform);
                    elem.y = (int)(elem.orig_design_y * scale_uniform);
                    elem.w = max(4, (int)(elem.orig_design_w * scale_uniform));
                    elem.h = max(4, (int)(elem.orig_design_h * scale_uniform));
                    elem.f_size = max(8, (int)(elem.orig_design_f_size * scale_uniform));
                    if (elem.orig_design_radius > 0) elem.radius = max(1, (int)(elem.orig_design_radius * scale_uniform));
                    continue;
                }

                // 3. Top-right toast notification
                if (elem.orig_design_y < 120 && elem.orig_design_x > base_design_w - 450) {
                    int dist_from_right = base_design_w - elem.orig_design_x;
                    elem.x = new_w - (int)(dist_from_right * scale_uniform) - (int)(20 * scale_uniform);
                    elem.y = (int)(elem.orig_design_y * scale_uniform);
                    elem.w = max(4, (int)(elem.orig_design_w * scale_uniform));
                    elem.h = max(4, (int)(elem.orig_design_h * scale_uniform));
                    elem.f_size = max(8, (int)(elem.orig_design_f_size * scale_uniform));
                    if (elem.orig_design_radius > 0) elem.radius = max(1, (int)(elem.orig_design_radius * scale_uniform));
                    continue;
                }

                // 4. Bottom floating dock (anchored to bottom center)
                if (elem.orig_design_y >= 650) {
                    int dock_center_offset = elem.orig_design_x - (base_design_w / 2);
                    elem.x = (new_w / 2) + (int)(dock_center_offset * scale_uniform);
                    elem.y = new_h - (int)((base_design_h - elem.orig_design_y) * scale_uniform) - (int)(16 * scale_uniform);
                    elem.w = max(4, (int)(elem.orig_design_w * scale_uniform));
                    elem.h = max(4, (int)(elem.orig_design_h * scale_uniform));
                    elem.f_size = max(8, (int)(elem.orig_design_f_size * scale_uniform));
                    if (elem.orig_design_radius > 0) elem.radius = max(1, (int)(elem.orig_design_radius * scale_uniform));
                    continue;
                }
            }

            // 5. Uniform proportional scaling for widgets, containers, and font sizes
            int min_dim = elem.is_scene3d ? 16 : 4;
            elem.x = content_offset_x + (int)(elem.orig_design_x * scale_uniform);
            elem.y = content_offset_y + (int)(elem.orig_design_y * scale_uniform);
            elem.w = max(min_dim, (int)(elem.orig_design_w * scale_uniform));
            elem.h = max(min_dim, (int)(elem.orig_design_h * scale_uniform));
            elem.f_size = max(8, (int)(elem.orig_design_f_size * scale_uniform));
            if (elem.orig_design_radius > 0) {
                elem.radius = max(1, (int)(elem.orig_design_radius * scale_uniform));
            }
        }
    }

    // --- Адаптивное управление таймером отрисовки (без холостого 60 FPS спина) ---
    static uint32_t g_active_timer_ms = 0;
    static uint64_t g_last_caret_toggle_tick = 0;
    static std::atomic<bool> g_is_resizing{false};

    static uint32_t compute_desired_timer_ms_common(bool iconic) {
        if (!iconic && (particles_active || window_blur.blur_radius > 0.01f || window_is_glass)) {
            return 16;
        }
        bool has_active_anim = false;
        bool has_clock = false;
        if (!iconic) {
            for (const auto& elem : elements) {
                if (!is_elem_visible(elem)) continue;
                if (elem.is_clock) has_clock = true;
                if (elem.animated && (elem.anim_progress < 1.0f || elem.anim_type == "pulse" || elem.anim_type == "glow")) {
                    has_active_anim = true;
                    break;
                }
                if (elem.hover_tilt_max > 0.01f &&
                    (elem.is_hovered || fabsf(elem.cur_tilt_x - elem.target_tilt_x) > 0.02f || fabsf(elem.cur_tilt_y - elem.target_tilt_y) > 0.02f)) {
                    has_active_anim = true;
                    break;
                }
                if (elem.is_scene3d && elem.scene3d_index >= 0 && elem.scene3d_index < (int)g_scenes3d.size()) {
                    for (const auto& obj : g_scenes3d[elem.scene3d_index].objects) {
                        if (obj.visible && (fabsf(obj.spin.x) > 0.001f || fabsf(obj.spin.y) > 0.001f || fabsf(obj.spin.z) > 0.001f)) {
                            has_active_anim = true;
                            break;
                        }
                    }
                    if (has_active_anim) break;
                }
            }
        }
        if (has_active_anim) return 16;

        uint32_t best_ms = 0;
        auto consider = [&](uint32_t ms) {
            if (ms < 16) ms = 16;
            if (best_ms == 0 || ms < best_ms) best_ms = ms;
        };

        for (const auto& t : g_window_timers) {
            if ((t.callback_ip != 0 || t.native_callback != nullptr) && t.interval_ms > 0) {
                consider((uint32_t)t.interval_ms);
            }
        }
        if (!iconic) {
            if (focused_elem_idx != -1) consider(500);
            if (has_clock) consider(1000);
        }
        return best_ms;
    }

#if defined(_WIN32)
    static UINT compute_desired_timer_ms(HWND hwnd) {
        return (UINT)compute_desired_timer_ms_common(hwnd && IsIconic(hwnd));
    }

    static void sync_render_timer(HWND hwnd) {
        if (!hwnd || !IsWindow(hwnd)) return;
        UINT desired = compute_desired_timer_ms(hwnd);
        if (desired == g_active_timer_ms) return;
        if (g_active_timer_ms != 0) {
            KillTimer(hwnd, 1);
        }
        if (desired != 0) {
            SetTimer(hwnd, 1, desired, NULL);
        }
        g_active_timer_ms = desired;
    }
#endif

    static void fire_on_click(const UIElement& elem) {
        if (elem.native_on_click) {
            elem.native_on_click();
        } else if (elem.on_click_ip != 0 && g_vm_callback_runner) {
            g_vm_callback_runner(elem.on_click_ip);
        }
    }

    static void fire_on_change(const UIElement& elem) {
        if (elem.native_on_change) {
            elem.native_on_change();
        } else if (elem.on_change_ip != 0 && g_vm_callback_runner) {
            g_vm_callback_runner(elem.on_change_ip);
        }
    }

#if defined(_WIN32)
    static void render_window_now(HWND hwnd, HDC hdc) {
        if (!hwnd || !IsWindow(hwnd)) return;
        static bool s_in_render_now = false;
        if (s_in_render_now) return;
        s_in_render_now = true;

        RECT cr;
        GetClientRect(hwnd, &cr);
        int cw = max(1, (int)(cr.right - cr.left));
        int ch = max(1, (int)(cr.bottom - cr.top));

        POINT cursorPt = { 0, 0 };
        GetCursorPos(&cursorPt);
        ScreenToClient(hwnd, &cursorPt);

        SurfaceMode active_mode = resolve_active_mode();
        bool is_modern_frameless = (active_mode == SurfaceMode::Borderless) ||
                                   (app_border_radius > 0) ||
                                   (current_header_style != HeaderStyle::Native);

        GuiRenderState state;
        state.hwnd = hwnd;
        state.width = cw;
        state.height = ch;
        state.bg_color = bg_color;
        state.bg_alpha = window_bg_alpha;
        state.window_is_glass = window_is_glass;
        state.app_border_radius = app_border_radius;
        state.win_border_width = win_border_width;
        state.win_border_color = win_border_color;
        state.header_style = current_header_style;
        state.header_bg_color = header_bg_color;
        state.has_custom_header_color = has_custom_header_color;
        state.header_txt_color = header_txt_color;
        state.header_bar_height = header_bar_height;
        state.header_buttons_mode = header_buttons_mode;
        state.header_buttons_pos = header_buttons_pos;
        state.header_buttons_offset = header_buttons_offset;
        state.header_title_align = header_title_align;
        state.window_title = window_title;
        state.is_modern_frameless = is_modern_frameless;
        state.is_maximized = (IsZoomed(hwnd) != FALSE);
        state.cursor_x = cursorPt.x;
        state.cursor_y = cursorPt.y;
        state.window_blur = window_blur;
        state.particles_active = particles_active;
        state.particle_color = particle_color;
        state.caret_pulse_phase = caret_pulse_phase;
        state.hovered_tooltip = g_hovered_tooltip;
        state.tooltip_x = g_hovered_tooltip_pt.x;
        state.tooltip_y = g_hovered_tooltip_pt.y;
        state.particles = &g_particles;
        state.elements = &elements;
        state.scenes3d = &g_scenes3d;
        state.time_sec = (float)g_anim_time_sec;
        state.active_tab = current_active_tab;
        state.bg_image_path = bg_image_path;
        state.bg_image_ptr = (void*)pBgImage;
        state.active_surface_mode = active_mode;
        state.freestanding_fb_addr = freestanding_fb_addr;
        state.freestanding_fb_pitch = freestanding_fb_pitch;

        bool force_cpu = (state.active_surface_mode == SurfaceMode::Freestanding) ||
                         GrassHAL::is_freestanding() ||
                         (requested_renderer_kind == GuiRendererKind::CpuLegacy);

        bool rendered = false;
        if (!force_cpu && requested_renderer_kind == GuiRendererKind::GpuVdpp) {
            if (g_current_renderer != &g_gpu_vdpp_renderer) {
                if (g_gpu_vdpp_renderer.initialize(hwnd, cw, ch)) {
                    g_current_renderer = &g_gpu_vdpp_renderer;
                } else {
                    if (!g_gpu_fallback_logged) {
                        g_gpu_fallback_logged = true;
                        std::cerr << "[GrassGUI]: GPU backend unavailable; falling back to CpuLegacyRenderer.\n";
                    }
                    g_current_renderer = &g_cpu_legacy_renderer;
                }
            }
            if (g_current_renderer && g_current_renderer->is_gpu_accelerated()) {
                rendered = g_current_renderer->render_frame(state, (void*)hdc);
                if (!rendered) {
                    g_gpu_vdpp_renderer.shutdown();
                    g_current_renderer = &g_cpu_legacy_renderer;
                }
            }
        }

        if (!rendered && hdc) {
            g_current_renderer = &g_cpu_legacy_renderer;
            g_cpu_legacy_renderer.initialize(hwnd, cw, ch);
            g_cpu_legacy_renderer.render_frame(state, (void*)hdc);
        }

        s_in_render_now = false;
    }
#endif

    static bool hit_test_ui_element(const UIElement& elem, int mx, int my) {
        if (elem.w <= 0 || elem.h <= 0) return false;
        if (elem.has_25d_transform() || (elem.parent_idx >= 0 && elem.parent_idx < (int)elements.size() && elements[elem.parent_idx].has_25d_transform())) {
            UI25DQuad q = compute_element_25d_quad(elem, &elements);
            return point_in_25d_quad((float)mx, (float)my, q);
        }
        return (mx >= elem.x && mx <= elem.x + elem.w && my >= elem.y && my <= elem.y + elem.h);
    }

    static void init_camera_orbit_if_needed(Scene3DCamera& cam) {
        if (cam.orbit_init) return;
        float dx = cam.pos.x - cam.look.x;
        float dy = cam.pos.y - cam.look.y;
        float dz = cam.pos.z - cam.look.z;
        cam.orbit_dist = max(0.5f, sqrtf(dx * dx + dy * dy + dz * dz));
        cam.orbit_pitch = asinf(max(-0.98f, min(0.98f, dy / cam.orbit_dist)));
        cam.orbit_yaw = atan2f(dx, dz);
        cam.orbit_init = true;
    }

    static void apply_camera_orbit_pos(Scene3DCamera& cam) {
        float cp = cosf(cam.orbit_pitch);
        cam.pos.x = cam.look.x + cam.orbit_dist * cp * sinf(cam.orbit_yaw);
        cam.pos.y = cam.look.y + cam.orbit_dist * sinf(cam.orbit_pitch);
        cam.pos.z = cam.look.z + cam.orbit_dist * cp * cosf(cam.orbit_yaw);
    }

#if defined(_WIN32)
    static void sync_window_round_rgn(HWND hwnd, int w, int h) {
        if (!hwnd) return;
        SurfaceMode active_mode = resolve_active_mode();
        bool is_modern_frameless = (active_mode == SurfaceMode::Borderless) ||
                                   (app_border_radius > 0) ||
                                   (current_header_style != HeaderStyle::Native);
        if (!is_modern_frameless || app_border_radius <= 0 || IsZoomed(hwnd)) {
            SetWindowRgn(hwnd, NULL, TRUE);
            return;
        }
        if (w > 0 && h > 0) {
            HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, app_border_radius * 2, app_border_radius * 2);
            if (rgn && !SetWindowRgn(hwnd, rgn, TRUE)) {
                DeleteObject(rgn);
            }
        }
    }

    // --- Обработчик оконных сообщений Win32 ---

    LRESULT CALLBACK MainWndProc(HWND hwnd, UINT uMsg, WPARAM wp, LPARAM lp) {
        SurfaceMode active_mode = resolve_active_mode();
        bool is_modern_frameless = (active_mode == SurfaceMode::Borderless) ||
                                   (app_border_radius > 0) ||
                                   (current_header_style != HeaderStyle::Native);

        switch (uMsg) {
            case WM_MOUSEACTIVATE: {
                BringWindowToTop(hwnd);
                SetForegroundWindow(hwnd);
                SetWindowPos(hwnd, (window_is_topmost || window_z_index > 0) ? HWND_TOPMOST : HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
                return MA_ACTIVATE;
            }

            case WM_ACTIVATE: {
                if (LOWORD(wp) != WA_INACTIVE) {
                    BringWindowToTop(hwnd);
                    SetForegroundWindow(hwnd);
                    SetWindowPos(hwnd, (window_is_topmost || window_z_index > 0) ? HWND_TOPMOST : HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
                }
                return 0;
            }

            case WM_TIMER: {
                if (wp == 1 && !g_is_resizing.load(std::memory_order_acquire)) {
                    bool iconic = IsIconic(hwnd);
                    uint64_t now_ticks = GetTickCount64();
                    float dt_sec = (g_last_spin_tick == 0) ? 0.016f : max(0.001f, min(0.05f, (float)(now_ticks - g_last_spin_tick) * 0.001f));
                    g_last_spin_tick = now_ticks;
                    g_anim_time_sec += (double)dt_sec;
                    bool need_redraw = false;

                    if (!iconic && particles_active) {
                        for (auto& p : g_particles) {
                            p.x += p.vx;
                            p.y += p.vy;
                            if (p.x < 0) p.x = (float)win_w;
                            else if (p.x > win_w) p.x = 0;
                            if (p.y < 0) p.y = (float)win_h;
                            else if (p.y > win_h) p.y = 0;
                            p.pulse_t += p.pulse_speed;
                            p.alpha = p.base_alpha * (0.6f + 0.4f * sinf(p.pulse_t));
                        }
                        need_redraw = true;
                    }

                    if (!iconic && focused_elem_idx != -1) {
                        if (g_active_timer_ms <= 60) {
                            caret_pulse_phase += 0.14f;
                            need_redraw = true;
                        } else if (now_ticks - g_last_caret_toggle_tick >= 450) {
                            caret_pulse_phase += 3.14159f;
                            g_last_caret_toggle_tick = now_ticks;
                            need_redraw = true;
                        }
                    }

                    // Обновление реактивных таймеров every(ms)
                    if (!g_window_timers.empty()) {
                        for (auto& t : g_window_timers) {
                            if ((t.callback_ip != 0 || t.native_callback != nullptr) &&
                                (now_ticks - t.last_tick >= (uint64_t)t.interval_ms)) {
                                t.last_tick = now_ticks;
                                if (t.native_callback) {
                                    t.native_callback();
                                    if (!iconic) need_redraw = true;
                                } else if (t.callback_ip != 0 && g_vm_callback_runner) {
                                    g_vm_callback_runner(t.callback_ip);
                                    if (!iconic) need_redraw = true;
                                }
                            }
                        }
                    }

                    if (!iconic) {
                        bool has_clock = false;
                        for (const auto& elem : elements) {
                            if (elem.is_clock) { has_clock = true; break; }
                        }
                        if (has_clock) {
                            SYSTEMTIME st;
                            GetLocalTime(&st);
                            static int last_clock_second = -1;
                            if (st.wSecond != last_clock_second) {
                                last_clock_second = st.wSecond;
                                for (auto& elem : elements) {
                                    if (elem.is_clock) {
                                        elem.text = format_current_time(st, elem.clock_format);
                                        need_redraw = true;
                                    }
                                }
                            }
                        }

                        for (auto& elem : elements) {
                            if (elem.animated) {
                                if (elem.anim_progress < 1.0f) {
                                    elem.anim_progress = min(1.0f, elem.anim_progress + 0.05f);
                                    elem.alpha = (int)(255 * elem.anim_progress);
                                    if (elem.anim_type == "slide-up") {
                                        elem.y = (int)(elem.orig_y + 15 * (1.0f - elem.anim_progress));
                                    }
                                    need_redraw = true;
                                }
                                if (elem.anim_type == "pulse" || elem.anim_type == "glow") {
                                    elem.pulse_phase += 0.08f;
                                    need_redraw = true;
                                }
                            }
                            if (elem.hover_tilt_max > 0.01f) {
                                float nx = elem.cur_tilt_x + (elem.target_tilt_x - elem.cur_tilt_x) * 0.22f;
                                float ny = elem.cur_tilt_y + (elem.target_tilt_y - elem.cur_tilt_y) * 0.22f;
                                if (fabsf(nx - elem.cur_tilt_x) > 0.005f || fabsf(ny - elem.cur_tilt_y) > 0.005f ||
                                    fabsf(elem.target_tilt_x - elem.cur_tilt_x) > 0.02f || fabsf(elem.target_tilt_y - elem.cur_tilt_y) > 0.02f) {
                                    elem.cur_tilt_x = (fabsf(elem.target_tilt_x - nx) < 0.02f) ? elem.target_tilt_x : nx;
                                    elem.cur_tilt_y = (fabsf(elem.target_tilt_y - ny) < 0.02f) ? elem.target_tilt_y : ny;
                                    need_redraw = true;
                                }
                            }
                            if (elem.is_scene3d && elem.scene3d_index >= 0 && elem.scene3d_index < (int)g_scenes3d.size()) {
                                Scene3DData& sc = g_scenes3d[elem.scene3d_index];
                                for (auto& obj : sc.objects) {
                                    if (!obj.visible) continue;
                                    if (fabsf(obj.spin.x) > 0.001f || fabsf(obj.spin.y) > 0.001f || fabsf(obj.spin.z) > 0.001f) {
                                        obj.rot.x = fmodf(obj.rot.x + obj.spin.x * dt_sec, 360.0f);
                                        obj.rot.y = fmodf(obj.rot.y + obj.spin.y * dt_sec, 360.0f);
                                        obj.rot.z = fmodf(obj.rot.z + obj.spin.z * dt_sec, 360.0f);
                                        need_redraw = true;
                                    }
                                }
                            }
                        }
                    }

                    if (!iconic && (window_blur.blur_radius > 0.01f || window_is_glass)) {
                        if (g_current_renderer && g_current_renderer->is_gpu_accelerated()) {
                            invalidate_backdrop_cache();
                            need_redraw = true;
                        }
                    }

                    if (need_redraw && !iconic) {
                        if (g_current_renderer && g_current_renderer->is_gpu_accelerated()) {
                            render_window_now(hwnd, NULL);
                        } else {
                            InvalidateRect(hwnd, NULL, FALSE);
                        }
                    }
                    sync_render_timer(hwnd);
                }
                break;
            }

            case WM_NCCALCSIZE: {
                if (is_modern_frameless && wp == TRUE) {
                    if (IsZoomed(hwnd)) {
                        NCCALCSIZE_PARAMS* ncp = (NCCALCSIZE_PARAMS*)lp;
                        HMONITOR hMon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
                        MONITORINFO mi = { sizeof(MONITORINFO) };
                        if (GetMonitorInfoW(hMon, &mi)) {
                            ncp->rgrc[0] = mi.rcWork;
                        }
                    }
                    return 0; // Вся область окна — клиентская, системная рамка не рисуется!
                }
                return DefWindowProcW(hwnd, uMsg, wp, lp);
            }

            case WM_NCACTIVATE: {
                if (is_modern_frameless) {
                    return TRUE; // Отключает перерисовку классической рамки Win32 при смене фокуса
                }
                return DefWindowProcW(hwnd, uMsg, wp, lp);
            }

            case WM_NCPAINT: {
                if (is_modern_frameless) {
                    return 0; // Отключает стандартную неклиентскую рамку
                }
                return DefWindowProcW(hwnd, uMsg, wp, lp);
            }

            case WM_GETMINMAXINFO: {
                if (is_modern_frameless) {
                    MINMAXINFO* mmi = (MINMAXINFO*)lp;
                    HMONITOR hMon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi = { sizeof(MONITORINFO) };
                    if (GetMonitorInfoW(hMon, &mi)) {
                        mmi->ptMaxPosition.x = abs(mi.rcWork.left - mi.rcMonitor.left);
                        mmi->ptMaxPosition.y = abs(mi.rcWork.top - mi.rcMonitor.top);
                        mmi->ptMaxSize.x = abs(mi.rcWork.right - mi.rcWork.left);
                        mmi->ptMaxSize.y = abs(mi.rcWork.bottom - mi.rcWork.top);
                    }
                    mmi->ptMinTrackSize.x = 360;
                    mmi->ptMinTrackSize.y = 240;
                    return 0;
                }
                return DefWindowProcW(hwnd, uMsg, wp, lp);
            }

            case WM_NCHITTEST: {
                if (!is_modern_frameless) return DefWindowProcW(hwnd, uMsg, wp, lp);

                POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
                ScreenToClient(hwnd, &pt);

                RECT clRc;
                GetClientRect(hwnd, &clRc);
                int cw = max(1, (int)(clRc.right - clRc.left));
                int ch = max(1, (int)(clRc.bottom - clRc.top));

                // Если окно не распахнуто на весь экран — обрабатываем 8px рамку для плавного изменения размера
                if (!IsZoomed(hwnd)) {
                    const int bSize = 8;
                    bool on_left   = (pt.x >= 0 && pt.x < bSize);
                    bool on_right  = (pt.x >= cw - bSize && pt.x <= cw);
                    bool on_top    = (pt.y >= 0 && pt.y < bSize);
                    bool on_bottom = (pt.y >= ch - bSize && pt.y <= ch);

                    if (on_top && on_left)     return HTTOPLEFT;
                    if (on_top && on_right)    return HTTOPRIGHT;
                    if (on_bottom && on_left)  return HTBOTTOMLEFT;
                    if (on_bottom && on_right) return HTBOTTOMRIGHT;
                    if (on_left)   return HTLEFT;
                    if (on_right)  return HTRIGHT;
                    if (on_top)    return HTTOP;
                    if (on_bottom) return HTBOTTOM;
                }

                // Нативное перетаскивание за заголовок (исключая кнопки управления окном)
                if (current_header_style != HeaderStyle::None && pt.y >= 0 && pt.y < header_bar_height) {
                    HeaderLayout hl = compute_header_layout(cw);
                    bool over_sys_btns = (header_buttons_mode != "none") &&
                                         (pt.x >= hl.btn_start_x - 6 && pt.x <= hl.btn_start_x + hl.btn_w + 6);
                    if (!over_sys_btns && !(GetKeyState(VK_SHIFT) & 0x8000) && !(GetKeyState(VK_CONTROL) & 0x8000)) {
                        return HTCAPTION;
                    }
                }

                return HTCLIENT;
            }

            case WM_ERASEBKGND:
                return 1; // Предотвращает мерцание при плавном ресайзе

            case WM_SIZE: {
                int new_w = LOWORD(lp);
                int new_h = HIWORD(lp);
                if (new_w > 0 && new_h > 0) {
                    bool prev_resizing = g_is_resizing.exchange(true, std::memory_order_acq_rel);

                    // Адаптивное масштабирование и распределение частиц на весь экран
                    update_particles_for_size(new_w, new_h);

                    win_w = new_w;
                    win_h = new_h;
                    apply_responsive_scaling(new_w, new_h);
                    sync_window_round_rgn(hwnd, new_w, new_h);
                    if (g_current_renderer) {
                        g_current_renderer->resize(new_w, new_h);
                    }

                    float u_scale = min((float)new_w / (float)max(1, base_design_w),
                                        (float)new_h / (float)max(1, base_design_h));
                    for (auto& elem : elements) {
                        if (elem.align == 1 || (window_auto_center_elements && elem.align != 2 && elem.align != 3)) {
                            elem.x = (win_w - elem.w) / 2;
                        } else if (elem.align == 3) {
                            int margin = max(8, (int)(24.0f * u_scale));
                            elem.x = win_w - elem.w - margin;
                        }
                    }

                    invalidate_backdrop_cache();
                    g_is_resizing.store(prev_resizing, std::memory_order_release);
                    if (!prev_resizing) {
                        if (g_current_renderer && g_current_renderer->is_gpu_accelerated()) {
                            render_window_now(hwnd, NULL);
                        } else {
                            InvalidateRect(hwnd, NULL, FALSE);
                        }
                    }
                }
                sync_render_timer(hwnd);
                return 0;
            }

            case WM_LBUTTONDBLCLK: {
                int mx = (short)LOWORD(lp);
                int my = (short)HIWORD(lp);
                g_last_mouse_x = mx;
                g_last_mouse_y = my;
                if (is_modern_frameless && current_header_style != HeaderStyle::None && my < header_bar_height) {
                    HeaderLayout hl = compute_header_layout(win_w);
                    bool on_btns = (mx >= hl.btn_start_x - 4 && mx <= hl.btn_start_x + hl.btn_w + 4);
                    if (!on_btns) {
                        ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
                        return 0;
                    }
                }
                break;
            }

            case WM_MBUTTONDOWN: {
                BringWindowToTop(hwnd);
                SetForegroundWindow(hwnd);
                SetWindowPos(hwnd, (window_is_topmost || window_z_index > 0) ? HWND_TOPMOST : HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
                int mx = (short)LOWORD(lp), my = (short)HIWORD(lp);
                g_last_mouse_x = mx; g_last_mouse_y = my;
                for (int i = (int)elements.size() - 1; i >= 0; --i) {
                    const auto& elem = elements[i];
                    if (is_elem_visible(elem) && elem.is_scene3d && elem.scene3d_index >= 0 &&
                        elem.scene3d_index < (int)g_scenes3d.size() && hit_test_ui_element(elem, mx, my)) {
                        if (g_scenes3d[elem.scene3d_index].camera.orbit_enabled) {
                            g_orbit_dragging = true;
                            g_orbit_drag_mode = 2; // pan
                            g_orbit_scene_idx = elem.scene3d_index;
                            g_orbit_last_x = mx; g_orbit_last_y = my;
                            SetCapture(hwnd);
                            return 0;
                        }
                    }
                }
                break;
            }

            case WM_MBUTTONUP: {
                if (g_orbit_dragging) {
                    g_orbit_dragging = false;
                    ReleaseCapture();
                    return 0;
                }
                break;
            }

            case WM_RBUTTONDOWN: {
                BringWindowToTop(hwnd);
                SetForegroundWindow(hwnd);
                SetWindowPos(hwnd, (window_is_topmost || window_z_index > 0) ? HWND_TOPMOST : HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);

                int mx = (short)LOWORD(lp);
                int my = (short)HIWORD(lp);
                g_last_mouse_x = mx; g_last_mouse_y = my;
                if (is_modern_frameless && current_header_style != HeaderStyle::None && my < header_bar_height) {
                    HeaderLayout hl = compute_header_layout(win_w);
                    if (mx >= hl.btn_start_x - 10 && mx <= hl.btn_start_x + hl.btn_w + 10) {
                        is_dragging_header_buttons = true;
                        drag_buttons_start_x = mx;
                        drag_buttons_initial_offset = header_buttons_offset;
                        SetCapture(hwnd);
                        return 0;
                    }
                }
                for (int i = (int)elements.size() - 1; i >= 0; --i) {
                    const auto& elem = elements[i];
                    if (is_elem_visible(elem) && elem.is_scene3d && elem.scene3d_index >= 0 &&
                        elem.scene3d_index < (int)g_scenes3d.size() && hit_test_ui_element(elem, mx, my)) {
                        if (g_scenes3d[elem.scene3d_index].camera.orbit_enabled) {
                            g_orbit_dragging = true;
                            g_orbit_drag_mode = 1; // orbit
                            g_orbit_scene_idx = elem.scene3d_index;
                            g_orbit_last_x = mx; g_orbit_last_y = my;
                            SetCapture(hwnd);
                            return 0;
                        }
                    }
                }
                break;
            }

            case WM_RBUTTONUP: {
                if (g_orbit_dragging) {
                    g_orbit_dragging = false;
                    ReleaseCapture();
                    return 0;
                }
                if (is_dragging_header_buttons) {
                    is_dragging_header_buttons = false;
                    ReleaseCapture();
                    return 0;
                }
                break;
            }

            case WM_MOUSEMOVE: {
                int mx = (short)LOWORD(lp);
                int my = (short)HIWORD(lp);
                g_last_mouse_x = mx;
                g_last_mouse_y = my;
                bool need_redraw = false;
                bool is_hand = false;
                bool is_ibeam = false;
                bool is_no = false;

                if (g_orbit_dragging && g_orbit_scene_idx >= 0 && g_orbit_scene_idx < (int)g_scenes3d.size()) {
                    Scene3DCamera& cam = g_scenes3d[g_orbit_scene_idx].camera;
                    init_camera_orbit_if_needed(cam);
                    int dx = mx - g_orbit_last_x;
                    int dy = my - g_orbit_last_y;
                    g_orbit_last_x = mx; g_orbit_last_y = my;
                    if (g_orbit_drag_mode == 1) {
                        cam.orbit_yaw -= (float)dx * 0.0085f;
                        cam.orbit_pitch = max(-1.45f, min(1.45f, cam.orbit_pitch + (float)dy * 0.0085f));
                        apply_camera_orbit_pos(cam);
                    } else if (g_orbit_drag_mode == 2) {
                        float sy = sinf(cam.orbit_yaw), cy = cosf(cam.orbit_yaw);
                        float pan_s = cam.orbit_dist * 0.002f;
                        cam.look.x += (-cy * (float)dx) * pan_s;
                        cam.look.z += (sy * (float)dx) * pan_s;
                        cam.look.y += ((float)dy) * pan_s;
                        apply_camera_orbit_pos(cam);
                    }
                    need_redraw = true;
                }

                if (is_dragging_header_buttons) {
                    header_buttons_offset = drag_buttons_initial_offset + (mx - drag_buttons_start_x);
                    InvalidateRect(hwnd, NULL, FALSE);
                    break;
                }

                // Перетаскивание слайдера (Slider dragging)
                for (auto& elem : elements) {
                    if (elem.type == "slider" && elem.is_slider_dragging) {
                        float pct = max(0.0f, min(1.0f, (float)(mx - elem.x) / (float)elem.w));
                        elem.slider_val = elem.slider_min + pct * (elem.slider_max - elem.slider_min);
                        fire_on_change(elem);
                        need_redraw = true;
                    }
                }

                if (is_modern_frameless && current_header_style != HeaderStyle::None && my < header_bar_height) {
                    HeaderLayout hl = compute_header_layout(win_w);
                    if (current_header_style == HeaderStyle::Dots || current_header_style == HeaderStyle::Minimal) {
                        int dotY = (header_bar_height - 12) / 2;
                        if (my >= dotY - 2 && my <= dotY + 14 && mx >= hl.btn_start_x - 2 && mx <= hl.btn_start_x + hl.btn_w + 2) {
                            is_hand = true;
                        }
                    } else if (header_buttons_mode != "none") {
                        if (mx >= hl.btn_start_x && mx <= hl.btn_start_x + hl.btn_w) {
                            is_hand = true;
                        }
                    }
                }

                wstring new_tt = L"";
                GuiPoint new_tt_pt = { mx, my };

                for (auto& elem : elements) {
                    if (!is_elem_visible(elem)) continue;
                    bool inside = hit_test_ui_element(elem, mx, my);
                    if (elem.hover_tilt_max > 0.01f) {
                        if (inside) {
                            float cx = elem.x + elem.w * 0.5f;
                            float cy = elem.y + elem.h * 0.5f;
                            float nx = max(-1.0f, min(1.0f, (mx - cx) / max(1.0f, elem.w * 0.5f)));
                            float ny = max(-1.0f, min(1.0f, (my - cy) / max(1.0f, elem.h * 0.5f)));
                            elem.target_tilt_x = -ny * elem.hover_tilt_max;
                            elem.target_tilt_y = nx * elem.hover_tilt_max;
                        } else {
                            elem.target_tilt_x = 0.0f;
                            elem.target_tilt_y = 0.0f;
                        }
                        if (fabsf(elem.target_tilt_x - elem.cur_tilt_x) > 0.02f || fabsf(elem.target_tilt_y - elem.cur_tilt_y) > 0.02f) {
                            sync_render_timer(hwnd);
                            need_redraw = true;
                        }
                    }
                    if (elem.is_hovered != inside) {
                        elem.is_hovered = inside;
                        need_redraw = true;
                        if (inside && !elem.is_disabled) {
                            if (elem.has_hover_synth) {
                                GrassAudio::synth_play(elem.hover_synth_wave, elem.hover_synth_freq, elem.hover_synth_dur, elem.hover_synth_vol);
                            } else if (elem.has_hover_sound_file) {
                                GrassAudio::play_sound_effect(elem.hover_sound_file);
                            }
                        }
                    }
                    if (inside) {
                        if (!elem.tooltip.empty()) {
                            new_tt = elem.tooltip;
                        }
                        if (elem.is_disabled) is_no = true;
                        else if (elem.cursor_type == "pointer" || elem.type == "button" || elem.type == "checkbox" || elem.type == "slider") is_hand = true;
                        else if (elem.cursor_type == "text" || elem.type == "enter") is_ibeam = true;
                    }
                }

                if (g_hovered_tooltip != new_tt) {
                    g_hovered_tooltip = new_tt;
                    g_hovered_tooltip_pt = new_tt_pt;
                    need_redraw = true;
                }

                if (is_no) SetCursor(LoadCursor(NULL, IDC_NO));
                else if (is_hand) SetCursor(LoadCursor(NULL, IDC_HAND));
                else if (is_ibeam) SetCursor(LoadCursor(NULL, IDC_IBEAM));
                else SetCursor(LoadCursor(NULL, IDC_ARROW));

                if (need_redraw) InvalidateRect(hwnd, NULL, FALSE);
                break;
            }

            case WM_SETCURSOR: {
                if (LOWORD(lp) == HTCLIENT) return TRUE;
                break;
            }

            case WM_LBUTTONDOWN: {
                BringWindowToTop(hwnd);
                SetForegroundWindow(hwnd);
                SetWindowPos(hwnd, (window_is_topmost || window_z_index > 0) ? HWND_TOPMOST : HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);

                int mx = (short)LOWORD(lp);
                int my = (short)HIWORD(lp);
                g_last_mouse_x = mx;
                g_last_mouse_y = my;

                // 1. Обработка шапки окна: системные кнопки и перетаскивание
                if (is_modern_frameless && current_header_style != HeaderStyle::None && my < header_bar_height) {
                    HeaderLayout hl = compute_header_layout(win_w);

                    // Интерактивное перетаскивание кнопок мышью при зажатом Shift или Ctrl
                    if ((GetKeyState(VK_SHIFT) & 0x8000) || (GetKeyState(VK_CONTROL) & 0x8000)) {
                        if (mx >= hl.btn_start_x - 10 && mx <= hl.btn_start_x + hl.btn_w + 10) {
                            is_dragging_header_buttons = true;
                            drag_buttons_start_x = mx;
                            drag_buttons_initial_offset = header_buttons_offset;
                            SetCapture(hwnd);
                            return 0;
                        }
                    }

                    bool hit_sys_btn = false;

                    if (current_header_style == HeaderStyle::Dots || current_header_style == HeaderStyle::Minimal) {
                        int dotY = (header_bar_height - 12) / 2;
                        if (my >= dotY - 2 && my <= dotY + 14) {
                            // Красная точка: Закрыть
                            if (mx >= hl.dot_red_x - 2 && mx <= hl.dot_red_x + 14) {
                                PostMessageW(hwnd, WM_CLOSE, 0, 0);
                                return 0;
                            }
                            // Желтая точка: Свернуть
                            if (mx >= hl.dot_yel_x - 2 && mx <= hl.dot_yel_x + 14) {
                                ShowWindow(hwnd, SW_MINIMIZE);
                                return 0;
                            }
                            // Зеленая точка: Развернуть / Восстановить (SW_MAXIMIZE / SW_RESTORE)
                            if (mx >= hl.dot_grn_x - 2 && mx <= hl.dot_grn_x + 14) {
                                ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
                                return 0;
                            }
                            hit_sys_btn = true;
                        }
                    } else if (header_buttons_mode != "none") {
                        if (my >= 4 && my <= header_bar_height - 4) {
                            // Кнопка Закрыть [X]
                            if (mx >= hl.cls_btn_x && mx <= hl.cls_btn_x + hl.btn_size_w) {
                                PostMessageW(hwnd, WM_CLOSE, 0, 0);
                                return 0;
                            }
                            // Кнопка Развернуть [□]
                            if (mx >= hl.max_btn_x && mx <= hl.max_btn_x + hl.btn_size_w) {
                                ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
                                return 0;
                            }
                            // Кнопка Свернуть [-]
                            if (mx >= hl.min_btn_x && mx <= hl.min_btn_x + hl.btn_size_w) {
                                ShowWindow(hwnd, SW_MINIMIZE);
                                return 0;
                            }
                            hit_sys_btn = true;
                        }
                    }

                    if (!hit_sys_btn) {
                        ReleaseCapture();
                        SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                        return 0;
                    }
                }

                // 2. Обработка клика по интерактивным элементам активной вкладки
                bool hit_input = false;
                bool hit_button = false;

                for (int i = (int)elements.size() - 1; i >= 0; --i) {
                    if (i >= (int)elements.size()) continue;
                    if (!is_elem_visible(elements[i])) continue;
                    if (elements[i].is_disabled) continue;

                    if (hit_test_ui_element(elements[i], mx, my)) {
                        if (elements[i].is_scene3d) {
                            hit_button = true;
                            int s3d_idx = elements[i].scene3d_index;
                            if (s3d_idx >= 0 && s3d_idx < (int)g_scenes3d.size()) {
                                if (g_scenes3d[s3d_idx].camera.orbit_enabled) {
                                    g_orbit_dragging = true;
                                    g_orbit_drag_mode = 1;
                                    g_orbit_scene_idx = s3d_idx;
                                    g_orbit_last_x = mx; g_orbit_last_y = my;
                                    SetCapture(hwnd);
                                }
                            }
                            UIElement elem_copy = elements[i];
                            fire_on_click(elem_copy);
                            InvalidateRect(hwnd, NULL, FALSE);
                            break;
                        }
                        if (elements[i].type == "button") {
                            hit_button = true;
                            elements[i].is_pressed = true;
                            UIElement elem_copy = elements[i];
                            if (elem_copy.has_click_synth) {
                                GrassAudio::synth_play(elem_copy.click_synth_wave, elem_copy.click_synth_freq, elem_copy.click_synth_dur, elem_copy.click_synth_vol);
                            } else if (elem_copy.has_click_sound_file) {
                                GrassAudio::play_sound_effect(elem_copy.click_sound_file);
                            } else if (elem_copy.click_sound) {
                                GrassAudio::tone(950, 12, 25);
                            } else if (g_default_btn_has_synth) {
                                GrassAudio::synth_play(g_default_btn_synth_wave, g_default_btn_synth_freq, g_default_btn_synth_dur, g_default_btn_synth_vol);
                            } else if (g_default_btn_has_sound_file) {
                                GrassAudio::play_sound_effect(g_default_btn_sound_file);
                            }

                            // Вызов обработчика клика виртуальной машины / нативного рантайма
                            fire_on_click(elem_copy);

                            // Переключение вкладки (tab switch)
                            if (elem_copy.has_tab_switch && !elem_copy.target_tab_name.empty()) {
                                if (elem_copy.click_sound) GrassAudio::tone(640, 20, 35);
                                switch_tab(elem_copy.target_tab_name);
                                InvalidateRect(hwnd, NULL, FALSE);
                                return 0;
                            }

                            if (elem_copy.has_run_action && !elem_copy.run_target.empty()) {
                                std::string lower = elem_copy.run_target;
                                std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
                                bool is_dangerous = (lower.find("powershell") != std::string::npos ||
                                                     lower.find("cmd.exe") != std::string::npos ||
                                                     lower.find(".bat") != std::string::npos ||
                                                     lower.find(".cmd") != std::string::npos ||
                                                     lower.find(".vbs") != std::string::npos ||
                                                     lower.find(".ps1") != std::string::npos ||
                                                     lower.find(".scr") != std::string::npos);
                                if (!is_dangerous) {
                                    ShellExecuteA(NULL, "open", elem_copy.run_target.c_str(), NULL, NULL, SW_SHOWNORMAL);
                                }
                            }
                            if (elem_copy.has_switch_event && !elem_copy.switch_target.empty()) {
                                pending_switch_file = elem_copy.switch_target;
                                PostMessage(hwnd, WM_CLOSE, 0, 0);
                                return 0;
                            }
                            if (elem_copy.has_click_action) {
                                wstring transfer_text = L"";
                                if (!elem_copy.target_input_id.empty()) {
                                    for (auto& inp : elements) {
                                        if (inp.id == elem_copy.target_input_id && inp.type == "enter") {
                                            transfer_text = inp.text;
                                            if (elem_copy.trigger_clear_on_click) {
                                                inp.text.clear();
                                                inp.caret_pos = 0;
                                                input_values_utf8[inp.id] = "";
                                            }
                                            break;
                                        }
                                    }
                                }
                                if (!elem_copy.target_label_id.empty() && !transfer_text.empty()) {
                                    for (auto& lbl : elements) {
                                        if (lbl.id == elem_copy.target_label_id && lbl.type == "label") {
                                            lbl.text = transfer_text;
                                            break;
                                        }
                                    }
                                }
                            }
                            InvalidateRect(hwnd, NULL, FALSE);
                            break;
                        } else if (elements[i].type == "checkbox") {
                            elements[i].is_checked = !elements[i].is_checked;
                            UIElement elem_copy = elements[i];
                            if (elem_copy.has_click_synth) {
                                GrassAudio::synth_play(elem_copy.click_synth_wave, elem_copy.click_synth_freq, elem_copy.click_synth_dur, elem_copy.click_synth_vol);
                            } else if (elem_copy.has_click_sound_file) {
                                GrassAudio::play_sound_effect(elem_copy.click_sound_file);
                            } else if (elem_copy.click_sound) {
                                GrassAudio::tone(800, 10, 20);
                            }
                            fire_on_change(elem_copy);
                            InvalidateRect(hwnd, NULL, FALSE);
                            break;
                        } else if (elements[i].type == "slider") {
                            auto& elem = elements[i];
                            elem.is_slider_dragging = true;
                            SetCapture(hwnd);
                            float pct = max(0.0f, min(1.0f, (float)(mx - elem.x) / (float)max(1, elem.w)));
                            elem.slider_val = elem.slider_min + pct * (elem.slider_max - elem.slider_min);
                            UIElement elem_copy = elem;
                            if (elem_copy.has_click_synth) {
                                GrassAudio::synth_play(elem_copy.click_synth_wave, elem_copy.click_synth_freq, elem_copy.click_synth_dur, elem_copy.click_synth_vol);
                            } else if (elem_copy.has_click_sound_file) {
                                GrassAudio::play_sound_effect(elem_copy.click_sound_file);
                            }
                            fire_on_change(elem_copy);
                            InvalidateRect(hwnd, NULL, FALSE);
                            break;
                        } else if (elements[i].type == "list") {
                            int item_h = 24;
                            int clicked_idx = (my - elements[i].y - 4 + elements[i].list_scroll_y) / item_h;
                            if (clicked_idx >= 0 && clicked_idx < (int)elements[i].list_items.size()) {
                                elements[i].list_selected_idx = clicked_idx;
                                UIElement elem_copy = elements[i];
                                fire_on_change(elem_copy);
                                InvalidateRect(hwnd, NULL, FALSE);
                            }
                            break;
                        } else if (elements[i].type == "enter") {
                            auto& elem = elements[i];
                            hit_input = true;
                            if (focused_elem_idx != i) {
                                if (focused_elem_idx >= 0 && focused_elem_idx < (int)elements.size()) {
                                    elements[focused_elem_idx].is_focused = false;
                                }
                                focused_elem_idx = i;
                                elem.is_focused = true;
                                elem.caret_pos = elem.text.length();
                                caret_pulse_phase = 0.0f;
                                g_last_caret_toggle_tick = GetTickCount64();
                                sync_render_timer(hwnd);
                                InvalidateRect(hwnd, NULL, FALSE);
                            }
                            break;
                        }
                    }
                }

                if (!hit_input && focused_elem_idx != -1) {
                    if (focused_elem_idx >= 0 && focused_elem_idx < (int)elements.size()) {
                        elements[focused_elem_idx].is_focused = false;
                    }
                    focused_elem_idx = -1;
                    sync_render_timer(hwnd);
                    InvalidateRect(hwnd, NULL, FALSE);
                }

                // 3. Если шапка "none" или пустая область кликнута — позволяем плавно двигать окно за любое пустое место!
                if (!hit_input && !hit_button && (current_header_style == HeaderStyle::None || my < header_bar_height)) {
                    ReleaseCapture();
                    SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                    return 0;
                }
                break;
            }

            case WM_LBUTTONUP: {
                if (g_orbit_dragging) {
                    g_orbit_dragging = false;
                    ReleaseCapture();
                }
                if (is_dragging_header_buttons) {
                    is_dragging_header_buttons = false;
                    ReleaseCapture();
                }
                for (auto& elem : elements) {
                    elem.is_pressed = false;
                    if (elem.is_slider_dragging) {
                        elem.is_slider_dragging = false;
                        ReleaseCapture();
                    }
                }
                InvalidateRect(hwnd, NULL, FALSE);
                break;
            }

            case WM_MOUSEWHEEL: {
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                short zDelta = GET_WHEEL_DELTA_WPARAM(wp);
                for (int i = (int)elements.size() - 1; i >= 0; --i) {
                    auto& elem = elements[i];
                    if (!is_elem_visible(elem)) continue;
                    if (elem.is_scene3d && elem.scene3d_index >= 0 && elem.scene3d_index < (int)g_scenes3d.size() &&
                        hit_test_ui_element(elem, pt.x, pt.y)) {
                        Scene3DCamera& cam = g_scenes3d[elem.scene3d_index].camera;
                        if (cam.orbit_enabled) {
                            init_camera_orbit_if_needed(cam);
                            float factor = (zDelta > 0) ? 0.88f : 1.12f;
                            cam.orbit_dist = max(0.8f, min(150.0f, cam.orbit_dist * factor));
                            apply_camera_orbit_pos(cam);
                            InvalidateRect(hwnd, NULL, FALSE);
                            return 0;
                        }
                    }
                    if (elem.type == "list" && hit_test_ui_element(elem, pt.x, pt.y)) {
                        elem.list_scroll_y = max(0, elem.list_scroll_y - (zDelta / 120) * 24);
                        InvalidateRect(hwnd, NULL, FALSE);
                        return 0;
                    }
                }
                break;
            }

            case WM_CHAR: {
                if (focused_elem_idx >= 0 && focused_elem_idx < (int)elements.size()) {
                    auto& elem = elements[focused_elem_idx];
                    if (elem.type == "enter") {
                        if (wp == VK_BACK) {
                            if (elem.caret_pos > 0 && !elem.text.empty()) {
                                elem.text.erase(elem.caret_pos - 1, 1);
                                elem.caret_pos--;
                                caret_pulse_phase = 0.0f;
                                if (!elem.id.empty()) input_values_utf8[elem.id] = wstring_to_utf8(elem.text);
                                fire_on_change(elem);
                                InvalidateRect(hwnd, NULL, FALSE);
                            }
                        } else if (wp >= 32) {
                            elem.text.insert(elem.caret_pos, 1, (wchar_t)wp);
                            elem.caret_pos++;
                            caret_pulse_phase = 0.0f;
                            if (!elem.id.empty()) input_values_utf8[elem.id] = wstring_to_utf8(elem.text);
                            fire_on_change(elem);
                            InvalidateRect(hwnd, NULL, FALSE);
                        }
                    }
                }
                break;
            }

            case WM_KEYDOWN: {
                if (focused_elem_idx >= 0 && focused_elem_idx < (int)elements.size()) {
                    auto& elem = elements[focused_elem_idx];
                    if (elem.type == "enter") {
                        if (wp == VK_LEFT && elem.caret_pos > 0) {
                            elem.caret_pos--; caret_pulse_phase = 0.0f; InvalidateRect(hwnd, NULL, FALSE);
                        } else if (wp == VK_RIGHT && elem.caret_pos < elem.text.length()) {
                            elem.caret_pos++; caret_pulse_phase = 0.0f; InvalidateRect(hwnd, NULL, FALSE);
                        } else if (wp == VK_HOME) {
                            elem.caret_pos = 0; caret_pulse_phase = 0.0f; InvalidateRect(hwnd, NULL, FALSE);
                        } else if (wp == VK_END) {
                            elem.caret_pos = elem.text.length(); caret_pulse_phase = 0.0f; InvalidateRect(hwnd, NULL, FALSE);
                        }
                    }
                }
                break;
            }

            case WM_ENTERSIZEMOVE: {
                sync_render_timer(hwnd);
                return 0;
            }

            case WM_MOVING: {
                if (g_current_renderer && g_current_renderer->is_gpu_accelerated() &&
                    (window_blur.blur_radius > 0.01f || window_is_glass)) {
                    invalidate_backdrop_cache();
                }
                return TRUE;
            }

            case WM_WINDOWPOSCHANGED: {
                LRESULT res = DefWindowProcW(hwnd, uMsg, wp, lp);
                WINDOWPOS* wpos = (WINDOWPOS*)lp;
                if (wpos && g_current_renderer && g_current_renderer->is_gpu_accelerated() &&
                    (window_blur.blur_radius > 0.01f || window_is_glass) &&
                    !(wpos->flags & SWP_NOMOVE)) {
                    invalidate_backdrop_cache();
                }
                return res;
            }

            case WM_MOVE: {
                if (g_current_renderer && g_current_renderer->is_gpu_accelerated() &&
                    (window_blur.blur_radius > 0.01f || window_is_glass)) {
                    invalidate_backdrop_cache();
                }
                return 0;
            }

            case WM_EXITSIZEMOVE: {
                if (g_current_renderer && g_current_renderer->is_gpu_accelerated() &&
                    (window_blur.blur_radius > 0.01f || window_is_glass)) {
                    invalidate_backdrop_cache();
                    render_window_now(hwnd, NULL);
                }
                sync_render_timer(hwnd);
                return 0;
            }

            case WM_PAINT: {
                PAINTSTRUCT ps;
                HDC hdc = BeginPaint(hwnd, &ps);
                render_window_now(hwnd, hdc);
                EndPaint(hwnd, &ps);
                return 0;
            }

            case WM_DESTROY:
                KillTimer(hwnd, 1);
                g_active_timer_ms = 0;
                if (g_current_renderer) {
                    g_current_renderer->shutdown();
                    g_current_renderer = nullptr;
                }
                if (pBgImage) { delete pBgImage; pBgImage = NULL; }
                g_hwnd_main = NULL;
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(hwnd, uMsg, wp, lp);
    }
#endif

using namespace std;

    static vector<float> parse_floats_list(string s) {
        cleanParentheses(s);
        string compact;
        compact.reserve(s.size());
        for (size_t i = 0; i < s.size(); ++i) {
            char c = s[i];
            if (c == ',') { compact.push_back(' '); continue; }
            if (c == '-' && i + 1 < s.size() && s[i + 1] == ' ') {
                size_t j = i + 1;
                while (j < s.size() && s[j] == ' ') ++j;
                if (j < s.size() && (isdigit((unsigned char)s[j]) || s[j] == '.')) {
                    compact.push_back('-');
                    i = j - 1;
                    continue;
                }
            }
            compact.push_back(c);
        }
        vector<float> out;
        stringstream ss(compact);
        float v = 0.0f;
        while (ss >> v) out.push_back(v);
        return out;
    }

    static bool parse_bool_arg(string s) {
        cleanParentheses(s);
        s = trim(stripQuotes(s));
        for (char& c : s) c = (char)::tolower((unsigned char)c);
        return (s.empty() || s == "true" || s == "1" || s == "yes" || s == "on");
    }

    // --- Публичные функции API ---

    void reset() {
        g_scenes3d.clear();
        g_mesh_cache.clear();
        current_scene3d_idx = -1;
        current_s3d_submode = 0;
        current_s3d_light_idx = -1;
        current_s3d_obj_idx = -1;
        g_last_mouse_x = 0;
        g_last_mouse_y = 0;
        g_orbit_dragging = false;
        g_orbit_drag_mode = 0;
        g_orbit_scene_idx = -1;
        g_last_spin_tick = 0;
        g_anim_time_sec = 0.0;
        window_title = L"GrassGreen UI";
        win_w = 640; win_h = 480;
        base_design_w = 640; base_design_h = 480;
        bg_color = RGB(9, 9, 11);
        window_bg_alpha = 255;
        window_is_glass = false;
        window_blur = GlassBlurParams();
        requested_renderer_kind = GuiRendererKind::Auto;
        if (g_current_renderer) {
            g_current_renderer->shutdown();
            g_current_renderer = nullptr;
        }
        g_gpu_fallback_logged = false;
        container_stack.clear();
        bg_image_path.clear();
        app_icon_path.clear();
        if (pBgImage) { delete pBgImage; pBgImage = NULL; }
        elements.clear();
        last_idx = -1;
        focused_elem_idx = -1;
        g_default_btn_has_synth = false;
        g_default_btn_has_sound_file = false;
        caret_pulse_phase = 0.0f;
        trigger_show = false;
        pending_switch_file.clear();
        current_header_style = HeaderStyle::Modern;
        user_specified_header_style = false;
        header_bar_height = 38;
        header_buttons_mode = "all";
        header_buttons_pos = "auto";
        header_buttons_offset = 0;
        header_title_align = "auto";
        is_dragging_header_buttons = false;
        win_border_width = 0;
        app_border_radius = 0;
        current_active_tab = "main";
        current_parsing_tab = "";
        particles_active = false;
        g_particles.clear();
        start_in_fullscreen = false;
        window_auto_center_elements = false;
        window_is_topmost = false;
        window_z_index = 0;
#if defined(_WIN32)
        g_hwnd_main = NULL;
#endif
        g_active_timer_ms = 0;
        g_window_timers.clear();
        g_vm_callback_runner = nullptr;
        g_hovered_tooltip.clear();
    }

    void set_variable(const string& name, const string& val) {
        variables_cache[name] = utf8_to_wstring(val);
    }

    string get_input_value(const string& element_id) {
        for (const auto& elem : elements) {
            if (elem.id == element_id && elem.type == "enter") {
                return wstring_to_utf8(elem.text);
            }
        }
        if (input_values_utf8.count(element_id)) return input_values_utf8[element_id];
        return "";
    }

    void exec_command(const string& raw_line) {
        string line = raw_line;
        cleanCarriageReturn(line);
        string trimmed = trim(line);
        if (trimmed.empty() || trimmed[0] == '*' || trimmed.substr(0, 2) == "//") return;

        if (trimmed.find("set ") == 0) {
            stringstream vss(trimmed.substr(4));
            string name, eq, val;
            vss >> name >> eq;
            getline(vss, val);
            val = stripQuotes(val);
            variables_cache[name] = utf8_to_wstring(val);
            return;
        }

        if (trimmed.find("animate-") == 0) {
            string target = trimmed.substr(8);
            cleanParentheses(target);
            target = stripQuotes(target);
            int idx = find_target_index(target);
            if (idx != -1) {
                elements[idx].animated = true;
                elements[idx].alpha = 0;
            }
            return;
        }

        string command;
        string inline_arg = "";
        size_t space_pos = trimmed.find(' ');
        size_t paren_pos = trimmed.find('(');

        if (paren_pos != string::npos && (space_pos == string::npos || paren_pos < space_pos)) {
            command = trimmed.substr(0, paren_pos);
            inline_arg = trimmed.substr(paren_pos);
        } else if (space_pos != string::npos) {
            command = trimmed.substr(0, space_pos);
            inline_arg = trimmed.substr(space_pos + 1);
        } else {
            command = trimmed;
        }

        if (command == "surface") {
            set_surface_mode(inline_arg);
        }
        else if (command == "engine" || command == "vd_plus" || command == "vdplus" || command == "vdpp" || command == "vd_pp") {
            cleanParentheses(inline_arg);
            string eng = stripQuotes(inline_arg);
            if (eng.empty()) {
                if (command == "vdpp" || command == "vd_pp") eng = "vd++";
                else if (command == "vd_plus" || command == "vdplus") eng = "vd+";
            }
            set_renderer_kind(eng);
        }
        else if (command == "begin_container") {
            vector<string> parts = split_csv_args(inline_arg);
            string ctype = parts.empty() ? "panel" : stripQuotes(parts[0]);
            UIElement elem;
            elem.type = ctype;
            elem.is_container = true;
            elem.parent_idx = container_stack.empty() ? -1 : container_stack.back();
            elem.tab_name = current_parsing_tab;
            elem.radius = 12;
            elem.w = 320;
            elem.h = 200;
            elem.btn_color = RGB(24, 24, 27);
            elem.bg_alpha = 200;
            elements.push_back(elem);
            last_idx = (int)elements.size() - 1;
            container_stack.push_back(last_idx);
        }
        else if (command == "end_container") {
            if (!container_stack.empty()) container_stack.pop_back();
            last_idx = container_stack.empty() ? -1 : container_stack.back();
        }
        else if (command == "end_elem") {
            last_idx = container_stack.empty() ? -1 : container_stack.back();
        }
        else if (command == "perspective") {
            auto vals = parse_floats_list(inline_arg);
            if (!vals.empty() && last_idx != -1) {
                elements[last_idx].perspective = max(120.0f, vals[0]);
            }
        }
        else if (command == "tilt") {
            auto vals = parse_floats_list(inline_arg);
            if (last_idx != -1 && !vals.empty()) {
                if (vals.size() >= 1) elements[last_idx].rot_x = vals[0];
                if (vals.size() >= 2) elements[last_idx].rot_y = vals[1];
                if (vals.size() >= 3) elements[last_idx].rot_z = vals[2];
            }
        }
        else if (command == "rotate-x" || command == "rotate_x") {
            auto vals = parse_floats_list(inline_arg);
            if (last_idx != -1 && !vals.empty()) elements[last_idx].rot_x = vals[0];
        }
        else if (command == "rotate-y" || command == "rotate_y") {
            auto vals = parse_floats_list(inline_arg);
            if (last_idx != -1 && !vals.empty()) elements[last_idx].rot_y = vals[0];
        }
        else if (command == "rotate-z" || command == "rotate_z") {
            auto vals = parse_floats_list(inline_arg);
            if (last_idx != -1 && !vals.empty()) elements[last_idx].rot_z = vals[0];
        }
        else if (command == "depth") {
            auto vals = parse_floats_list(inline_arg);
            if (last_idx != -1 && !vals.empty()) elements[last_idx].depth_z = vals[0];
        }
        else if (command == "hover-tilt" || command == "hover_tilt") {
            auto vals = parse_floats_list(inline_arg);
            if (last_idx != -1 && !vals.empty()) elements[last_idx].hover_tilt_max = max(0.0f, vals[0]);
        }
        else if (command == "begin_scene3d") {
            string sid = stripQuotes(inline_arg);
            if (sid.empty()) sid = "default";
            Scene3DData sc;
            sc.scene_id = sid;
            g_scenes3d.push_back(sc);
            current_scene3d_idx = (int)g_scenes3d.size() - 1;
            current_s3d_submode = 0;

            UIElement elem;
            elem.type = "scene3d";
            elem.id = sid;
            elem.is_scene3d = true;
            elem.scene3d_index = current_scene3d_idx;
            elem.parent_idx = container_stack.empty() ? -1 : container_stack.back();
            elem.tab_name = current_parsing_tab;
            elem.w = 640;
            elem.h = 360;
            elem.radius = 12;
            elements.push_back(elem);
            last_idx = (int)elements.size() - 1;
            container_stack.push_back(last_idx);
        }
        else if (command == "end_scene3d") {
            if (!container_stack.empty()) container_stack.pop_back();
            last_idx = container_stack.empty() ? -1 : container_stack.back();
            current_scene3d_idx = -1;
            current_s3d_submode = 0;
        }
        else if (command.rfind("s3d_", 0) == 0 && current_scene3d_idx >= 0 && current_scene3d_idx < (int)g_scenes3d.size()) {
            Scene3DData& sc = g_scenes3d[current_scene3d_idx];
            if (command == "s3d_begin_camera") { current_s3d_submode = 1; }
            else if (command == "s3d_end_camera") { current_s3d_submode = 0; }
            else if (command == "s3d_begin_sun") { current_s3d_submode = 2; }
            else if (command == "s3d_end_sun") { current_s3d_submode = 0; }
            else if (command == "s3d_begin_light") {
                Scene3DLight l;
                l.id = stripQuotes(inline_arg);
                if (l.id.empty()) l.id = "light_" + to_string(sc.lights.size());
                if (sc.lights.size() < 8) {
                    sc.lights.push_back(l);
                    current_s3d_light_idx = (int)sc.lights.size() - 1;
                }
                current_s3d_submode = 3;
            }
            else if (command == "s3d_end_light") { current_s3d_submode = 0; current_s3d_light_idx = -1; }
            else if (command == "s3d_begin_obj") {
                vector<string> parts = split_csv_args(inline_arg);
                Scene3DObject obj;
                obj.kind = parts.empty() ? "cube" : stripQuotes(parts[0]);
                if (obj.kind == "mesh") {
                    obj.mesh_path = (parts.size() >= 2) ? stripQuotes(parts[1]) : "";
                    obj.id = (parts.size() >= 3) ? stripQuotes(parts[2]) : ("mesh_" + to_string(sc.objects.size()));
                } else {
                    obj.id = (parts.size() >= 2) ? stripQuotes(parts[1]) : (obj.kind + "_" + to_string(sc.objects.size()));
                }
                sc.objects.push_back(obj);
                current_s3d_obj_idx = (int)sc.objects.size() - 1;
                current_s3d_submode = 4;
            }
            else if (command == "s3d_end_obj") { current_s3d_submode = 0; current_s3d_obj_idx = -1; }
            else if (command == "s3d_sky") {
                vector<string> parts = split_csv_args(inline_arg);
                if (!parts.empty()) {
                    COLORREF ct = hex_to_rgb(parts[0]);
                    sc.sky_top_r = GetRValue(ct); sc.sky_top_g = GetGValue(ct); sc.sky_top_b = GetBValue(ct);
                }
                if (parts.size() >= 2) {
                    COLORREF cb = hex_to_rgb(parts[1]);
                    sc.sky_bot_r = GetRValue(cb); sc.sky_bot_g = GetGValue(cb); sc.sky_bot_b = GetBValue(cb);
                }
            }
            else if (command == "s3d_fog") {
                vector<string> parts = split_csv_args(inline_arg);
                sc.has_fog = true;
                if (!parts.empty()) {
                    COLORREF cf = hex_to_rgb(parts[0]);
                    sc.fog_r = GetRValue(cf); sc.fog_g = GetGValue(cf); sc.fog_b = GetBValue(cf);
                }
                auto vals = parse_floats_list((parts.size() >= 2 ? parts[1] : "16") + "," + (parts.size() >= 3 ? parts[2] : "60"));
                if (vals.size() >= 1) sc.fog_start = vals[0];
                if (vals.size() >= 2) sc.fog_end = vals[1];
            }
            else if (command == "s3d_ambient") {
                vector<string> parts = split_csv_args(inline_arg);
                if (!parts.empty()) {
                    COLORREF ca = hex_to_rgb(parts[0]);
                    sc.amb_r = GetRValue(ca); sc.amb_g = GetGValue(ca); sc.amb_b = GetBValue(ca);
                }
                if (parts.size() >= 2) {
                    auto vals = parse_floats_list(parts[1]);
                    if (!vals.empty()) sc.amb_intensity = vals[0];
                }
            }
            else if (command.rfind("s3d_cam_", 0) == 0) {
                string k = command.substr(8);
                auto vals = parse_floats_list(inline_arg);
                if (k == "pos" && vals.size() >= 3) { sc.camera.pos = { vals[0], vals[1], vals[2] }; sc.camera.orbit_init = false; }
                else if (k == "look" && vals.size() >= 3) { sc.camera.look = { vals[0], vals[1], vals[2] }; sc.camera.orbit_init = false; }
                else if (k == "fov" && !vals.empty()) { sc.camera.fov = max(15.0f, min(140.0f, vals[0])); }
                else if (k == "near" && !vals.empty()) { sc.camera.near_z = max(0.01f, vals[0]); }
                else if (k == "far" && !vals.empty()) { sc.camera.far_z = max(1.0f, vals[0]); }
                else if (k == "orbit") { sc.camera.orbit_enabled = parse_bool_arg(inline_arg); }
            }
            else if (command.rfind("s3d_sun_", 0) == 0) {
                string k = command.substr(8);
                auto vals = parse_floats_list(inline_arg);
                if (k == "dir" && vals.size() >= 3) { sc.sun.dir = { vals[0], vals[1], vals[2] }; }
                else if (k == "color") {
                    COLORREF c = hex_to_rgb(inline_arg);
                    sc.sun.r = GetRValue(c); sc.sun.g = GetGValue(c); sc.sun.b = GetBValue(c);
                }
                else if (k == "intensity" && !vals.empty()) { sc.sun.intensity = vals[0]; }
                else if (k == "shadows") { sc.sun.shadows = parse_bool_arg(inline_arg); }
            }
            else if (command.rfind("s3d_light_", 0) == 0 && current_s3d_light_idx >= 0 && current_s3d_light_idx < (int)sc.lights.size()) {
                Scene3DLight& l = sc.lights[current_s3d_light_idx];
                string k = command.substr(10);
                auto vals = parse_floats_list(inline_arg);
                if (k == "pos" && vals.size() >= 3) l.pos = { vals[0], vals[1], vals[2] };
                else if (k == "color") {
                    COLORREF c = hex_to_rgb(inline_arg);
                    l.r = GetRValue(c); l.g = GetGValue(c); l.b = GetBValue(c);
                }
                else if (k == "range" && !vals.empty()) l.range = max(0.5f, vals[0]);
                else if (k == "intensity" && !vals.empty()) l.intensity = vals[0];
            }
            else if (command.rfind("s3d_obj_", 0) == 0 && current_s3d_obj_idx >= 0 && current_s3d_obj_idx < (int)sc.objects.size()) {
                Scene3DObject& obj = sc.objects[current_s3d_obj_idx];
                string k = command.substr(8);
                auto vals = parse_floats_list(inline_arg);
                if (k == "id") obj.id = stripQuotes(inline_arg);
                else if (k == "pos" && vals.size() >= 3) obj.pos = { vals[0], vals[1], vals[2] };
                else if (k == "rot" && vals.size() >= 3) obj.rot = { vals[0], vals[1], vals[2] };
                else if (k == "scale") {
                    if (vals.size() >= 3) obj.scale = { vals[0], vals[1], vals[2] };
                    else if (vals.size() == 1) obj.scale = { vals[0], vals[0], vals[0] };
                }
                else if (k == "spin" && vals.size() >= 3) obj.spin = { vals[0], vals[1], vals[2] };
                else if (k == "color") {
                    uint8_t r = 200, g = 200, b = 200, a = 255;
                    bool has_a = false;
                    if (hex_to_rgba(inline_arg, r, g, b, a, has_a)) {
                        obj.r = r; obj.g = g; obj.b = b; obj.a = a;
                    } else {
                        COLORREF c = hex_to_rgb(inline_arg);
                        obj.r = GetRValue(c); obj.g = GetGValue(c); obj.b = GetBValue(c); obj.a = 255;
                    }
                }
                else if (k == "texture") obj.texture_path = stripQuotes(inline_arg);
                else if (k == "metal" && !vals.empty()) obj.metal = max(0.0f, min(1.0f, vals[0]));
                else if (k == "rough" && !vals.empty()) obj.rough = max(0.02f, min(1.0f, vals[0]));
                else if (k == "emission") {
                    vector<string> parts = split_csv_args(inline_arg);
                    if (!parts.empty()) {
                        COLORREF ce = hex_to_rgb(parts[0]);
                        obj.emit_r = GetRValue(ce); obj.emit_g = GetGValue(ce); obj.emit_b = GetBValue(ce);
                    }
                    if (parts.size() >= 2) {
                        auto ev = parse_floats_list(parts[1]);
                        if (!ev.empty()) obj.emit_power = max(0.0f, ev[0]);
                    } else {
                        obj.emit_power = 1.0f;
                    }
                }
                else if (k == "wireframe") obj.wireframe = parse_bool_arg(inline_arg);
                else if (k == "glass3d") {
                    obj.is_glass3d = true;
                    if (vals.size() >= 1) obj.glass_opacity = max(0.05f, min(0.95f, vals[0]));
                    if (vals.size() >= 2) obj.glass_ior = max(1.0f, min(2.5f, vals[1]));
                }
                else if (k == "visible") obj.visible = parse_bool_arg(inline_arg);
            }
        }
        else if (command == "blur") {
            cleanParentheses(inline_arg);
            float rad = 16.0f;
            try { if (!inline_arg.empty()) rad = stof(stripQuotes(inline_arg)); } catch (...) {}
            if (last_idx != -1 && elements[last_idx].is_container) {
                elements[last_idx].backdrop_blur = max(0.0f, min(128.0f, rad));
            } else {
                set_window_blur(rad);
            }
        }
        else if (command == "backdrop-blur" || command == "backdrop_blur") {
            cleanParentheses(inline_arg);
            float rad = 14.0f;
            try { if (!inline_arg.empty()) rad = stof(stripQuotes(inline_arg)); } catch (...) {}
            if (last_idx != -1) {
                elements[last_idx].backdrop_blur = max(0.0f, min(128.0f, rad));
                elements[last_idx].is_glass = true;
            } else {
                set_window_blur(rad);
            }
        }
        else if (command == "blur-passes" || command == "blur_passes") {
            cleanParentheses(inline_arg);
            int p = 3;
            try { if (!inline_arg.empty()) p = stoi(stripQuotes(inline_arg)); } catch (...) {}
            if (last_idx != -1) {
                elements[last_idx].blur_passes = max(1, min(6, p));
            } else {
                set_window_blur_passes(p);
            }
        }
        else if (command == "blur-noise" || command == "blur_noise") {
            cleanParentheses(inline_arg);
            float n = 0.02f;
            try { if (!inline_arg.empty()) n = stof(stripQuotes(inline_arg)); } catch (...) {}
            if (last_idx != -1) {
                elements[last_idx].blur_noise = max(0.0f, min(1.0f, n));
            } else {
                set_window_blur_noise(n);
            }
        }
        else if (command == "blur-vibrancy" || command == "blur_vibrancy") {
            cleanParentheses(inline_arg);
            float v = 1.2f;
            try { if (!inline_arg.empty()) v = stof(stripQuotes(inline_arg)); } catch (...) {}
            if (last_idx != -1) {
                elements[last_idx].blur_vibrancy = max(0.5f, min(2.0f, v));
            } else {
                set_window_blur_vibrancy(v);
            }
        }
        else if (command == "blur-tint" || command == "blur_tint") {
            if (last_idx != -1) {
                auto& el = elements[last_idx];
                parse_tint_args(inline_arg, el.blur_tint_r, el.blur_tint_g, el.blur_tint_b, el.blur_tint_a);
                el.has_blur_tint = true;
            } else {
                set_window_blur_tint(inline_arg);
            }
        }
        else if (command == "auto_size_display" || command == "auto-size-display") {
            auto_size_display(true);
        }
        else if (command == "border-radius-app" || command == "border_radius_app") {
            cleanParentheses(inline_arg);
            try { set_app_border_radius(stoi(inline_arg)); } catch (...) { set_app_border_radius(12); }
        }
        else if (command == "header") {
            set_header_style(inline_arg);
        }
        else if (command == "header-color" || command == "header_color") {
            cleanParentheses(inline_arg);
            set_header_color(hex_to_rgb(inline_arg));
        }
        else if (command == "header-text-color" || command == "header_text_color") {
            cleanParentheses(inline_arg);
            set_header_text_color(hex_to_rgb(inline_arg));
        }
        else if (command == "header-height" || command == "header_height") {
            cleanParentheses(inline_arg);
            try { set_header_height(stoi(inline_arg)); } catch(...) {}
        }
        else if (command == "header-buttons-pos" || command == "header_buttons_pos") {
            cleanParentheses(inline_arg);
            set_header_buttons_pos(inline_arg);
        }
        else if (command == "header-buttons-offset" || command == "header_buttons_offset") {
            cleanParentheses(inline_arg);
            try { set_header_buttons_offset(stoi(inline_arg)); } catch(...) {}
        }
        else if (command == "header-title-align" || command == "header_title_align" || command == "header-align" || command == "header_align") {
            cleanParentheses(inline_arg);
            set_header_title_align(inline_arg);
        }
        else if (command == "header-buttons" || command == "header_buttons") {
            cleanParentheses(inline_arg);
            set_header_buttons(inline_arg);
        }
        else if (command == "fullscreen" || command == "fullscrean" || command == "maximize" || command == "maximized") {
            set_fullscreen(true);
        }
        else if (command == "topmost") {
            cleanParentheses(inline_arg);
            string val = stripQuotes(inline_arg);
            bool enable = (val.empty() || val == "true" || val == "1" || val == "on");
            set_window_topmost(enable);
        }
        else if (command == "z-index" || command == "z_index" || command == "layer") {
            cleanParentheses(inline_arg);
            string val = stripQuotes(inline_arg);
            try {
                int z = stoi(val);
                set_window_z_index(z);
            } catch (...) {
                set_window_topmost(true);
            }
        }
        else if (command == "clock") {
            cleanParentheses(inline_arg);
            string val = stripQuotes(inline_arg);
            if (val.empty()) val = "HH:mm:ss";
            if (last_idx != -1) {
                elements[last_idx].is_clock = true;
                elements[last_idx].clock_format = val;
                if (elements[last_idx].type == "label") elements[last_idx].type = "clock";
            } else {
                UIElement elem;
                elem.type = "clock";
                elem.is_clock = true;
                elem.clock_format = val;
                elem.text = L"--:--:--";
                elem.tab_name = current_parsing_tab;
                elem.txt_color = RGB(34, 197, 94);
                elem.radius = 6;
                elem.w = 110;
                elem.h = 28;
                elem.f_size = 13;
                elem.font_bold = true;
                elements.push_back(elem);
                last_idx = (int)elements.size() - 1;
            }
        }
        else if (command == "clock-format" || command == "clock_format" || command == "time-format" || command == "time_format") {
            cleanParentheses(inline_arg);
            string val = stripQuotes(inline_arg);
            if (last_idx != -1 && !val.empty()) {
                elements[last_idx].is_clock = true;
                elements[last_idx].clock_format = val;
            }
        }
        else if (command == "layout" || command == "align-all" || command == "align_all" || command == "center-all" || command == "center_all") {
            cleanParentheses(inline_arg);
            string a = stripQuotes(inline_arg);
            if (a.empty() || a == "center" || a == "middle" || a == "1") {
                set_auto_center_elements(true);
            }
        }
        else if (command == "align") {
            cleanParentheses(inline_arg);
            string a = stripQuotes(inline_arg);
            int idx = last_idx;
            if (idx != -1) {
                if (a == "center" || a == "middle") {
                    elements[idx].align = 1;
                    elements[idx].x = (win_w - elements[idx].w) / 2;
                } else if (a == "left") {
                    elements[idx].align = 2;
                } else if (a == "right") {
                    elements[idx].align = 3;
                }
            }
        }
        else if (command == "window-border" || command == "window_border") {
            cleanParentheses(inline_arg);
            for (char& c : inline_arg) if (c == ',') c = ' ';
            stringstream ss(inline_arg);
            int bw = 1; string bcol = "#27272a";
            if (ss >> bw) ss >> bcol;
            set_window_border(bw, hex_to_rgb(bcol));
        }
        else if (command == "tab") {
            cleanParentheses(inline_arg);
            string tname = stripQuotes(inline_arg);
            if (tname.empty() || tname == "all" || tname == "global" || tname == "__global__") {
                current_parsing_tab = "";
            } else {
                current_parsing_tab = tname;
            }
        }
        else if (command == "switch" || command == "switch_tab") {
            cleanParentheses(inline_arg);
            string target = stripQuotes(inline_arg);
            if (last_idx != -1 && elements[last_idx].type == "button") {
                elements[last_idx].has_tab_switch = true;
                elements[last_idx].target_tab_name = target;
            } else {
                switch_tab(target);
            }
        }
        else if (command == "click-switch" || command == "click_switch") {
            cleanParentheses(inline_arg);
            if (last_idx != -1) {
                elements[last_idx].has_tab_switch = true;
                elements[last_idx].target_tab_name = stripQuotes(inline_arg);
            }
        }
        else if (command == "particles") {
            cleanParentheses(inline_arg);
            for (char& c : inline_arg) if (c == ',') c = ' ';
            stringstream pss(inline_arg);
            int cnt = 35; string col = "#22c55e"; float spd = 1.0f;
            if (pss >> cnt) { pss >> col; pss >> spd; }
            enable_particles(cnt, hex_to_rgb(col), spd);
        }
        else if (command == "animate") {
            cleanParentheses(inline_arg);
            for (char& c : inline_arg) if (c == ',') c = ' ';
            stringstream ass(inline_arg);
            string atype = "fade-in"; int dur = 300;
            if (ass >> atype) ass >> dur;
            atype = stripQuotes(atype);
            if (last_idx != -1) {
                elements[last_idx].animated = true;
                elements[last_idx].anim_type = atype;
                elements[last_idx].anim_duration = dur;
                if (atype == "pulse" || atype == "glow") {
                    elements[last_idx].anim_progress = 1.0f;
                    elements[last_idx].alpha = 255;
                } else {
                    elements[last_idx].anim_progress = 0.0f;
                    elements[last_idx].alpha = 0;
                    if (atype == "slide-up") elements[last_idx].y = elements[last_idx].orig_y + 15;
                }
            }
        }
        else if (command == "title" || command == "name") {
            string val = inline_arg.empty() ? trimmed.substr(command.length()) : inline_arg;
            cleanParentheses(val);
            val = stripQuotes(val);
            if (command == "name" && last_idx != -1 && !inline_arg.empty()) {
                elements[last_idx].id = val;
            } else {
                window_title = utf8_to_wstring(val);
                unpack_cached_vars(window_title);
            }
        }
        else if (command == "size") {
            cleanParentheses(inline_arg);
            if (inline_arg.find(',') != string::npos) {
                int w = 640, h = 480;
                parse_two_args_fixed(inline_arg, w, h);
                if (last_idx != -1) {
                    elements[last_idx].w = w; elements[last_idx].h = h;
                    elements[last_idx].orig_design_w = w; elements[last_idx].orig_design_h = h;
                } else {
                    win_w = w; win_h = h;
                    base_design_w = w; base_design_h = h;
                }
            } else {
                try {
                    int val = stoi(inline_arg);
                    if (last_idx != -1) {
                        elements[last_idx].w = val;
                        elements[last_idx].orig_design_w = val;
                    } else {
                        win_w = val;
                        base_design_w = val;
                    }
                } catch (...) {}
            }
        }
        else if (command == "size-top" || command == "height") {
            cleanParentheses(inline_arg);
            try {
                int val = stoi(inline_arg);
                if (last_idx != -1) {
                    elements[last_idx].h = val;
                    elements[last_idx].orig_design_h = val;
                } else {
                    win_h = val;
                    base_design_h = val;
                }
            } catch (...) {}
        }
        else if (command == "color" || command == "bg" || command == "background") {
            cleanParentheses(inline_arg);
            uint8_t r = 9, g = 9, b = 11, a = 255;
            bool has_a = false;
            if (hex_to_rgba(inline_arg, r, g, b, a, has_a)) {
                if (last_idx != -1 && elements[last_idx].is_container) {
                    elements[last_idx].btn_color = RGB(r, g, b);
                    elements[last_idx].bg_alpha = a;
                    elements[last_idx].has_custom_btn_color = true;
                } else {
                    bg_color = RGB(r, g, b);
                    window_bg_alpha = a;
                }
            } else {
                COLORREF c = hex_to_rgb(inline_arg);
                if (last_idx != -1 && elements[last_idx].is_container) {
                    elements[last_idx].btn_color = c;
                    elements[last_idx].has_custom_btn_color = true;
                } else {
                    bg_color = c;
                }
            }
        }
        else if (command == "theme") {
            cleanParentheses(inline_arg);
            string th = stripQuotes(inline_arg);
            if (th == "light") bg_color = RGB(244, 244, 245);
            else if (th == "emerald" || th == "grass") bg_color = RGB(6, 26, 18);
            else if (th == "cyber") bg_color = RGB(15, 8, 28);
            else bg_color = RGB(9, 9, 11);
        }
        else if (command == "fon") {
            cleanParentheses(inline_arg);
            bg_image_path = utf8_to_wstring(stripQuotes(inline_arg));
            if (pBgImage) delete pBgImage;
            pBgImage = Gdiplus::Image::FromFile(bg_image_path.c_str());
        }
        else if (command == "iconP") {
            cleanParentheses(inline_arg);
            app_icon_path = utf8_to_wstring(stripQuotes(inline_arg));
        }
        else if (command == "button" || command == "label" || command == "enter" || command == "clock") {
            string val = stripQuotes(inline_arg);
            UIElement elem;
            elem.type = command;
            elem.parent_idx = container_stack.empty() ? -1 : container_stack.back();
            elem.tab_name = current_parsing_tab;
            if (command == "clock") {
                elem.is_clock = true;
                elem.clock_format = val.empty() ? "HH:mm:ss" : val;
                elem.text = L"--:--:--";
                elem.txt_color = RGB(34, 197, 94);
                elem.radius = 6;
                elem.w = 110;
                elem.h = 28;
                elem.f_size = 13;
                elem.font_bold = true;
            } else {
                elem.text = utf8_to_wstring(val);
                elem.template_text = elem.text;
                unpack_cached_vars(elem.text);
            }
            if (command == "button") {
                elem.has_shadow = true;
                elem.shadow_blur = 10;
                elem.radius = 8;
                if (g_default_btn_has_synth) {
                    elem.has_click_synth = true;
                    elem.click_synth_wave = g_default_btn_synth_wave;
                    elem.click_synth_freq = g_default_btn_synth_freq;
                    elem.click_synth_dur = g_default_btn_synth_dur;
                    elem.click_synth_vol = g_default_btn_synth_vol;
                }
                if (g_default_btn_has_sound_file) {
                    elem.has_click_sound_file = true;
                    elem.click_sound_file = g_default_btn_sound_file;
                }
            } else if (command == "enter") {
                elem.has_border = true;
                elem.border_width = 1;
                elem.border_color = RGB(39, 39, 42);
                elem.radius = 8;
            } else if (command == "label") {
                elem.radius = 0;
            }
            elements.push_back(elem);
            last_idx = (int)elements.size() - 1;
        }
        else if (command == "progress") {
            cleanParentheses(inline_arg);
            float pval = 0.0f;
            try { pval = stof(stripQuotes(inline_arg)); } catch (...) {}
            UIElement elem;
            elem.type = "progress";
            elem.parent_idx = container_stack.empty() ? -1 : container_stack.back();
            elem.tab_name = current_parsing_tab;
            elem.progress_val = pval;
            elem.radius = 6;
            elem.w = 200;
            elem.h = 20;
            elem.txt_color = RGB(255, 255, 255);
            elements.push_back(elem);
            last_idx = (int)elements.size() - 1;
        }
        else if (command == "slider") {
            cleanParentheses(inline_arg);
            for (char& c : inline_arg) if (c == ',') c = ' ';
            stringstream ss(inline_arg);
            float smin = 0.0f, smax = 100.0f, sval = 50.0f;
            if (ss >> smin) {
                if (ss >> smax) {
                    if (ss >> sval) {} else sval = smin;
                }
            }
            UIElement elem;
            elem.type = "slider";
            elem.parent_idx = container_stack.empty() ? -1 : container_stack.back();
            elem.tab_name = current_parsing_tab;
            elem.slider_min = smin;
            elem.slider_max = smax;
            elem.slider_val = sval;
            elem.radius = 4;
            elem.w = 180;
            elem.h = 24;
            elements.push_back(elem);
            last_idx = (int)elements.size() - 1;
        }
        else if (command == "checkbox") {
            cleanParentheses(inline_arg);
            string val = stripQuotes(inline_arg);
            UIElement elem;
            elem.type = "checkbox";
            elem.parent_idx = container_stack.empty() ? -1 : container_stack.back();
            elem.tab_name = current_parsing_tab;
            elem.text = utf8_to_wstring(val);
            elem.template_text = elem.text;
            unpack_cached_vars(elem.text);
            elem.is_checked = false;
            elem.w = 160;
            elem.h = 24;
            elem.txt_color = RGB(244, 244, 245);
            elements.push_back(elem);
            last_idx = (int)elements.size() - 1;
        }
        else if (command == "list" || command == "scroll-box" || command == "scroll_box") {
            UIElement elem;
            elem.type = "list";
            elem.parent_idx = container_stack.empty() ? -1 : container_stack.back();
            elem.tab_name = current_parsing_tab;
            elem.radius = 6;
            elem.w = 200;
            elem.h = 120;
            elements.push_back(elem);
            last_idx = (int)elements.size() - 1;
        }
        else if (command == "icon" || command == "video" || command == "svg") {
            cleanParentheses(inline_arg);
            string val = stripQuotes(inline_arg);
            UIElement elem;
            elem.type = command;
            elem.parent_idx = container_stack.empty() ? -1 : container_stack.back();
            elem.media_path = utf8_to_wstring(val);
            elem.tab_name = current_parsing_tab;
            elem.w = 200; elem.h = 150;
            if (command == "svg") elem.is_svg = true;
            elements.push_back(elem);
            last_idx = (int)elements.size() - 1;
        }
        else if (command == "id" || command == "name_el") {
            cleanParentheses(inline_arg);
            if (last_idx != -1) elements[last_idx].id = stripQuotes(inline_arg);
        }
        else if (command == "window-ob" || command == "pos" || command == "position") {
            int arg1 = 0, arg2 = 0;
            parse_two_args_fixed(inline_arg, arg1, arg2);
            if (last_idx != -1) {
                elements[last_idx].x = arg1;
                elements[last_idx].y = arg2;
                elements[last_idx].orig_y = arg2;
                elements[last_idx].orig_design_x = arg1;
                elements[last_idx].orig_design_y = arg2;
            }
        }
        else if (command == "middle" || command == "center") {
            int idx = find_target_index(inline_arg);
            if (idx != -1) elements[idx].align = 1;
        }
        else if (command == "left") {
            int idx = find_target_index(inline_arg);
            if (idx != -1) elements[idx].align = 2;
        }
        else if (command == "right") {
            int idx = find_target_index(inline_arg);
            if (idx != -1) elements[idx].align = 3;
        }
        else if (command == "text-color" || command == "text_color") {
            cleanParentheses(inline_arg);
            if (last_idx != -1) elements[last_idx].txt_color = hex_to_rgb(inline_arg);
        }
        else if (command == "button-color" || command == "button_color") {
            cleanParentheses(inline_arg);
            if (last_idx != -1) {
                elements[last_idx].btn_color = hex_to_rgb(inline_arg);
                elements[last_idx].has_custom_btn_color = true;
            }
        }
        else if (command == "gradient") {
            cleanParentheses(inline_arg);
            for (char& c : inline_arg) if (c == ',') c = ' ';
            stringstream gss(inline_arg);
            string c1, c2;
            float angle = 90.0f;
            gss >> c1 >> c2;
            if (gss >> angle) {}
            if (last_idx != -1 && !c1.empty()) {
                elements[last_idx].has_gradient = true;
                elements[last_idx].grad_color1 = hex_to_rgb(c1);
                elements[last_idx].grad_color2 = c2.empty() ? elements[last_idx].grad_color1 : hex_to_rgb(c2);
                elements[last_idx].grad_angle = angle;
            }
        }
        else if (command == "glow") {
            cleanParentheses(inline_arg);
            for (char& c : inline_arg) if (c == ',') c = ' ';
            stringstream gss(inline_arg);
            string col;
            int rad = 8;
            gss >> col;
            if (gss >> rad) {}
            if (last_idx != -1) {
                elements[last_idx].has_glow = true;
                if (!col.empty()) elements[last_idx].glow_color = hex_to_rgb(col);
                elements[last_idx].glow_radius = rad;
            }
        }
        else if (command == "border") {
            cleanParentheses(inline_arg);
            for (char& c : inline_arg) if (c == ',') c = ' ';
            stringstream bss(inline_arg);
            int w = 1;
            string col = "#27272a";
            if (bss >> w) {
                bss >> col;
            }
            if (last_idx != -1) {
                elements[last_idx].has_border = true;
                elements[last_idx].border_width = w;
                elements[last_idx].border_color = hex_to_rgb(col);
            }
        }
        else if (command == "hover-color" || command == "hover_color") {
            cleanParentheses(inline_arg);
            if (last_idx != -1) {
                elements[last_idx].has_hover_color = true;
                elements[last_idx].hover_color = hex_to_rgb(inline_arg);
            }
        }
        else if (command == "active-color" || command == "active_color") {
            cleanParentheses(inline_arg);
            if (last_idx != -1) {
                elements[last_idx].has_active_color = true;
                elements[last_idx].active_color = hex_to_rgb(inline_arg);
            }
        }
        else if (command == "placeholder") {
            cleanParentheses(inline_arg);
            if (last_idx != -1) {
                elements[last_idx].placeholder = utf8_to_wstring(stripQuotes(inline_arg));
            }
        }
        else if (command == "placeholder-color" || command == "placeholder_color") {
            cleanParentheses(inline_arg);
            if (last_idx != -1) {
                elements[last_idx].placeholder_color = hex_to_rgb(inline_arg);
            }
        }
        else if (command == "font-size" || command == "font_size") {
            cleanParentheses(inline_arg);
            try {
                if (last_idx != -1) {
                    elements[last_idx].f_size = stoi(inline_arg);
                    elements[last_idx].orig_design_f_size = elements[last_idx].f_size;
                }
            } catch (...) {}
        }
        else if (command == "font-style" || command == "font_style") {
            cleanParentheses(inline_arg);
            if (last_idx != -1) elements[last_idx].f_style = utf8_to_wstring(stripQuotes(inline_arg));
        }
        else if (command == "font-weight" || command == "font_weight") {
            cleanParentheses(inline_arg);
            string w = stripQuotes(inline_arg);
            if (last_idx != -1) {
                elements[last_idx].font_bold = (w != "normal" && w != "regular" && w != "400");
            }
        }
        else if (command == "radius") {
            cleanParentheses(inline_arg);
            try {
                if (last_idx != -1) {
                    elements[last_idx].radius = stoi(inline_arg);
                    elements[last_idx].orig_design_radius = elements[last_idx].radius;
                }
            } catch (...) {}
        }
        else if (command == "pad") {
            cleanParentheses(inline_arg);
            try { if (last_idx != -1) elements[last_idx].pad = stoi(inline_arg); } catch (...) {}
        }
        else if (command == "shadow") {
            cleanParentheses(inline_arg);
            for (char& c : inline_arg) if (c == ',') c = ' ';
            stringstream sss(inline_arg);
            int blur = 12;
            string col = "#000000";
            if (sss >> blur) {
                sss >> col;
            }
            if (last_idx != -1) {
                elements[last_idx].has_shadow = true;
                elements[last_idx].shadow_blur = blur;
                elements[last_idx].shadow_color = hex_to_rgb(col);
            }
        }
        else if (command == "glass") {
            if (last_idx != -1) elements[last_idx].is_glass = true;
            else window_is_glass = true;
        }
        else if (command == "click-ob") {
            cleanParentheses(inline_arg);
            for (char& c : inline_arg) if (c == ',') c = ' ';
            stringstream ss(inline_arg);
            string in_id, lbl_id;
            ss >> in_id >> lbl_id;
            if (last_idx != -1) {
                elements[last_idx].has_click_action = true;
                elements[last_idx].target_input_id = in_id;
                elements[last_idx].target_label_id = lbl_id;
            }
        }
        else if (command == "switch_file") {
            cleanParentheses(inline_arg);
            if (last_idx != -1) {
                elements[last_idx].has_switch_event = true;
                elements[last_idx].switch_target = stripQuotes(inline_arg);
            }
        }
        else if (command == "run") {
            cleanParentheses(inline_arg);
            if (last_idx != -1) {
                elements[last_idx].has_run_action = true;
                elements[last_idx].run_target = stripQuotes(inline_arg);
            }
        }
        else if (command == "click-sound" || command == "click_sound") {
            cleanParentheses(inline_arg);
            string v = stripQuotes(inline_arg);
            if (v == "true" || v == "1" || v == "on") {
                if (last_idx != -1) {
                    elements[last_idx].click_sound = true;
                    elements[last_idx].has_click_sound_file = false;
                }
            } else if (v == "false" || v == "0" || v == "off") {
                if (last_idx != -1) {
                    elements[last_idx].click_sound = false;
                    elements[last_idx].has_click_sound_file = false;
                }
            } else if (!v.empty()) {
                if (last_idx != -1) {
                    elements[last_idx].has_click_sound_file = true;
                    elements[last_idx].click_sound_file = v;
                }
            } else {
                if (last_idx != -1) elements[last_idx].click_sound = true;
            }
        }
        else if (command == "click-synth" || command == "click_synth") {
            vector<string> parts = split_csv_args(inline_arg);
            if (last_idx != -1 && !parts.empty()) {
                elements[last_idx].has_click_synth = true;
                elements[last_idx].click_synth_wave = stripQuotes(parts[0]);
                if (parts.size() >= 2) {
                    try { elements[last_idx].click_synth_freq = stod(parts[1]); } catch(...) {}
                }
                if (parts.size() >= 3) {
                    try { elements[last_idx].click_synth_dur = stoi(parts[2]); } catch(...) {}
                }
                if (parts.size() >= 4) {
                    try { elements[last_idx].click_synth_vol = stod(parts[3]); } catch(...) {}
                }
            }
        }
        else if (command == "hover-synth" || command == "hover_synth") {
            vector<string> parts = split_csv_args(inline_arg);
            if (last_idx != -1 && !parts.empty()) {
                elements[last_idx].has_hover_synth = true;
                elements[last_idx].hover_synth_wave = stripQuotes(parts[0]);
                if (parts.size() >= 2) {
                    try { elements[last_idx].hover_synth_freq = stod(parts[1]); } catch(...) {}
                }
                if (parts.size() >= 3) {
                    try { elements[last_idx].hover_synth_dur = stoi(parts[2]); } catch(...) {}
                }
                if (parts.size() >= 4) {
                    try { elements[last_idx].hover_synth_vol = stod(parts[3]); } catch(...) {}
                }
            }
        }
        else if (command == "hover-sound" || command == "hover_sound") {
            cleanParentheses(inline_arg);
            string v = stripQuotes(inline_arg);
            if (last_idx != -1 && !v.empty()) {
                elements[last_idx].has_hover_sound_file = true;
                elements[last_idx].hover_sound_file = v;
            }
        }
        else if (command == "tooltip") {
            cleanParentheses(inline_arg);
            if (last_idx != -1) elements[last_idx].tooltip = utf8_to_wstring(stripQuotes(inline_arg));
        }
        else if (command == "cursor") {
            cleanParentheses(inline_arg);
            if (last_idx != -1) elements[last_idx].cursor_type = stripQuotes(inline_arg);
        }
        else if (command == "disabled") {
            cleanParentheses(inline_arg);
            string v = stripQuotes(inline_arg);
            bool dis = (v.empty() || v == "true" || v == "1" || v == "on");
            if (last_idx != -1) elements[last_idx].is_disabled = dis;
        }
        else if (command == "val" || command == "value") {
            cleanParentheses(inline_arg);
            string v = stripQuotes(inline_arg);
            if (last_idx != -1) {
                if (elements[last_idx].type == "progress") {
                    try { elements[last_idx].progress_val = stof(v); } catch(...) {}
                } else if (elements[last_idx].type == "slider") {
                    try { elements[last_idx].slider_val = stof(v); } catch(...) {}
                } else if (elements[last_idx].type == "checkbox") {
                    elements[last_idx].is_checked = (v == "1" || v == "true" || v == "on");
                } else if (elements[last_idx].type == "enter") {
                    elements[last_idx].text = utf8_to_wstring(v);
                    elements[last_idx].template_text = elements[last_idx].text;
                }
            }
        }
        else if (command == "item" || command == "add_item" || command == "add-item") {
            cleanParentheses(inline_arg);
            string itm = stripQuotes(inline_arg);
            if (last_idx != -1 && elements[last_idx].type == "list") {
                elements[last_idx].list_items.push_back(utf8_to_wstring(itm));
            }
        }
        else if (command == "on_click_callback" || command == "on_click_ip" || command == "click_callback") {
            cleanParentheses(inline_arg);
            try {
                uint32_t ip = (uint32_t)stoul(stripQuotes(inline_arg));
                if (last_idx != -1) elements[last_idx].on_click_ip = ip;
            } catch(...) {}
        }
        else if (command == "on_change_callback" || command == "on_change_ip" || command == "change_callback") {
            cleanParentheses(inline_arg);
            try {
                uint32_t ip = (uint32_t)stoul(stripQuotes(inline_arg));
                if (last_idx != -1) elements[last_idx].on_change_ip = ip;
            } catch(...) {}
        }
        else if (command == "every") {
            cleanParentheses(inline_arg);
            for (char& c : inline_arg) if (c == ',') c = ' ';
            stringstream ss(inline_arg);
            int interval = 1000;
            uint32_t cb_ip = 0;
            if (ss >> interval >> cb_ip) {
                add_timer(interval, cb_ip);
            }
        }
        else if (command == "show") {
            trigger_show = true;
        }
    }

#if defined(__linux__)
    // =========================================================================
    // Linux X11 + MIT-SHM + FreeType + SSE2 Backend (!vd++!)
    // =========================================================================

    struct LnxXShmSegmentInfo {
        unsigned long shmseg;
        int           shmid;
        char*         shmaddr;
        int           readOnly;
    };

    struct LnxXImageFuncs {
        void* (*create_image)(void*, void*, unsigned int, int, int, char*, unsigned int, unsigned int, int, int);
        int   (*destroy_image)(void*);
        unsigned long (*get_pixel)(void*, int, int);
        int   (*put_pixel)(void*, int, int, unsigned long);
        void* (*sub_image)(void*, int, int, unsigned int, unsigned int);
        int   (*add_pixel)(void*, long);
    };

    struct LnxXImage {
        int width, height;
        int xoffset;
        int format;
        char* data;
        int byte_order;
        int bitmap_unit;
        int bitmap_bit_order;
        int bitmap_pad;
        int depth;
        int bytes_per_line;
        int bits_per_pixel;
        unsigned long red_mask;
        unsigned long green_mask;
        unsigned long blue_mask;
        void* obdata;
        LnxXImageFuncs f;
    };

    struct LnxXSetWindowAttributes {
        unsigned long background_pixmap;
        unsigned long background_pixel;
        unsigned long border_pixmap;
        unsigned long border_pixel;
        int bit_gravity;
        int win_gravity;
        int backing_store;
        unsigned long backing_planes;
        unsigned long backing_pixel;
        int save_under;
        long event_mask;
        long do_not_propagate_mask;
        int override_redirect;
        unsigned long colormap;
        unsigned long cursor;
    };

    struct LnxXConfigureEvent {
        int type;
        unsigned long serial;
        int send_event;
        void* display;
        unsigned long event;
        unsigned long window;
        int x, y;
        int width, height;
        int border_width;
        unsigned long above;
        int override_redirect;
    };

    struct LnxXPointerEvent {
        int type;
        unsigned long serial;
        int send_event;
        void* display;
        unsigned long window;
        unsigned long root;
        unsigned long subwindow;
        unsigned long time;
        int x, y;
        int x_root, y_root;
        unsigned int state;
        unsigned int button_or_keycode;
        int same_screen;
    };

    struct LnxXClientMessageEvent {
        int type;
        unsigned long serial;
        int send_event;
        void* display;
        unsigned long window;
        unsigned long message_type;
        int format;
        union {
            char b[20];
            short s[10];
            long l[5];
        } data;
    };

    union LnxXEvent {
        int type;
        LnxXConfigureEvent xconfigure;
        LnxXPointerEvent xbutton;
        LnxXPointerEvent xmotion;
        LnxXPointerEvent xkey;
        LnxXClientMessageEvent xclient;
        long pad[24];
    };

    // FreeType 2 minimal LP64 ABI
    struct LnxFTBitmap {
        unsigned int rows;
        unsigned int width;
        int pitch;
        unsigned char* buffer;
        unsigned short num_grays;
        unsigned char pixel_mode;
        unsigned char palette_mode;
        void* palette;
    };

    struct LnxFTGlyphSlotRec {
        void* library;
        void* face;
        void* next;
        unsigned int glyph_index;
        void* generic_data;
        void (*generic_finalizer)(void*);
        long metrics[8];
        long linearHoriAdvance;
        long linearVertAdvance;
        long advance_x;
        long advance_y;
        unsigned int format;
        LnxFTBitmap bitmap;
        int bitmap_left;
        int bitmap_top;
    };

    struct LnxFTFaceRec {
        long num_faces;
        long face_index;
        long face_flags;
        long style_flags;
        long num_glyphs;
        char* family_name;
        char* style_name;
        int num_fixed_sizes;
        void* available_sizes;
        int num_charmaps;
        void* charmaps;
        void* generic_data;
        void (*generic_finalizer)(void*);
        long bbox[4];
        unsigned short units_per_EM;
        short ascender;
        short descender;
        short height;
        short max_advance_width;
        short max_advance_height;
        short underline_position;
        short underline_thickness;
        LnxFTGlyphSlotRec* glyph;
    };

    struct LnxGlyph {
        int w = 0;
        int h = 0;
        int left = 0;
        int top = 0;
        int advance = 8;
        std::vector<uint8_t> alpha;
    };

    struct LinuxX11State {
        void* lib_x11 = nullptr;
        void* lib_xext = nullptr;
        void* lib_ft = nullptr;
        bool libs_loaded = false;
        bool ft_tried = false;

        // X11 symbols
        void* (*pXOpenDisplay)(const char*) = nullptr;
        int   (*pXCloseDisplay)(void*) = nullptr;
        int   (*pXDefaultScreen)(void*) = nullptr;
        unsigned long (*pXRootWindow)(void*, int) = nullptr;
        void* (*pXDefaultVisual)(void*, int) = nullptr;
        int   (*pXDefaultDepth)(void*, int) = nullptr;
        int   (*pXDisplayWidth)(void*, int) = nullptr;
        int   (*pXDisplayHeight)(void*, int) = nullptr;
        unsigned long (*pXCreateWindow)(void*, unsigned long, int, int, unsigned int, unsigned int, unsigned int, int, unsigned int, void*, unsigned long, LnxXSetWindowAttributes*) = nullptr;
        int   (*pXDestroyWindow)(void*, unsigned long) = nullptr;
        int   (*pXMapWindow)(void*, unsigned long) = nullptr;
        int   (*pXRaiseWindow)(void*, unsigned long) = nullptr;
        int   (*pXStoreName)(void*, unsigned long, const char*) = nullptr;
        int   (*pXChangeProperty)(void*, unsigned long, unsigned long, unsigned long, int, int, const unsigned char*, int) = nullptr;
        int   (*pXSelectInput)(void*, unsigned long, long) = nullptr;
        unsigned long (*pXInternAtom)(void*, const char*, int) = nullptr;
        int   (*pXSetWMProtocols)(void*, unsigned long, unsigned long*, int) = nullptr;
        int   (*pXSendEvent)(void*, unsigned long, int, long, LnxXEvent*) = nullptr;
        int   (*pXIconifyWindow)(void*, unsigned long, int) = nullptr;
        int   (*pXUngrabPointer)(void*, unsigned long) = nullptr;
        void* (*pXCreateGC)(void*, unsigned long, unsigned long, void*) = nullptr;
        int   (*pXFreeGC)(void*, void*) = nullptr;
        LnxXImage* (*pXCreateImage)(void*, void*, unsigned int, int, int, char*, unsigned int, unsigned int, int, int) = nullptr;
        int   (*pXPutImage)(void*, unsigned long, void*, LnxXImage*, int, int, int, int, unsigned int, unsigned int) = nullptr;
        int   (*pXPending)(void*) = nullptr;
        int   (*pXNextEvent)(void*, LnxXEvent*) = nullptr;
        int   (*pXFlush)(void*) = nullptr;
        int   (*pXSync)(void*, int) = nullptr;
        int   (*pXLookupString)(LnxXPointerEvent*, char*, int, unsigned long*, void*) = nullptr;
        unsigned long (*pXCreateFontCursor)(void*, unsigned int) = nullptr;
        int   (*pXDefineCursor)(void*, unsigned long, unsigned long) = nullptr;
        int   (*pXFreeCursor)(void*, unsigned long) = nullptr;

        // MIT-SHM symbols
        int   (*pXShmQueryExtension)(void*) = nullptr;
        LnxXImage* (*pXShmCreateImage)(void*, void*, unsigned int, int, char*, LnxXShmSegmentInfo*, unsigned int, unsigned int) = nullptr;
        int   (*pXShmAttach)(void*, LnxXShmSegmentInfo*) = nullptr;
        int   (*pXShmDetach)(void*, LnxXShmSegmentInfo*) = nullptr;
        int   (*pXShmPutImage)(void*, unsigned long, void*, LnxXImage*, int, int, int, int, unsigned int, unsigned int, int) = nullptr;

        // FreeType symbols
        int (*pFT_Init_FreeType)(void**) = nullptr;
        int (*pFT_Done_FreeType)(void*) = nullptr;
        int (*pFT_New_Face)(void*, const char*, long, LnxFTFaceRec**) = nullptr;
        int (*pFT_Done_Face)(LnxFTFaceRec*) = nullptr;
        int (*pFT_Set_Pixel_Sizes)(LnxFTFaceRec*, unsigned int, unsigned int) = nullptr;
        int (*pFT_Load_Char)(LnxFTFaceRec*, unsigned long, int) = nullptr;

        void* ft_lib = nullptr;
        LnxFTFaceRec* ft_face_reg = nullptr;
        LnxFTFaceRec* ft_face_bold = nullptr;
        std::unordered_map<uint64_t, LnxGlyph> glyph_cache;

        // Active window state
        void*         dpy = nullptr;
        int           screen = 0;
        unsigned long root = 0;
        void*         vis = nullptr;
        int           depth = 24;
        unsigned long win = 0;
        void*         gc = nullptr;
        unsigned long wm_delete = 0;
        unsigned long atom_net_wm_name = 0;
        unsigned long atom_utf8_string = 0;
        unsigned long atom_net_wm_state = 0;
        unsigned long atom_net_wm_above = 0;
        unsigned long atom_net_wm_max_v = 0;
        unsigned long atom_net_wm_max_h = 0;
        unsigned long atom_net_wm_full = 0;
        unsigned long atom_net_wm_moveresize = 0;
        unsigned long cur_arrow = 0;
        unsigned long cur_hand = 0;
        unsigned long cur_xterm = 0;
        int           cur_cursor_kind = -1;

        LnxXImage*    ximg = nullptr;
        bool          use_shm = false;
        LnxXShmSegmentInfo shm_info = {};
        uint32_t*     fb_buf = nullptr;
        int           buf_w = 0;
        int           buf_h = 0;
        int           buf_stride_px = 0;
        bool          owns_fb_buf = false;

        bool          is_open = false;
        bool          is_maximized = false;
        bool          needs_redraw = true;

        // Persistent scratch buffers (zero per-frame allocations)
        std::vector<uint32_t> blur_scratch;
        std::vector<uint32_t> cached_bg;
        uint64_t cached_bg_hash = 0;
        std::vector<float> zbuf;
    };

    static LinuxX11State g_lnx;

    static bool lnx_load_libs() {
        if (g_lnx.libs_loaded) return (g_lnx.lib_x11 != nullptr);
        g_lnx.libs_loaded = true;

        g_lnx.lib_x11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
        if (!g_lnx.lib_x11) return false;

        auto sym = [](void* lib, const char* name) -> void* { return dlsym(lib, name); };
        g_lnx.pXOpenDisplay      = reinterpret_cast<decltype(g_lnx.pXOpenDisplay)>(sym(g_lnx.lib_x11, "XOpenDisplay"));
        g_lnx.pXCloseDisplay     = reinterpret_cast<decltype(g_lnx.pXCloseDisplay)>(sym(g_lnx.lib_x11, "XCloseDisplay"));
        g_lnx.pXDefaultScreen    = reinterpret_cast<decltype(g_lnx.pXDefaultScreen)>(sym(g_lnx.lib_x11, "XDefaultScreen"));
        g_lnx.pXRootWindow       = reinterpret_cast<decltype(g_lnx.pXRootWindow)>(sym(g_lnx.lib_x11, "XRootWindow"));
        g_lnx.pXDefaultVisual    = reinterpret_cast<decltype(g_lnx.pXDefaultVisual)>(sym(g_lnx.lib_x11, "XDefaultVisual"));
        g_lnx.pXDefaultDepth     = reinterpret_cast<decltype(g_lnx.pXDefaultDepth)>(sym(g_lnx.lib_x11, "XDefaultDepth"));
        g_lnx.pXDisplayWidth     = reinterpret_cast<decltype(g_lnx.pXDisplayWidth)>(sym(g_lnx.lib_x11, "XDisplayWidth"));
        g_lnx.pXDisplayHeight    = reinterpret_cast<decltype(g_lnx.pXDisplayHeight)>(sym(g_lnx.lib_x11, "XDisplayHeight"));
        g_lnx.pXCreateWindow     = reinterpret_cast<decltype(g_lnx.pXCreateWindow)>(sym(g_lnx.lib_x11, "XCreateWindow"));
        g_lnx.pXDestroyWindow    = reinterpret_cast<decltype(g_lnx.pXDestroyWindow)>(sym(g_lnx.lib_x11, "XDestroyWindow"));
        g_lnx.pXMapWindow        = reinterpret_cast<decltype(g_lnx.pXMapWindow)>(sym(g_lnx.lib_x11, "XMapWindow"));
        g_lnx.pXRaiseWindow      = reinterpret_cast<decltype(g_lnx.pXRaiseWindow)>(sym(g_lnx.lib_x11, "XRaiseWindow"));
        g_lnx.pXStoreName        = reinterpret_cast<decltype(g_lnx.pXStoreName)>(sym(g_lnx.lib_x11, "XStoreName"));
        g_lnx.pXChangeProperty   = reinterpret_cast<decltype(g_lnx.pXChangeProperty)>(sym(g_lnx.lib_x11, "XChangeProperty"));
        g_lnx.pXSelectInput      = reinterpret_cast<decltype(g_lnx.pXSelectInput)>(sym(g_lnx.lib_x11, "XSelectInput"));
        g_lnx.pXInternAtom       = reinterpret_cast<decltype(g_lnx.pXInternAtom)>(sym(g_lnx.lib_x11, "XInternAtom"));
        g_lnx.pXSetWMProtocols   = reinterpret_cast<decltype(g_lnx.pXSetWMProtocols)>(sym(g_lnx.lib_x11, "XSetWMProtocols"));
        g_lnx.pXSendEvent        = reinterpret_cast<decltype(g_lnx.pXSendEvent)>(sym(g_lnx.lib_x11, "XSendEvent"));
        g_lnx.pXIconifyWindow    = reinterpret_cast<decltype(g_lnx.pXIconifyWindow)>(sym(g_lnx.lib_x11, "XIconifyWindow"));
        g_lnx.pXUngrabPointer    = reinterpret_cast<decltype(g_lnx.pXUngrabPointer)>(sym(g_lnx.lib_x11, "XUngrabPointer"));
        g_lnx.pXCreateGC         = reinterpret_cast<decltype(g_lnx.pXCreateGC)>(sym(g_lnx.lib_x11, "XCreateGC"));
        g_lnx.pXFreeGC           = reinterpret_cast<decltype(g_lnx.pXFreeGC)>(sym(g_lnx.lib_x11, "XFreeGC"));
        g_lnx.pXCreateImage      = reinterpret_cast<decltype(g_lnx.pXCreateImage)>(sym(g_lnx.lib_x11, "XCreateImage"));
        g_lnx.pXPutImage         = reinterpret_cast<decltype(g_lnx.pXPutImage)>(sym(g_lnx.lib_x11, "XPutImage"));
        g_lnx.pXPending          = reinterpret_cast<decltype(g_lnx.pXPending)>(sym(g_lnx.lib_x11, "XPending"));
        g_lnx.pXNextEvent        = reinterpret_cast<decltype(g_lnx.pXNextEvent)>(sym(g_lnx.lib_x11, "XNextEvent"));
        g_lnx.pXFlush            = reinterpret_cast<decltype(g_lnx.pXFlush)>(sym(g_lnx.lib_x11, "XFlush"));
        g_lnx.pXSync             = reinterpret_cast<decltype(g_lnx.pXSync)>(sym(g_lnx.lib_x11, "XSync"));
        g_lnx.pXLookupString     = reinterpret_cast<decltype(g_lnx.pXLookupString)>(sym(g_lnx.lib_x11, "XLookupString"));
        g_lnx.pXCreateFontCursor = reinterpret_cast<decltype(g_lnx.pXCreateFontCursor)>(sym(g_lnx.lib_x11, "XCreateFontCursor"));
        g_lnx.pXDefineCursor     = reinterpret_cast<decltype(g_lnx.pXDefineCursor)>(sym(g_lnx.lib_x11, "XDefineCursor"));
        g_lnx.pXFreeCursor       = reinterpret_cast<decltype(g_lnx.pXFreeCursor)>(sym(g_lnx.lib_x11, "XFreeCursor"));

        if (!g_lnx.pXOpenDisplay || !g_lnx.pXCreateWindow || !g_lnx.pXCreateImage || !g_lnx.pXPutImage) {
            dlclose(g_lnx.lib_x11);
            g_lnx.lib_x11 = nullptr;
            return false;
        }

        g_lnx.lib_xext = dlopen("libXext.so.6", RTLD_LAZY | RTLD_LOCAL);
        if (g_lnx.lib_xext) {
            g_lnx.pXShmQueryExtension = reinterpret_cast<decltype(g_lnx.pXShmQueryExtension)>(sym(g_lnx.lib_xext, "XShmQueryExtension"));
            g_lnx.pXShmCreateImage    = reinterpret_cast<decltype(g_lnx.pXShmCreateImage)>(sym(g_lnx.lib_xext, "XShmCreateImage"));
            g_lnx.pXShmAttach         = reinterpret_cast<decltype(g_lnx.pXShmAttach)>(sym(g_lnx.lib_xext, "XShmAttach"));
            g_lnx.pXShmDetach         = reinterpret_cast<decltype(g_lnx.pXShmDetach)>(sym(g_lnx.lib_xext, "XShmDetach"));
            g_lnx.pXShmPutImage       = reinterpret_cast<decltype(g_lnx.pXShmPutImage)>(sym(g_lnx.lib_xext, "XShmPutImage"));
        }
        return true;
    }

    static void lnx_init_freetype() {
        if (g_lnx.ft_tried) return;
        g_lnx.ft_tried = true;
        g_lnx.lib_ft = dlopen("libfreetype.so.6", RTLD_LAZY | RTLD_LOCAL);
        if (!g_lnx.lib_ft) return;

        auto sym = [](void* lib, const char* name) -> void* { return dlsym(lib, name); };
        g_lnx.pFT_Init_FreeType   = reinterpret_cast<decltype(g_lnx.pFT_Init_FreeType)>(sym(g_lnx.lib_ft, "FT_Init_FreeType"));
        g_lnx.pFT_Done_FreeType   = reinterpret_cast<decltype(g_lnx.pFT_Done_FreeType)>(sym(g_lnx.lib_ft, "FT_Done_FreeType"));
        g_lnx.pFT_New_Face        = reinterpret_cast<decltype(g_lnx.pFT_New_Face)>(sym(g_lnx.lib_ft, "FT_New_Face"));
        g_lnx.pFT_Done_Face       = reinterpret_cast<decltype(g_lnx.pFT_Done_Face)>(sym(g_lnx.lib_ft, "FT_Done_Face"));
        g_lnx.pFT_Set_Pixel_Sizes = reinterpret_cast<decltype(g_lnx.pFT_Set_Pixel_Sizes)>(sym(g_lnx.lib_ft, "FT_Set_Pixel_Sizes"));
        g_lnx.pFT_Load_Char       = reinterpret_cast<decltype(g_lnx.pFT_Load_Char)>(sym(g_lnx.lib_ft, "FT_Load_Char"));

        if (!g_lnx.pFT_Init_FreeType || !g_lnx.pFT_New_Face || !g_lnx.pFT_Set_Pixel_Sizes || !g_lnx.pFT_Load_Char) {
            return;
        }
        if (g_lnx.pFT_Init_FreeType(&g_lnx.ft_lib) != 0 || !g_lnx.ft_lib) {
            g_lnx.ft_lib = nullptr;
            return;
        }

        const char* reg_candidates[] = {
            "/usr/share/fonts/TTF/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/TTF/LiberationSans-Regular.ttf",
            "/usr/share/fonts/liberation/LiberationSans-Regular.ttf",
            "/usr/share/fonts/gnu-free/FreeSans.ttf",
            "/usr/share/fonts/truetype/freefont/FreeSans.ttf"
        };
        for (const char* p : reg_candidates) {
            if (access(p, R_OK) == 0 && g_lnx.pFT_New_Face(g_lnx.ft_lib, p, 0, &g_lnx.ft_face_reg) == 0) {
                break;
            }
        }
        const char* bold_candidates[] = {
            "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
            "/usr/share/fonts/noto/NotoSans-Bold.ttf",
            "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf",
            "/usr/share/fonts/TTF/LiberationSans-Bold.ttf",
            "/usr/share/fonts/liberation/LiberationSans-Bold.ttf",
            "/usr/share/fonts/gnu-free/FreeSansBold.ttf"
        };
        for (const char* p : bold_candidates) {
            if (access(p, R_OK) == 0 && g_lnx.pFT_New_Face(g_lnx.ft_lib, p, 0, &g_lnx.ft_face_bold) == 0) {
                break;
            }
        }
        if (!g_lnx.ft_face_bold) g_lnx.ft_face_bold = g_lnx.ft_face_reg;
    }

    // Embedded 8x8 fallback font (ASCII + Cyrillic) when FreeType/TTF is unavailable
    static const uint8_t kLnxFontAscii[95][8] = {
        {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},{0x18,0x18,0x18,0x18,0x18,0x00,0x18,0x00},
        {0x66,0x66,0x66,0x00,0x00,0x00,0x00,0x00},{0x66,0x66,0xFF,0x66,0xFF,0x66,0x66,0x00},
        {0x18,0x3E,0x60,0x3C,0x06,0x7C,0x18,0x00},{0x62,0x64,0x08,0x10,0x26,0x46,0x00,0x00},
        {0x38,0x44,0x38,0x54,0x48,0x44,0x3A,0x00},{0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00},
        {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00},{0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00},
        {0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00},{0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00},
        {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30},{0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00},
        {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00},{0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x00},
        {0x3C,0x66,0x6E,0x76,0x66,0x66,0x3C,0x00},{0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00},
        {0x3C,0x66,0x06,0x1C,0x30,0x60,0x7E,0x00},{0x3C,0x66,0x06,0x1C,0x06,0x66,0x3C,0x00},
        {0x0C,0x1C,0x3C,0x6C,0x7E,0x0C,0x0C,0x00},{0x7E,0x60,0x7C,0x06,0x06,0x66,0x3C,0x00},
        {0x3C,0x60,0x7C,0x66,0x66,0x66,0x3C,0x00},{0x7E,0x06,0x0C,0x18,0x30,0x30,0x30,0x00},
        {0x3C,0x66,0x66,0x3C,0x66,0x66,0x3C,0x00},{0x3C,0x66,0x66,0x3E,0x06,0x0C,0x38,0x00},
        {0x00,0x18,0x18,0x00,0x18,0x18,0x00,0x00},{0x00,0x18,0x18,0x00,0x18,0x18,0x30,0x00},
        {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00},{0x00,0x00,0x7E,0x00,0x7E,0x00,0x00,0x00},
        {0x30,0x18,0x0C,0x06,0x0C,0x18,0x30,0x00},{0x3C,0x66,0x0C,0x18,0x18,0x00,0x18,0x00},
        {0x3C,0x66,0x6E,0x6A,0x6E,0x60,0x3C,0x00},{0x18,0x3C,0x66,0x66,0x7E,0x66,0x66,0x00},
        {0x7C,0x66,0x66,0x7C,0x66,0x66,0x7C,0x00},{0x3C,0x66,0x60,0x60,0x60,0x66,0x3C,0x00},
        {0x78,0x6C,0x66,0x66,0x66,0x6C,0x78,0x00},{0x7E,0x60,0x60,0x78,0x60,0x60,0x7E,0x00},
        {0x7E,0x60,0x60,0x78,0x60,0x60,0x60,0x00},{0x3C,0x66,0x60,0x6E,0x66,0x66,0x3E,0x00},
        {0x66,0x66,0x66,0x7E,0x66,0x66,0x66,0x00},{0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00},
        {0x1E,0x0C,0x0C,0x0C,0x6C,0x6C,0x38,0x00},{0x66,0x6C,0x78,0x70,0x78,0x6C,0x66,0x00},
        {0x60,0x60,0x60,0x60,0x60,0x60,0x7E,0x00},{0xC6,0xEE,0xFE,0xD6,0xC6,0xC6,0xC6,0x00},
        {0x66,0x76,0x7E,0x7E,0x6E,0x66,0x66,0x00},{0x3C,0x66,0x66,0x66,0x66,0x66,0x3C,0x00},
        {0x7C,0x66,0x66,0x7C,0x60,0x60,0x60,0x00},{0x3C,0x66,0x66,0x66,0x6A,0x6C,0x36,0x00},
        {0x7C,0x66,0x66,0x7C,0x6C,0x66,0x66,0x00},{0x3C,0x66,0x60,0x3C,0x06,0x66,0x3C,0x00},
        {0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0x00},{0x66,0x66,0x66,0x66,0x66,0x66,0x3C,0x00},
        {0x66,0x66,0x66,0x66,0x66,0x3C,0x18,0x00},{0xC6,0xC6,0xC6,0xD6,0xFE,0xEE,0xC6,0x00},
        {0x66,0x66,0x3C,0x18,0x3C,0x66,0x66,0x00},{0x66,0x66,0x66,0x3C,0x18,0x18,0x18,0x00},
        {0x7E,0x06,0x0C,0x18,0x30,0x60,0x7E,0x00},{0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0x00},
        {0x80,0x40,0x20,0x10,0x08,0x04,0x02,0x00},{0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00},
        {0x18,0x3C,0x66,0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x00,0x00,0x00,0x00,0xFF,0x00},
        {0x30,0x18,0x0C,0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x3C,0x06,0x3E,0x66,0x3E,0x00},
        {0x60,0x60,0x7C,0x66,0x66,0x66,0x7C,0x00},{0x00,0x00,0x3C,0x66,0x60,0x66,0x3C,0x00},
        {0x06,0x06,0x3E,0x66,0x66,0x66,0x3E,0x00},{0x00,0x00,0x3C,0x66,0x7E,0x60,0x3C,0x00},
        {0x1C,0x30,0x7C,0x30,0x30,0x30,0x30,0x00},{0x00,0x00,0x3E,0x66,0x66,0x3E,0x06,0x7C},
        {0x60,0x60,0x7C,0x66,0x66,0x66,0x66,0x00},{0x18,0x00,0x38,0x18,0x18,0x18,0x3C,0x00},
        {0x0C,0x00,0x1C,0x0C,0x0C,0x6C,0x6C,0x38},{0x60,0x60,0x66,0x6C,0x78,0x6C,0x66,0x00},
        {0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0x00},{0x00,0x00,0xEC,0xFE,0xD6,0xC6,0xC6,0x00},
        {0x00,0x00,0x7C,0x66,0x66,0x66,0x66,0x00},{0x00,0x00,0x3C,0x66,0x66,0x66,0x3C,0x00},
        {0x00,0x00,0x7C,0x66,0x66,0x7C,0x60,0x60},{0x00,0x00,0x3E,0x66,0x66,0x3E,0x06,0x06},
        {0x00,0x00,0x7C,0x66,0x60,0x60,0x60,0x00},{0x00,0x00,0x3E,0x60,0x3C,0x06,0x7C,0x00},
        {0x30,0x30,0x7C,0x30,0x30,0x34,0x18,0x00},{0x00,0x00,0x66,0x66,0x66,0x66,0x3E,0x00},
        {0x00,0x00,0x66,0x66,0x66,0x3C,0x18,0x00},{0x00,0x00,0xC6,0xC6,0xD6,0xFE,0x6C,0x00},
        {0x00,0x00,0x66,0x3C,0x18,0x3C,0x66,0x00},{0x00,0x00,0x66,0x66,0x66,0x3E,0x06,0x7C},
        {0x00,0x00,0x7E,0x0C,0x18,0x30,0x7E,0x00},{0x0E,0x18,0x18,0x70,0x18,0x18,0x0E,0x00},
        {0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x00},{0x70,0x18,0x18,0x0E,0x18,0x18,0x70,0x00},
        {0x72,0x9C,0x00,0x00,0x00,0x00,0x00,0x00}
    };
    static const uint8_t kLnxFontCyr[64][8] = {
        {0x18,0x3C,0x66,0x66,0x7E,0x66,0x66,0x00},{0x7E,0x60,0x60,0x7C,0x66,0x66,0x7C,0x00},
        {0x7C,0x66,0x66,0x7C,0x66,0x66,0x7C,0x00},{0x7E,0x62,0x60,0x60,0x60,0x60,0x60,0x00},
        {0x1E,0x36,0x36,0x66,0x66,0xFF,0xC3,0x00},{0x7E,0x60,0x60,0x78,0x60,0x60,0x7E,0x00},
        {0xDB,0xDB,0x7E,0x3C,0x7E,0xDB,0xDB,0x00},{0x3C,0x66,0x06,0x1C,0x06,0x66,0x3C,0x00},
        {0x66,0x66,0x6E,0x7E,0x76,0x66,0x66,0x00},{0x3C,0x00,0x66,0x6E,0x7E,0x76,0x66,0x00},
        {0x66,0x6C,0x78,0x70,0x78,0x6C,0x66,0x00},{0x1E,0x36,0x66,0x66,0x66,0x66,0xC6,0x00},
        {0xC6,0xEE,0xFE,0xD6,0xC6,0xC6,0xC6,0x00},{0x66,0x66,0x66,0x7E,0x66,0x66,0x66,0x00},
        {0x3C,0x66,0x66,0x66,0x66,0x66,0x3C,0x00},{0x7E,0x66,0x66,0x66,0x66,0x66,0x66,0x00},
        {0x7C,0x66,0x66,0x7C,0x60,0x60,0x60,0x00},{0x3C,0x66,0x60,0x60,0x60,0x66,0x3C,0x00},
        {0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0x00},{0x66,0x66,0x66,0x3E,0x06,0x66,0x3C,0x00},
        {0x18,0x7E,0xDB,0xDB,0xDB,0x7E,0x18,0x00},{0x66,0x66,0x3C,0x18,0x3C,0x66,0x66,0x00},
        {0x66,0x66,0x66,0x66,0x66,0xFF,0x03,0x00},{0x66,0x66,0x66,0x3E,0x06,0x06,0x06,0x00},
        {0xDB,0xDB,0xDB,0xDB,0xDB,0xDB,0xFF,0x00},{0xDB,0xDB,0xDB,0xDB,0xDB,0xFF,0x03,0x00},
        {0xE0,0x60,0x60,0x7C,0x66,0x66,0x7C,0x00},{0xC6,0xC6,0xC6,0xF6,0xDE,0xDE,0xF6,0x00},
        {0x60,0x60,0x60,0x7C,0x66,0x66,0x7C,0x00},{0x3C,0x66,0x06,0x3E,0x06,0x66,0x3C,0x00},
        {0xCC,0xDE,0xD6,0xF6,0xD6,0xDE,0xCC,0x00},{0x3E,0x66,0x66,0x3E,0x36,0x66,0x66,0x00},
        {0x00,0x00,0x3C,0x06,0x3E,0x66,0x3E,0x00},{0x0E,0x30,0x60,0x7C,0x66,0x66,0x3C,0x00},
        {0x00,0x00,0x7C,0x66,0x7C,0x66,0x7C,0x00},{0x00,0x00,0x7E,0x62,0x60,0x60,0x60,0x00},
        {0x00,0x00,0x3E,0x36,0x66,0xFF,0xC3,0x00},{0x00,0x00,0x3C,0x66,0x7E,0x60,0x3C,0x00},
        {0x00,0x00,0xDB,0x7E,0x3C,0x7E,0xDB,0x00},{0x00,0x00,0x3C,0x66,0x1C,0x66,0x3C,0x00},
        {0x00,0x00,0x66,0x6E,0x7E,0x76,0x66,0x00},{0x18,0x00,0x66,0x6E,0x7E,0x76,0x66,0x00},
        {0x00,0x00,0x66,0x6C,0x78,0x6C,0x66,0x00},{0x00,0x00,0x3E,0x66,0x66,0x66,0xC6,0x00},
        {0x00,0x00,0xC6,0xEE,0xFE,0xD6,0xC6,0x00},{0x00,0x00,0x66,0x66,0x7E,0x66,0x66,0x00},
        {0x00,0x00,0x3C,0x66,0x66,0x66,0x3C,0x00},{0x00,0x00,0x7E,0x66,0x66,0x66,0x66,0x00},
        {0x00,0x00,0x7C,0x66,0x66,0x7C,0x60,0x60},{0x00,0x00,0x3C,0x66,0x60,0x66,0x3C,0x00},
        {0x00,0x00,0x7E,0x18,0x18,0x18,0x18,0x00},{0x00,0x00,0x66,0x66,0x66,0x3E,0x06,0x7C},
        {0x00,0x18,0x7E,0xDB,0xDB,0x7E,0x18,0x18},{0x00,0x00,0x66,0x3C,0x18,0x3C,0x66,0x00},
        {0x00,0x00,0x66,0x66,0x66,0xFF,0x03,0x00},{0x00,0x00,0x66,0x66,0x3E,0x06,0x06,0x00},
        {0x00,0x00,0xDB,0xDB,0xDB,0xDB,0xFF,0x00},{0x00,0x00,0xDB,0xDB,0xDB,0xFF,0x03,0x00},
        {0x00,0x00,0xE0,0x60,0x7C,0x66,0x7C,0x00},{0x00,0x00,0xC6,0xC6,0xF6,0xDE,0xF6,0x00},
        {0x00,0x00,0x60,0x60,0x7C,0x66,0x7C,0x00},{0x00,0x00,0x3C,0x66,0x3E,0x66,0x3C,0x00},
        {0x00,0x00,0xCC,0xDE,0xF6,0xDE,0xCC,0x00},{0x00,0x00,0x3E,0x66,0x3E,0x36,0x66,0x00}
    };

    static const LnxGlyph& lnx_get_glyph(uint32_t cp, int px_size, bool bold) {
        lnx_init_freetype();
        int sz = max(8, min(96, px_size));
        uint64_t key = ((uint64_t)cp << 16) | ((uint64_t)(sz & 0x7FFF) << 1) | (bold ? 1ULL : 0ULL);
        auto it = g_lnx.glyph_cache.find(key);
        if (it != g_lnx.glyph_cache.end()) return it->second;

        LnxGlyph g;
        LnxFTFaceRec* face = bold ? g_lnx.ft_face_bold : g_lnx.ft_face_reg;
        if (face && g_lnx.pFT_Set_Pixel_Sizes && g_lnx.pFT_Load_Char) {
            g_lnx.pFT_Set_Pixel_Sizes(face, 0, (unsigned int)sz);
            if (g_lnx.pFT_Load_Char(face, (unsigned long)cp, 4 /* FT_LOAD_RENDER */) == 0 && face->glyph) {
                const LnxFTBitmap& bm = face->glyph->bitmap;
                g.w = (int)bm.width;
                g.h = (int)bm.rows;
                g.left = face->glyph->bitmap_left;
                g.top = face->glyph->bitmap_top;
                g.advance = max(1, (int)(face->glyph->advance_x >> 6));
                if (g.w > 0 && g.h > 0 && bm.buffer) {
                    g.alpha.resize((size_t)g.w * (size_t)g.h);
                    int p = bm.pitch;
                    for (int y = 0; y < g.h; ++y) {
                        const uint8_t* src = (p >= 0) ? (bm.buffer + (size_t)y * (size_t)p)
                                                      : (bm.buffer + (size_t)(g.h - 1 - y) * (size_t)(-p));
                        std::memcpy(&g.alpha[(size_t)y * (size_t)g.w], src, (size_t)g.w);
                    }
                }
                return g_lnx.glyph_cache.emplace(key, std::move(g)).first->second;
            }
        }

        // Bilinear 8x8 fallback
        const uint8_t* rows = nullptr;
        static const uint8_t kYoU[8] = {0x66,0x00,0x7E,0x60,0x78,0x60,0x7E,0x00};
        static const uint8_t kYoL[8] = {0x66,0x00,0x3C,0x66,0x7E,0x60,0x3C,0x00};
        static const uint8_t kQ[8]   = {0x3C,0x66,0x0C,0x18,0x18,0x00,0x18,0x00};
        if (cp >= 0x20u && cp <= 0x7Eu) rows = kLnxFontAscii[cp - 0x20u];
        else if (cp >= 0x0410u && cp <= 0x044Fu) rows = kLnxFontCyr[cp - 0x0410u];
        else if (cp == 0x0401u) rows = kYoU;
        else if (cp == 0x0451u) rows = kYoL;
        else rows = kQ;

        g.w = sz;
        g.h = sz;
        g.left = 0;
        g.top = (int)(sz * 0.82f);
        g.advance = max(5, (int)(sz * 0.62f));
        g.alpha.resize((size_t)g.w * (size_t)g.h);
        auto sample8 = [&](float u, float v) -> float {
            float fx = u * 7.0f;
            float fy = v * 7.0f;
            int x0 = max(0, min(7, (int)fx));
            int y0 = max(0, min(7, (int)fy));
            int x1 = min(7, x0 + 1);
            int y1 = min(7, y0 + 1);
            float tx = fx - x0, ty = fy - y0;
            float s00 = ((rows[y0] >> (7 - x0)) & 1) ? 1.0f : 0.0f;
            float s10 = ((rows[y0] >> (7 - x1)) & 1) ? 1.0f : 0.0f;
            float s01 = ((rows[y1] >> (7 - x0)) & 1) ? 1.0f : 0.0f;
            float s11 = ((rows[y1] >> (7 - x1)) & 1) ? 1.0f : 0.0f;
            return (s00 * (1.0f - tx) + s10 * tx) * (1.0f - ty) + (s01 * (1.0f - tx) + s11 * tx) * ty;
        };
        for (int y = 0; y < g.h; ++y) {
            for (int x = 0; x < g.w; ++x) {
                float cov = sample8((float)x / max(1, g.w - 1), (float)y / max(1, g.h - 1));
                if (bold) cov = min(1.0f, cov * 1.25f);
                g.alpha[(size_t)y * (size_t)g.w + (size_t)x] = (uint8_t)max(0, min(255, (int)(cov * 255.0f)));
            }
        }
        return g_lnx.glyph_cache.emplace(key, std::move(g)).first->second;
    }

    static int lnx_measure_text_w(const wstring& text, int px_size, bool bold) {
        int w = 0, max_w = 0;
        for (wchar_t ch : text) {
            if (ch == L'\n') {
                max_w = max(max_w, w);
                w = 0;
                continue;
            }
            if (ch == L'\r') continue;
            w += lnx_get_glyph((uint32_t)ch, px_size, bold).advance;
        }
        return max(max_w, w);
    }

    static inline void lnx_blend_px_alpha(uint32_t& dst, uint8_t sr, uint8_t sg, uint8_t sb, uint8_t a) {
        if (a == 0) return;
        if (a == 255) {
            dst = 0xFF000000u | ((uint32_t)sr << 16) | ((uint32_t)sg << 8) | (uint32_t)sb;
            return;
        }
        uint32_t d = dst;
        uint32_t dr = (d >> 16) & 0xFFu;
        uint32_t dg = (d >> 8) & 0xFFu;
        uint32_t db = d & 0xFFu;
        uint32_t inv = 255u - (uint32_t)a;
        uint32_t rr = (sr * (uint32_t)a + dr * inv + 127u) / 255u;
        uint32_t gg = (sg * (uint32_t)a + dg * inv + 127u) / 255u;
        uint32_t bb = (sb * (uint32_t)a + db * inv + 127u) / 255u;
        dst = 0xFF000000u | (rr << 16) | (gg << 8) | bb;
    }

    static void lnx_draw_text(uint32_t* fb, int bw, int bh, const wstring& text,
                              int rx, int ry, int rw, int rh,
                              int px_size, bool bold, uint8_t r, uint8_t g_c, uint8_t b, uint8_t alpha,
                              int h_align, int v_align) {
        if (!fb || text.empty() || rw <= 0 || rh <= 0 || alpha == 0) return;
        int clip_x0 = max(0, rx), clip_y0 = max(0, ry);
        int clip_x1 = min(bw, rx + rw), clip_y1 = min(bh, ry + rh);
        if (clip_x0 >= clip_x1 || clip_y0 >= clip_y1) return;

        std::vector<wstring> lines;
        size_t start = 0;
        for (size_t i = 0; i <= text.size(); ++i) {
            if (i == text.size() || text[i] == L'\n') {
                wstring ln = text.substr(start, i - start);
                if (!ln.empty() && ln.back() == L'\r') ln.pop_back();
                lines.push_back(std::move(ln));
                start = i + 1;
            }
        }
        int line_h = max(px_size + 4, (int)(px_size * 1.25f));
        int total_h = (int)lines.size() * line_h;
        int base_y = (v_align == 1) ? (ry + (rh - total_h) / 2 + px_size) : (ry + px_size);

        for (size_t li = 0; li < lines.size(); ++li) {
            const wstring& ln = lines[li];
            int lw = lnx_measure_text_w(ln, px_size, bold);
            int pen_x = rx;
            if (h_align == 1) pen_x = rx + (rw - lw) / 2;
            else if (h_align == 2) pen_x = rx + rw - lw;
            int baseline_y = base_y + (int)li * line_h;

            for (wchar_t ch : ln) {
                const LnxGlyph& gl = lnx_get_glyph((uint32_t)ch, px_size, bold);
                int gx = pen_x + gl.left;
                int gy = baseline_y - gl.top;
                if (gl.w > 0 && gl.h > 0 && !gl.alpha.empty()) {
                    int y0 = max(clip_y0, gy), y1 = min(clip_y1, gy + gl.h);
                    int x0 = max(clip_x0, gx), x1 = min(clip_x1, gx + gl.w);
                    for (int py = y0; py < y1; ++py) {
                        uint32_t* dst_row = fb + (size_t)py * (size_t)bw;
                        const uint8_t* g_row = &gl.alpha[(size_t)(py - gy) * (size_t)gl.w];
                        for (int px = x0; px < x1; ++px) {
                            uint8_t ga = g_row[px - gx];
                            if (ga > 0) {
                                uint8_t final_a = (alpha == 255) ? ga : (uint8_t)(((uint32_t)ga * (uint32_t)alpha) / 255u);
                                lnx_blend_px_alpha(dst_row[px], r, g_c, b, final_a);
                            }
                        }
                    }
                }
                pen_x += gl.advance;
            }
        }
    }

    // SSE2-accelerated pixel primitives
    static inline void lnx_sse2_fill_u32(uint32_t* dst, size_t count, uint32_t color) {
        if (!dst || count == 0) return;
#if GRASS_GUI_HAS_SSE2
        while (count > 0 && (reinterpret_cast<uintptr_t>(dst) & 15u) != 0) {
            *dst++ = color; --count;
        }
        if (count >= 4) {
            const __m128i v = _mm_set1_epi32((int)color);
            while (count >= 16) {
                _mm_store_si128(reinterpret_cast<__m128i*>(dst + 0), v);
                _mm_store_si128(reinterpret_cast<__m128i*>(dst + 4), v);
                _mm_store_si128(reinterpret_cast<__m128i*>(dst + 8), v);
                _mm_store_si128(reinterpret_cast<__m128i*>(dst + 12), v);
                dst += 16; count -= 16;
            }
            while (count >= 4) {
                _mm_store_si128(reinterpret_cast<__m128i*>(dst), v);
                dst += 4; count -= 4;
            }
        }
#endif
        while (count > 0) { *dst++ = color; --count; }
    }

    static inline void lnx_sse2_copy_u32(uint32_t* dst, const uint32_t* src, size_t count) {
        if (!dst || !src || count == 0 || dst == src) return;
#if GRASS_GUI_HAS_SSE2
        while (count > 0 && (reinterpret_cast<uintptr_t>(dst) & 15u) != 0) {
            *dst++ = *src++; --count;
        }
        if ((reinterpret_cast<uintptr_t>(src) & 15u) == 0) {
            while (count >= 16) {
                _mm_store_si128(reinterpret_cast<__m128i*>(dst + 0), _mm_load_si128(reinterpret_cast<const __m128i*>(src + 0)));
                _mm_store_si128(reinterpret_cast<__m128i*>(dst + 4), _mm_load_si128(reinterpret_cast<const __m128i*>(src + 4)));
                _mm_store_si128(reinterpret_cast<__m128i*>(dst + 8), _mm_load_si128(reinterpret_cast<const __m128i*>(src + 8)));
                _mm_store_si128(reinterpret_cast<__m128i*>(dst + 12), _mm_load_si128(reinterpret_cast<const __m128i*>(src + 12)));
                src += 16; dst += 16; count -= 16;
            }
            while (count >= 4) {
                _mm_store_si128(reinterpret_cast<__m128i*>(dst), _mm_load_si128(reinterpret_cast<const __m128i*>(src)));
                src += 4; dst += 4; count -= 4;
            }
        } else {
            while (count >= 4) {
                _mm_store_si128(reinterpret_cast<__m128i*>(dst), _mm_loadu_si128(reinterpret_cast<const __m128i*>(src)));
                src += 4; dst += 4; count -= 4;
            }
        }
#endif
        while (count > 0) { *dst++ = *src++; --count; }
    }

    static inline void lnx_sse2_blend_span(uint32_t* dst, size_t count, uint8_t sr, uint8_t sg, uint8_t sb, uint8_t a) {
        if (!dst || count == 0 || a == 0) return;
        if (a == 255) {
            lnx_sse2_fill_u32(dst, count, 0xFF000000u | ((uint32_t)sr << 16) | ((uint32_t)sg << 8) | (uint32_t)sb);
            return;
        }
#if GRASS_GUI_HAS_SSE2
        while (count > 0 && (reinterpret_cast<uintptr_t>(dst) & 15u) != 0) {
            lnx_blend_px_alpha(*dst++, sr, sg, sb, a);
            --count;
        }
        if (count >= 4) {
            const uint16_t a16 = (uint16_t)a;
            const uint16_t inv16 = (uint16_t)(255u - a16);
            const __m128i zero = _mm_setzero_si128();
            const __m128i v_inv = _mm_set1_epi16((short)inv16);
            const __m128i v_src = _mm_set_epi16(
                (short)(255u * 255u), (short)(sr * a16), (short)(sg * a16), (short)(sb * a16),
                (short)(255u * 255u), (short)(sr * a16), (short)(sg * a16), (short)(sb * a16));
            const __m128i v_alpha_mask = _mm_set1_epi32((int)0xFF000000u);
            while (count >= 4) {
                __m128i d = _mm_load_si128(reinterpret_cast<const __m128i*>(dst));
                __m128i lo = _mm_unpacklo_epi8(d, zero);
                __m128i hi = _mm_unpackhi_epi8(d, zero);
                lo = _mm_add_epi16(_mm_mullo_epi16(lo, v_inv), v_src);
                hi = _mm_add_epi16(_mm_mullo_epi16(hi, v_inv), v_src);
                lo = _mm_srli_epi16(lo, 8);
                hi = _mm_srli_epi16(hi, 8);
                __m128i res = _mm_or_si128(_mm_packus_epi16(lo, hi), v_alpha_mask);
                _mm_store_si128(reinterpret_cast<__m128i*>(dst), res);
                dst += 4;
                count -= 4;
            }
        }
#endif
        while (count > 0) {
            lnx_blend_px_alpha(*dst++, sr, sg, sb, a);
            --count;
        }
    }

    static void lnx_sse2_box_blur(uint32_t* buf, int bw, int bh,
                                  int rx, int ry, int rw, int rh,
                                  int radius, int passes, std::vector<uint32_t>& scratch) {
        if (!buf || radius < 1 || rw <= 0 || rh <= 0) return;
        int x0 = max(0, rx), y0 = max(0, ry);
        int x1 = min(bw, rx + rw), y1 = min(bh, ry + rh);
        if (x0 >= x1 || y0 >= y1) return;
        int r = min(radius, 24);
        int span_w = x1 - x0;
        int span_h = y1 - y0;
        size_t need = (size_t)span_w * (size_t)span_h;
        if (scratch.size() < need) scratch.resize(need);
        uint32_t* tmp = scratch.data();
        int actual_passes = max(1, min(passes, 4));
        const uint32_t cnt = (uint32_t)(2 * r + 1);
        const uint32_t inv_cnt = (1u << 16) / cnt;

        for (int p = 0; p < actual_passes; ++p) {
            for (int y = 0; y < span_h; ++y) {
                const uint32_t* src_row = buf + (size_t)(y0 + y) * (size_t)bw;
                uint32_t* dst_row = tmp + (size_t)y * (size_t)span_w;
                uint32_t sr = 0, sg = 0, sb = 0;
                for (int kx = -r; kx <= r; ++kx) {
                    int sx = min(x1 - 1, max(x0, x0 + kx));
                    uint32_t c = src_row[sx];
                    sr += (c >> 16) & 0xFFu; sg += (c >> 8) & 0xFFu; sb += c & 0xFFu;
                }
                for (int x = 0; x < span_w; ++x) {
                    uint32_t rr = (sr * inv_cnt) >> 16;
                    uint32_t gg = (sg * inv_cnt) >> 16;
                    uint32_t bb = (sb * inv_cnt) >> 16;
                    dst_row[x] = 0xFF000000u | (rr << 16) | (gg << 8) | bb;
                    int out_x = max(x0, x0 + x - r);
                    int in_x  = min(x1 - 1, x0 + x + r + 1);
                    uint32_t co = src_row[out_x];
                    uint32_t ci = src_row[in_x];
                    sr = sr - ((co >> 16) & 0xFFu) + ((ci >> 16) & 0xFFu);
                    sg = sg - ((co >> 8) & 0xFFu) + ((ci >> 8) & 0xFFu);
                    sb = sb - (co & 0xFFu) + (ci & 0xFFu);
                }
            }
            for (int x = 0; x < span_w; ++x) {
                uint32_t sr = 0, sg = 0, sb = 0;
                for (int ky = -r; ky <= r; ++ky) {
                    int sy = min(span_h - 1, max(0, ky));
                    uint32_t c = tmp[(size_t)sy * (size_t)span_w + (size_t)x];
                    sr += (c >> 16) & 0xFFu; sg += (c >> 8) & 0xFFu; sb += c & 0xFFu;
                }
                for (int y = 0; y < span_h; ++y) {
                    uint32_t rr = (sr * inv_cnt) >> 16;
                    uint32_t gg = (sg * inv_cnt) >> 16;
                    uint32_t bb = (sb * inv_cnt) >> 16;
                    buf[(size_t)(y0 + y) * (size_t)bw + (size_t)(x0 + x)] =
                        0xFF000000u | (rr << 16) | (gg << 8) | bb;
                    int out_y = max(0, y - r);
                    int in_y  = min(span_h - 1, y + r + 1);
                    uint32_t co = tmp[(size_t)out_y * (size_t)span_w + (size_t)x];
                    uint32_t ci = tmp[(size_t)in_y * (size_t)span_w + (size_t)x];
                    sr = sr - ((co >> 16) & 0xFFu) + ((ci >> 16) & 0xFFu);
                    sg = sg - ((co >> 8) & 0xFFu) + ((ci >> 8) & 0xFFu);
                    sb = sb - (co & 0xFFu) + (ci & 0xFFu);
                }
            }
        }
    }

    static inline float lnx_sdf_round_rect(float px, float py, float rx, float ry, float rw, float rh, float rad) {
        float hw = rw * 0.5f, hh = rh * 0.5f;
        float r = min(rad, min(hw, hh));
        float cx = rx + hw, cy = ry + hh;
        float qx = fabsf(px - cx) - (hw - r);
        float qy = fabsf(py - cy) - (hh - r);
        float out_d = sqrtf(max(0.0f, qx) * max(0.0f, qx) + max(0.0f, qy) * max(0.0f, qy));
        float in_d = min(max(qx, qy), 0.0f);
        return out_d + in_d - r;
    }

    static void lnx_draw_rounded_rect_aa(uint32_t* fb, int bw, int bh,
                                         float fx, float fy, float fw, float fh, float rad,
                                         uint8_t r, uint8_t g_c, uint8_t b, uint8_t a,
                                         bool has_grad = false, uint8_t r2 = 0, uint8_t g2 = 0, uint8_t b2 = 0) {
        if (!fb || fw <= 0.5f || fh <= 0.5f || a == 0) return;
        int x0 = max(0, (int)floorf(fx)), y0 = max(0, (int)floorf(fy));
        int x1 = min(bw, (int)ceilf(fx + fw)), y1 = min(bh, (int)ceilf(fy + fh));
        if (x0 >= x1 || y0 >= y1) return;
        float eff_r = min(rad, min(fw, fh) * 0.5f);
        int ir = (int)ceilf(eff_r) + 1;

        for (int y = y0; y < y1; ++y) {
            uint32_t* row = fb + (size_t)y * (size_t)bw;
            uint8_t cr = r, cg = g_c, cb = b;
            if (has_grad) {
                float t = max(0.0f, min(1.0f, ((float)y - fy) / max(1.0f, fh)));
                cr = (uint8_t)(r + (r2 - r) * t);
                cg = (uint8_t)(g_c + (g2 - g_c) * t);
                cb = (uint8_t)(b + (b2 - b) * t);
            }
            bool in_y_mid = (y >= y0 + ir && y < y1 - ir);
            if (in_y_mid && x1 - x0 > 2 * ir) {
                for (int x = x0; x < x0 + ir; ++x) {
                    float d = lnx_sdf_round_rect((float)x + 0.5f, (float)y + 0.5f, fx, fy, fw, fh, eff_r);
                    float cov = max(0.0f, min(1.0f, 0.5f - d));
                    if (cov > 0.0f) lnx_blend_px_alpha(row[x], cr, cg, cb, (uint8_t)(cov * a));
                }
                lnx_sse2_blend_span(row + x0 + ir, (size_t)(x1 - x0 - 2 * ir), cr, cg, cb, a);
                for (int x = x1 - ir; x < x1; ++x) {
                    float d = lnx_sdf_round_rect((float)x + 0.5f, (float)y + 0.5f, fx, fy, fw, fh, eff_r);
                    float cov = max(0.0f, min(1.0f, 0.5f - d));
                    if (cov > 0.0f) lnx_blend_px_alpha(row[x], cr, cg, cb, (uint8_t)(cov * a));
                }
            } else {
                for (int x = x0; x < x1; ++x) {
                    float d = lnx_sdf_round_rect((float)x + 0.5f, (float)y + 0.5f, fx, fy, fw, fh, eff_r);
                    float cov = max(0.0f, min(1.0f, 0.5f - d));
                    if (cov > 0.0f) lnx_blend_px_alpha(row[x], cr, cg, cb, (uint8_t)(cov * a));
                }
            }
        }
    }

    static void lnx_draw_rounded_border_aa(uint32_t* fb, int bw, int bh,
                                           float fx, float fy, float fw, float fh, float rad, float stroke,
                                           uint8_t r, uint8_t g_c, uint8_t b, uint8_t a) {
        if (!fb || stroke <= 0.0f || a == 0) return;
        int x0 = max(0, (int)floorf(fx - 1.0f)), y0 = max(0, (int)floorf(fy - 1.0f));
        int x1 = min(bw, (int)ceilf(fx + fw + 1.0f)), y1 = min(bh, (int)ceilf(fy + fh + 1.0f));
        float eff_r = min(rad, min(fw, fh) * 0.5f);
        for (int y = y0; y < y1; ++y) {
            uint32_t* row = fb + (size_t)y * (size_t)bw;
            for (int x = x0; x < x1; ++x) {
                float d = lnx_sdf_round_rect((float)x + 0.5f, (float)y + 0.5f, fx, fy, fw, fh, eff_r);
                float bd = fabsf(d + stroke * 0.5f) - stroke * 0.5f;
                float cov = max(0.0f, min(1.0f, 0.5f - bd));
                if (cov > 0.0f) lnx_blend_px_alpha(row[x], r, g_c, b, (uint8_t)(cov * a));
            }
        }
    }

    static void lnx_draw_circle_aa(uint32_t* fb, int bw, int bh, float cx, float cy, float rad,
                                   uint8_t r, uint8_t g_c, uint8_t b, uint8_t a) {
        int x0 = max(0, (int)floorf(cx - rad - 1.0f)), y0 = max(0, (int)floorf(cy - rad - 1.0f));
        int x1 = min(bw, (int)ceilf(cx + rad + 1.0f)), y1 = min(bh, (int)ceilf(cy + rad + 1.0f));
        for (int y = y0; y < y1; ++y) {
            uint32_t* row = fb + (size_t)y * (size_t)bw;
            float dy = ((float)y + 0.5f) - cy;
            for (int x = x0; x < x1; ++x) {
                float dx = ((float)x + 0.5f) - cx;
                float dist = sqrtf(dx * dx + dy * dy);
                float cov = max(0.0f, min(1.0f, rad + 0.5f - dist));
                if (cov > 0.0f) lnx_blend_px_alpha(row[x], r, g_c, b, (uint8_t)(cov * a));
            }
        }
    }

    static void lnx_render_software_frame(const GuiRenderState& state, uint32_t* fb, int cw, int ch) {
        if (!fb || cw <= 0 || ch <= 0) return;
        size_t total_px = (size_t)cw * (size_t)ch;

        auto pack_rgb = [](uint8_t r, uint8_t g, uint8_t b) -> uint32_t {
            return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        };

        uint64_t bh_hash = 1469598103934665603ULL;
        auto mix_h = [&](uint64_t v) { bh_hash ^= v; bh_hash *= 1099511628211ULL; };
        mix_h((uint64_t)cw); mix_h((uint64_t)ch);
        mix_h((uint64_t)state.bg_color);
        mix_h((uint64_t)(state.window_blur.blur_radius * 10.0f));
        mix_h((uint64_t)state.window_blur.blur_passes);
        mix_h(((uint64_t)state.window_blur.tint_r << 24) | ((uint64_t)state.window_blur.tint_g << 16) |
              ((uint64_t)state.window_blur.tint_b << 8) | (uint64_t)state.window_blur.tint_a);
        mix_h((uint64_t)(state.window_blur.has_tint ? 1 : 0));

        if (bh_hash != g_lnx.cached_bg_hash || g_lnx.cached_bg.size() != total_px) {
            g_lnx.cached_bg.resize(total_px);
            uint8_t br = GetRValue(state.bg_color), bg_c = GetGValue(state.bg_color), bb = GetBValue(state.bg_color);
            for (int y = 0; y < ch; ++y) {
                uint8_t gr = (uint8_t)min(255, (int)br + (y * 12) / max(1, ch));
                uint8_t gg = (uint8_t)min(255, (int)bg_c + (y * 16) / max(1, ch));
                uint8_t gb = (uint8_t)min(255, (int)bb + (y * 24) / max(1, ch));
                lnx_sse2_fill_u32(g_lnx.cached_bg.data() + (size_t)y * (size_t)cw, (size_t)cw, pack_rgb(gr, gg, gb));
            }
            if (state.window_blur.blur_radius > 0.5f) {
                lnx_sse2_box_blur(g_lnx.cached_bg.data(), cw, ch, 0, 0, cw, ch,
                                  (int)state.window_blur.blur_radius, state.window_blur.blur_passes, g_lnx.blur_scratch);
            }
            if (state.window_blur.has_tint && state.window_blur.tint_a > 0) {
                lnx_sse2_blend_span(g_lnx.cached_bg.data(), total_px,
                                    state.window_blur.tint_r, state.window_blur.tint_g,
                                    state.window_blur.tint_b, state.window_blur.tint_a);
            }
            g_lnx.cached_bg_hash = bh_hash;
        }
        lnx_sse2_copy_u32(fb, g_lnx.cached_bg.data(), total_px);

        if (state.particles_active && state.particles) {
            uint8_t pr = GetRValue(state.particle_color);
            uint8_t pg = GetGValue(state.particle_color);
            uint8_t pb = GetBValue(state.particle_color);
            for (const auto& pt : *state.particles) {
                uint8_t pa = (uint8_t)max(10, min(220, (int)pt.alpha));
                lnx_draw_circle_aa(fb, cw, ch, pt.x, pt.y, pt.size * 1.8f, pr, pg, pb, (uint8_t)(pa / 3));
                lnx_draw_circle_aa(fb, cw, ch, pt.x, pt.y, pt.size, pr, pg, pb, pa);
            }
        }

        auto draw_scene3d_lnx = [&](const UIElement& elem, const Scene3DData& sc) {
            int x0 = max(0, elem.x), y0 = max(0, elem.y);
            int x1 = min(cw, elem.x + elem.w), y1 = min(ch, elem.y + elem.h);
            if (x0 >= x1 || y0 >= y1 || elem.w <= 0 || elem.h <= 0) return;

            if (g_lnx.zbuf.size() != total_px) g_lnx.zbuf.assign(total_px, 1e9f);
            for (int y = y0; y < y1; ++y) {
                float t = (float)(y - elem.y) / (float)max(1, elem.h);
                uint8_t sr = (uint8_t)(sc.sky_top_r * (1.0f - t) + sc.sky_bot_r * t);
                uint8_t sg = (uint8_t)(sc.sky_top_g * (1.0f - t) + sc.sky_bot_g * t);
                uint8_t sb = (uint8_t)(sc.sky_top_b * (1.0f - t) + sc.sky_bot_b * t);
                uint32_t sky_px = pack_rgb(sr, sg, sb);
                size_t row = (size_t)y * (size_t)cw;
                for (int x = x0; x < x1; ++x) {
                    g_lnx.zbuf[row + (size_t)x] = 1e9f;
                    float d = lnx_sdf_round_rect((float)x + 0.5f, (float)y + 0.5f, (float)elem.x, (float)elem.y, (float)elem.w, (float)elem.h, (float)elem.radius);
                    if (d <= 0.0f) fb[row + (size_t)x] = sky_px;
                }
            }

            Mat4f view = build_view_matrix(sc.camera.pos, sc.camera.look, { 0.0f, 1.0f, 0.0f });
            Mat4f proj = build_proj_matrix(sc.camera.fov, (float)elem.w / (float)elem.h, sc.camera.near_z, sc.camera.far_z);
            Mat4f vp = mat4_mul(proj, view);
            Vec3f sunL = v3_norm({ -sc.sun.dir.x, -sc.sun.dir.y, -sc.sun.dir.z });

            auto render_obj = [&](const Scene3DObject& obj) {
                const MeshData3D& mesh = get_or_build_mesh(obj.kind, obj.mesh_path);
                if (mesh.vertices.empty() || mesh.indices.empty()) return;
                Mat4f model = build_object_matrix(obj);
                Mat4f mvp = mat4_mul(vp, model);

                struct XVert { float sx, sy, sz; float r, g, b; bool valid; };
                std::vector<XVert> xverts(mesh.vertices.size());
                for (size_t vi = 0; vi < mesh.vertices.size(); ++vi) {
                    const auto& mv = mesh.vertices[vi];
                    float cp[4], wp[4], wn4[4];
                    transform_point4(mvp, mv.px, mv.py, mv.pz, 1.0f, cp);
                    if (cp[3] <= 0.05f) { xverts[vi].valid = false; continue; }
                    transform_point4(model, mv.px, mv.py, mv.pz, 1.0f, wp);
                    transform_point4(model, mv.nx, mv.ny, mv.nz, 0.0f, wn4);
                    Vec3f N = v3_norm({ wn4[0], wn4[1], wn4[2] });
                    Vec3f V = v3_norm({ sc.camera.pos.x - wp[0], sc.camera.pos.y - wp[1], sc.camera.pos.z - wp[2] });

                    float br = obj.r / 255.0f, bg_f = obj.g / 255.0f, bb_f = obj.b / 255.0f;
                    float lr = br * (sc.amb_r / 255.0f) * sc.amb_intensity;
                    float lg = bg_f * (sc.amb_g / 255.0f) * sc.amb_intensity;
                    float lb = bb_f * (sc.amb_b / 255.0f) * sc.amb_intensity;

                    float ndl_s = max(0.0f, v3_dot(N, sunL));
                    if (ndl_s > 0.0f) {
                        Vec3f H = v3_norm({ sunL.x + V.x, sunL.y + V.y, sunL.z + V.z });
                        float sp = powf(max(0.0f, v3_dot(N, H)), 24.0f) * (0.25f + 0.6f * obj.metal);
                        lr += (br * ndl_s + sp) * (sc.sun.r / 255.0f) * sc.sun.intensity;
                        lg += (bg_f * ndl_s + sp) * (sc.sun.g / 255.0f) * sc.sun.intensity;
                        lb += (bb_f * ndl_s + sp) * (sc.sun.b / 255.0f) * sc.sun.intensity;
                    }
                    for (size_t li = 0; li < sc.lights.size() && li < 8; ++li) {
                        const auto& l = sc.lights[li];
                        Vec3f d = { l.pos.x - wp[0], l.pos.y - wp[1], l.pos.z - wp[2] };
                        float dist = sqrtf(v3_dot(d, d));
                        if (dist < l.range) {
                            float att = 1.0f - dist / max(0.1f, l.range); att *= att;
                            Vec3f L = { d.x / max(0.001f, dist), d.y / max(0.001f, dist), d.z / max(0.001f, dist) };
                            float ndl = max(0.0f, v3_dot(N, L));
                            lr += br * ndl * (l.r / 255.0f) * l.intensity * att;
                            lg += bg_f * ndl * (l.g / 255.0f) * l.intensity * att;
                            lb += bb_f * ndl * (l.b / 255.0f) * l.intensity * att;
                        }
                    }
                    lr += (obj.emit_r / 255.0f) * obj.emit_power;
                    lg += (obj.emit_g / 255.0f) * obj.emit_power;
                    lb += (obj.emit_b / 255.0f) * obj.emit_power;

                    if (sc.has_fog) {
                        float cd = sqrtf((sc.camera.pos.x - wp[0]) * (sc.camera.pos.x - wp[0]) +
                                         (sc.camera.pos.y - wp[1]) * (sc.camera.pos.y - wp[1]) +
                                         (sc.camera.pos.z - wp[2]) * (sc.camera.pos.z - wp[2]));
                        float ft = max(0.0f, min(1.0f, (cd - sc.fog_start) / max(0.1f, sc.fog_end - sc.fog_start)));
                        lr = lr * (1.0f - ft) + (sc.fog_r / 255.0f) * ft;
                        lg = lg * (1.0f - ft) + (sc.fog_g / 255.0f) * ft;
                        lb = lb * (1.0f - ft) + (sc.fog_b / 255.0f) * ft;
                    }
                    float ndcX = cp[0] / cp[3], ndcY = cp[1] / cp[3], ndcZ = cp[2] / cp[3];
                    xverts[vi].sx = elem.x + (ndcX * 0.5f + 0.5f) * elem.w;
                    xverts[vi].sy = elem.y + (0.5f - ndcY * 0.5f) * elem.h;
                    xverts[vi].sz = ndcZ;
                    xverts[vi].r = max(0.0f, min(1.0f, lr));
                    xverts[vi].g = max(0.0f, min(1.0f, lg));
                    xverts[vi].b = max(0.0f, min(1.0f, lb));
                    xverts[vi].valid = (ndcZ >= 0.0f && ndcZ <= 1.0f);
                }

                uint8_t oa = obj.is_glass3d ? (uint8_t)max(20, min(240, (int)(obj.glass_opacity * 255.0f))) : obj.a;
                for (size_t ii = 0; ii + 2 < mesh.indices.size(); ii += 3) {
                    const XVert& v0 = xverts[mesh.indices[ii]];
                    const XVert& v1 = xverts[mesh.indices[ii + 1]];
                    const XVert& v2 = xverts[mesh.indices[ii + 2]];
                    if (!v0.valid || !v1.valid || !v2.valid) continue;
                    float area = (v1.sx - v0.sx) * (v2.sy - v0.sy) - (v1.sy - v0.sy) * (v2.sx - v0.sx);
                    if (fabsf(area) < 0.01f) continue;
                    float invA = 1.0f / area;
                    int minX = max(x0, (int)floorf(min(v0.sx, min(v1.sx, v2.sx))));
                    int maxX = min(x1 - 1, (int)ceilf(max(v0.sx, max(v1.sx, v2.sx))));
                    int minY = max(y0, (int)floorf(min(v0.sy, min(v1.sy, v2.sy))));
                    int maxY = min(y1 - 1, (int)ceilf(max(v0.sy, max(v1.sy, v2.sy))));
                    for (int py = minY; py <= maxY; ++py) {
                        for (int px = minX; px <= maxX; ++px) {
                            float fx = px + 0.5f, fy = py + 0.5f;
                            float w0 = ((v1.sx - fx) * (v2.sy - fy) - (v1.sy - fy) * (v2.sx - fx)) * invA;
                            float w1 = ((v2.sx - fx) * (v0.sy - fy) - (v2.sy - fy) * (v0.sx - fx)) * invA;
                            float w2 = 1.0f - w0 - w1;
                            if (w0 < -0.001f || w1 < -0.001f || w2 < -0.001f) continue;
                            float pz = w0 * v0.sz + w1 * v1.sz + w2 * v2.sz;
                            size_t idx = (size_t)py * (size_t)cw + (size_t)px;
                            if (pz >= g_lnx.zbuf[idx]) continue;
                            if (!obj.is_glass3d) g_lnx.zbuf[idx] = pz;
                            uint8_t cr = (uint8_t)((w0 * v0.r + w1 * v1.r + w2 * v2.r) * 255.0f);
                            uint8_t cg = (uint8_t)((w0 * v0.g + w1 * v1.g + w2 * v2.g) * 255.0f);
                            uint8_t cb_u = (uint8_t)((w0 * v0.b + w1 * v1.b + w2 * v2.b) * 255.0f);
                            if (oa < 255) lnx_blend_px_alpha(fb[idx], cr, cg, cb_u, oa);
                            else fb[idx] = pack_rgb(cr, cg, cb_u);
                        }
                    }
                }
            };
            for (const auto& obj : sc.objects) if (obj.visible && !obj.is_glass3d) render_obj(obj);
            for (const auto& obj : sc.objects) if (obj.visible && obj.is_glass3d) render_obj(obj);
            if (elem.has_border && elem.border_width > 0) {
                lnx_draw_rounded_border_aa(fb, cw, ch, (float)elem.x, (float)elem.y, (float)elem.w, (float)elem.h, (float)elem.radius,
                                           (float)elem.border_width, GetRValue(elem.border_color), GetGValue(elem.border_color), GetBValue(elem.border_color), 255);
            }
        };

        auto draw_elem_lnx = [&](const UIElement& elem) {
            if (elem.is_scene3d && state.scenes3d && elem.scene3d_index >= 0 &&
                elem.scene3d_index < (int)state.scenes3d->size()) {
                draw_scene3d_lnx(elem, (*state.scenes3d)[elem.scene3d_index]);
                return;
            }

            float ex = (float)elem.x, ey = (float)elem.y, ew = (float)elem.w, eh = (float)elem.h, er = (float)elem.radius;
            if (elem.animated && elem.anim_type == "pulse") {
                float pScale = 1.0f + 0.03f * sinf(elem.pulse_phase);
                float oldW = ew, oldH = eh;
                ew *= pScale; eh *= pScale;
                ex -= (ew - oldW) * 0.5f;
                ey -= (eh - oldH) * 0.5f;
            }

            bool use_25d = elem.has_25d_transform() || (elem.parent_idx >= 0 && elem.parent_idx < (int)state.elements->size() &&
                           (*state.elements)[elem.parent_idx].has_25d_transform());
            UI25DQuad q25{};
            int bx0 = max(0, (int)floorf(ex)), by0 = max(0, (int)floorf(ey));
            int bx1 = min(cw, (int)ceilf(ex + ew)), by1 = min(ch, (int)ceilf(ey + eh));
            if (use_25d) {
                q25 = compute_element_25d_quad(elem, state.elements);
                float mnX = min(min(q25.sx[0], q25.sx[1]), min(q25.sx[2], q25.sx[3]));
                float mxX = max(max(q25.sx[0], q25.sx[1]), max(q25.sx[2], q25.sx[3]));
                float mnY = min(min(q25.sy[0], q25.sy[1]), min(q25.sy[2], q25.sy[3]));
                float mxY = max(max(q25.sy[0], q25.sy[1]), max(q25.sy[2], q25.sy[3]));
                bx0 = max(0, (int)floorf(mnX)); by0 = max(0, (int)floorf(mnY));
                bx1 = min(cw, (int)ceilf(mxX)); by1 = min(ch, (int)ceilf(mxY));
            }

            if (elem.backdrop_blur > 0.5f && bx0 < bx1 && by0 < by1) {
                lnx_sse2_box_blur(fb, cw, ch, bx0, by0, bx1 - bx0, by1 - by0,
                                  max(1, (int)(elem.backdrop_blur * 0.5f)), max(1, min(3, elem.blur_passes)), g_lnx.blur_scratch);
            }

            if (elem.has_shadow && !use_25d) {
                lnx_draw_rounded_rect_aa(fb, cw, ch, ex - 4.0f, ey + 5.0f, ew + 8.0f, eh + 8.0f, er + 4.0f,
                                         GetRValue(elem.shadow_color), GetGValue(elem.shadow_color), GetBValue(elem.shadow_color), 65);
            }
            if (elem.has_glow && !use_25d) {
                lnx_draw_rounded_rect_aa(fb, cw, ch, ex - 3.0f, ey - 3.0f, ew + 6.0f, eh + 6.0f, er + 3.0f,
                                         GetRValue(elem.glow_color), GetGValue(elem.glow_color), GetBValue(elem.glow_color), 55);
            }

            uint8_t fill_r = elem.has_blur_tint ? elem.blur_tint_r : GetRValue(elem.btn_color);
            uint8_t fill_g = elem.has_blur_tint ? elem.blur_tint_g : GetGValue(elem.btn_color);
            uint8_t fill_b = elem.has_blur_tint ? elem.blur_tint_b : GetBValue(elem.btn_color);
            uint8_t fill_a = elem.has_blur_tint ? elem.blur_tint_a : elem.bg_alpha;

            if (elem.is_container && !elem.has_custom_btn_color && !elem.has_blur_tint) {
                fill_r = 22; fill_g = 27; fill_b = 34; fill_a = (elem.backdrop_blur > 0.5f) ? 160 : 220;
            }
            if (elem.type == "label" && !elem.has_custom_btn_color) {
                fill_a = 0;
            }
            if (elem.type == "enter" && !elem.has_custom_btn_color) {
                fill_r = 24; fill_g = 24; fill_b = 27; fill_a = 235;
            }
            if (elem.type == "button") {
                if (elem.is_pressed && elem.has_active_color) {
                    fill_r = GetRValue(elem.active_color); fill_g = GetGValue(elem.active_color); fill_b = GetBValue(elem.active_color);
                } else if (elem.is_hovered && elem.has_hover_color) {
                    fill_r = GetRValue(elem.hover_color); fill_g = GetGValue(elem.hover_color); fill_b = GetBValue(elem.hover_color);
                } else if (elem.is_hovered) {
                    fill_r = (uint8_t)min(255, (int)fill_r + 18);
                    fill_g = (uint8_t)min(255, (int)fill_g + 18);
                    fill_b = (uint8_t)min(255, (int)fill_b + 18);
                }
            }

            if (fill_a > 0) {
                if (use_25d) {
                    for (int y = by0; y < by1; ++y) {
                        uint32_t* row = fb + (size_t)y * (size_t)cw;
                        for (int x = bx0; x < bx1; ++x) {
                            if (point_in_25d_quad((float)x + 0.5f, (float)y + 0.5f, q25)) {
                                lnx_blend_px_alpha(row[x], fill_r, fill_g, fill_b, fill_a);
                            }
                        }
                    }
                } else {
                    bool grad = elem.has_gradient && !(elem.is_hovered && elem.has_hover_color) && !(elem.is_pressed && elem.has_active_color);
                    lnx_draw_rounded_rect_aa(fb, cw, ch, ex, ey, ew, eh, er,
                                             grad ? GetRValue(elem.grad_color1) : fill_r,
                                             grad ? GetGValue(elem.grad_color1) : fill_g,
                                             grad ? GetBValue(elem.grad_color1) : fill_b,
                                             fill_a, grad,
                                             GetRValue(elem.grad_color2), GetGValue(elem.grad_color2), GetBValue(elem.grad_color2));
                }
            }

            if (elem.has_border && elem.border_width > 0 && !use_25d) {
                lnx_draw_rounded_border_aa(fb, cw, ch, ex, ey, ew, eh, er, (float)elem.border_width,
                                           GetRValue(elem.border_color), GetGValue(elem.border_color), GetBValue(elem.border_color), 255);
            }

            uint8_t tr = GetRValue(elem.txt_color), tg = GetGValue(elem.txt_color), tb = GetBValue(elem.txt_color);
            uint8_t ta = (uint8_t)max(0, min(255, elem.alpha));

            if (elem.type == "button") {
                lnx_draw_text(fb, cw, ch, elem.text, (int)ex + elem.pad, (int)ey + (elem.is_pressed ? 1 : 0),
                              (int)ew - elem.pad * 2, (int)eh, elem.f_size, elem.font_bold, tr, tg, tb, ta, 1, 1);
            } else if (elem.type == "label" || elem.type == "clock") {
                int ha = (elem.align == 1) ? 1 : ((elem.align == 3) ? 2 : 0);
                lnx_draw_text(fb, cw, ch, elem.text, (int)ex + elem.pad, (int)ey,
                              (int)ew - elem.pad * 2, (int)eh, elem.f_size, elem.font_bold, tr, tg, tb, ta, ha, 1);
            } else if (elem.type == "enter") {
                int padX = max(10, elem.pad);
                if (elem.text.empty() && !elem.placeholder.empty()) {
                    lnx_draw_text(fb, cw, ch, elem.placeholder, (int)ex + padX, (int)ey, (int)ew - padX * 2, (int)eh,
                                  elem.f_size, elem.font_bold, GetRValue(elem.placeholder_color), GetGValue(elem.placeholder_color), GetBValue(elem.placeholder_color), 220, 0, 1);
                } else if (!elem.text.empty()) {
                    lnx_draw_text(fb, cw, ch, elem.text, (int)ex + padX, (int)ey, (int)ew - padX * 2, (int)eh,
                                  elem.f_size, elem.font_bold, tr, tg, tb, 255, 0, 1);
                }
                if (elem.is_focused) {
                    wstring prefix = (elem.caret_pos > 0 && !elem.text.empty()) ? elem.text.substr(0, min(elem.caret_pos, elem.text.size())) : L"";
                    int cx_off = lnx_measure_text_w(prefix, elem.f_size, elem.font_bold);
                    int caret_x = (int)ex + padX + cx_off + 2;
                    int cy0 = max(0, (int)ey + ((int)eh - elem.f_size) / 2);
                    int cy1 = min(ch, cy0 + elem.f_size + 2);
                    uint8_t ca = (uint8_t)(80 + 175 * (sinf(state.caret_pulse_phase) * 0.5f + 0.5f));
                    for (int py = cy0; py < cy1; ++py) {
                        if (caret_x >= 0 && caret_x < cw) lnx_blend_px_alpha(fb[(size_t)py * (size_t)cw + (size_t)caret_x], 34, 197, 94, ca);
                        if (caret_x + 1 >= 0 && caret_x + 1 < cw) lnx_blend_px_alpha(fb[(size_t)py * (size_t)cw + (size_t)(caret_x + 1)], 34, 197, 94, ca);
                    }
                }
            } else if (elem.type == "progress") {
                lnx_draw_rounded_rect_aa(fb, cw, ch, ex, ey, ew, eh, er, 24, 24, 27, 220);
                double pVal = max(0.0, min(100.0, elem.progress_val));
                float pw = (float)(ew * (pVal / 100.0));
                if (pw > 1.0f) lnx_draw_rounded_rect_aa(fb, cw, ch, ex, ey, pw, eh, er, 34, 197, 94, 255);
                wstring pText = elem.text.empty() ? (to_wstring((int)pVal) + L"%") : elem.text;
                lnx_draw_text(fb, cw, ch, pText, (int)ex, (int)ey, (int)ew, (int)eh, max(10, elem.f_size - 2), true, 255, 255, 255, 255, 1, 1);
            } else if (elem.type == "slider") {
                float track_y = ey + eh * 0.5f - 3.0f;
                lnx_draw_rounded_rect_aa(fb, cw, ch, ex, track_y, ew, 6.0f, 3.0f, 39, 39, 42, 230);
                double span = max(0.0001, elem.slider_max - elem.slider_min);
                double pct = max(0.0, min(1.0, (elem.slider_val - elem.slider_min) / span));
                float fw = (float)(ew * pct);
                if (fw > 1.0f) lnx_draw_rounded_rect_aa(fb, cw, ch, ex, track_y, fw, 6.0f, 3.0f, 34, 197, 94, 255);
                lnx_draw_circle_aa(fb, cw, ch, ex + fw, ey + eh * 0.5f, 8.0f, 244, 244, 245, 255);
            } else if (elem.type == "checkbox") {
                float box_sz = 18.0f, box_x = ex, box_y = ey + (eh - box_sz) * 0.5f;
                lnx_draw_rounded_rect_aa(fb, cw, ch, box_x, box_y, box_sz, box_sz, 4.0f,
                                         elem.is_checked ? 22 : 24, elem.is_checked ? 163 : 24, elem.is_checked ? 74 : 27, 255);
                lnx_draw_rounded_border_aa(fb, cw, ch, box_x, box_y, box_sz, box_sz, 4.0f, 1.5f,
                                           elem.is_checked ? 34 : 63, elem.is_checked ? 197 : 63, elem.is_checked ? 94 : 70, 255);
                lnx_draw_text(fb, cw, ch, elem.text, (int)(ex + box_sz + 8.0f), (int)ey,
                              (int)(ew - box_sz - 8.0f), (int)eh, elem.f_size, false, tr, tg, tb, 255, 0, 1);
            } else if (elem.type == "list") {
                int item_h = 24;
                for (size_t li = 0; li < elem.list_items.size(); ++li) {
                    int iy = (int)ey + 4 + (int)(li * item_h) - elem.list_scroll_y;
                    if (iy + item_h < (int)ey || iy > (int)(ey + eh)) continue;
                    bool is_sel = ((int)li == elem.list_selected_idx);
                    if (is_sel) lnx_draw_rounded_rect_aa(fb, cw, ch, ex + 4.0f, (float)iy, ew - 8.0f, (float)item_h, 6.0f, 22, 101, 52, 230);
                    lnx_draw_text(fb, cw, ch, elem.list_items[li], (int)ex + 10, iy, (int)ew - 20, item_h,
                                  elem.f_size, false, is_sel ? 255 : 212, is_sel ? 255 : 212, is_sel ? 255 : 216, 255, 0, 1);
                }
            }
        };

        if (state.elements) {
            for (const auto& elem : *state.elements) {
                if (!is_element_visible_in_state(elem, state.active_tab)) continue;
                if (elem.is_container) draw_elem_lnx(elem);
            }
            for (const auto& elem : *state.elements) {
                if (!is_element_visible_in_state(elem, state.active_tab)) continue;
                if (!elem.is_container) draw_elem_lnx(elem);
            }
        }

        if (state.is_modern_frameless && state.header_style != HeaderStyle::None) {
            int hH = state.header_bar_height;
            if (state.header_style == HeaderStyle::Emerald) {
                lnx_draw_rounded_rect_aa(fb, cw, ch, 0, 0, (float)cw, (float)hH, 0, 6, 78, 59, 255, true, 2, 44, 34);
            } else if (state.header_style == HeaderStyle::Glass) {
                lnx_draw_rounded_rect_aa(fb, cw, ch, 0, 0, (float)cw, (float)hH, 0, 30, 41, 59, 200, true, 15, 23, 42);
            } else {
                lnx_draw_rounded_rect_aa(fb, cw, ch, 0, 0, (float)cw, (float)hH, 0,
                                         GetRValue(state.header_bg_color), GetGValue(state.header_bg_color), GetBValue(state.header_bg_color), 235);
            }
            int tw = lnx_measure_text_w(state.window_title, 13, true);
            HeaderLayout hl = compute_header_layout(cw, (float)tw);
            lnx_draw_text(fb, cw, ch, state.window_title, (int)hl.title_x, 0, cw - (int)hl.title_x - 20, hH, 13, true,
                          GetRValue(state.header_txt_color), GetGValue(state.header_txt_color), GetBValue(state.header_txt_color), 255, 0, 1);

            if (state.header_style == HeaderStyle::Dots || state.header_style == HeaderStyle::Minimal) {
                float dotY = hH * 0.5f;
                lnx_draw_circle_aa(fb, cw, ch, (float)hl.dot_red_x + 6.0f, dotY, 6.0f, 239, 68, 68, 255);
                lnx_draw_circle_aa(fb, cw, ch, (float)hl.dot_yel_x + 6.0f, dotY, 6.0f, 245, 158, 11, 255);
                lnx_draw_circle_aa(fb, cw, ch, (float)hl.dot_grn_x + 6.0f, dotY, 6.0f, 34, 197, 94, 255);
            } else if (state.header_buttons_mode != "none") {
                lnx_draw_rounded_rect_aa(fb, cw, ch, (float)hl.min_btn_x, 6.0f, 32.0f, (float)hH - 12.0f, 6.0f, 51, 65, 85, 160);
                lnx_draw_text(fb, cw, ch, L"-", hl.min_btn_x, 4, 32, hH - 8, 13, true, 226, 232, 240, 255, 1, 1);
                lnx_draw_rounded_rect_aa(fb, cw, ch, (float)hl.max_btn_x, 6.0f, 32.0f, (float)hH - 12.0f, 6.0f, 51, 65, 85, 160);
                lnx_draw_text(fb, cw, ch, L"[]", hl.max_btn_x, 4, 32, hH - 8, 11, true, 226, 232, 240, 255, 1, 1);
                lnx_draw_rounded_rect_aa(fb, cw, ch, (float)hl.cls_btn_x, 6.0f, 32.0f, (float)hH - 12.0f, 6.0f, 220, 38, 38, 190);
                lnx_draw_text(fb, cw, ch, L"x", hl.cls_btn_x, 4, 32, hH - 8, 13, true, 255, 255, 255, 255, 1, 1);
            }
        }

        if (state.win_border_width > 0) {
            lnx_draw_rounded_border_aa(fb, cw, ch, 0.0f, 0.0f, (float)cw, (float)ch, (float)state.app_border_radius,
                                       (float)state.win_border_width, GetRValue(state.win_border_color), GetGValue(state.win_border_color), GetBValue(state.win_border_color), 255);
        }

        if (!state.hovered_tooltip.empty()) {
            int ttw = lnx_measure_text_w(state.hovered_tooltip, 12, false) + 16;
            int tth = 24;
            int ttx = min(cw - ttw - 4, max(4, state.tooltip_x + 12));
            int tty = min(ch - tth - 4, max(4, state.tooltip_y + 18));
            lnx_draw_rounded_rect_aa(fb, cw, ch, (float)ttx, (float)tty, (float)ttw, (float)tth, 6.0f, 24, 24, 27, 240);
            lnx_draw_rounded_border_aa(fb, cw, ch, (float)ttx, (float)tty, (float)ttw, (float)tth, 6.0f, 1.0f, 63, 63, 70, 255);
            lnx_draw_text(fb, cw, ch, state.hovered_tooltip, ttx + 8, tty, ttw - 16, tth, 12, false, 244, 244, 245, 255, 0, 1);
        }
    }

    static void lnx_release_buffers() {
        if (g_lnx.dpy && g_lnx.use_shm && g_lnx.pXShmDetach) {
            g_lnx.pXShmDetach(g_lnx.dpy, &g_lnx.shm_info);
            if (g_lnx.pXSync) g_lnx.pXSync(g_lnx.dpy, 0);
        }
        if (g_lnx.ximg) {
            if (!g_lnx.use_shm) g_lnx.ximg->data = nullptr;
            if (g_lnx.ximg->f.destroy_image) g_lnx.ximg->f.destroy_image(g_lnx.ximg);
            g_lnx.ximg = nullptr;
        }
        if (g_lnx.use_shm && g_lnx.shm_info.shmaddr && g_lnx.shm_info.shmaddr != reinterpret_cast<char*>(-1)) {
            shmdt(g_lnx.shm_info.shmaddr);
            g_lnx.shm_info.shmaddr = nullptr;
        }
        if (g_lnx.owns_fb_buf && g_lnx.fb_buf) {
            free(g_lnx.fb_buf);
        }
        g_lnx.fb_buf = nullptr;
        g_lnx.owns_fb_buf = false;
        g_lnx.use_shm = false;
        g_lnx.buf_w = 0;
        g_lnx.buf_h = 0;
    }

    static bool lnx_ensure_buffers(int w, int h) {
        w = max(1, w);
        h = max(1, h);
        if (g_lnx.ximg && g_lnx.fb_buf && g_lnx.buf_w == w && g_lnx.buf_h == h) return true;
        lnx_release_buffers();

        if (g_lnx.pXShmQueryExtension && g_lnx.pXShmCreateImage &&
            g_lnx.pXShmAttach && g_lnx.pXShmPutImage &&
            g_lnx.pXShmQueryExtension(g_lnx.dpy)) {
            LnxXImage* ximg = g_lnx.pXShmCreateImage(
                g_lnx.dpy, g_lnx.vis, (unsigned int)g_lnx.depth, 2 /* ZPixmap */,
                nullptr, &g_lnx.shm_info, (unsigned int)w, (unsigned int)h);
            if (ximg) {
                size_t shm_bytes = (size_t)ximg->bytes_per_line * (size_t)h;
                int shmid = shmget(IPC_PRIVATE, shm_bytes, IPC_CREAT | 0600);
                if (shmid >= 0) {
                    char* addr = static_cast<char*>(shmat(shmid, nullptr, 0));
                    shmctl(shmid, IPC_RMID, nullptr);
                    if (addr && addr != reinterpret_cast<char*>(-1)) {
                        g_lnx.shm_info.shmid = shmid;
                        g_lnx.shm_info.shmaddr = addr;
                        g_lnx.shm_info.readOnly = 0;
                        ximg->data = addr;
                        if (g_lnx.pXShmAttach(g_lnx.dpy, &g_lnx.shm_info)) {
                            if (g_lnx.pXSync) g_lnx.pXSync(g_lnx.dpy, 0);
                            g_lnx.ximg = ximg;
                            g_lnx.use_shm = true;
                            g_lnx.fb_buf = reinterpret_cast<uint32_t*>(addr);
                            g_lnx.buf_w = w;
                            g_lnx.buf_h = h;
                            g_lnx.buf_stride_px = ximg->bytes_per_line / 4;
                            g_lnx.owns_fb_buf = false;
                            return true;
                        }
                        shmdt(addr);
                    }
                }
                if (ximg->f.destroy_image) ximg->f.destroy_image(ximg);
            }
        }

        void* ram_buf = nullptr;
        int pitch = w * 4;
        if (posix_memalign(&ram_buf, 16, (size_t)pitch * (size_t)h) == 0 && ram_buf) {
            LnxXImage* ximg = g_lnx.pXCreateImage(
                g_lnx.dpy, g_lnx.vis, (unsigned int)g_lnx.depth, 2 /* ZPixmap */, 0,
                static_cast<char*>(ram_buf), (unsigned int)w, (unsigned int)h, 32, pitch);
            if (ximg) {
                g_lnx.ximg = ximg;
                g_lnx.use_shm = false;
                g_lnx.fb_buf = static_cast<uint32_t*>(ram_buf);
                g_lnx.buf_w = w;
                g_lnx.buf_h = h;
                g_lnx.buf_stride_px = ximg->bytes_per_line / 4;
                g_lnx.owns_fb_buf = true;
                return true;
            }
            free(ram_buf);
        }
        return false;
    }

    static void lnx_send_wm_state(unsigned long action, unsigned long atom1, unsigned long atom2 = 0) {
        if (!g_lnx.dpy || !g_lnx.win || !g_lnx.pXSendEvent || !g_lnx.atom_net_wm_state) return;
        LnxXEvent ev = {};
        ev.xclient.type = 33;
        ev.xclient.window = g_lnx.win;
        ev.xclient.message_type = g_lnx.atom_net_wm_state;
        ev.xclient.format = 32;
        ev.xclient.data.l[0] = (long)action;
        ev.xclient.data.l[1] = (long)atom1;
        ev.xclient.data.l[2] = (long)atom2;
        ev.xclient.data.l[3] = 1;
        g_lnx.pXSendEvent(g_lnx.dpy, g_lnx.root, 0, (1L << 20) | (1L << 19), &ev);
        if (g_lnx.pXFlush) g_lnx.pXFlush(g_lnx.dpy);
    }

    static void lnx_start_wm_drag(int root_x, int root_y) {
        if (!g_lnx.dpy || !g_lnx.win || !g_lnx.pXSendEvent || !g_lnx.atom_net_wm_moveresize) return;
        if (g_lnx.pXUngrabPointer) g_lnx.pXUngrabPointer(g_lnx.dpy, 0UL);
        LnxXEvent ev = {};
        ev.xclient.type = 33;
        ev.xclient.window = g_lnx.win;
        ev.xclient.message_type = g_lnx.atom_net_wm_moveresize;
        ev.xclient.format = 32;
        ev.xclient.data.l[0] = root_x;
        ev.xclient.data.l[1] = root_y;
        ev.xclient.data.l[2] = 8;
        ev.xclient.data.l[3] = 1;
        ev.xclient.data.l[4] = 1;
        g_lnx.pXSendEvent(g_lnx.dpy, g_lnx.root, 0, (1L << 20) | (1L << 19), &ev);
        if (g_lnx.pXFlush) g_lnx.pXFlush(g_lnx.dpy);
    }

    bool linux_is_window_open() {
        return g_lnx.is_open;
    }

    void set_window_topmost(bool topmost) {
        window_is_topmost = topmost;
        if (g_lnx.is_open && g_lnx.atom_net_wm_above) {
            lnx_send_wm_state(topmost ? 1 : 0, g_lnx.atom_net_wm_above);
        }
    }

    void bring_window_to_front() {
        if (g_lnx.dpy && g_lnx.win && g_lnx.pXRaiseWindow) {
            g_lnx.pXRaiseWindow(g_lnx.dpy, g_lnx.win);
            if (g_lnx.pXFlush) g_lnx.pXFlush(g_lnx.dpy);
        }
    }
#endif

    int show_window() {
        SurfaceMode active_mode = resolve_active_mode();

        if (active_mode == SurfaceMode::Freestanding) {
            GuiRenderState state;
            state.width = win_w;
            state.height = win_h;
            state.bg_color = bg_color;
            state.bg_alpha = window_bg_alpha;
            state.window_is_glass = window_is_glass;
            state.app_border_radius = app_border_radius;
            state.win_border_width = win_border_width;
            state.win_border_color = win_border_color;
            state.header_style = current_header_style;
            state.window_blur = window_blur;
            state.elements = &elements;
            state.active_tab = current_active_tab;
            state.active_surface_mode = SurfaceMode::Freestanding;
            state.freestanding_fb_addr = freestanding_fb_addr;
            state.freestanding_fb_pitch = freestanding_fb_pitch;
            g_current_renderer = &g_cpu_legacy_renderer;
            g_cpu_legacy_renderer.initialize(nullptr, win_w, win_h);
            g_cpu_legacy_renderer.render_frame(state, nullptr);
            return 0;
        }

#if defined(_WIN32)
        // Всегда включаем Per-Monitor DPI Awareness v2, чтобы координаты GetWindowRect/ClientToScreen
        // совпадали 1-в-1 с физическими пикселями рабочего стола при захвате фона (BitBlt)
        enable_high_dpi_awareness();

        GdiplusStartupInput gdiplusStartupInput;
        ULONG_PTR gdiplusToken;
        GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, NULL);

        float dpi_scale = 1.0f;
        if (g_auto_size_display) {
            dpi_scale = get_dpi_scale();
            if (dpi_scale > 1.05f) {
                win_w = (int)(win_w * dpi_scale);
                win_h = (int)(win_h * dpi_scale);
                base_design_w = win_w;
                base_design_h = win_h;
                header_bar_height = (int)(header_bar_height * dpi_scale);
                if (app_border_radius > 0) app_border_radius = (int)(app_border_radius * dpi_scale);

                for (auto& elem : elements) {
                    elem.x = (int)(elem.x * dpi_scale);
                    elem.y = (int)(elem.y * dpi_scale);
                    elem.orig_y = elem.y;
                    elem.w = (int)(elem.w * dpi_scale);
                    elem.h = (int)(elem.h * dpi_scale);
                    elem.f_size = (int)(elem.f_size * dpi_scale);
                    elem.radius = (int)(elem.radius * dpi_scale);
                    elem.pad = (int)(elem.pad * dpi_scale);
                    elem.orig_design_x = elem.x;
                    elem.orig_design_y = elem.y;
                    elem.orig_design_w = elem.w;
                    elem.orig_design_h = elem.h;
                    elem.orig_design_f_size = elem.f_size;
                    elem.orig_design_radius = elem.radius;
                }
            }
        }
        if (base_design_w <= 0) base_design_w = win_w;
        if (base_design_h <= 0) base_design_h = win_h;
        for (auto& elem : elements) {
            if (elem.orig_design_x < 0) elem.orig_design_x = elem.x;
            if (elem.orig_design_y < 0) elem.orig_design_y = elem.y;
            if (elem.orig_design_w < 0) elem.orig_design_w = elem.w;
            if (elem.orig_design_h < 0) elem.orig_design_h = elem.h;
            if (elem.orig_design_f_size < 0) elem.orig_design_f_size = elem.f_size;
            if (elem.orig_design_radius < 0) elem.orig_design_radius = elem.radius;
        }

        // Распаковка переменных и инициализация отображения времени для виджетов
        SYSTEMTIME init_st;
        GetLocalTime(&init_st);
        for (auto& elem : elements) {
            unpack_cached_vars(elem.text);
            if (elem.is_clock) {
                elem.text = format_current_time(init_st, elem.clock_format);
            }
        }

        bool is_modern_frameless = (active_mode == SurfaceMode::Borderless) ||
                                   (app_border_radius > 0) ||
                                   (current_header_style != HeaderStyle::Native);
        bool use_dcomp_gpu = is_modern_frameless &&
                             (requested_renderer_kind == GuiRendererKind::GpuVdpp) &&
                             !GrassHAL::is_freestanding();

        WNDCLASSEXW wc = { sizeof(WNDCLASSEXW) };
        wc.style = use_dcomp_gpu ? (CS_HREDRAW | CS_VREDRAW) : (CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW);
        wc.lpfnWndProc = MainWndProc;
        wc.hInstance = GetModuleHandle(NULL);
        wc.lpszClassName = L"GrassUIMaximumClass";
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = use_dcomp_gpu ? NULL : CreateSolidBrush(bg_color);
        RegisterClassExW(&wc);

        DWORD dwStyle = 0;
        DWORD dwExStyle = 0;

        bool use_layered_legacy = window_is_glass && (requested_renderer_kind != GuiRendererKind::GpuVdpp);
        if (is_modern_frameless) {
            // WS_THICKFRAME нужен для нативного ресайза, но WM_NCCALCSIZE->0 и WM_NCPAINT->0 подавляют старую рамку
            dwStyle = WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN;
            dwExStyle = WS_EX_APPWINDOW;
            if (use_dcomp_gpu) dwExStyle |= 0x00200000L; // WS_EX_NOREDIRECTIONBITMAP для DirectComposition alpha
            // Слоистый стиль включается для legacy glass без GPU-композитора
            if (use_layered_legacy) dwExStyle |= WS_EX_LAYERED;
        } else {
            dwStyle = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
            dwExStyle = use_layered_legacy ? WS_EX_LAYERED : 0;
        }

        if (window_is_topmost || window_z_index > 0) {
            dwExStyle |= WS_EX_TOPMOST;
        }

        RECT wr = { 0, 0, win_w, win_h };
        if (!is_modern_frameless) {
            AdjustWindowRectEx(&wr, dwStyle, FALSE, dwExStyle);
        }

        int screenW = GetSystemMetrics(SM_CXSCREEN);
        int screenH = GetSystemMetrics(SM_CYSCREEN);
        int final_w = wr.right - wr.left;
        int final_h = wr.bottom - wr.top;
        int win_x = (screenW > final_w) ? (screenW - final_w) / 2 : CW_USEDEFAULT;
        int win_y = (screenH > final_h) ? (screenH - final_h) / 2 : CW_USEDEFAULT;

        HWND hwndMain = CreateWindowExW(
            dwExStyle, L"GrassUIMaximumClass", window_title.c_str(), dwStyle,
            win_x, win_y, final_w, final_h,
            NULL, NULL, GetModuleHandle(NULL), NULL
        );
        if (!hwndMain) {
            GdiplusShutdown(gdiplusToken);
            return 1;
        }
        g_hwnd_main = hwndMain;

        // По умолчанию окно всегда видно на скриншотах и при записи экрана
        SetWindowDisplayAffinity(hwndMain, 0);

        if (app_border_radius > 0 || is_modern_frameless) {
            HMODULE hDwmapi = LoadLibraryW(L"dwmapi.dll");
            if (hDwmapi) {
                typedef HRESULT(WINAPI* DwmSetWindowAttributeProc)(HWND, DWORD, LPCVOID, DWORD);
                DwmSetWindowAttributeProc pDwmSet = reinterpret_cast<DwmSetWindowAttributeProc>(
                    reinterpret_cast<void*>(GetProcAddress(hDwmapi, "DwmSetWindowAttribute")));
                if (pDwmSet) {
                    if (app_border_radius > 0) {
                        int pref = (app_border_radius <= 8) ? 3 : 2; // DWMWCP_ROUNDSMALL / DWMWCP_ROUND
                        pDwmSet(hwndMain, 33, &pref, sizeof(pref));
                    }
                    // Сброс неклиентской рамки DWM в ноль, форму рисует GPU SDF шейдер
                    COLORREF borderNone = 0xFFFFFFFE; // DWMWA_COLOR_NONE
                    pDwmSet(hwndMain, 34, &borderNone, sizeof(borderNone));
                }
                if (!use_dcomp_gpu) {
                    struct DwmMargins { int cxLeftWidth; int cxRightWidth; int cyTopHeight; int cyBottomHeight; };
                    typedef HRESULT(WINAPI* DwmExtendFrameProc)(HWND, const DwmMargins*);
                    DwmExtendFrameProc pDwmExtend = reinterpret_cast<DwmExtendFrameProc>(
                        reinterpret_cast<void*>(GetProcAddress(hDwmapi, "DwmExtendFrameIntoClientArea")));
                    if (pDwmExtend) {
                        DwmMargins m = { 0, 0, 0, 1 };
                        pDwmExtend(hwndMain, &m);
                    }
                }
                FreeLibrary(hDwmapi);
            }
            SetWindowPos(hwndMain, NULL, 0, 0, 0, 0,
                         SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            RECT rgnRc;
            GetClientRect(hwndMain, &rgnRc);
            sync_window_round_rgn(hwndMain, rgnRc.right - rgnRc.left, rgnRc.bottom - rgnRc.top);
        }

        if (use_layered_legacy && (dwExStyle & WS_EX_LAYERED)) {
            SetLayeredWindowAttributes(hwndMain, 0, 240, LWA_ALPHA);
        }

        if (!app_icon_path.empty()) {
            Bitmap* iconBmp = Bitmap::FromFile(app_icon_path.c_str());
            if (iconBmp && iconBmp->GetLastStatus() == Ok) {
                HICON hIcon = NULL;
                iconBmp->GetHICON(&hIcon);
                if (hIcon) {
                    SendMessageW(hwndMain, WM_SETICON, ICON_BIG, (LPARAM)hIcon);
                    SendMessageW(hwndMain, WM_SETICON, ICON_SMALL, (LPARAM)hIcon);
                }
                delete iconBmp;
            }
        }

        for (size_t i = 0; i < elements.size(); i++) {
            auto& elem = elements[i];
            if (elem.align == 1 || (window_auto_center_elements && elem.align != 2 && elem.align != 3)) {
                elem.align = 1;
                elem.x = (win_w - elem.w) / 2;
            }
            else if (elem.align == 2) elem.x = (int)(40 * (g_auto_size_display ? dpi_scale : 1.0f));
            else if (elem.align == 3) elem.x = win_w - elem.w - (int)(24 * (g_auto_size_display ? dpi_scale : 1.0f));

            if (elem.type == "video" && !elem.media_path.empty()) {
                wstring openCmd = L"open \"" + elem.media_path + L"\" alias grass_vid";
                mciSendStringW(openCmd.c_str(), NULL, 0, NULL);
                wstring winCmd = L"window grass_vid handle " + to_wstring((uintptr_t)hwndMain);
                mciSendStringW(winCmd.c_str(), NULL, 0, NULL);
                wstring rectCmd = L"put grass_vid window at " + to_wstring(elem.x) + L" " +
                    to_wstring(elem.y) + L" " + to_wstring(elem.w) + L" " + to_wstring(elem.h);
                mciSendStringW(rectCmd.c_str(), NULL, 0, NULL);
                mciSendStringW(L"play grass_vid repeat", NULL, 0, NULL);
                continue;
            }
        }

        // Адаптивный таймер отрисовки (запускается только при наличии анимаций/таймеров/часов)
        g_active_timer_ms = 0;
        sync_render_timer(hwndMain);

        if (start_in_fullscreen) {
            ShowWindow(hwndMain, SW_MAXIMIZE);
            RECT rc;
            GetClientRect(hwndMain, &rc);
            if (rc.right > 0 && rc.bottom > 0) {
                win_w = rc.right;
                win_h = rc.bottom;
                apply_responsive_scaling(win_w, win_h);
            }
        } else {
            ShowWindow(hwndMain, SW_SHOWNORMAL);
        }
        UpdateWindow(hwndMain);
        bring_window_to_front();

        MSG msg;
        while (GetMessage(&msg, NULL, 0, 0)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }

        mciSendStringW(L"close grass_vid", NULL, 0, NULL);
        GdiplusShutdown(gdiplusToken);

        if (!pending_switch_file.empty()) {
            string next_file = pending_switch_file;
            return run_from_file(next_file);
        }
        return 0;
#elif defined(__linux__)
        float dpi_scale = 1.0f;
        if (g_auto_size_display) {
            dpi_scale = get_dpi_scale();
            if (dpi_scale > 1.05f) {
                win_w = (int)(win_w * dpi_scale);
                win_h = (int)(win_h * dpi_scale);
                base_design_w = win_w;
                base_design_h = win_h;
                header_bar_height = (int)(header_bar_height * dpi_scale);
                if (app_border_radius > 0) app_border_radius = (int)(app_border_radius * dpi_scale);
                for (auto& elem : elements) {
                    elem.x = (int)(elem.x * dpi_scale);
                    elem.y = (int)(elem.y * dpi_scale);
                    elem.orig_y = elem.y;
                    elem.w = (int)(elem.w * dpi_scale);
                    elem.h = (int)(elem.h * dpi_scale);
                    elem.f_size = (int)(elem.f_size * dpi_scale);
                    elem.radius = (int)(elem.radius * dpi_scale);
                    elem.pad = (int)(elem.pad * dpi_scale);
                    elem.orig_design_x = elem.x;
                    elem.orig_design_y = elem.y;
                    elem.orig_design_w = elem.w;
                    elem.orig_design_h = elem.h;
                    elem.orig_design_f_size = elem.f_size;
                    elem.orig_design_radius = elem.radius;
                }
            }
        }
        if (base_design_w <= 0) base_design_w = win_w;
        if (base_design_h <= 0) base_design_h = win_h;
        for (auto& elem : elements) {
            if (elem.orig_design_x < 0) elem.orig_design_x = elem.x;
            if (elem.orig_design_y < 0) elem.orig_design_y = elem.y;
            if (elem.orig_design_w < 0) elem.orig_design_w = elem.w;
            if (elem.orig_design_h < 0) elem.orig_design_h = elem.h;
            if (elem.orig_design_f_size < 0) elem.orig_design_f_size = elem.f_size;
            if (elem.orig_design_radius < 0) elem.orig_design_radius = elem.radius;
            unpack_cached_vars(elem.text);
            if (elem.is_clock) elem.text = format_current_time_now(elem.clock_format);
            if (elem.align == 1 || (window_auto_center_elements && elem.align != 2 && elem.align != 3)) {
                elem.align = 1;
                elem.x = (win_w - elem.w) / 2;
            } else if (elem.align == 2) {
                elem.x = (int)(40 * (g_auto_size_display ? dpi_scale : 1.0f));
            } else if (elem.align == 3) {
                elem.x = win_w - elem.w - (int)(24 * (g_auto_size_display ? dpi_scale : 1.0f));
            }
        }

        if (!lnx_load_libs()) {
            std::cerr << "[GrassGUI]: libX11.so.6 not available.\n";
            return 1;
        }
        void* dpy = g_lnx.pXOpenDisplay(nullptr);
        if (!dpy) {
            std::cerr << "[GrassGUI]: Cannot open X11 display (check DISPLAY / XWayland).\n";
            return 1;
        }

        int scr = g_lnx.pXDefaultScreen(dpy);
        unsigned long root = g_lnx.pXRootWindow(dpy, scr);
        void* vis = g_lnx.pXDefaultVisual(dpy, scr);
        int depth = g_lnx.pXDefaultDepth(dpy, scr);
        int scr_w = g_lnx.pXDisplayWidth ? g_lnx.pXDisplayWidth(dpy, scr) : 1920;
        int scr_h = g_lnx.pXDisplayHeight ? g_lnx.pXDisplayHeight(dpy, scr) : 1080;
        int win_x = max(0, (scr_w - win_w) / 2);
        int win_y = max(0, (scr_h - win_h) / 2);

        bool is_modern_frameless = (active_mode == SurfaceMode::Borderless) ||
                                   (app_border_radius > 0) ||
                                   (current_header_style != HeaderStyle::Native);

        LnxXSetWindowAttributes swa = {};
        swa.background_pixel = ((uint32_t)GetRValue(bg_color) << 16) | ((uint32_t)GetGValue(bg_color) << 8) | (uint32_t)GetBValue(bg_color);
        swa.border_pixel = 0;
        swa.event_mask = 0x00008000L | 0x00020000L | 0x00000001L | 0x00000002L |
                         0x00000004L | 0x00000008L | 0x00000040L | 0x00200000L;

        unsigned long win = g_lnx.pXCreateWindow(
            dpy, root, win_x, win_y, (unsigned int)max(1, win_w), (unsigned int)max(1, win_h),
            0, depth, 1 /* InputOutput */, vis,
            (1L << 1) | (1L << 3) | (1L << 11), &swa);
        if (!win) {
            g_lnx.pXCloseDisplay(dpy);
            return 1;
        }

        g_lnx.dpy = dpy;
        g_lnx.screen = scr;
        g_lnx.root = root;
        g_lnx.vis = vis;
        g_lnx.depth = depth;
        g_lnx.win = win;
        g_lnx.gc = g_lnx.pXCreateGC ? g_lnx.pXCreateGC(dpy, win, 0, nullptr) : nullptr;
        g_lnx.is_open = true;
        g_lnx.is_maximized = start_in_fullscreen;
        g_lnx.needs_redraw = true;

        string title_u8 = wstring_to_utf8(window_title);
        if (title_u8.empty()) title_u8 = "GrassGreen UI";
        if (g_lnx.pXStoreName) g_lnx.pXStoreName(dpy, win, title_u8.c_str());
        if (g_lnx.pXInternAtom) {
            g_lnx.wm_delete = g_lnx.pXInternAtom(dpy, "WM_DELETE_WINDOW", 0);
            g_lnx.atom_net_wm_name = g_lnx.pXInternAtom(dpy, "_NET_WM_NAME", 0);
            g_lnx.atom_utf8_string = g_lnx.pXInternAtom(dpy, "UTF8_STRING", 0);
            g_lnx.atom_net_wm_state = g_lnx.pXInternAtom(dpy, "_NET_WM_STATE", 0);
            g_lnx.atom_net_wm_above = g_lnx.pXInternAtom(dpy, "_NET_WM_STATE_ABOVE", 0);
            g_lnx.atom_net_wm_max_v = g_lnx.pXInternAtom(dpy, "_NET_WM_STATE_MAXIMIZED_VERT", 0);
            g_lnx.atom_net_wm_max_h = g_lnx.pXInternAtom(dpy, "_NET_WM_STATE_MAXIMIZED_HORZ", 0);
            g_lnx.atom_net_wm_full = g_lnx.pXInternAtom(dpy, "_NET_WM_STATE_FULLSCREEN", 0);
            g_lnx.atom_net_wm_moveresize = g_lnx.pXInternAtom(dpy, "_NET_WM_MOVERESIZE", 0);

            if (g_lnx.wm_delete && g_lnx.pXSetWMProtocols) {
                g_lnx.pXSetWMProtocols(dpy, win, &g_lnx.wm_delete, 1);
            }
            if (g_lnx.atom_net_wm_name && g_lnx.atom_utf8_string && g_lnx.pXChangeProperty) {
                g_lnx.pXChangeProperty(dpy, win, g_lnx.atom_net_wm_name, g_lnx.atom_utf8_string, 8, 0,
                                       reinterpret_cast<const unsigned char*>(title_u8.c_str()), (int)title_u8.size());
            }
            if (is_modern_frameless && g_lnx.pXChangeProperty) {
                unsigned long motif_atom = g_lnx.pXInternAtom(dpy, "_MOTIF_WM_HINTS", 0);
                if (motif_atom) {
                    struct { unsigned long flags, functions, decorations; long input_mode; unsigned long status; } mhints = { 2, 0, 0, 0, 0 };
                    g_lnx.pXChangeProperty(dpy, win, motif_atom, motif_atom, 32, 0,
                                           reinterpret_cast<const unsigned char*>(&mhints), 5);
                }
            }
        }
        if (g_lnx.pXCreateFontCursor) {
            g_lnx.cur_arrow = g_lnx.pXCreateFontCursor(dpy, 68);
            g_lnx.cur_hand  = g_lnx.pXCreateFontCursor(dpy, 60);
            g_lnx.cur_xterm = g_lnx.pXCreateFontCursor(dpy, 152);
        }

        if (g_lnx.pXMapWindow) g_lnx.pXMapWindow(dpy, win);
        if (window_is_topmost || window_z_index > 0) set_window_topmost(true);
        if (start_in_fullscreen && g_lnx.atom_net_wm_full) lnx_send_wm_state(1, g_lnx.atom_net_wm_full);
        if (g_lnx.pXFlush) g_lnx.pXFlush(dpy);

        lnx_ensure_buffers(win_w, win_h);

        g_last_spin_tick = grass_get_ticks_ms();
        uint64_t last_frame_ms = g_last_spin_tick;
        uint64_t last_clock_ms = g_last_spin_tick;

        while (g_lnx.is_open) {
            while (g_lnx.pXPending && g_lnx.pXNextEvent && g_lnx.pXPending(dpy) > 0) {
                LnxXEvent ev = {};
                g_lnx.pXNextEvent(dpy, &ev);
                switch (ev.type) {
                    case 33: {
                        if (g_lnx.wm_delete != 0 && (unsigned long)ev.xclient.data.l[0] == g_lnx.wm_delete) {
                            g_lnx.is_open = false;
                        }
                        break;
                    }
                    case 17: {
                        g_lnx.is_open = false;
                        break;
                    }
                    case 12: {
                        g_lnx.needs_redraw = true;
                        break;
                    }
                    case 22: {
                        int nw = ev.xconfigure.width;
                        int nh = ev.xconfigure.height;
                        if (nw > 0 && nh > 0 && (nw != win_w || nh != win_h)) {
                            win_w = nw;
                            win_h = nh;
                            update_particles_for_size(nw, nh);
                            apply_responsive_scaling(nw, nh);
                            float u_scale = min((float)nw / (float)max(1, base_design_w),
                                                (float)nh / (float)max(1, base_design_h));
                            for (auto& elem : elements) {
                                if (elem.align == 1 || (window_auto_center_elements && elem.align != 2 && elem.align != 3)) {
                                    elem.x = (win_w - elem.w) / 2;
                                } else if (elem.align == 3) {
                                    int margin = max(8, (int)(24.0f * u_scale));
                                    elem.x = win_w - elem.w - margin;
                                }
                            }
                            lnx_ensure_buffers(nw, nh);
                            g_lnx.needs_redraw = true;
                        }
                        break;
                    }
                    case 6: {
                        int mx = ev.xmotion.x;
                        int my = ev.xmotion.y;
                        g_last_mouse_x = mx;
                        g_last_mouse_y = my;
                        if (g_orbit_dragging && g_orbit_scene_idx >= 0 && g_orbit_scene_idx < (int)g_scenes3d.size()) {
                            Scene3DCamera& cam = g_scenes3d[g_orbit_scene_idx].camera;
                            init_camera_orbit_if_needed(cam);
                            int dx = mx - g_orbit_last_x;
                            int dy = my - g_orbit_last_y;
                            g_orbit_last_x = mx; g_orbit_last_y = my;
                            if (g_orbit_drag_mode == 1) {
                                cam.orbit_yaw -= (float)dx * 0.0085f;
                                cam.orbit_pitch = max(-1.45f, min(1.45f, cam.orbit_pitch + (float)dy * 0.0085f));
                                apply_camera_orbit_pos(cam);
                            } else if (g_orbit_drag_mode == 2) {
                                float sy = sinf(cam.orbit_yaw), cy = cosf(cam.orbit_yaw);
                                float pan_s = cam.orbit_dist * 0.002f;
                                cam.look.x += (-cy * (float)dx) * pan_s;
                                cam.look.z += (sy * (float)dx) * pan_s;
                                cam.look.y += ((float)dy) * pan_s;
                                apply_camera_orbit_pos(cam);
                            }
                            g_lnx.needs_redraw = true;
                        }
                        if (is_dragging_header_buttons) {
                            header_buttons_offset = drag_buttons_initial_offset + (mx - drag_buttons_start_x);
                            g_lnx.needs_redraw = true;
                            break;
                        }
                        for (auto& elem : elements) {
                            if (elem.type == "slider" && elem.is_slider_dragging) {
                                float pct = max(0.0f, min(1.0f, (float)(mx - elem.x) / (float)max(1, elem.w)));
                                elem.slider_val = elem.slider_min + pct * (elem.slider_max - elem.slider_min);
                                fire_on_change(elem);
                                g_lnx.needs_redraw = true;
                            }
                        }
                        bool is_hand = false, is_ibeam = false;
                        wstring new_tt = L"";
                        for (auto& elem : elements) {
                            if (!is_elem_visible(elem)) continue;
                            bool inside = hit_test_ui_element(elem, mx, my);
                            if (elem.hover_tilt_max > 0.01f) {
                                if (inside) {
                                    float cx = elem.x + elem.w * 0.5f, cy = elem.y + elem.h * 0.5f;
                                    float nx = max(-1.0f, min(1.0f, (mx - cx) / max(1.0f, elem.w * 0.5f)));
                                    float ny = max(-1.0f, min(1.0f, (my - cy) / max(1.0f, elem.h * 0.5f)));
                                    elem.target_tilt_x = -ny * elem.hover_tilt_max;
                                    elem.target_tilt_y = nx * elem.hover_tilt_max;
                                } else {
                                    elem.target_tilt_x = 0.0f;
                                    elem.target_tilt_y = 0.0f;
                                }
                                if (fabsf(elem.target_tilt_x - elem.cur_tilt_x) > 0.02f || fabsf(elem.target_tilt_y - elem.cur_tilt_y) > 0.02f) {
                                    g_lnx.needs_redraw = true;
                                }
                            }
                            if (elem.is_hovered != inside) {
                                elem.is_hovered = inside;
                                g_lnx.needs_redraw = true;
                            }
                            if (inside) {
                                if (!elem.tooltip.empty()) new_tt = elem.tooltip;
                                if (!elem.is_disabled) {
                                    if (elem.cursor_type == "pointer" || elem.type == "button" || elem.type == "checkbox" || elem.type == "slider") is_hand = true;
                                    else if (elem.cursor_type == "text" || elem.type == "enter") is_ibeam = true;
                                }
                            }
                        }
                        if (g_hovered_tooltip != new_tt) {
                            g_hovered_tooltip = new_tt;
                            g_hovered_tooltip_pt = { mx, my };
                            g_lnx.needs_redraw = true;
                        }
                        int want_cur = is_hand ? 1 : (is_ibeam ? 2 : 0);
                        if (want_cur != g_lnx.cur_cursor_kind && g_lnx.pXDefineCursor) {
                            unsigned long cid = (want_cur == 1) ? g_lnx.cur_hand : ((want_cur == 2) ? g_lnx.cur_xterm : g_lnx.cur_arrow);
                            if (cid) g_lnx.pXDefineCursor(dpy, win, cid);
                            g_lnx.cur_cursor_kind = want_cur;
                        }
                        break;
                    }
                    case 4: {
                        int mx = ev.xbutton.x;
                        int my = ev.xbutton.y;
                        unsigned int btn = ev.xbutton.button_or_keycode;
                        g_last_mouse_x = mx;
                        g_last_mouse_y = my;

                        if (btn == 4 || btn == 5) {
                            int delta = (btn == 4) ? 1 : -1;
                            for (int i = (int)elements.size() - 1; i >= 0; --i) {
                                auto& elem = elements[i];
                                if (!is_elem_visible(elem)) continue;
                                if (elem.is_scene3d && elem.scene3d_index >= 0 && elem.scene3d_index < (int)g_scenes3d.size() &&
                                    hit_test_ui_element(elem, mx, my)) {
                                    Scene3DCamera& cam = g_scenes3d[elem.scene3d_index].camera;
                                    if (cam.orbit_enabled) {
                                        init_camera_orbit_if_needed(cam);
                                        cam.orbit_dist = max(0.8f, min(150.0f, cam.orbit_dist * (delta > 0 ? 0.88f : 1.12f)));
                                        apply_camera_orbit_pos(cam);
                                        g_lnx.needs_redraw = true;
                                        break;
                                    }
                                }
                                if (elem.type == "list" && hit_test_ui_element(elem, mx, my)) {
                                    elem.list_scroll_y = max(0, elem.list_scroll_y - delta * 24);
                                    g_lnx.needs_redraw = true;
                                    break;
                                }
                            }
                            break;
                        }
                        if (btn == 2) {
                            for (int i = (int)elements.size() - 1; i >= 0; --i) {
                                const auto& elem = elements[i];
                                if (is_elem_visible(elem) && elem.is_scene3d && elem.scene3d_index >= 0 &&
                                    elem.scene3d_index < (int)g_scenes3d.size() && hit_test_ui_element(elem, mx, my)) {
                                    if (g_scenes3d[elem.scene3d_index].camera.orbit_enabled) {
                                        g_orbit_dragging = true;
                                        g_orbit_drag_mode = 2;
                                        g_orbit_scene_idx = elem.scene3d_index;
                                        g_orbit_last_x = mx; g_orbit_last_y = my;
                                        break;
                                    }
                                }
                            }
                            break;
                        }
                        if (btn == 3) {
                            for (int i = (int)elements.size() - 1; i >= 0; --i) {
                                const auto& elem = elements[i];
                                if (is_elem_visible(elem) && elem.is_scene3d && elem.scene3d_index >= 0 &&
                                    elem.scene3d_index < (int)g_scenes3d.size() && hit_test_ui_element(elem, mx, my)) {
                                    if (g_scenes3d[elem.scene3d_index].camera.orbit_enabled) {
                                        g_orbit_dragging = true;
                                        g_orbit_drag_mode = 1;
                                        g_orbit_scene_idx = elem.scene3d_index;
                                        g_orbit_last_x = mx; g_orbit_last_y = my;
                                        break;
                                    }
                                }
                            }
                            break;
                        }
                        if (btn == 1) {
                            if (is_modern_frameless && current_header_style != HeaderStyle::None && my < header_bar_height) {
                                HeaderLayout hl = compute_header_layout(win_w);
                                bool hit_sys = false;
                                if (current_header_style == HeaderStyle::Dots || current_header_style == HeaderStyle::Minimal) {
                                    int dotY = (header_bar_height - 12) / 2;
                                    if (my >= dotY - 2 && my <= dotY + 14) {
                                        if (mx >= hl.dot_red_x - 2 && mx <= hl.dot_red_x + 14) { g_lnx.is_open = false; break; }
                                        if (mx >= hl.dot_yel_x - 2 && mx <= hl.dot_yel_x + 14) {
                                            if (g_lnx.pXIconifyWindow) g_lnx.pXIconifyWindow(dpy, win, scr);
                                            hit_sys = true;
                                        }
                                        if (mx >= hl.dot_grn_x - 2 && mx <= hl.dot_grn_x + 14) {
                                            g_lnx.is_maximized = !g_lnx.is_maximized;
                                            lnx_send_wm_state(g_lnx.is_maximized ? 1 : 0, g_lnx.atom_net_wm_max_v, g_lnx.atom_net_wm_max_h);
                                            hit_sys = true;
                                        }
                                    }
                                } else if (header_buttons_mode != "none" && my >= 4 && my <= header_bar_height - 4) {
                                    if (mx >= hl.cls_btn_x && mx <= hl.cls_btn_x + hl.btn_size_w) { g_lnx.is_open = false; break; }
                                    if (mx >= hl.max_btn_x && mx <= hl.max_btn_x + hl.btn_size_w) {
                                        g_lnx.is_maximized = !g_lnx.is_maximized;
                                        lnx_send_wm_state(g_lnx.is_maximized ? 1 : 0, g_lnx.atom_net_wm_max_v, g_lnx.atom_net_wm_max_h);
                                        hit_sys = true;
                                    }
                                    if (mx >= hl.min_btn_x && mx <= hl.min_btn_x + hl.btn_size_w) {
                                        if (g_lnx.pXIconifyWindow) g_lnx.pXIconifyWindow(dpy, win, scr);
                                        hit_sys = true;
                                    }
                                }
                                if (!hit_sys) {
                                    lnx_start_wm_drag(ev.xbutton.x_root, ev.xbutton.y_root);
                                }
                                break;
                            }

                            bool hit_input = false, hit_button = false;
                            for (int i = (int)elements.size() - 1; i >= 0; --i) {
                                if (i >= (int)elements.size()) continue;
                                if (!is_elem_visible(elements[i]) || elements[i].is_disabled) continue;
                                if (hit_test_ui_element(elements[i], mx, my)) {
                                    if (elements[i].is_scene3d) {
                                        hit_button = true;
                                        int s3d_idx = elements[i].scene3d_index;
                                        if (s3d_idx >= 0 && s3d_idx < (int)g_scenes3d.size() && g_scenes3d[s3d_idx].camera.orbit_enabled) {
                                            g_orbit_dragging = true;
                                            g_orbit_drag_mode = 1;
                                            g_orbit_scene_idx = s3d_idx;
                                            g_orbit_last_x = mx; g_orbit_last_y = my;
                                        }
                                        UIElement elem_copy = elements[i];
                                        fire_on_click(elem_copy);
                                        g_lnx.needs_redraw = true;
                                        break;
                                    }
                                    if (elements[i].type == "button") {
                                        hit_button = true;
                                        elements[i].is_pressed = true;
                                        UIElement elem_copy = elements[i];
                                        fire_on_click(elem_copy);
                                        if (elem_copy.has_tab_switch && !elem_copy.target_tab_name.empty()) {
                                            switch_tab(elem_copy.target_tab_name);
                                        }
                                        if (elem_copy.has_switch_event && !elem_copy.switch_target.empty()) {
                                            pending_switch_file = elem_copy.switch_target;
                                            g_lnx.is_open = false;
                                        }
                                        if (elem_copy.has_click_action) {
                                            wstring transfer_text = L"";
                                            if (!elem_copy.target_input_id.empty()) {
                                                for (auto& inp : elements) {
                                                    if (inp.id == elem_copy.target_input_id && inp.type == "enter") {
                                                        transfer_text = inp.text;
                                                        if (elem_copy.trigger_clear_on_click) {
                                                            inp.text.clear(); inp.caret_pos = 0; input_values_utf8[inp.id] = "";
                                                        }
                                                        break;
                                                    }
                                                }
                                            }
                                            if (!elem_copy.target_label_id.empty() && !transfer_text.empty()) {
                                                for (auto& lbl : elements) {
                                                    if (lbl.id == elem_copy.target_label_id && lbl.type == "label") {
                                                        lbl.text = transfer_text; break;
                                                    }
                                                }
                                            }
                                        }
                                        g_lnx.needs_redraw = true;
                                        break;
                                    } else if (elements[i].type == "checkbox") {
                                        elements[i].is_checked = !elements[i].is_checked;
                                        UIElement elem_copy = elements[i];
                                        fire_on_change(elem_copy);
                                        g_lnx.needs_redraw = true;
                                        break;
                                    } else if (elements[i].type == "slider") {
                                        elements[i].is_slider_dragging = true;
                                        float pct = max(0.0f, min(1.0f, (float)(mx - elements[i].x) / (float)max(1, elements[i].w)));
                                        elements[i].slider_val = elements[i].slider_min + pct * (elements[i].slider_max - elements[i].slider_min);
                                        UIElement elem_copy = elements[i];
                                        fire_on_change(elem_copy);
                                        g_lnx.needs_redraw = true;
                                        break;
                                    } else if (elements[i].type == "list") {
                                        int clicked_idx = (my - elements[i].y - 4 + elements[i].list_scroll_y) / 24;
                                        if (clicked_idx >= 0 && clicked_idx < (int)elements[i].list_items.size()) {
                                            elements[i].list_selected_idx = clicked_idx;
                                            UIElement elem_copy = elements[i];
                                            fire_on_change(elem_copy);
                                            g_lnx.needs_redraw = true;
                                        }
                                        break;
                                    } else if (elements[i].type == "enter") {
                                        hit_input = true;
                                        if (focused_elem_idx != i) {
                                            if (focused_elem_idx >= 0 && focused_elem_idx < (int)elements.size()) {
                                                elements[focused_elem_idx].is_focused = false;
                                            }
                                            focused_elem_idx = i;
                                            elements[i].is_focused = true;
                                            elements[i].caret_pos = elements[i].text.length();
                                            caret_pulse_phase = 0.0f;
                                            g_lnx.needs_redraw = true;
                                        }
                                        break;
                                    }
                                }
                            }
                            if (!hit_input && focused_elem_idx != -1) {
                                if (focused_elem_idx >= 0 && focused_elem_idx < (int)elements.size()) {
                                    elements[focused_elem_idx].is_focused = false;
                                }
                                focused_elem_idx = -1;
                                g_lnx.needs_redraw = true;
                            }
                            if (!hit_input && !hit_button && current_header_style == HeaderStyle::None) {
                                lnx_start_wm_drag(ev.xbutton.x_root, ev.xbutton.y_root);
                            }
                        }
                        break;
                    }
                    case 5: {
                        g_orbit_dragging = false;
                        is_dragging_header_buttons = false;
                        for (auto& elem : elements) {
                            if (elem.is_pressed || elem.is_slider_dragging) g_lnx.needs_redraw = true;
                            elem.is_pressed = false;
                            elem.is_slider_dragging = false;
                        }
                        break;
                    }
                    case 2: {
                        if (g_lnx.pXLookupString) {
                            char kbuf[32] = {};
                            unsigned long keysym = 0;
                            int n = g_lnx.pXLookupString(&ev.xkey, kbuf, (int)sizeof(kbuf) - 1, &keysym, nullptr);
                            if (keysym == 0xFF1B) {
                                g_lnx.is_open = false;
                                break;
                            }
                            if (focused_elem_idx >= 0 && focused_elem_idx < (int)elements.size()) {
                                auto& elem = elements[focused_elem_idx];
                                if (elem.type == "enter") {
                                    if (keysym == 0xFF08) {
                                        if (elem.caret_pos > 0 && !elem.text.empty()) {
                                            elem.text.erase(elem.caret_pos - 1, 1);
                                            elem.caret_pos--;
                                            caret_pulse_phase = 0.0f;
                                            if (!elem.id.empty()) input_values_utf8[elem.id] = wstring_to_utf8(elem.text);
                                            fire_on_change(elem);
                                            g_lnx.needs_redraw = true;
                                        }
                                    } else if (keysym == 0xFF51 && elem.caret_pos > 0) {
                                        elem.caret_pos--; caret_pulse_phase = 0.0f; g_lnx.needs_redraw = true;
                                    } else if (keysym == 0xFF53 && elem.caret_pos < elem.text.length()) {
                                        elem.caret_pos++; caret_pulse_phase = 0.0f; g_lnx.needs_redraw = true;
                                    } else if (keysym == 0xFF50) {
                                        elem.caret_pos = 0; caret_pulse_phase = 0.0f; g_lnx.needs_redraw = true;
                                    } else if (keysym == 0xFF57) {
                                        elem.caret_pos = elem.text.length(); caret_pulse_phase = 0.0f; g_lnx.needs_redraw = true;
                                    } else if (n > 0 && (unsigned char)kbuf[0] >= 32) {
                                        kbuf[n] = '\0';
                                        wstring ins = utf8_to_wstring(kbuf);
                                        if (!ins.empty()) {
                                            elem.text.insert(elem.caret_pos, ins);
                                            elem.caret_pos += ins.length();
                                            caret_pulse_phase = 0.0f;
                                            if (!elem.id.empty()) input_values_utf8[elem.id] = wstring_to_utf8(elem.text);
                                            fire_on_change(elem);
                                            g_lnx.needs_redraw = true;
                                        }
                                    }
                                }
                            }
                        }
                        break;
                    }
                    case 3:
                        break;
                }
            }

            if (!g_lnx.is_open) break;

            uint64_t now_ms = grass_get_ticks_ms();
            float dt = (float)(now_ms - g_last_spin_tick) * 0.001f;
            if (dt > 0.1f) dt = 0.1f;
            g_last_spin_tick = now_ms;
            g_anim_time_sec += dt;

            for (auto& sc : g_scenes3d) {
                for (auto& obj : sc.objects) {
                    if (obj.visible && (fabsf(obj.spin.x) > 0.001f || fabsf(obj.spin.y) > 0.001f || fabsf(obj.spin.z) > 0.001f)) {
                        obj.rot.x += obj.spin.x * dt;
                        obj.rot.y += obj.spin.y * dt;
                        obj.rot.z += obj.spin.z * dt;
                        g_lnx.needs_redraw = true;
                    }
                }
            }
            if (particles_active && !g_particles.empty()) {
                for (auto& p : g_particles) {
                    p.x += p.vx;
                    p.y += p.vy;
                    if (p.x < 0) p.x += win_w; else if (p.x >= win_w) p.x -= win_w;
                    if (p.y < 0) p.y += win_h; else if (p.y >= win_h) p.y -= win_h;
                    p.pulse_t += p.pulse_speed;
                    p.alpha = p.base_alpha + sinf(p.pulse_t) * 40.0f;
                }
                g_lnx.needs_redraw = true;
            }
            for (auto& elem : elements) {
                if (elem.hover_tilt_max > 0.01f &&
                    (fabsf(elem.target_tilt_x - elem.cur_tilt_x) > 0.01f || fabsf(elem.target_tilt_y - elem.cur_tilt_y) > 0.01f)) {
                    elem.cur_tilt_x += (elem.target_tilt_x - elem.cur_tilt_x) * min(1.0f, dt * 12.0f);
                    elem.cur_tilt_y += (elem.target_tilt_y - elem.cur_tilt_y) * min(1.0f, dt * 12.0f);
                    g_lnx.needs_redraw = true;
                }
                if (elem.animated) {
                    if (elem.anim_type == "pulse" || elem.anim_type == "glow") {
                        elem.pulse_phase += dt * 4.0f;
                        g_lnx.needs_redraw = true;
                    } else if (elem.anim_progress < 1.0f) {
                        elem.anim_progress = min(1.0f, elem.anim_progress + dt * 1000.0f / max(1, elem.anim_duration));
                        elem.alpha = (int)(255.0f * elem.anim_progress);
                        if (elem.anim_type == "slide-up") elem.y = elem.orig_y + (int)(15.0f * (1.0f - elem.anim_progress));
                        g_lnx.needs_redraw = true;
                    }
                }
            }
            if (focused_elem_idx != -1) {
                caret_pulse_phase += dt * 4.5f;
                g_lnx.needs_redraw = true;
            }
            if (now_ms - last_clock_ms >= 1000) {
                last_clock_ms = now_ms;
                for (auto& elem : elements) {
                    if (elem.is_clock) {
                        elem.text = format_current_time_now(elem.clock_format);
                        g_lnx.needs_redraw = true;
                    }
                }
            }
            for (auto& te : g_window_timers) {
                if (te.interval_ms > 0 && now_ms - te.last_tick >= (uint64_t)te.interval_ms) {
                    te.last_tick = now_ms;
                    if (te.native_callback) te.native_callback();
                    else if (te.callback_ip != 0 && g_vm_callback_runner) g_vm_callback_runner(te.callback_ip);
                    g_lnx.needs_redraw = true;
                }
            }

            if (g_lnx.needs_redraw && g_lnx.fb_buf && g_lnx.ximg) {
                g_lnx.needs_redraw = false;
                GuiRenderState state;
                state.width = win_w;
                state.height = win_h;
                state.bg_color = bg_color;
                state.bg_alpha = window_bg_alpha;
                state.window_is_glass = window_is_glass;
                state.app_border_radius = app_border_radius;
                state.win_border_width = win_border_width;
                state.win_border_color = win_border_color;
                state.header_style = current_header_style;
                state.header_bg_color = header_bg_color;
                state.has_custom_header_color = has_custom_header_color;
                state.header_txt_color = header_txt_color;
                state.header_bar_height = header_bar_height;
                state.header_buttons_mode = header_buttons_mode;
                state.header_buttons_pos = header_buttons_pos;
                state.header_buttons_offset = header_buttons_offset;
                state.header_title_align = header_title_align;
                state.window_title = window_title;
                state.is_modern_frameless = is_modern_frameless;
                state.is_maximized = g_lnx.is_maximized;
                state.cursor_x = g_last_mouse_x;
                state.cursor_y = g_last_mouse_y;
                state.window_blur = window_blur;
                state.particles_active = particles_active;
                state.particle_color = particle_color;
                state.caret_pulse_phase = caret_pulse_phase;
                state.hovered_tooltip = g_hovered_tooltip;
                state.tooltip_x = g_hovered_tooltip_pt.x;
                state.tooltip_y = g_hovered_tooltip_pt.y;
                state.particles = &g_particles;
                state.elements = &elements;
                state.scenes3d = &g_scenes3d;
                state.time_sec = (float)g_anim_time_sec;
                state.active_tab = current_active_tab;
                state.active_surface_mode = active_mode;

                lnx_render_software_frame(state, g_lnx.fb_buf, g_lnx.buf_w, g_lnx.buf_h);

                if (g_lnx.use_shm && g_lnx.pXShmPutImage) {
                    g_lnx.pXShmPutImage(dpy, win, g_lnx.gc, g_lnx.ximg, 0, 0, 0, 0,
                                        (unsigned int)g_lnx.buf_w, (unsigned int)g_lnx.buf_h, 0);
                } else if (g_lnx.pXPutImage) {
                    g_lnx.pXPutImage(dpy, win, g_lnx.gc, g_lnx.ximg, 0, 0, 0, 0,
                                     (unsigned int)g_lnx.buf_w, (unsigned int)g_lnx.buf_h);
                }
                if (g_lnx.pXFlush) g_lnx.pXFlush(dpy);
            }

            uint64_t elapsed = grass_get_ticks_ms() - last_frame_ms;
            if (elapsed < 16) {
                std::this_thread::sleep_for(std::chrono::milliseconds(16 - elapsed));
            }
            last_frame_ms = grass_get_ticks_ms();
        }

        lnx_release_buffers();
        if (g_lnx.pXFreeCursor) {
            if (g_lnx.cur_arrow) { g_lnx.pXFreeCursor(dpy, g_lnx.cur_arrow); g_lnx.cur_arrow = 0; }
            if (g_lnx.cur_hand)  { g_lnx.pXFreeCursor(dpy, g_lnx.cur_hand);  g_lnx.cur_hand = 0; }
            if (g_lnx.cur_xterm) { g_lnx.pXFreeCursor(dpy, g_lnx.cur_xterm); g_lnx.cur_xterm = 0; }
        }
        if (g_lnx.gc && g_lnx.pXFreeGC) { g_lnx.pXFreeGC(dpy, g_lnx.gc); g_lnx.gc = nullptr; }
        if (g_lnx.win && g_lnx.pXDestroyWindow) { g_lnx.pXDestroyWindow(dpy, g_lnx.win); g_lnx.win = 0; }
        if (g_lnx.pXCloseDisplay) g_lnx.pXCloseDisplay(dpy);
        g_lnx.dpy = nullptr;
        g_lnx.is_open = false;

        if (!pending_switch_file.empty()) {
            string next_file = pending_switch_file;
            return run_from_file(next_file);
        }
        return 0;
#else
        GuiRenderState state;
        state.width = win_w;
        state.height = win_h;
        state.bg_color = bg_color;
        state.window_title = window_title;
        state.window_blur = window_blur;
        state.elements = &elements;
        state.active_tab = current_active_tab;
        state.active_surface_mode = active_mode;

        if (!GrassHAL::is_freestanding() && requested_renderer_kind == GuiRendererKind::GpuVdpp) {
            if (g_gpu_vdpp_renderer.initialize(nullptr, win_w, win_h)) {
                g_current_renderer = &g_gpu_vdpp_renderer;
                if (g_gpu_vdpp_renderer.render_frame(state, nullptr)) {
                    g_gpu_vdpp_renderer.shutdown();
                    return 0;
                }
                g_gpu_vdpp_renderer.shutdown();
            }
        }
        g_current_renderer = &g_cpu_legacy_renderer;
        g_cpu_legacy_renderer.initialize(nullptr, win_w, win_h);
        g_cpu_legacy_renderer.render_frame(state, nullptr);
        return 0;
#endif

using namespace std;
    }

    int run_from_lines(const vector<string>& lines) {
        reset();
        for (const string& line : lines) {
            exec_command(line);
        }
        if (trigger_show) return show_window();
        return 0;
    }

    int run_from_file(const string& filepath) {
        ifstream file(filepath);
        if (!file.is_open()) return 1;
        reset();
        string line;
        while (getline(file, line)) {
            exec_command(line);
        }
        file.close();
        return show_window();
    }

    static UIElement* find_element_by_id(const string& id) {
        for (auto& elem : elements) {
            if (elem.id == id) return &elem;
        }
        try {
            size_t idx = (size_t)stoul(id);
            if (idx < elements.size()) return &elements[idx];
        } catch (...) {}
        return nullptr;
    }

    void set_text(const string& id, const string& val) {
        UIElement* elem = find_element_by_id(id);
        if (elem) {
            elem->text = utf8_to_wstring(val);
            elem->template_text = elem->text;
            unpack_cached_vars(elem->text);
            request_redraw();
        }
    }

    string get_text(const string& id) {
        UIElement* elem = find_element_by_id(id);
        if (elem) {
            return wstring_to_utf8(elem->text);
        }
        if (input_values_utf8.count(id)) return input_values_utf8[id];
        return "";
    }

    void set_val(const string& id, double val) {
        UIElement* elem = find_element_by_id(id);
        if (elem) {
            if (elem->type == "progress") {
                elem->progress_val = (float)val;
            } else if (elem->type == "slider") {
                elem->slider_val = (float)val;
            } else if (elem->type == "checkbox") {
                elem->is_checked = (val != 0.0);
            } else if (elem->type == "enter") {
                elem->text = utf8_to_wstring(to_string((long long)val));
                elem->template_text = elem->text;
            }
            request_redraw();
        }
    }

    void set_val(const string& id, const string& val) {
        UIElement* elem = find_element_by_id(id);
        if (elem) {
            if (elem->type == "progress") {
                try { elem->progress_val = stof(val); } catch (...) {}
            } else if (elem->type == "slider") {
                try { elem->slider_val = stof(val); } catch (...) {}
            } else if (elem->type == "checkbox") {
                elem->is_checked = (val == "1" || val == "true" || val == "on");
            } else {
                elem->text = utf8_to_wstring(val);
                elem->template_text = elem->text;
                unpack_cached_vars(elem->text);
            }
            request_redraw();
        }
    }

    double get_val(const string& id) {
        UIElement* elem = find_element_by_id(id);
        if (elem) {
            if (elem->type == "progress") return (double)elem->progress_val;
            if (elem->type == "slider") return (double)elem->slider_val;
            if (elem->type == "checkbox") return elem->is_checked ? 1.0 : 0.0;
            if (elem->type == "enter") {
                try { return stod(wstring_to_utf8(elem->text)); } catch(...) {}
            }
        }
        return 0.0;
    }

    string get_val_str(const string& id) {
        UIElement* elem = find_element_by_id(id);
        if (elem) {
            if (elem->type == "list") {
                if (elem->list_selected_idx >= 0 && elem->list_selected_idx < (int)elem->list_items.size()) {
                    return wstring_to_utf8(elem->list_items[elem->list_selected_idx]);
                }
                return "";
            }
            if (elem->type == "checkbox") return elem->is_checked ? "1" : "0";
            if (elem->type == "slider") return to_string(elem->slider_val);
            if (elem->type == "progress") return to_string(elem->progress_val);
            return wstring_to_utf8(elem->text);
        }
        return "";
    }

    void set_color(const string& id, const string& hex) {
        UIElement* elem = find_element_by_id(id);
        if (elem) {
            elem->txt_color = hex_to_rgb(hex);
            request_redraw();
        }
    }

    void set_bg(const string& id, const string& hex) {
        UIElement* elem = find_element_by_id(id);
        if (elem) {
            elem->btn_color = hex_to_rgb(hex);
            elem->has_custom_btn_color = true;
            request_redraw();
        }
    }

    void set_visible(const string& id, bool visible) {
        UIElement* elem = find_element_by_id(id);
        if (elem) {
            elem->is_visible = visible;
            request_redraw();
        }
    }

    bool is_checked(const string& id) {
        UIElement* elem = find_element_by_id(id);
        if (elem) return elem->is_checked;
        return false;
    }

    void add_list_item(const string& id, const string& text) {
        UIElement* elem = find_element_by_id(id);
        if (elem && elem->type == "list") {
            elem->list_items.push_back(utf8_to_wstring(text));
            request_redraw();
        }
    }

    void clear_list(const string& id) {
        UIElement* elem = find_element_by_id(id);
        if (elem && elem->type == "list") {
            elem->list_items.clear();
            elem->list_selected_idx = -1;
            elem->list_scroll_y = 0;
            request_redraw();
        }
    }

    string get_list_selected(const string& id) {
        UIElement* elem = find_element_by_id(id);
        if (elem && elem->type == "list") {
            if (elem->list_selected_idx >= 0 && elem->list_selected_idx < (int)elem->list_items.size()) {
                return wstring_to_utf8(elem->list_items[elem->list_selected_idx]);
            }
        }
        return "";
    }

    bool has_element(const string& id) {
        return find_element_by_id(id) != nullptr;
    }

    void refresh_elements() {
        for (auto& elem : elements) {
            if (!elem.template_text.empty()) {
                elem.text = elem.template_text;
                unpack_cached_vars(elem.text);
            }
        }
        request_redraw();
    }

    bool is_window_active() {
#if defined(_WIN32)
        return g_hwnd_main != NULL && IsWindow(g_hwnd_main);
#elif defined(__linux__)
        extern bool linux_is_window_open();
        return linux_is_window_open();
#else
        return false;
#endif
    }

    void bind_synth(const string& target_id, const string& waveform, double freq_hz, int duration_ms, double volume) {
        if (target_id == "all" || target_id == "buttons" || target_id.empty()) {
            g_default_btn_has_synth = true;
            g_default_btn_synth_wave = waveform;
            g_default_btn_synth_freq = freq_hz;
            g_default_btn_synth_dur = duration_ms;
            g_default_btn_synth_vol = volume;
            for (auto& elem : elements) {
                if (elem.type == "button") {
                    elem.has_click_synth = true;
                    elem.click_synth_wave = waveform;
                    elem.click_synth_freq = freq_hz;
                    elem.click_synth_dur = duration_ms;
                    elem.click_synth_vol = volume;
                }
            }
        } else {
            for (auto& elem : elements) {
                if (elem.id == target_id) {
                    elem.has_click_synth = true;
                    elem.click_synth_wave = waveform;
                    elem.click_synth_freq = freq_hz;
                    elem.click_synth_dur = duration_ms;
                    elem.click_synth_vol = volume;
                }
            }
        }
    }

    void bind_sound(const string& target_id, const string& filepath) {
        if (target_id == "all" || target_id == "buttons" || target_id.empty()) {
            g_default_btn_has_sound_file = true;
            g_default_btn_sound_file = filepath;
            for (auto& elem : elements) {
                if (elem.type == "button") {
                    elem.has_click_sound_file = true;
                    elem.click_sound_file = filepath;
                }
            }
        } else {
            for (auto& elem : elements) {
                if (elem.id == target_id) {
                    elem.has_click_sound_file = true;
                    elem.click_sound_file = filepath;
                }
            }
        }
    }

    void set_vm_callback_runner(VMCallbackRunner runner) {
        g_vm_callback_runner = runner;
    }

    void add_timer(int interval_ms, uint32_t callback_ip) {
        TimerEntry te;
        te.interval_ms = interval_ms;
        te.callback_ip = callback_ip;
        te.last_tick = grass_get_ticks_ms();
        g_window_timers.push_back(te);
#if defined(_WIN32)
        if (g_hwnd_main && IsWindow(g_hwnd_main)) {
            sync_render_timer(g_hwnd_main);
        }
#endif
    }

    void set_native_on_click(void (*fn)(void)) {
        if (last_idx >= 0 && last_idx < (int)elements.size()) {
            elements[last_idx].native_on_click = fn;
        }
    }

    void set_native_on_change(void (*fn)(void)) {
        if (last_idx >= 0 && last_idx < (int)elements.size()) {
            elements[last_idx].native_on_change = fn;
        }
    }

    void add_native_timer(int interval_ms, void (*fn)(void)) {
        TimerEntry te;
        te.interval_ms = interval_ms;
        te.native_callback = fn;
        te.last_tick = grass_get_ticks_ms();
        g_window_timers.push_back(te);
#if defined(_WIN32)
        if (g_hwnd_main && IsWindow(g_hwnd_main)) {
            sync_render_timer(g_hwnd_main);
        }
#endif
    }

    void invalidate_backdrop_cache() {
        if (g_current_renderer == &g_gpu_vdpp_renderer) {
            g_gpu_vdpp_renderer.invalidate_backdrop();
        }
    }

#if defined(_WIN32)
    static void draw_header_overlay(Graphics& graphics, const GuiRenderState& state, int cw, bool draw_bg) {
        if (!state.is_modern_frameless || state.header_style == HeaderStyle::None) return;

        REAL hH = (REAL)state.header_bar_height;
        RectF hRect(0, 0, (REAL)cw, hH);

        if (draw_bg) {
            if (state.header_style == HeaderStyle::Emerald) {
                Color c1(255, 6, 78, 59);
                Color c2(255, 2, 44, 34);
                LinearGradientBrush emGrad(hRect, c1, c2, 90.0f);
                graphics.FillRectangle(&emGrad, hRect);
            } else if (state.header_style == HeaderStyle::Glass) {
                Color gTop(220, 30, 41, 59);
                Color gBot(190, 15, 23, 42);
                LinearGradientBrush glassGrad(hRect, gTop, gBot, 90.0f);
                graphics.FillRectangle(&glassGrad, hRect);
                Pen glassSpec(Color(70, 255, 255, 255), 1.0f);
                graphics.DrawLine(&glassSpec, 0.0f, 1.0f, (REAL)cw, 1.0f);
            } else {
                Color hCol = state.has_custom_header_color ?
                    Color(255, GetRValue(state.header_bg_color), GetGValue(state.header_bg_color), GetBValue(state.header_bg_color)) :
                    Color(255, 15, 23, 42);
                SolidBrush headerBrush(hCol);
                graphics.FillRectangle(&headerBrush, hRect);
            }
            Pen divPen(Color(160, 39, 39, 42), 1.0f);
            graphics.DrawLine(&divPen, 0.0f, hH, (REAL)cw, hH);
        }

        FontFamily hFontFam(L"Segoe UI");
        Gdiplus::Font hFont(&hFontFam, 12, FontStyleBold, UnitPixel);
        RectF layoutRect(0, 0, 10000.0f, (REAL)state.header_bar_height);
        RectF titleBounds;
        StringFormat sfmt(StringFormat::GenericTypographic());
        graphics.MeasureString(state.window_title.c_str(), -1, &hFont, layoutRect, &sfmt, &titleBounds);

        HeaderLayout hl = compute_header_layout(cw, titleBounds.Width);
        int cx = state.cursor_x;
        int cy = state.cursor_y;

        if (state.header_style == HeaderStyle::Dots || state.header_style == HeaderStyle::Minimal) {
            int dotY = (state.header_bar_height - 12) / 2;
            bool closeHover = (cy >= dotY - 2 && cy <= dotY + 14 && cx >= hl.dot_red_x - 2 && cx <= hl.dot_red_x + 14);
            bool minHover   = (cy >= dotY - 2 && cy <= dotY + 14 && cx >= hl.dot_yel_x - 2 && cx <= hl.dot_yel_x + 14);
            bool maxHover   = (cy >= dotY - 2 && cy <= dotY + 14 && cx >= hl.dot_grn_x - 2 && cx <= hl.dot_grn_x + 14);

            SolidBrush redDot(closeHover ? Color(255, 248, 113, 113) : Color(255, 239, 68, 68));
            SolidBrush yelDot(minHover ? Color(255, 251, 191, 36) : Color(255, 245, 158, 11));
            SolidBrush grnDot(maxHover ? Color(255, 52, 211, 153) : Color(255, 16, 185, 129));

            graphics.FillEllipse(&redDot, hl.dot_red_x, dotY, 12, 12);
            graphics.FillEllipse(&yelDot, hl.dot_yel_x, dotY, 12, 12);
            graphics.FillEllipse(&grnDot, hl.dot_grn_x, dotY, 12, 12);

            if (closeHover) {
                Pen symPen(Color(180, 0, 0, 0), 1.2f);
                graphics.DrawLine(&symPen, (REAL)hl.dot_red_x + 3.0f, (REAL)dotY + 3.0f, (REAL)hl.dot_red_x + 9.0f, (REAL)dotY + 9.0f);
                graphics.DrawLine(&symPen, (REAL)hl.dot_red_x + 9.0f, (REAL)dotY + 3.0f, (REAL)hl.dot_red_x + 3.0f, (REAL)dotY + 9.0f);
            }
            if (minHover) {
                Pen symPen(Color(180, 0, 0, 0), 1.2f);
                graphics.DrawLine(&symPen, (REAL)hl.dot_yel_x + 3.0f, (REAL)dotY + 6.0f, (REAL)hl.dot_yel_x + 9.0f, (REAL)dotY + 6.0f);
            }
            if (maxHover) {
                Pen symPen(Color(180, 0, 0, 0), 1.2f);
                if (state.is_maximized) {
                    graphics.DrawLine(&symPen, (REAL)hl.dot_grn_x + 3.0f, (REAL)dotY + 6.0f, (REAL)hl.dot_grn_x + 9.0f, (REAL)dotY + 6.0f);
                } else {
                    graphics.DrawLine(&symPen, (REAL)hl.dot_grn_x + 3.0f, (REAL)dotY + 6.0f, (REAL)hl.dot_grn_x + 9.0f, (REAL)dotY + 6.0f);
                    graphics.DrawLine(&symPen, (REAL)hl.dot_grn_x + 6.0f, (REAL)dotY + 3.0f, (REAL)hl.dot_grn_x + 6.0f, (REAL)dotY + 9.0f);
                }
            }

            SolidBrush hTxtBrush(Color(255, GetRValue(state.header_txt_color), GetGValue(state.header_txt_color), GetBValue(state.header_txt_color)));
            graphics.DrawString(state.window_title.c_str(), -1, &hFont, PointF(hl.title_x, (REAL)((state.header_bar_height - 16) / 2)), &hTxtBrush);
        } else {
            if (hl.resolved_pos == "right") {
                SolidBrush dotBrush(Color(255, 34, 197, 94));
                graphics.FillEllipse(&dotBrush, 16, (state.header_bar_height - 9) / 2, 9, 9);
            }

            SolidBrush hTxtBrush(Color(255, GetRValue(state.header_txt_color), GetGValue(state.header_txt_color), GetBValue(state.header_txt_color)));
            graphics.DrawString(state.window_title.c_str(), -1, &hFont, PointF(hl.title_x, (REAL)((state.header_bar_height - 16) / 2)), &hTxtBrush);

            if (state.header_buttons_mode != "none") {
                REAL minMidY = (REAL)(state.header_bar_height / 2);

                bool minHov = (cy >= hl.btn_y && cy <= hl.btn_y + hl.btn_h && cx >= hl.min_btn_x && cx <= hl.min_btn_x + hl.btn_size_w);
                if (minHov) {
                    GraphicsPath minP;
                    MakeRoundedRectPath(minP, (REAL)hl.min_btn_x, (REAL)hl.btn_y, (REAL)hl.btn_size_w, (REAL)hl.btn_h, 6.0f);
                    SolidBrush hMin(Color(60, 255, 255, 255));
                    graphics.FillPath(&hMin, &minP);
                }
                Pen ctrlPen(minHov ? Color(255, 255, 255, 255) : Color(255, 161, 161, 170), 2.0f);
                graphics.DrawLine(&ctrlPen, (REAL)hl.min_btn_x + 11.0f, minMidY, (REAL)hl.min_btn_x + 25.0f, minMidY);

                bool maxHov = (cy >= hl.btn_y && cy <= hl.btn_y + hl.btn_h && cx >= hl.max_btn_x && cx <= hl.max_btn_x + hl.btn_size_w);
                if (maxHov) {
                    GraphicsPath maxP;
                    MakeRoundedRectPath(maxP, (REAL)hl.max_btn_x, (REAL)hl.btn_y, (REAL)hl.btn_size_w, (REAL)hl.btn_h, 6.0f);
                    SolidBrush hMax(Color(60, 255, 255, 255));
                    graphics.FillPath(&hMax, &maxP);
                }
                Pen maxPen(maxHov ? Color(255, 255, 255, 255) : Color(255, 161, 161, 170), 1.5f);
                REAL maxMidX = (REAL)hl.max_btn_x + (REAL)hl.btn_size_w / 2.0f;
                if (state.is_maximized) {
                    graphics.DrawRectangle(&maxPen, maxMidX - 4.0f, minMidY - 6.0f, 9.0f, 9.0f);
                    graphics.DrawRectangle(&maxPen, maxMidX - 6.0f, minMidY - 4.0f, 9.0f, 9.0f);
                } else {
                    graphics.DrawRectangle(&maxPen, maxMidX - 5.0f, minMidY - 5.0f, 10.0f, 10.0f);
                }

                bool closeHov = (cy >= hl.btn_y && cy <= hl.btn_y + hl.btn_h && cx >= hl.cls_btn_x && cx <= hl.cls_btn_x + hl.btn_size_w);
                if (closeHov) {
                    GraphicsPath clsP;
                    MakeRoundedRectPath(clsP, (REAL)hl.cls_btn_x, (REAL)hl.btn_y, (REAL)hl.btn_size_w, (REAL)hl.btn_h, 6.0f);
                    SolidBrush hClose(Color(230, 239, 68, 68));
                    graphics.FillPath(&hClose, &clsP);
                }
                Pen clsPen(closeHov ? Color(255, 255, 255, 255) : Color(255, 161, 161, 170), 2.0f);
                REAL cMidX = (REAL)hl.cls_btn_x + (REAL)hl.btn_size_w / 2.0f;
                graphics.DrawLine(&clsPen, cMidX - 5.0f, minMidY - 5.0f, cMidX + 5.0f, minMidY + 5.0f);
                graphics.DrawLine(&clsPen, cMidX + 5.0f, minMidY - 5.0f, cMidX - 5.0f, minMidY + 5.0f);
            }
        }
    }

    static void draw_tooltip_overlay(Graphics& graphics, const GuiRenderState& state, int cw, int ch) {
        if (state.hovered_tooltip.empty()) return;
        graphics.ResetClip();
        FontFamily ttFamily(L"Segoe UI");
        Gdiplus::Font ttFont(&ttFamily, 12.0f, FontStyleRegular, UnitPixel);
        RectF layoutRect(0, 0, 300.0f, 100.0f);
        RectF boundRect;
        graphics.MeasureString(state.hovered_tooltip.c_str(), -1, &ttFont, layoutRect, NULL, &boundRect);

        REAL ttPadX = 8.0f;
        REAL ttPadY = 5.0f;
        REAL ttW = boundRect.Width + ttPadX * 2.0f;
        REAL ttH = boundRect.Height + ttPadY * 2.0f;
        REAL ttX = (REAL)state.tooltip_x + 12.0f;
        REAL ttY = (REAL)state.tooltip_y + 16.0f;
        if (ttX + ttW > (REAL)cw - 6.0f) ttX = (REAL)cw - ttW - 6.0f;
        if (ttY + ttH > (REAL)ch - 6.0f) ttY = (REAL)state.tooltip_y - ttH - 6.0f;
        if (ttX < 6.0f) ttX = 6.0f;
        if (ttY < 6.0f) ttY = 6.0f;

        GraphicsPath ttPath;
        MakeRoundedRectPath(ttPath, ttX, ttY, ttW, ttH, 4.0f);
        SolidBrush ttBg(Color(240, 24, 24, 27));
        graphics.FillPath(&ttBg, &ttPath);
        Pen ttBorder(Color(255, 63, 63, 70), 1.0f);
        graphics.DrawPath(&ttBorder, &ttPath);

        SolidBrush ttTxt(Color(255, 244, 244, 245));
        graphics.DrawString(state.hovered_tooltip.c_str(), -1, &ttFont, PointF(ttX + ttPadX, ttY + ttPadY), &ttTxt);
    }
#endif

    void render_gpu_text_and_media_overlay(const GuiRenderState& state, uint32_t* bgra_pixels, int width, int height) {
#if defined(_WIN32)
        if (!bgra_pixels || width <= 0 || height <= 0) return;
        Bitmap bmp(width, height, width * 4, PixelFormat32bppPARGB, (BYTE*)bgra_pixels);
        Graphics graphics(&bmp);
        graphics.SetSmoothingMode(SmoothingMode::SmoothingModeHighQuality);
        graphics.SetTextRenderingHint(TextRenderingHint::TextRenderingHintAntiAliasGridFit);
        graphics.SetInterpolationMode(InterpolationMode::InterpolationModeHighQualityBicubic);
        graphics.SetPixelOffsetMode(PixelOffsetMode::PixelOffsetModeHighQuality);

        GraphicsPath winPath;
        if (state.app_border_radius > 0) {
            MakeRoundedRectPath(winPath, 0, 0, (REAL)width, (REAL)height, (REAL)state.app_border_radius);
            graphics.SetClip(&winPath);
        }

        draw_header_overlay(graphics, state, width, false);

        if (state.elements) {
            for (const auto& elem : *state.elements) {
                if (!is_element_visible_in_state(elem, state.active_tab)) continue;

                REAL ex = (REAL)elem.x;
                REAL ey = (REAL)elem.y;
                REAL ew = (REAL)elem.w;
                REAL eh = (REAL)elem.h;
                REAL er = (REAL)elem.radius;

                if (elem.animated && elem.anim_type == "pulse") {
                    float pScale = 1.0f + 0.03f * sinf(elem.pulse_phase);
                    REAL oldW = ew, oldH = eh;
                    ew *= pScale; eh *= pScale;
                    ex -= (ew - oldW) * 0.5f;
                    ey -= (eh - oldH) * 0.5f;
                }

                bool applied_25d = false;
                bool has_parent_25d = (elem.parent_idx >= 0 && elem.parent_idx < (int)state.elements->size() &&
                                       (*state.elements)[elem.parent_idx].has_25d_transform());
                if ((elem.has_25d_transform() || has_parent_25d) && ew > 1.0f && eh > 1.0f) {
                    UI25DQuad q = compute_element_25d_quad(elem, state.elements);
                    PointF dst[3] = {
                        PointF(q.sx[0], q.sy[0]),
                        PointF(q.sx[1], q.sy[1]),
                        PointF(q.sx[3], q.sy[3])
                    };
                    Gdiplus::Matrix m25(RectF(ex, ey, ew, eh), dst);
                    graphics.SetTransform(&m25);
                    applied_25d = true;
                }

                if (elem.type == "button") {
                    FontFamily fontFamily(elem.f_style.c_str());
                    Gdiplus::Font font(&fontFamily, (REAL)elem.f_size, elem.font_bold ? FontStyleBold : FontStyleRegular, UnitPixel);
                    SolidBrush textBrush(Color(255, GetRValue(elem.txt_color), GetGValue(elem.txt_color), GetBValue(elem.txt_color)));
                    StringFormat format;
                    format.SetAlignment(StringAlignmentCenter);
                    format.SetLineAlignment(StringAlignmentCenter);
                    RectF textRect(ex + (REAL)elem.pad, ey + (elem.is_pressed ? 1.0f : 0.0f), ew - (REAL)(elem.pad * 2), eh);
                    graphics.DrawString(elem.text.c_str(), -1, &font, textRect, &format, &textBrush);
                } else if (elem.type == "enter") {
                    FontFamily fontFamily(elem.f_style.c_str());
                    Gdiplus::Font font(&fontFamily, (REAL)elem.f_size, elem.font_bold ? FontStyleBold : FontStyleRegular, UnitPixel);
                    REAL padX = (REAL)max(10, elem.pad);
                    REAL textX = ex + padX;
                    REAL textY = ey + (eh - (REAL)elem.f_size) / 2.0f - 1.0f;

                    StringFormat sfmt(StringFormat::GenericTypographic());
                    sfmt.SetFormatFlags(sfmt.GetFormatFlags() | StringFormatFlagsMeasureTrailingSpaces | StringFormatFlagsNoFitBlackBox);

                    if (elem.text.empty() && !elem.placeholder.empty()) {
                        SolidBrush phBrush(Color(255, GetRValue(elem.placeholder_color), GetGValue(elem.placeholder_color), GetBValue(elem.placeholder_color)));
                        graphics.DrawString(elem.placeholder.c_str(), -1, &font, PointF(textX, textY), &sfmt, &phBrush);
                    } else if (!elem.text.empty()) {
                        SolidBrush valBrush(Color(255, GetRValue(elem.txt_color), GetGValue(elem.txt_color), GetBValue(elem.txt_color)));
                        graphics.DrawString(elem.text.c_str(), -1, &font, PointF(textX, textY), &sfmt, &valBrush);
                    }

                    if (elem.is_focused) {
                        REAL caretX = textX;
                        if (elem.caret_pos > 0 && !elem.text.empty()) {
                            wstring prefix = elem.text.substr(0, elem.caret_pos);
                            RectF layoutRect(0, 0, 10000.0f, eh);
                            RectF boundingBox;
                            graphics.MeasureString(prefix.c_str(), -1, &font, layoutRect, &sfmt, &boundingBox);
                            caretX += boundingBox.Width + 2.0f;
                        } else {
                            caretX += 1.0f;
                        }
                        float pulse = (sinf(state.caret_pulse_phase) * 0.5f + 0.5f);
                        BYTE caret_a = (BYTE)(80 + 175 * pulse);
                        Pen caretGlow(Color((BYTE)(caret_a / 4), 34, 197, 94), 4.0f);
                        graphics.DrawLine(&caretGlow, caretX, textY, caretX, textY + (REAL)elem.f_size + 2.0f);
                        Pen caretPen(Color(caret_a, 34, 197, 94), 2.0f);
                        graphics.DrawLine(&caretPen, caretX, textY, caretX, textY + (REAL)elem.f_size + 2.0f);
                    }
                } else if (elem.type == "label" || elem.type == "clock") {
                    BYTE a = elem.is_glass ? 220 : (BYTE)elem.alpha;
                    FontFamily fontFamily(elem.f_style.c_str());
                    Gdiplus::Font font(&fontFamily, (REAL)elem.f_size, elem.font_bold ? FontStyleBold : FontStyleRegular, UnitPixel);
                    SolidBrush textBrush(Color(a, GetRValue(elem.txt_color), GetGValue(elem.txt_color), GetBValue(elem.txt_color)));
                    StringFormat format;
                    if (elem.align == 1) format.SetAlignment(StringAlignmentCenter);
                    else if (elem.align == 3) format.SetAlignment(StringAlignmentFar);
                    else format.SetAlignment(StringAlignmentNear);
                    format.SetLineAlignment(StringAlignmentCenter);
                    RectF rectF(ex + (REAL)elem.pad, ey, ew - (REAL)(elem.pad * 2), eh);
                    graphics.DrawString(elem.text.c_str(), -1, &font, rectF, &format, &textBrush);
                } else if (elem.type == "progress") {
                    double pVal = max(0.0, min(100.0, elem.progress_val));
                    wstring pText = elem.text.empty() ? (to_wstring((int)pVal) + L"%") : elem.text;
                    FontFamily fontFamily(elem.f_style.c_str());
                    Gdiplus::Font font(&fontFamily, (REAL)elem.f_size, FontStyleBold, UnitPixel);
                    SolidBrush textBrush(Color(255, GetRValue(elem.txt_color), GetGValue(elem.txt_color), GetBValue(elem.txt_color)));
                    StringFormat format;
                    format.SetAlignment(StringAlignmentCenter);
                    format.SetLineAlignment(StringAlignmentCenter);
                    graphics.DrawString(pText.c_str(), -1, &font, RectF(ex, ey, ew, eh), &format, &textBrush);
                } else if (elem.type == "checkbox") {
                    REAL box_sz = 18.0f;
                    REAL box_x = ex;
                    REAL box_y = ey + (eh - box_sz) / 2.0f;
                    GraphicsPath boxPath;
                    MakeRoundedRectPath(boxPath, box_x, box_y, box_sz, box_sz, 4.0f);
                    SolidBrush boxBg(elem.is_checked ? Color(255, 22, 163, 74) : Color(255, 24, 24, 27));
                    graphics.FillPath(&boxBg, &boxPath);
                    Pen boxPen(elem.is_checked ? Color(255, 34, 197, 94) : Color(255, 63, 63, 70), 1.5f);
                    graphics.DrawPath(&boxPen, &boxPath);
                    if (elem.is_checked) {
                        Pen checkPen(Color(255, 255, 255, 255), 2.2f);
                        graphics.DrawLine(&checkPen, box_x + 3.5f, box_y + 9.0f, box_x + 7.5f, box_y + 13.5f);
                        graphics.DrawLine(&checkPen, box_x + 7.5f, box_y + 13.5f, box_x + 14.5f, box_y + 4.5f);
                    }
                    FontFamily fontFamily(elem.f_style.c_str());
                    Gdiplus::Font font(&fontFamily, (REAL)elem.f_size, FontStyleRegular, UnitPixel);
                    SolidBrush textBrush(Color(255, GetRValue(elem.txt_color), GetGValue(elem.txt_color), GetBValue(elem.txt_color)));
                    StringFormat sfmt;
                    sfmt.SetLineAlignment(StringAlignmentCenter);
                    RectF txtRect(ex + box_sz + 8.0f, ey, ew - box_sz - 8.0f, eh);
                    graphics.DrawString(elem.text.c_str(), -1, &font, txtRect, &sfmt, &textBrush);
                } else if (elem.type == "list") {
                    GraphicsPath lPath;
                    MakeRoundedRectPath(lPath, ex, ey, ew, eh, er);
                    graphics.SetClip(&lPath);
                    int item_h = 24;
                    FontFamily fontFamily(elem.f_style.c_str());
                    Gdiplus::Font font(&fontFamily, (REAL)elem.f_size, FontStyleRegular, UnitPixel);
                    for (size_t li = 0; li < elem.list_items.size(); ++li) {
                        REAL iy = ey + 4.0f + (REAL)(li * item_h) - (REAL)elem.list_scroll_y;
                        if (iy + item_h < ey || iy > ey + eh) continue;
                        bool is_sel = ((int)li == elem.list_selected_idx);
                        if (is_sel) {
                            SolidBrush selBrush(Color(255, 22, 101, 52));
                            graphics.FillRectangle(&selBrush, ex + 4.0f, iy, ew - 8.0f, (REAL)item_h);
                        }
                        SolidBrush itmBrush(is_sel ? Color(255, 255, 255, 255) : Color(255, 212, 212, 216));
                        StringFormat sfmt;
                        sfmt.SetLineAlignment(StringAlignmentCenter);
                        RectF itmRect(ex + 10.0f, iy, ew - 20.0f, (REAL)item_h);
                        graphics.DrawString(elem.list_items[li].c_str(), -1, &font, itmRect, &sfmt, &itmBrush);
                    }
                    graphics.ResetClip();
                    if (state.app_border_radius > 0) graphics.SetClip(&winPath);
                } else if (elem.type == "icon" || elem.type == "svg") {
                    if (!elem.media_path.empty()) {
                        size_t dot = elem.media_path.find_last_of(L".");
                        wstring ext = (dot != wstring::npos) ? elem.media_path.substr(dot + 1) : L"";
                        transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
                        if (ext == L"svg") {
                            RenderSVG(graphics, elem.media_path, ex, ey, ew, eh);
                        } else {
                            Image img(elem.media_path.c_str());
                            if (img.GetLastStatus() == Ok) {
                                graphics.DrawImage(&img, ex, ey, ew, eh);
                            }
                        }
                    }
                }
                if (applied_25d) {
                    graphics.ResetTransform();
                }
            }
        }

        draw_tooltip_overlay(graphics, state, width, height);
#elif defined(__linux__)
        if (!bgra_pixels || width <= 0 || height <= 0) return;
        if (state.elements) {
            for (const auto& elem : *state.elements) {
                if (!is_element_visible_in_state(elem, state.active_tab)) continue;
                uint8_t tr = GetRValue(elem.txt_color), tg = GetGValue(elem.txt_color), tb = GetBValue(elem.txt_color);
                uint8_t ta = (uint8_t)max(0, min(255, elem.alpha));
                if (elem.type == "button") {
                    lnx_draw_text(bgra_pixels, width, height, elem.text, elem.x + elem.pad, elem.y,
                                  elem.w - elem.pad * 2, elem.h, elem.f_size, elem.font_bold, tr, tg, tb, ta, 1, 1);
                } else if (elem.type == "label" || elem.type == "clock") {
                    int ha = (elem.align == 1) ? 1 : ((elem.align == 3) ? 2 : 0);
                    lnx_draw_text(bgra_pixels, width, height, elem.text, elem.x + elem.pad, elem.y,
                                  elem.w - elem.pad * 2, elem.h, elem.f_size, elem.font_bold, tr, tg, tb, ta, ha, 1);
                } else if (elem.type == "enter") {
                    int padX = max(10, elem.pad);
                    const wstring& txt = elem.text.empty() ? elem.placeholder : elem.text;
                    lnx_draw_text(bgra_pixels, width, height, txt, elem.x + padX, elem.y,
                                  elem.w - padX * 2, elem.h, elem.f_size, elem.font_bold, tr, tg, tb, 255, 0, 1);
                }
            }
        }
#else
        (void)state; (void)bgra_pixels; (void)width; (void)height;
#endif
    }

    static Vec3f v3_sub(Vec3f a, Vec3f b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
    static float v3_dot(Vec3f a, Vec3f b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    static Vec3f v3_cross(Vec3f a, Vec3f b) {
        return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
    }
    static Vec3f v3_norm(Vec3f a) {
        float l = sqrtf(a.x * a.x + a.y * a.y + a.z * a.z);
        if (l < 1e-6f) return { 0.0f, 1.0f, 0.0f };
        return { a.x / l, a.y / l, a.z / l };
    }

    void render_legacy_frame_internal(const GuiRenderState& state, void* native_paint_ctx) {
        if (state.active_surface_mode == SurfaceMode::Freestanding) {
            int cw = max(1, state.width);
            int ch = max(1, state.height);
            size_t total_px = (size_t)cw * (size_t)ch;

            static std::vector<uint32_t> s_prev_pixels;
            static int s_prev_w = 0;
            static int s_prev_h = 0;
            static uint64_t s_prev_blur_hash = 0;
            static std::vector<uint32_t> s_cached_blurred_bg;

            auto pack_rgb = [](uint8_t r, uint8_t g, uint8_t b) -> uint32_t {
                return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
            };
            auto blend_px = [](uint32_t dst, uint8_t sr, uint8_t sg, uint8_t sb, uint8_t a) -> uint32_t {
                if (a >= 255) return 0xFF000000u | ((uint32_t)sr << 16) | ((uint32_t)sg << 8) | (uint32_t)sb;
                if (a == 0) return dst;
                uint32_t dr = (dst >> 16) & 0xFF;
                uint32_t dg = (dst >> 8) & 0xFF;
                uint32_t db = dst & 0xFF;
                uint32_t inv = 255u - (uint32_t)a;
                uint32_t rr = (sr * (uint32_t)a + dr * inv) / 255u;
                uint32_t gg = (sg * (uint32_t)a + dg * inv) / 255u;
                uint32_t bb = (sb * (uint32_t)a + db * inv) / 255u;
                return 0xFF000000u | (rr << 16) | (gg << 8) | bb;
            };
            auto box_blur_region = [](std::vector<uint32_t>& buf, int bw, int bh,
                                      int rx, int ry, int rw, int rh, int radius, int passes) {
                if (radius < 1 || rw <= 0 || rh <= 0) return;
                int x0 = max(0, rx), y0 = max(0, ry);
                int x1 = min(bw, rx + rw), y1 = min(bh, ry + rh);
                if (x0 >= x1 || y0 >= y1) return;
                int r = min(radius, 24);
                std::vector<uint32_t> tmp((size_t)(x1 - x0) * (size_t)(y1 - y0));
                int span_w = x1 - x0;
                int span_h = y1 - y0;
                int actual_passes = max(1, min(passes, 4));
                for (int p = 0; p < actual_passes; ++p) {
                    // Горизонтальный проход
                    for (int y = 0; y < span_h; ++y) {
                        uint32_t sr = 0, sg = 0, sb = 0, cnt = 0;
                        int gy = y0 + y;
                        for (int kx = -r; kx <= r; ++kx) {
                            int sx = min(x1 - 1, max(x0, x0 + kx));
                            uint32_t c = buf[(size_t)gy * (size_t)bw + (size_t)sx];
                            sr += (c >> 16) & 0xFF; sg += (c >> 8) & 0xFF; sb += c & 0xFF; cnt++;
                        }
                        for (int x = 0; x < span_w; ++x) {
                            tmp[(size_t)y * (size_t)span_w + (size_t)x] =
                                0xFF000000u | ((sr / cnt) << 16) | ((sg / cnt) << 8) | (sb / cnt);
                            int out_x = max(x0, x0 + x - r);
                            int in_x  = min(x1 - 1, x0 + x + r + 1);
                            uint32_t co = buf[(size_t)gy * (size_t)bw + (size_t)out_x];
                            uint32_t ci = buf[(size_t)gy * (size_t)bw + (size_t)in_x];
                            sr = sr - ((co >> 16) & 0xFF) + ((ci >> 16) & 0xFF);
                            sg = sg - ((co >> 8) & 0xFF) + ((ci >> 8) & 0xFF);
                            sb = sb - (co & 0xFF) + (ci & 0xFF);
                        }
                    }
                    // Вертикальный проход
                    for (int x = 0; x < span_w; ++x) {
                        uint32_t sr = 0, sg = 0, sb = 0, cnt = 0;
                        for (int ky = -r; ky <= r; ++ky) {
                            int sy = min(span_h - 1, max(0, ky));
                            uint32_t c = tmp[(size_t)sy * (size_t)span_w + (size_t)x];
                            sr += (c >> 16) & 0xFF; sg += (c >> 8) & 0xFF; sb += c & 0xFF; cnt++;
                        }
                        for (int y = 0; y < span_h; ++y) {
                            buf[(size_t)(y0 + y) * (size_t)bw + (size_t)(x0 + x)] =
                                0xFF000000u | ((sr / cnt) << 16) | ((sg / cnt) << 8) | (sb / cnt);
                            int out_y = max(0, y - r);
                            int in_y  = min(span_h - 1, y + r + 1);
                            uint32_t co = tmp[(size_t)out_y * (size_t)span_w + (size_t)x];
                            uint32_t ci = tmp[(size_t)in_y * (size_t)span_w + (size_t)x];
                            sr = sr - ((co >> 16) & 0xFF) + ((ci >> 16) & 0xFF);
                            sg = sg - ((co >> 8) & 0xFF) + ((ci >> 8) & 0xFF);
                            sb = sb - (co & 0xFF) + (ci & 0xFF);
                        }
                    }
                }
            };

            auto inside_rounded_rect = [](int px, int py, int rx, int ry, int rw, int rh, int rad) -> bool {
                if (rad <= 0) return (px >= rx && px < rx + rw && py >= ry && py < ry + rh);
                int r = min(rad, min(rw / 2, rh / 2));
                int cx = rx + rw / 2;
                int cy = ry + rh / 2;
                int qx = abs(px - cx) - (rw / 2 - r);
                int qy = abs(py - cy) - (rh / 2 - r);
                if (qx <= 0 || qy <= 0) return true;
                return (qx * qx + qy * qy) <= r * r;
            };

            GrassHAL::g_software_fb.init(cw, ch, pack_rgb(GetRValue(state.bg_color), GetGValue(state.bg_color), GetBValue(state.bg_color)));
            auto& fb = GrassHAL::g_software_fb.pixels;

            // Кэшированный размытый фон для !vd++! / baremetal
            uint64_t blur_hash = 1469598103934665603ULL;
            auto mix_hash = [&](uint64_t v) { blur_hash ^= v; blur_hash *= 1099511628211ULL; };
            mix_hash((uint64_t)cw); mix_hash((uint64_t)ch);
            mix_hash((uint64_t)state.bg_color);
            mix_hash((uint64_t)(state.window_blur.blur_radius * 10.0f));
            mix_hash((uint64_t)state.window_blur.blur_passes);
            mix_hash((uint64_t)state.window_blur.tint_r << 24 | ((uint64_t)state.window_blur.tint_g << 16) |
                     ((uint64_t)state.window_blur.tint_b << 8) | (uint64_t)state.window_blur.tint_a);
            mix_hash((uint64_t)(state.window_blur.has_tint ? 1 : 0));

            if (blur_hash != s_prev_blur_hash || s_cached_blurred_bg.size() != total_px) {
                s_cached_blurred_bg.resize(total_px);
                uint8_t br = GetRValue(state.bg_color), bg_c = GetGValue(state.bg_color), bb = GetBValue(state.bg_color);
                for (int y = 0; y < ch; ++y) {
                    uint8_t grad_r = (uint8_t)min(255, (int)br + (y * 12) / max(1, ch));
                    uint8_t grad_g = (uint8_t)min(255, (int)bg_c + (y * 16) / max(1, ch));
                    uint8_t grad_b = (uint8_t)min(255, (int)bb + (y * 24) / max(1, ch));
                    uint32_t row_col = pack_rgb(grad_r, grad_g, grad_b);
                    for (int x = 0; x < cw; ++x) {
                        s_cached_blurred_bg[(size_t)y * (size_t)cw + (size_t)x] = row_col;
                    }
                }
                if (state.window_blur.blur_radius > 0.5f) {
                    box_blur_region(s_cached_blurred_bg, cw, ch, 0, 0, cw, ch,
                                    (int)state.window_blur.blur_radius, state.window_blur.blur_passes);
                }
                if (state.window_blur.has_tint && state.window_blur.tint_a > 0) {
                    for (size_t i = 0; i < total_px; ++i) {
                        s_cached_blurred_bg[i] = blend_px(s_cached_blurred_bg[i],
                            state.window_blur.tint_r, state.window_blur.tint_g,
                            state.window_blur.tint_b, state.window_blur.tint_a);
                    }
                }
                s_prev_blur_hash = blur_hash;
            }
            std::copy(s_cached_blurred_bg.begin(), s_cached_blurred_bg.end(), fb.begin());

            // Отрисовка контейнеров (panel, card), 2.5D виджетов, scene3d Z-buffer и backdrop-blur
            if (state.elements) {
                static std::vector<float> s_soft_zbuf;
                auto draw_scene3d_soft = [&](const UIElement& elem, const Scene3DData& sc) {
                    int x0 = max(0, elem.x), y0 = max(0, elem.y);
                    int x1 = min(cw, elem.x + elem.w), y1 = min(ch, elem.y + elem.h);
                    if (x0 >= x1 || y0 >= y1 || elem.w <= 0 || elem.h <= 0) return;

                    if (s_soft_zbuf.size() != total_px) s_soft_zbuf.assign(total_px, 1e9f);
                    for (int y = y0; y < y1; ++y) {
                        float t = (float)(y - elem.y) / (float)max(1, elem.h);
                        uint8_t sr = (uint8_t)(sc.sky_top_r * (1.0f - t) + sc.sky_bot_r * t);
                        uint8_t sg = (uint8_t)(sc.sky_top_g * (1.0f - t) + sc.sky_bot_g * t);
                        uint8_t sb = (uint8_t)(sc.sky_top_b * (1.0f - t) + sc.sky_bot_b * t);
                        uint32_t sky_px = pack_rgb(sr, sg, sb);
                        size_t row = (size_t)y * (size_t)cw;
                        for (int x = x0; x < x1; ++x) {
                            s_soft_zbuf[row + (size_t)x] = 1e9f;
                            if (inside_rounded_rect(x, y, elem.x, elem.y, elem.w, elem.h, elem.radius)) {
                                fb[row + (size_t)x] = sky_px;
                            }
                        }
                    }

                    Mat4f view = build_view_matrix(sc.camera.pos, sc.camera.look, { 0.0f, 1.0f, 0.0f });
                    Mat4f proj = build_proj_matrix(sc.camera.fov, (float)elem.w / (float)elem.h, sc.camera.near_z, sc.camera.far_z);
                    Mat4f vp = mat4_mul(proj, view);
                    Vec3f sunL = v3_norm({ -sc.sun.dir.x, -sc.sun.dir.y, -sc.sun.dir.z });

                    auto draw_wire_line = [&](float xA, float yA, float zA, float xB, float yB, float zB, uint32_t col) {
                        int steps = max(1, (int)max(fabsf(xB - xA), fabsf(yB - yA)));
                        steps = min(steps, 1024);
                        for (int s = 0; s <= steps; ++s) {
                            float ft = (float)s / (float)steps;
                            int px = (int)(xA + (xB - xA) * ft);
                            int py = (int)(yA + (yB - yA) * ft);
                            float pz = zA + (zB - zA) * ft;
                            if (px >= x0 && px < x1 && py >= y0 && py < y1 && inside_rounded_rect(px, py, elem.x, elem.y, elem.w, elem.h, elem.radius)) {
                                size_t idx = (size_t)py * (size_t)cw + (size_t)px;
                                if (pz <= s_soft_zbuf[idx] + 0.002f) {
                                    s_soft_zbuf[idx] = pz;
                                    fb[idx] = col;
                                }
                            }
                        }
                    };

                    auto render_soft_obj = [&](const Scene3DObject& obj) {
                        const MeshData3D& mesh = get_or_build_mesh(obj.kind, obj.mesh_path);
                        if (mesh.vertices.empty() || mesh.indices.empty()) return;
                        Mat4f model = build_object_matrix(obj);
                        Mat4f mvp = mat4_mul(vp, model);

                        struct XVert { float sx, sy, sz, wp[3]; float r, g, b; bool valid; };
                        std::vector<XVert> xverts(mesh.vertices.size());
                        for (size_t vi = 0; vi < mesh.vertices.size(); ++vi) {
                            const auto& mv = mesh.vertices[vi];
                            float cp[4], wp[4];
                            transform_point4(mvp, mv.px, mv.py, mv.pz, 1.0f, cp);
                            if (cp[3] <= 0.05f) { xverts[vi].valid = false; continue; }
                            transform_point4(model, mv.px, mv.py, mv.pz, 1.0f, wp);
                            float wn4[4];
                            transform_point4(model, mv.nx, mv.ny, mv.nz, 0.0f, wn4);
                            Vec3f N = v3_norm({ wn4[0], wn4[1], wn4[2] });
                            Vec3f V = v3_norm({ sc.camera.pos.x - wp[0], sc.camera.pos.y - wp[1], sc.camera.pos.z - wp[2] });

                            float br = obj.r / 255.0f, bg_f = obj.g / 255.0f, bb_f = obj.b / 255.0f;
                            float lr = br * (sc.amb_r / 255.0f) * sc.amb_intensity;
                            float lg = bg_f * (sc.amb_g / 255.0f) * sc.amb_intensity;
                            float lb = bb_f * (sc.amb_b / 255.0f) * sc.amb_intensity;

                            float ndl_s = max(0.0f, v3_dot(N, sunL));
                            if (ndl_s > 0.0f) {
                                Vec3f H = v3_norm({ sunL.x + V.x, sunL.y + V.y, sunL.z + V.z });
                                float sp = powf(max(0.0f, v3_dot(N, H)), 24.0f) * (0.25f + 0.6f * obj.metal);
                                lr += (br * ndl_s + sp) * (sc.sun.r / 255.0f) * sc.sun.intensity;
                                lg += (bg_f * ndl_s + sp) * (sc.sun.g / 255.0f) * sc.sun.intensity;
                                lb += (bb_f * ndl_s + sp) * (sc.sun.b / 255.0f) * sc.sun.intensity;
                            }
                            for (size_t li = 0; li < sc.lights.size() && li < 8; ++li) {
                                const auto& l = sc.lights[li];
                                Vec3f d = { l.pos.x - wp[0], l.pos.y - wp[1], l.pos.z - wp[2] };
                                float dist = sqrtf(v3_dot(d, d));
                                if (dist < l.range) {
                                    float att = 1.0f - dist / max(0.1f, l.range); att *= att;
                                    Vec3f L = { d.x / max(0.001f, dist), d.y / max(0.001f, dist), d.z / max(0.001f, dist) };
                                    float ndl = max(0.0f, v3_dot(N, L));
                                    lr += br * ndl * (l.r / 255.0f) * l.intensity * att;
                                    lg += bg_f * ndl * (l.g / 255.0f) * l.intensity * att;
                                    lb += bb_f * ndl * (l.b / 255.0f) * l.intensity * att;
                                }
                            }
                            lr += (obj.emit_r / 255.0f) * obj.emit_power;
                            lg += (obj.emit_g / 255.0f) * obj.emit_power;
                            lb += (obj.emit_b / 255.0f) * obj.emit_power;

                            if (sc.has_fog) {
                                float cd = sqrtf((sc.camera.pos.x - wp[0]) * (sc.camera.pos.x - wp[0]) +
                                                 (sc.camera.pos.y - wp[1]) * (sc.camera.pos.y - wp[1]) +
                                                 (sc.camera.pos.z - wp[2]) * (sc.camera.pos.z - wp[2]));
                                float ft = max(0.0f, min(1.0f, (cd - sc.fog_start) / max(0.1f, sc.fog_end - sc.fog_start)));
                                lr = lr * (1.0f - ft) + (sc.fog_r / 255.0f) * ft;
                                lg = lg * (1.0f - ft) + (sc.fog_g / 255.0f) * ft;
                                lb = lb * (1.0f - ft) + (sc.fog_b / 255.0f) * ft;
                            }
                            float ndcX = cp[0] / cp[3], ndcY = cp[1] / cp[3], ndcZ = cp[2] / cp[3];
                            xverts[vi].sx = elem.x + (ndcX * 0.5f + 0.5f) * elem.w;
                            xverts[vi].sy = elem.y + (0.5f - ndcY * 0.5f) * elem.h;
                            xverts[vi].sz = ndcZ;
                            xverts[vi].r = max(0.0f, min(1.0f, lr));
                            xverts[vi].g = max(0.0f, min(1.0f, lg));
                            xverts[vi].b = max(0.0f, min(1.0f, lb));
                            xverts[vi].valid = (ndcZ >= 0.0f && ndcZ <= 1.0f);
                        }

                        uint8_t oa = obj.is_glass3d ? (uint8_t)max(20, min(240, (int)(obj.glass_opacity * 255.0f))) : obj.a;
                        for (size_t ii = 0; ii + 2 < mesh.indices.size(); ii += 3) {
                            const XVert& v0 = xverts[mesh.indices[ii]];
                            const XVert& v1 = xverts[mesh.indices[ii + 1]];
                            const XVert& v2 = xverts[mesh.indices[ii + 2]];
                            if (!v0.valid || !v1.valid || !v2.valid) continue;
                            if (obj.wireframe) {
                                uint32_t wc = pack_rgb((uint8_t)(v0.r * 255.0f), (uint8_t)(v0.g * 255.0f), (uint8_t)(v0.b * 255.0f));
                                draw_wire_line(v0.sx, v0.sy, v0.sz, v1.sx, v1.sy, v1.sz, wc);
                                draw_wire_line(v1.sx, v1.sy, v1.sz, v2.sx, v2.sy, v2.sz, wc);
                                draw_wire_line(v2.sx, v2.sy, v2.sz, v0.sx, v0.sy, v0.sz, wc);
                                continue;
                            }
                            float area = (v1.sx - v0.sx) * (v2.sy - v0.sy) - (v1.sy - v0.sy) * (v2.sx - v0.sx);
                            if (fabsf(area) < 0.01f) continue;
                            float invA = 1.0f / area;
                            int minX = max(x0, (int)floorf(min(v0.sx, min(v1.sx, v2.sx))));
                            int maxX = min(x1 - 1, (int)ceilf(max(v0.sx, max(v1.sx, v2.sx))));
                            int minY = max(y0, (int)floorf(min(v0.sy, min(v1.sy, v2.sy))));
                            int maxY = min(y1 - 1, (int)ceilf(max(v0.sy, max(v1.sy, v2.sy))));
                            for (int py = minY; py <= maxY; ++py) {
                                for (int px = minX; px <= maxX; ++px) {
                                    float fx = px + 0.5f, fy = py + 0.5f;
                                    float w0 = ((v1.sx - fx) * (v2.sy - fy) - (v1.sy - fy) * (v2.sx - fx)) * invA;
                                    float w1 = ((v2.sx - fx) * (v0.sy - fy) - (v2.sy - fy) * (v0.sx - fx)) * invA;
                                    float w2 = 1.0f - w0 - w1;
                                    if (w0 < -0.001f || w1 < -0.001f || w2 < -0.001f) continue;
                                    if (!inside_rounded_rect(px, py, elem.x, elem.y, elem.w, elem.h, elem.radius)) continue;
                                    float pz = w0 * v0.sz + w1 * v1.sz + w2 * v2.sz;
                                    size_t idx = (size_t)py * (size_t)cw + (size_t)px;
                                    if (pz >= s_soft_zbuf[idx]) continue;
                                    if (!obj.is_glass3d) s_soft_zbuf[idx] = pz;
                                    uint8_t cr = (uint8_t)((w0 * v0.r + w1 * v1.r + w2 * v2.r) * 255.0f);
                                    uint8_t cg = (uint8_t)((w0 * v0.g + w1 * v1.g + w2 * v2.g) * 255.0f);
                                    uint8_t cb_u = (uint8_t)((w0 * v0.b + w1 * v1.b + w2 * v2.b) * 255.0f);
                                    fb[idx] = (oa < 255) ? blend_px(fb[idx], cr, cg, cb_u, oa) : pack_rgb(cr, cg, cb_u);
                                }
                            }
                        }
                    };
                    for (const auto& obj : sc.objects) if (obj.visible && !obj.is_glass3d) render_soft_obj(obj);
                    for (const auto& obj : sc.objects) if (obj.visible && obj.is_glass3d) render_soft_obj(obj);
                };

                auto draw_elem = [&](const UIElement& elem) {
                    if (elem.is_scene3d && state.scenes3d && elem.scene3d_index >= 0 &&
                        elem.scene3d_index < (int)state.scenes3d->size()) {
                        draw_scene3d_soft(elem, (*state.scenes3d)[elem.scene3d_index]);
                        return;
                    }
                    bool use_25d = elem.has_25d_transform() || (elem.parent_idx >= 0 && elem.parent_idx < (int)state.elements->size() &&
                                   (*state.elements)[elem.parent_idx].has_25d_transform());
                    UI25DQuad q25{};
                    int x0 = max(0, elem.x), y0 = max(0, elem.y);
                    int x1 = min(cw, elem.x + elem.w), y1 = min(ch, elem.y + elem.h);
                    if (use_25d) {
                        q25 = compute_element_25d_quad(elem, state.elements);
                        float mnX = min(min(q25.sx[0], q25.sx[1]), min(q25.sx[2], q25.sx[3]));
                        float mxX = max(max(q25.sx[0], q25.sx[1]), max(q25.sx[2], q25.sx[3]));
                        float mnY = min(min(q25.sy[0], q25.sy[1]), min(q25.sy[2], q25.sy[3]));
                        float mxY = max(max(q25.sy[0], q25.sy[1]), max(q25.sy[2], q25.sy[3]));
                        x0 = max(0, (int)floorf(mnX)); y0 = max(0, (int)floorf(mnY));
                        x1 = min(cw, (int)ceilf(mxX)); y1 = min(ch, (int)ceilf(mxY));
                    }
                    if (x0 >= x1 || y0 >= y1) return;

                    if (elem.backdrop_blur > 0.5f) {
                        box_blur_region(fb, cw, ch, x0, y0, x1 - x0, y1 - y0,
                                        max(1, (int)(elem.backdrop_blur * 0.5f)), 2);
                    }

                    uint8_t fill_r = elem.has_blur_tint ? elem.blur_tint_r : GetRValue(elem.btn_color);
                    uint8_t fill_g = elem.has_blur_tint ? elem.blur_tint_g : GetGValue(elem.btn_color);
                    uint8_t fill_b = elem.has_blur_tint ? elem.blur_tint_b : GetBValue(elem.btn_color);
                    uint8_t fill_a = elem.has_blur_tint ? elem.blur_tint_a : elem.bg_alpha;
                    if (elem.is_container && !elem.has_custom_btn_color && !elem.has_blur_tint) {
                        fill_r = 22; fill_g = 27; fill_b = 34; fill_a = (elem.backdrop_blur > 0.5f) ? 160 : 220;
                    }
                    if (elem.type == "label" && !elem.has_custom_btn_color) {
                        fill_a = 0;
                    }

                    for (int y = y0; y < y1; ++y) {
                        for (int x = x0; x < x1; ++x) {
                            if (use_25d) {
                                if (!point_in_25d_quad((float)x + 0.5f, (float)y + 0.5f, q25)) continue;
                            } else {
                                if (!inside_rounded_rect(x, y, elem.x, elem.y, elem.w, elem.h, elem.radius)) continue;
                            }
                            size_t idx = (size_t)y * (size_t)cw + (size_t)x;
                            if (fill_a > 0) {
                                fb[idx] = blend_px(fb[idx], fill_r, fill_g, fill_b, fill_a);
                            }
                            if (elem.has_border && elem.border_width > 0 && !use_25d) {
                                bool on_edge = (x - elem.x < elem.border_width) || (elem.x + elem.w - 1 - x < elem.border_width) ||
                                               (y - elem.y < elem.border_width) || (elem.y + elem.h - 1 - y < elem.border_width);
                                if (on_edge) {
                                    fb[idx] = pack_rgb(GetRValue(elem.border_color), GetGValue(elem.border_color), GetBValue(elem.border_color));
                                }
                            }
                        }
                    }

                    if (elem.type == "progress") {
                        double pct = max(0.0, min(100.0, elem.progress_val)) / 100.0;
                        int fw = (int)((x1 - x0) * pct);
                        for (int y = y0; y < y1; ++y) {
                            for (int x = x0; x < min(x1, x0 + fw); ++x) {
                                fb[(size_t)y * (size_t)cw + (size_t)x] = pack_rgb(34, 197, 94);
                            }
                        }
                    } else if (elem.type == "slider") {
                        double span = max(0.0001, elem.slider_max - elem.slider_min);
                        double pct = max(0.0, min(1.0, (elem.slider_val - elem.slider_min) / span));
                        int kx = x0 + (int)((x1 - x0 - 12) * pct);
                        int ky = y0 + max(0, (y1 - y0 - 12) / 2);
                        for (int y = ky; y < min(y1, ky + 12); ++y) {
                            for (int x = kx; x < min(x1, kx + 12); ++x) {
                                fb[(size_t)y * (size_t)cw + (size_t)x] = pack_rgb(244, 244, 245);
                            }
                        }
                    } else if (elem.type == "checkbox" && elem.is_checked) {
                        int pad = 4;
                        for (int y = y0 + pad; y < y1 - pad; ++y) {
                            for (int x = x0 + pad; x < x1 - pad; ++x) {
                                fb[(size_t)y * (size_t)cw + (size_t)x] = pack_rgb(34, 197, 94);
                            }
                        }
                    }
                };

                for (const auto& elem : *state.elements) {
                    if (!is_element_visible_in_state(elem, state.active_tab)) continue;
                    if (elem.is_container) draw_elem(elem);
                }
                for (const auto& elem : *state.elements) {
                    if (!is_element_visible_in_state(elem, state.active_tab)) continue;
                    if (!elem.is_container) draw_elem(elem);
                }
            }

            // Отслеживание изменённых областей (Dirty Rectangles)
            bool full_dirty = (s_prev_w != cw || s_prev_h != ch || s_prev_pixels.size() != total_px);
            int d_min_x = cw, d_min_y = ch, d_max_x = -1, d_max_y = -1;
            if (full_dirty) {
                d_min_x = 0; d_min_y = 0; d_max_x = cw - 1; d_max_y = ch - 1;
            } else {
                for (int y = 0; y < ch; ++y) {
                    size_t row = (size_t)y * (size_t)cw;
                    for (int x = 0; x < cw; ++x) {
                        if (fb[row + (size_t)x] != s_prev_pixels[row + (size_t)x]) {
                            if (x < d_min_x) d_min_x = x;
                            if (x > d_max_x) d_max_x = x;
                            if (y < d_min_y) d_min_y = y;
                            if (y > d_max_y) d_max_y = y;
                        }
                    }
                }
            }

            size_t dirty_px = 0;
            bool mmio_writable = (state.freestanding_fb_addr != 0);
#if defined(_WIN32)
            if (mmio_writable) {
                MEMORY_BASIC_INFORMATION mbi = {};
                if (VirtualQuery((LPCVOID)(uintptr_t)state.freestanding_fb_addr, &mbi, sizeof(mbi)) == 0 ||
                    mbi.State != MEM_COMMIT || (mbi.Protect & PAGE_GUARD) != 0 ||
                    (mbi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_WRITECOPY)) == 0) {
                    mmio_writable = false;
                }
            }
#endif
            if (d_max_x >= d_min_x && d_max_y >= d_min_y) {
                for (int y = d_min_y; y <= d_max_y; ++y) {
                    size_t row = (size_t)y * (size_t)cw;
                    uint64_t row_addr = state.freestanding_fb_addr + (uint64_t)y * state.freestanding_fb_pitch;
                    for (int x = d_min_x; x <= d_max_x; ++x) {
                        uint32_t px = fb[row + (size_t)x];
                        if (full_dirty || px != s_prev_pixels[row + (size_t)x]) {
                            dirty_px++;
                            if (mmio_writable) {
                                GrassMMIO::write32(row_addr + (uint64_t)x * 4, px & 0x00FFFFFFu);
                            }
                        }
                    }
                }
            }

            s_prev_pixels = fb;
            s_prev_w = cw;
            s_prev_h = ch;

            std::cout << "[GrassGUI Freestanding]: Surface (" << cw << "x" << ch << ", blur="
                      << state.window_blur.blur_radius << ") updated " << dirty_px << " dirty pixels"
                      << (mmio_writable ? " -> MMIO 0x" : " -> SoftwareFB")
                      << (mmio_writable ? "" : "");
            if (mmio_writable) {
                std::cout << std::hex << state.freestanding_fb_addr << std::dec;
            }
            std::cout << ".\n";
            return;
        }

#if defined(_WIN32)
        HDC hdc = (HDC)native_paint_ctx;
        if (!hdc) return;
        int cw = max(1, state.width);
        int ch = max(1, state.height);

        HDC memDC = CreateCompatibleDC(hdc);
        BITMAPINFO bmi = {};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = cw;
        bmi.bmiHeader.biHeight = -ch;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = DIB_RGB_COLORS;

        void* pVirtualPixels = NULL;
        HBITMAP hBitmap = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &pVirtualPixels, NULL, 0);
        HBITMAP hOldBitmap = (HBITMAP)SelectObject(memDC, hBitmap);

        {
            Graphics graphics(memDC);
            graphics.SetSmoothingMode(SmoothingMode::SmoothingModeHighQuality);
            graphics.SetTextRenderingHint(TextRenderingHint::TextRenderingHintClearTypeGridFit);
            graphics.SetInterpolationMode(InterpolationMode::InterpolationModeHighQualityBicubic);
            graphics.SetPixelOffsetMode(PixelOffsetMode::PixelOffsetModeHighQuality);

            GraphicsPath winPath;
            if (state.app_border_radius > 0) {
                MakeRoundedRectPath(winPath, 0, 0, (REAL)cw, (REAL)ch, (REAL)state.app_border_radius);
                graphics.SetClip(&winPath);
            }

            Gdiplus::Image* bgImg = (Gdiplus::Image*)state.bg_image_ptr;
            if (bgImg && bgImg->GetLastStatus() == Ok) {
                graphics.DrawImage(bgImg, 0, 0, cw, ch);
            } else {
                RectF bgRect(0, 0, (REAL)cw, (REAL)ch);
                Color topBg(255, min(255, GetRValue(state.bg_color) + 5), min(255, GetGValue(state.bg_color) + 5), min(255, GetBValue(state.bg_color) + 6));
                Color botBg(255, GetRValue(state.bg_color), GetGValue(state.bg_color), GetBValue(state.bg_color));
                LinearGradientBrush bgGrad(bgRect, topBg, botBg, 90.0f);
                graphics.FillRectangle(&bgGrad, bgRect);
            }

            if (state.particles_active && state.particles && !state.particles->empty()) {
                for (const auto& p : *state.particles) {
                    BYTE pa = (BYTE)max(0.0f, min(255.0f, p.alpha));
                    SolidBrush pBrush(Color(pa, GetRValue(state.particle_color), GetGValue(state.particle_color), GetBValue(state.particle_color)));
                    graphics.FillEllipse(&pBrush, p.x - p.size * 0.5f, p.y - p.size * 0.5f, p.size, p.size);
                }
            }

            draw_header_overlay(graphics, state, cw, true);

            if (state.elements) {
                for (const auto& elem : *state.elements) {
                    if (!is_element_visible_in_state(elem, state.active_tab)) continue;

                    REAL ex = (REAL)elem.x;
                    REAL ey = (REAL)elem.y;
                    REAL ew = (REAL)elem.w;
                    REAL eh = (REAL)elem.h;
                    REAL er = (REAL)elem.radius;

                    if (elem.animated && elem.anim_type == "pulse") {
                        float pScale = 1.0f + 0.03f * sinf(elem.pulse_phase);
                        REAL oldW = ew, oldH = eh;
                        ew *= pScale; eh *= pScale;
                        ex -= (ew - oldW) * 0.5f;
                        ey -= (eh - oldH) * 0.5f;
                    }

                    if (elem.has_shadow) {
                        DrawVDSoftShadow(graphics, ex, ey, ew, eh, er, elem.shadow_blur, elem.shadow_color);
                    }

                    if (elem.has_glow || (elem.animated && elem.anim_type == "glow")) {
                        int gRad = elem.glow_radius;
                        if (elem.animated && elem.anim_type == "glow") {
                            gRad = (int)(elem.glow_radius * (0.8f + 0.4f * sinf(elem.pulse_phase)));
                        }
                        DrawVDGlow(graphics, ex, ey, ew, eh, er, gRad, elem.glow_color);
                    }

                    GraphicsPath path;
                    MakeRoundedRectPath(path, ex, ey, ew, eh, er);

                    if (elem.is_container || elem.type == "panel" || elem.type == "card" || elem.type == "group") {
                        Color pCol = elem.has_blur_tint ?
                            Color(elem.blur_tint_a, elem.blur_tint_r, elem.blur_tint_g, elem.blur_tint_b) :
                            Color(elem.bg_alpha, GetRValue(elem.btn_color), GetGValue(elem.btn_color), GetBValue(elem.btn_color));
                        SolidBrush panelBg(pCol);
                        graphics.FillPath(&panelBg, &path);
                        Color bCol = elem.has_border ?
                            Color(255, GetRValue(elem.border_color), GetGValue(elem.border_color), GetBValue(elem.border_color)) :
                            Color(80, 255, 255, 255);
                        DrawSmoothRoundedBorder(graphics, ex, ey, ew, eh, er, (REAL)max(1, elem.border_width), bCol);
                    } else if (elem.type == "button") {
                        RectF bRect(ex, ey, ew, eh);
                        Color c1, c2;
                        if (elem.has_gradient) {
                            c1 = Color(255, GetRValue(elem.grad_color1), GetGValue(elem.grad_color1), GetBValue(elem.grad_color1));
                            c2 = Color(255, GetRValue(elem.grad_color2), GetGValue(elem.grad_color2), GetBValue(elem.grad_color2));
                        } else if (elem.has_custom_btn_color) {
                            c1 = Color(255, GetRValue(elem.btn_color), GetGValue(elem.btn_color), GetBValue(elem.btn_color));
                            c2 = Color(255, max(0, GetRValue(elem.btn_color) - 20), max(0, GetGValue(elem.btn_color) - 20), max(0, GetBValue(elem.btn_color) - 20));
                        } else {
                            c1 = Color(255, 34, 197, 94);
                            c2 = Color(255, 22, 163, 74);
                        }

                        if (elem.is_hovered) {
                            if (elem.has_hover_color) {
                                c1 = Color(255, GetRValue(elem.hover_color), GetGValue(elem.hover_color), GetBValue(elem.hover_color));
                                c2 = Color(255, max(0, GetRValue(elem.hover_color) - 15), max(0, GetGValue(elem.hover_color) - 15), max(0, GetBValue(elem.hover_color) - 15));
                            } else {
                                c1 = Color(255, min(255, c1.GetR() + 25), min(255, c1.GetG() + 25), min(255, c1.GetB() + 25));
                                c2 = Color(255, min(255, c2.GetR() + 25), min(255, c2.GetG() + 25), min(255, c2.GetB() + 25));
                            }
                            DrawVDGlow(graphics, ex, ey, ew, eh, er, 6, RGB(34, 197, 94));
                        }

                        if (elem.is_pressed) {
                            if (elem.has_active_color) {
                                c1 = Color(255, GetRValue(elem.active_color), GetGValue(elem.active_color), GetBValue(elem.active_color));
                                c2 = c1;
                            } else {
                                c1 = Color(255, max(0, c1.GetR() - 30), max(0, c1.GetG() - 30), max(0, c1.GetB() - 30));
                                c2 = Color(255, max(0, c2.GetR() - 30), max(0, c2.GetG() - 30), max(0, c2.GetB() - 30));
                            }
                        }

                        LinearGradientBrush btnBrush(bRect, c1, c2, elem.grad_angle);
                        graphics.FillPath(&btnBrush, &path);

                        REAL bWidth = (REAL)max(1, elem.border_width);
                        Color bColor = elem.has_border ?
                            Color(255, GetRValue(elem.border_color), GetGValue(elem.border_color), GetBValue(elem.border_color)) :
                            (elem.is_hovered ? Color(90, 255, 255, 255) : Color(25, 255, 255, 255));
                        DrawSmoothRoundedBorder(graphics, ex, ey, ew, eh, er, bWidth, bColor);

                        FontFamily fontFamily(elem.f_style.c_str());
                        Gdiplus::Font font(&fontFamily, (REAL)elem.f_size, elem.font_bold ? FontStyleBold : FontStyleRegular, UnitPixel);
                        SolidBrush textBrush(Color(255, GetRValue(elem.txt_color), GetGValue(elem.txt_color), GetBValue(elem.txt_color)));
                        StringFormat format;
                        format.SetAlignment(StringAlignmentCenter);
                        format.SetLineAlignment(StringAlignmentCenter);
                        RectF textRect(ex + (REAL)elem.pad, ey + (elem.is_pressed ? 1.0f : 0.0f), ew - (REAL)(elem.pad * 2), eh);
                        graphics.DrawString(elem.text.c_str(), -1, &font, textRect, &format, &textBrush);
                    } else if (elem.type == "enter") {
                        SolidBrush inputBg(Color(255, 24, 24, 27));
                        graphics.FillPath(&inputBg, &path);

                        REAL bWidth = elem.is_focused ? 2.0f : (REAL)max(1, elem.border_width);
                        Color inBorder = elem.is_focused ? Color(255, 34, 197, 94) :
                            (elem.has_border ? Color(255, GetRValue(elem.border_color), GetGValue(elem.border_color), GetBValue(elem.border_color)) : Color(255, 63, 63, 70));
                        DrawSmoothRoundedBorder(graphics, ex, ey, ew, eh, er, bWidth, inBorder);

                        if (elem.is_focused) {
                            DrawVDGlow(graphics, ex, ey, ew, eh, er, 4, RGB(34, 197, 94));
                        }

                        FontFamily fontFamily(elem.f_style.c_str());
                        Gdiplus::Font font(&fontFamily, (REAL)elem.f_size, elem.font_bold ? FontStyleBold : FontStyleRegular, UnitPixel);
                        REAL padX = (REAL)max(10, elem.pad);
                        REAL textX = ex + padX;
                        REAL textY = ey + (eh - (REAL)elem.f_size) / 2.0f - 1.0f;

                        StringFormat sfmt(StringFormat::GenericTypographic());
                        sfmt.SetFormatFlags(sfmt.GetFormatFlags() | StringFormatFlagsMeasureTrailingSpaces | StringFormatFlagsNoFitBlackBox);

                        if (elem.text.empty() && !elem.placeholder.empty()) {
                            SolidBrush phBrush(Color(255, GetRValue(elem.placeholder_color), GetGValue(elem.placeholder_color), GetBValue(elem.placeholder_color)));
                            graphics.DrawString(elem.placeholder.c_str(), -1, &font, PointF(textX, textY), &sfmt, &phBrush);
                        } else if (!elem.text.empty()) {
                            SolidBrush valBrush(Color(255, GetRValue(elem.txt_color), GetGValue(elem.txt_color), GetBValue(elem.txt_color)));
                            graphics.DrawString(elem.text.c_str(), -1, &font, PointF(textX, textY), &sfmt, &valBrush);
                        }

                        if (elem.is_focused) {
                            REAL caretX = textX;
                            if (elem.caret_pos > 0 && !elem.text.empty()) {
                                wstring prefix = elem.text.substr(0, elem.caret_pos);
                                RectF layoutRect(0, 0, 10000.0f, eh);
                                RectF boundingBox;
                                graphics.MeasureString(prefix.c_str(), -1, &font, layoutRect, &sfmt, &boundingBox);
                                caretX += boundingBox.Width + 2.0f;
                            } else {
                                caretX += 1.0f;
                            }
                            float pulse = (sinf(state.caret_pulse_phase) * 0.5f + 0.5f);
                            BYTE caret_a = (BYTE)(80 + 175 * pulse);
                            Pen caretGlow(Color((BYTE)(caret_a / 4), 34, 197, 94), 4.0f);
                            graphics.DrawLine(&caretGlow, caretX, textY, caretX, textY + (REAL)elem.f_size + 2.0f);
                            Pen caretPen(Color(caret_a, 34, 197, 94), 2.0f);
                            graphics.DrawLine(&caretPen, caretX, textY, caretX, textY + (REAL)elem.f_size + 2.0f);
                        }
                    } else if (elem.type == "label" || elem.type == "clock") {
                        BYTE a = elem.is_glass ? 140 : (BYTE)elem.alpha;
                        if (elem.has_custom_btn_color || elem.is_glass || elem.radius > 0) {
                            Color cardBg = elem.is_glass ?
                                Color(90, GetRValue(elem.btn_color), GetGValue(elem.btn_color), GetBValue(elem.btn_color)) :
                                Color(220, GetRValue(elem.btn_color), GetGValue(elem.btn_color), GetBValue(elem.btn_color));
                            SolidBrush cardBrush(cardBg);
                            graphics.FillPath(&cardBrush, &path);

                            if (elem.has_border || elem.border_width > 0) {
                                Color cardBorder = elem.has_border ?
                                    Color(255, GetRValue(elem.border_color), GetGValue(elem.border_color), GetBValue(elem.border_color)) :
                                    Color(elem.is_glass ? 70 : 180, 39, 39, 42);
                                DrawSmoothRoundedBorder(graphics, ex, ey, ew, eh, er, (REAL)max(1, elem.border_width), cardBorder);
                            }
                        }

                        FontFamily fontFamily(elem.f_style.c_str());
                        Gdiplus::Font font(&fontFamily, (REAL)elem.f_size, elem.font_bold ? FontStyleBold : FontStyleRegular, UnitPixel);
                        SolidBrush textBrush(Color(a, GetRValue(elem.txt_color), GetGValue(elem.txt_color), GetBValue(elem.txt_color)));
                        StringFormat format;
                        if (elem.align == 1) format.SetAlignment(StringAlignmentCenter);
                        else if (elem.align == 3) format.SetAlignment(StringAlignmentFar);
                        else format.SetAlignment(StringAlignmentNear);
                        format.SetLineAlignment(StringAlignmentCenter);
                        RectF rectF(ex + (REAL)elem.pad, ey, ew - (REAL)(elem.pad * 2), eh);
                        graphics.DrawString(elem.text.c_str(), -1, &font, rectF, &format, &textBrush);
                    } else if (elem.type == "progress") {
                        SolidBrush progBg(Color(255, 24, 24, 27));
                        graphics.FillPath(&progBg, &path);
                        double pVal = max(0.0, min(100.0, elem.progress_val));
                        REAL fill_w = ew * (REAL)(pVal / 100.0);
                        if (fill_w > 2.0f) {
                            GraphicsPath fillPath;
                            MakeRoundedRectPath(fillPath, ex, ey, fill_w, eh, er);
                            Color c1 = elem.has_gradient ?
                                Color(255, GetRValue(elem.grad_color1), GetGValue(elem.grad_color1), GetBValue(elem.grad_color1)) :
                                Color(255, 34, 197, 94);
                            Color c2 = elem.has_gradient ?
                                Color(255, GetRValue(elem.grad_color2), GetGValue(elem.grad_color2), GetBValue(elem.grad_color2)) :
                                Color(255, 22, 163, 74);
                            LinearGradientBrush fillBrush(RectF(ex, ey, fill_w, eh), c1, c2, elem.has_gradient ? elem.grad_angle : 90.0f);
                            graphics.FillPath(&fillBrush, &fillPath);
                        }
                        Color inBorder = elem.has_border ?
                            Color(255, GetRValue(elem.border_color), GetGValue(elem.border_color), GetBValue(elem.border_color)) : Color(255, 63, 63, 70);
                        DrawSmoothRoundedBorder(graphics, ex, ey, ew, eh, er, (REAL)max(1, elem.border_width), inBorder);

                        wstring pText = elem.text.empty() ? (to_wstring((int)pVal) + L"%") : elem.text;
                        FontFamily fontFamily(elem.f_style.c_str());
                        Gdiplus::Font font(&fontFamily, (REAL)elem.f_size, FontStyleBold, UnitPixel);
                        SolidBrush textBrush(Color(255, GetRValue(elem.txt_color), GetGValue(elem.txt_color), GetBValue(elem.txt_color)));
                        StringFormat format;
                        format.SetAlignment(StringAlignmentCenter);
                        format.SetLineAlignment(StringAlignmentCenter);
                        graphics.DrawString(pText.c_str(), -1, &font, RectF(ex, ey, ew, eh), &format, &textBrush);
                    } else if (elem.type == "slider") {
                        REAL track_y = ey + eh / 2.0f;
                        REAL track_h = 6.0f;
                        GraphicsPath trackPath;
                        MakeRoundedRectPath(trackPath, ex, track_y - track_h / 2.0f, ew, track_h, 3.0f);
                        SolidBrush trackBg(Color(255, 39, 39, 42));
                        graphics.FillPath(&trackBg, &trackPath);

                        float pct = (elem.slider_max > elem.slider_min) ? (float)((elem.slider_val - elem.slider_min) / (elem.slider_max - elem.slider_min)) : 0.0f;
                        pct = max(0.0f, min(1.0f, pct));
                        REAL fill_w = ew * pct;
                        if (fill_w > 1.0f) {
                            GraphicsPath fillTrack;
                            MakeRoundedRectPath(fillTrack, ex, track_y - track_h / 2.0f, fill_w, track_h, 3.0f);
                            SolidBrush fillBrush(Color(255, 34, 197, 94));
                            graphics.FillPath(&fillBrush, &fillTrack);
                        }
                        REAL thumb_r = 9.0f;
                        REAL thumb_x = ex + fill_w;
                        SolidBrush thumbBrush(Color(255, 244, 244, 245));
                        graphics.FillEllipse(&thumbBrush, thumb_x - thumb_r, track_y - thumb_r, thumb_r * 2.0f, thumb_r * 2.0f);
                        Pen thumbPen(Color(255, 34, 197, 94), 2.0f);
                        graphics.DrawEllipse(&thumbPen, thumb_x - thumb_r, track_y - thumb_r, thumb_r * 2.0f, thumb_r * 2.0f);
                    } else if (elem.type == "checkbox") {
                        REAL box_sz = 18.0f;
                        REAL box_x = ex;
                        REAL box_y = ey + (eh - box_sz) / 2.0f;
                        GraphicsPath boxPath;
                        MakeRoundedRectPath(boxPath, box_x, box_y, box_sz, box_sz, 4.0f);
                        SolidBrush boxBg(elem.is_checked ? Color(255, 22, 163, 74) : Color(255, 24, 24, 27));
                        graphics.FillPath(&boxBg, &boxPath);
                        Pen boxPen(elem.is_checked ? Color(255, 34, 197, 94) : Color(255, 63, 63, 70), 1.5f);
                        graphics.DrawPath(&boxPen, &boxPath);
                        if (elem.is_checked) {
                            Pen checkPen(Color(255, 255, 255, 255), 2.2f);
                            graphics.DrawLine(&checkPen, box_x + 3.5f, box_y + 9.0f, box_x + 7.5f, box_y + 13.5f);
                            graphics.DrawLine(&checkPen, box_x + 7.5f, box_y + 13.5f, box_x + 14.5f, box_y + 4.5f);
                        }
                        FontFamily fontFamily(elem.f_style.c_str());
                        Gdiplus::Font font(&fontFamily, (REAL)elem.f_size, FontStyleRegular, UnitPixel);
                        SolidBrush textBrush(Color(255, GetRValue(elem.txt_color), GetGValue(elem.txt_color), GetBValue(elem.txt_color)));
                        StringFormat sfmt;
                        sfmt.SetLineAlignment(StringAlignmentCenter);
                        RectF txtRect(ex + box_sz + 8.0f, ey, ew - box_sz - 8.0f, eh);
                        graphics.DrawString(elem.text.c_str(), -1, &font, txtRect, &sfmt, &textBrush);
                    } else if (elem.type == "list") {
                        SolidBrush listBg(Color(255, 18, 18, 22));
                        graphics.FillPath(&listBg, &path);
                        DrawSmoothRoundedBorder(graphics, ex, ey, ew, eh, er, 1.0f, Color(255, 39, 39, 42));
                        graphics.SetClip(&path);
                        int item_h = 24;
                        FontFamily fontFamily(elem.f_style.c_str());
                        Gdiplus::Font font(&fontFamily, (REAL)elem.f_size, FontStyleRegular, UnitPixel);
                        for (size_t li = 0; li < elem.list_items.size(); ++li) {
                            REAL iy = ey + 4.0f + (REAL)(li * item_h) - (REAL)elem.list_scroll_y;
                            if (iy + item_h < ey || iy > ey + eh) continue;
                            bool is_sel = ((int)li == elem.list_selected_idx);
                            if (is_sel) {
                                SolidBrush selBrush(Color(255, 22, 101, 52));
                                graphics.FillRectangle(&selBrush, ex + 4.0f, iy, ew - 8.0f, (REAL)item_h);
                            }
                            SolidBrush itmBrush(is_sel ? Color(255, 255, 255, 255) : Color(255, 212, 212, 216));
                            StringFormat sfmt;
                            sfmt.SetLineAlignment(StringAlignmentCenter);
                            RectF itmRect(ex + 10.0f, iy, ew - 20.0f, (REAL)item_h);
                            graphics.DrawString(elem.list_items[li].c_str(), -1, &font, itmRect, &sfmt, &itmBrush);
                        }
                        graphics.ResetClip();
                    } else if (elem.type == "icon" || elem.type == "svg") {
                        if (!elem.media_path.empty()) {
                            size_t dot = elem.media_path.find_last_of(L".");
                            wstring ext = (dot != wstring::npos) ? elem.media_path.substr(dot + 1) : L"";
                            transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
                            if (ext == L"svg") {
                                RenderSVG(graphics, elem.media_path, ex, ey, ew, eh);
                            } else {
                                Image img(elem.media_path.c_str());
                                if (img.GetLastStatus() == Ok) {
                                    graphics.DrawImage(&img, ex, ey, ew, eh);
                                }
                            }
                        }
                    }
                }
            }

            if (state.win_border_width > 0) {
                graphics.ResetClip();
                Color wbColor(255, GetRValue(state.win_border_color), GetGValue(state.win_border_color), GetBValue(state.win_border_color));
                DrawSmoothRoundedBorder(graphics, 0, 0, (REAL)cw, (REAL)ch, (REAL)state.app_border_radius, (REAL)state.win_border_width, wbColor);
            }

            draw_tooltip_overlay(graphics, state, cw, ch);
        }

        BitBlt(hdc, 0, 0, cw, ch, memDC, 0, 0, SRCCOPY);
        SelectObject(memDC, hOldBitmap);
        DeleteObject(hBitmap);
        DeleteDC(memDC);
#elif defined(__linux__)
        if (native_paint_ctx) {
            lnx_render_software_frame(state, static_cast<uint32_t*>(native_paint_ctx), max(1, state.width), max(1, state.height));
        }
#else
        (void)native_paint_ctx;
        std::cout << "[GrassGUI]: Visual surface active in Linux console/freestanding mode: " << wstring_to_utf8(state.window_title) << "\n";
        std::cout << "[GrassGUI]: Canvas: " << state.width << "x" << state.height << " px | "
                  << (state.elements ? state.elements->size() : 0) << " UI elements.\n";
        if (state.elements) {
            for (const auto& elem : *state.elements) {
                std::cout << "  - (" << elem.type << ") '" << wstring_to_utf8(elem.text) << "' at "
                          << elem.x << "," << elem.y << " size " << elem.w << "x" << elem.h << "\n";
            }
        }
#endif
    }

    // --- Общие 3D математические утилиты, генераторы мешей, OBJ-загрузчик и императивное API ---

    Mat4f mat4_identity() {
        Mat4f r{};
        r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
        return r;
    }

    Mat4f mat4_mul(const Mat4f& a, const Mat4f& b) {
        Mat4f r{};
        for (int row = 0; row < 4; ++row) {
            for (int col = 0; col < 4; ++col) {
                r.m[row * 4 + col] =
                    a.m[row * 4 + 0] * b.m[0 * 4 + col] +
                    a.m[row * 4 + 1] * b.m[1 * 4 + col] +
                    a.m[row * 4 + 2] * b.m[2 * 4 + col] +
                    a.m[row * 4 + 3] * b.m[3 * 4 + col];
            }
        }
        return r;
    }

    void transform_point4(const Mat4f& m, float x, float y, float z, float w, float out[4]) {
        for (int i = 0; i < 4; ++i) {
            out[i] = m.m[i * 4 + 0] * x + m.m[i * 4 + 1] * y + m.m[i * 4 + 2] * z + m.m[i * 4 + 3] * w;
        }
    }

    Mat4f build_object_matrix(const Scene3DObject& obj) {
        constexpr float kD2R = 3.1415926535f / 180.0f;
        float cx = cosf(obj.rot.x * kD2R), sx = sinf(obj.rot.x * kD2R);
        float cy = cosf(obj.rot.y * kD2R), sy = sinf(obj.rot.y * kD2R);
        float cz = cosf(obj.rot.z * kD2R), sz = sinf(obj.rot.z * kD2R);

        Mat4f rx = mat4_identity(); rx.m[5] = cx; rx.m[6] = -sx; rx.m[9] = sx; rx.m[10] = cx;
        Mat4f ry = mat4_identity(); ry.m[0] = cy; ry.m[2] = sy; ry.m[8] = -sy; ry.m[10] = cy;
        Mat4f rz = mat4_identity(); rz.m[0] = cz; rz.m[1] = -sz; rz.m[4] = sz; rz.m[5] = cz;
        Mat4f rot = mat4_mul(rz, mat4_mul(ry, rx));

        Mat4f sc = mat4_identity();
        sc.m[0] = obj.scale.x; sc.m[5] = obj.scale.y; sc.m[10] = obj.scale.z;

        Mat4f tr = mat4_identity();
        tr.m[3] = obj.pos.x; tr.m[7] = obj.pos.y; tr.m[11] = obj.pos.z;
        return mat4_mul(tr, mat4_mul(rot, sc));
    }

    Mat4f build_view_matrix(const Vec3f& eye, const Vec3f& target, const Vec3f& up) {
        Vec3f up_use = up;
        Vec3f zaxis = v3_norm(v3_sub(eye, target));
        if (fabsf(v3_dot(zaxis, v3_norm(up_use))) > 0.999f) {
            up_use = { 0.0f, 0.0f, 1.0f };
        }
        Vec3f xaxis = v3_norm(v3_cross(up_use, zaxis));
        Vec3f yaxis = v3_cross(zaxis, xaxis);
        Mat4f v = mat4_identity();
        v.m[0] = xaxis.x; v.m[1] = xaxis.y; v.m[2] = xaxis.z; v.m[3] = -v3_dot(xaxis, eye);
        v.m[4] = yaxis.x; v.m[5] = yaxis.y; v.m[6] = yaxis.z; v.m[7] = -v3_dot(yaxis, eye);
        v.m[8] = zaxis.x; v.m[9] = zaxis.y; v.m[10] = zaxis.z; v.m[11] = -v3_dot(zaxis, eye);
        return v;
    }

    Mat4f build_proj_matrix(float fov_deg, float aspect, float zn, float zf) {
        float f = 1.0f / tanf(fov_deg * 0.5f * 3.1415926535f / 180.0f);
        float a = max(0.01f, aspect);
        float denom = zn - zf;
        if (fabsf(denom) < 1e-4f) denom = -1.0f;
        Mat4f p{};
        p.m[0] = f / a;
        p.m[5] = f;
        p.m[10] = zf / denom;
        p.m[11] = (zn * zf) / denom;
        p.m[14] = -1.0f;
        return p;
    }

    Mat4f build_ortho_matrix(float l, float r, float b, float t, float zn, float zf) {
        Mat4f o{};
        o.m[0] = 2.0f / max(0.001f, r - l);
        o.m[3] = -(r + l) / max(0.001f, r - l);
        o.m[5] = 2.0f / max(0.001f, t - b);
        o.m[7] = -(t + b) / max(0.001f, t - b);
        o.m[10] = -1.0f / max(0.001f, zf - zn);
        o.m[11] = -zn / max(0.001f, zf - zn);
        o.m[15] = 1.0f;
        return o;
    }

    static void finalize_mesh_bounds(MeshData3D& mesh) {
        if (mesh.vertices.empty()) {
            mesh.bbox_min = { -0.5f, -0.5f, -0.5f };
            mesh.bbox_max = { 0.5f, 0.5f, 0.5f };
            mesh.valid = false;
            return;
        }
        mesh.bbox_min = { 1e9f, 1e9f, 1e9f };
        mesh.bbox_max = { -1e9f, -1e9f, -1e9f };
        for (const auto& v : mesh.vertices) {
            mesh.bbox_min.x = min(mesh.bbox_min.x, v.px);
            mesh.bbox_min.y = min(mesh.bbox_min.y, v.py);
            mesh.bbox_min.z = min(mesh.bbox_min.z, v.pz);
            mesh.bbox_max.x = max(mesh.bbox_max.x, v.px);
            mesh.bbox_max.y = max(mesh.bbox_max.y, v.py);
            mesh.bbox_max.z = max(mesh.bbox_max.z, v.pz);
        }
        mesh.valid = true;
    }

    static MeshData3D build_cube_mesh() {
        MeshData3D m;
        struct Face { float nx, ny, nz; float v[4][5]; };
        static const Face faces[6] = {
            { 0, 0, 1,  { {-0.5f,-0.5f, 0.5f,0,1}, { 0.5f,-0.5f, 0.5f,1,1}, { 0.5f, 0.5f, 0.5f,1,0}, {-0.5f, 0.5f, 0.5f,0,0} } },
            { 0, 0,-1,  { { 0.5f,-0.5f,-0.5f,0,1}, {-0.5f,-0.5f,-0.5f,1,1}, {-0.5f, 0.5f,-0.5f,1,0}, { 0.5f, 0.5f,-0.5f,0,0} } },
            { 1, 0, 0,  { { 0.5f,-0.5f, 0.5f,0,1}, { 0.5f,-0.5f,-0.5f,1,1}, { 0.5f, 0.5f,-0.5f,1,0}, { 0.5f, 0.5f, 0.5f,0,0} } },
            {-1, 0, 0,  { {-0.5f,-0.5f,-0.5f,0,1}, {-0.5f,-0.5f, 0.5f,1,1}, {-0.5f, 0.5f, 0.5f,1,0}, {-0.5f, 0.5f,-0.5f,0,0} } },
            { 0, 1, 0,  { {-0.5f, 0.5f, 0.5f,0,1}, { 0.5f, 0.5f, 0.5f,1,1}, { 0.5f, 0.5f,-0.5f,1,0}, {-0.5f, 0.5f,-0.5f,0,0} } },
            { 0,-1, 0,  { {-0.5f,-0.5f,-0.5f,0,1}, { 0,-0.5f,-0.5f,1,1}, { 0.5f,-0.5f, 0.5f,1,0}, {-0.5f,-0.5f, 0.5f,0,0} } }
        };
        for (int f = 0; f < 6; ++f) {
            uint32_t base = (uint32_t)m.vertices.size();
            for (int i = 0; i < 4; ++i) {
                float px = (f == 5 && i == 1) ? 0.5f : faces[f].v[i][0];
                m.vertices.push_back({ px, faces[f].v[i][1], faces[f].v[i][2], faces[f].nx, faces[f].ny, faces[f].nz, faces[f].v[i][3], faces[f].v[i][4] });
            }
            m.indices.push_back(base); m.indices.push_back(base + 1); m.indices.push_back(base + 2);
            m.indices.push_back(base); m.indices.push_back(base + 2); m.indices.push_back(base + 3);
        }
        finalize_mesh_bounds(m);
        return m;
    }

    static MeshData3D build_plane_mesh() {
        MeshData3D m;
        m.vertices = {
            { -1.0f, 0.0f,  1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f },
            {  1.0f, 0.0f,  1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f },
            {  1.0f, 0.0f, -1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f },
            { -1.0f, 0.0f, -1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f }
        };
        m.indices = { 0, 1, 2, 0, 2, 3 };
        finalize_mesh_bounds(m);
        m.bbox_min.y = -0.02f; m.bbox_max.y = 0.02f;
        return m;
    }

    static MeshData3D build_sphere_mesh(int slices = 24, int stacks = 16) {
        MeshData3D m;
        constexpr float kPi = 3.1415926535f;
        for (int iy = 0; iy <= stacks; ++iy) {
            float v = (float)iy / (float)stacks;
            float phi = v * kPi;
            for (int ix = 0; ix <= slices; ++ix) {
                float u = (float)ix / (float)slices;
                float theta = u * 2.0f * kPi;
                float nx = sinf(phi) * cosf(theta);
                float ny = cosf(phi);
                float nz = sinf(phi) * sinf(theta);
                m.vertices.push_back({ nx * 0.5f, ny * 0.5f, nz * 0.5f, nx, ny, nz, u, v });
            }
        }
        int stride = slices + 1;
        for (int iy = 0; iy < stacks; ++iy) {
            for (int ix = 0; ix < slices; ++ix) {
                uint32_t a = (uint32_t)(iy * stride + ix);
                uint32_t b = a + 1;
                uint32_t c = a + stride;
                uint32_t d = c + 1;
                m.indices.push_back(a); m.indices.push_back(c); m.indices.push_back(b);
                m.indices.push_back(b); m.indices.push_back(c); m.indices.push_back(d);
            }
        }
        finalize_mesh_bounds(m);
        return m;
    }

    static MeshData3D build_cylinder_mesh(int segs = 24, bool is_cone = false) {
        MeshData3D m;
        constexpr float kPi = 3.1415926535f;
        float topR = is_cone ? 0.0f : 0.5f;
        float slopeY = is_cone ? 0.4472136f : 0.0f;
        float slopeXZ = is_cone ? 0.8944272f : 1.0f;
        // Side
        for (int i = 0; i <= segs; ++i) {
            float u = (float)i / (float)segs;
            float ang = u * 2.0f * kPi;
            float ca = cosf(ang), sa = sinf(ang);
            Vec3f n = v3_norm({ ca * slopeXZ, slopeY, sa * slopeXZ });
            m.vertices.push_back({ ca * 0.5f, -0.5f, sa * 0.5f, n.x, n.y, n.z, u, 1.0f });
            m.vertices.push_back({ ca * topR,  0.5f, sa * topR, n.x, n.y, n.z, u, 0.0f });
        }
        for (int i = 0; i < segs; ++i) {
            uint32_t b = (uint32_t)(i * 2);
            m.indices.push_back(b); m.indices.push_back(b + 1); m.indices.push_back(b + 2);
            m.indices.push_back(b + 2); m.indices.push_back(b + 1); m.indices.push_back(b + 3);
        }
        // Bottom cap
        uint32_t botC = (uint32_t)m.vertices.size();
        m.vertices.push_back({ 0.0f, -0.5f, 0.0f, 0.0f, -1.0f, 0.0f, 0.5f, 0.5f });
        for (int i = 0; i <= segs; ++i) {
            float ang = (float)i / (float)segs * 2.0f * kPi;
            m.vertices.push_back({ cosf(ang) * 0.5f, -0.5f, sinf(ang) * 0.5f, 0.0f, -1.0f, 0.0f, 0.5f, 0.5f });
        }
        for (int i = 0; i < segs; ++i) {
            m.indices.push_back(botC); m.indices.push_back(botC + 1 + i); m.indices.push_back(botC + 2 + i);
        }
        if (!is_cone) {
            uint32_t topC = (uint32_t)m.vertices.size();
            m.vertices.push_back({ 0.0f, 0.5f, 0.0f, 0.0f, 1.0f, 0.0f, 0.5f, 0.5f });
            for (int i = 0; i <= segs; ++i) {
                float ang = (float)i / (float)segs * 2.0f * kPi;
                m.vertices.push_back({ cosf(ang) * 0.5f, 0.5f, sinf(ang) * 0.5f, 0.0f, 1.0f, 0.0f, 0.5f, 0.5f });
            }
            for (int i = 0; i < segs; ++i) {
                m.indices.push_back(topC); m.indices.push_back(topC + 2 + i); m.indices.push_back(topC + 1 + i);
            }
        }
        finalize_mesh_bounds(m);
        return m;
    }

    static MeshData3D build_torus_mesh(int maj = 28, int min_s = 16, float R = 0.5f, float r = 0.18f) {
        MeshData3D m;
        constexpr float kPi = 3.1415926535f;
        for (int i = 0; i <= maj; ++i) {
            float u = (float)i / (float)maj;
            float phi = u * 2.0f * kPi;
            float cp = cosf(phi), sp = sinf(phi);
            for (int j = 0; j <= min_s; ++j) {
                float v = (float)j / (float)min_s;
                float theta = v * 2.0f * kPi;
                float ct = cosf(theta), st = sinf(theta);
                float px = (R + r * ct) * cp;
                float py = r * st;
                float pz = (R + r * ct) * sp;
                Vec3f n = v3_norm({ ct * cp, st, ct * sp });
                m.vertices.push_back({ px, py, pz, n.x, n.y, n.z, u, v });
            }
        }
        int stride = min_s + 1;
        for (int i = 0; i < maj; ++i) {
            for (int j = 0; j < min_s; ++j) {
                uint32_t a = (uint32_t)(i * stride + j);
                uint32_t b = a + stride;
                m.indices.push_back(a); m.indices.push_back(b); m.indices.push_back(a + 1);
                m.indices.push_back(a + 1); m.indices.push_back(b); m.indices.push_back(b + 1);
            }
        }
        finalize_mesh_bounds(m);
        return m;
    }

    static MeshData3D load_wavefront_obj(const string& path) {
        MeshData3D m;
        ifstream f(path);
        if (!f.is_open()) return build_cube_mesh();
        vector<Vec3f> pos;
        vector<Vec3f> norm;
        vector<pair<float, float>> uv;
        string line;
        while (getline(f, line)) {
            if (line.empty() || line[0] == '#') continue;
            stringstream ss(line);
            string tag;
            ss >> tag;
            if (tag == "v") {
                Vec3f p; ss >> p.x >> p.y >> p.z; pos.push_back(p);
            } else if (tag == "vn") {
                Vec3f n; ss >> n.x >> n.y >> n.z; norm.push_back(v3_norm(n));
            } else if (tag == "vt") {
                float u = 0, v = 0; ss >> u >> v; uv.emplace_back(u, 1.0f - v);
            } else if (tag == "f") {
                vector<uint32_t> face_verts;
                string tok;
                while (ss >> tok) {
                    int vi = 0, ti = 0, ni = 0;
                    size_t s1 = tok.find('/');
                    if (s1 == string::npos) {
                        vi = stoi(tok);
                    } else {
                        vi = stoi(tok.substr(0, s1));
                        size_t s2 = tok.find('/', s1 + 1);
                        if (s2 == string::npos) {
                            string tstr = tok.substr(s1 + 1);
                            if (!tstr.empty()) ti = stoi(tstr);
                        } else {
                            string tstr = tok.substr(s1 + 1, s2 - s1 - 1);
                            string nstr = tok.substr(s2 + 1);
                            if (!tstr.empty()) ti = stoi(tstr);
                            if (!nstr.empty()) ni = stoi(nstr);
                        }
                    }
                    if (vi < 0) vi = (int)pos.size() + vi + 1;
                    if (ti < 0) ti = (int)uv.size() + ti + 1;
                    if (ni < 0) ni = (int)norm.size() + ni + 1;
                    Vec3f p = (vi >= 1 && vi <= (int)pos.size()) ? pos[vi - 1] : Vec3f{};
                    Vec3f n = (ni >= 1 && ni <= (int)norm.size()) ? norm[ni - 1] : Vec3f{ 0, 1, 0 };
                    float tu = (ti >= 1 && ti <= (int)uv.size()) ? uv[ti - 1].first : 0.0f;
                    float tv = (ti >= 1 && ti <= (int)uv.size()) ? uv[ti - 1].second : 0.0f;
                    uint32_t out_idx = (uint32_t)m.vertices.size();
                    m.vertices.push_back({ p.x, p.y, p.z, n.x, n.y, n.z, tu, tv });
                    face_verts.push_back(out_idx);
                }
                for (size_t k = 1; k + 1 < face_verts.size(); ++k) {
                    m.indices.push_back(face_verts[0]);
                    m.indices.push_back(face_verts[k]);
                    m.indices.push_back(face_verts[k + 1]);
                    if (norm.empty()) {
                        auto& v0 = m.vertices[face_verts[0]];
                        auto& v1 = m.vertices[face_verts[k]];
                        auto& v2 = m.vertices[face_verts[k + 1]];
                        Vec3f fn = v3_norm(v3_cross(
                            { v1.px - v0.px, v1.py - v0.py, v1.pz - v0.pz },
                            { v2.px - v0.px, v2.py - v0.py, v2.pz - v0.pz }
                        ));
                        v0.nx = v1.nx = v2.nx = fn.x;
                        v0.ny = v1.ny = v2.ny = fn.y;
                        v0.nz = v1.nz = v2.nz = fn.z;
                    }
                }
            }
        }
        if (m.vertices.empty() || m.indices.empty()) return build_cube_mesh();
        finalize_mesh_bounds(m);
        return m;
    }

    const MeshData3D& get_or_build_mesh(const string& kind, const string& mesh_path) {
        string key = (kind == "mesh") ? ("mesh:" + mesh_path) : ("prim:" + kind);
        auto it = g_mesh_cache.find(key);
        if (it != g_mesh_cache.end()) return it->second;
        if (kind == "sphere") g_mesh_cache[key] = build_sphere_mesh();
        else if (kind == "plane") g_mesh_cache[key] = build_plane_mesh();
        else if (kind == "cylinder") g_mesh_cache[key] = build_cylinder_mesh(24, false);
        else if (kind == "cone") g_mesh_cache[key] = build_cylinder_mesh(24, true);
        else if (kind == "torus") g_mesh_cache[key] = build_torus_mesh();
        else if (kind == "mesh" && !mesh_path.empty()) g_mesh_cache[key] = load_wavefront_obj(mesh_path);
        else g_mesh_cache[key] = build_cube_mesh();
        return g_mesh_cache[key];
    }

    int mouse_x() { return g_last_mouse_x; }
    int mouse_y() { return g_last_mouse_y; }

    static void request_redraw() {
#if defined(_WIN32)
        if (g_hwnd_main && IsWindow(g_hwnd_main)) InvalidateRect(g_hwnd_main, NULL, FALSE);
#elif defined(__linux__)
        g_lnx.needs_redraw = true;
#endif
    }

    void obj_pos(const string& id, double x, double y, double z) {
        for (auto& sc : g_scenes3d)
            for (auto& o : sc.objects)
                if (o.id == id) { o.pos = { (float)x, (float)y, (float)z }; request_redraw(); }
    }
    void obj_rot(const string& id, double rx, double ry, double rz) {
        for (auto& sc : g_scenes3d)
            for (auto& o : sc.objects)
                if (o.id == id) { o.rot = { (float)rx, (float)ry, (float)rz }; request_redraw(); }
    }
    void obj_scale(const string& id, double sx, double sy, double sz) {
        for (auto& sc : g_scenes3d)
            for (auto& o : sc.objects)
                if (o.id == id) { o.scale = { (float)sx, (float)sy, (float)sz }; request_redraw(); }
    }
    void obj_color(const string& id, const string& hex) {
        uint8_t r = 255, g = 255, b = 255, a = 255; bool has_a = false;
        if (!hex_to_rgba(hex, r, g, b, a, has_a)) {
            COLORREF c = hex_to_rgb(hex); r = GetRValue(c); g = GetGValue(c); b = GetBValue(c); a = 255;
        }
        for (auto& sc : g_scenes3d)
            for (auto& o : sc.objects)
                if (o.id == id) { o.r = r; o.g = g; o.b = b; o.a = a; request_redraw(); }
    }
    void obj_visible(const string& id, bool visible) {
        for (auto& sc : g_scenes3d)
            for (auto& o : sc.objects)
                if (o.id == id) { o.visible = visible; request_redraw(); }
    }
    void cam_pos(double x, double y, double z) {
        for (auto& sc : g_scenes3d) { sc.camera.pos = { (float)x, (float)y, (float)z }; sc.camera.orbit_init = false; }
        request_redraw();
    }
    void cam_look(double x, double y, double z) {
        for (auto& sc : g_scenes3d) { sc.camera.look = { (float)x, (float)y, (float)z }; sc.camera.orbit_init = false; }
        request_redraw();
    }
    void cam_fov(double fov) {
        for (auto& sc : g_scenes3d) sc.camera.fov = max(15.0f, min(140.0f, (float)fov));
        request_redraw();
    }
    void light_pos(const string& id, double x, double y, double z) {
        for (auto& sc : g_scenes3d)
            for (auto& l : sc.lights)
                if (l.id == id) { l.pos = { (float)x, (float)y, (float)z }; request_redraw(); }
    }
    void light_color(const string& id, const string& hex) {
        COLORREF c = hex_to_rgb(hex);
        for (auto& sc : g_scenes3d)
            for (auto& l : sc.lights)
                if (l.id == id) { l.r = GetRValue(c); l.g = GetGValue(c); l.b = GetBValue(c); request_redraw(); }
    }

    string raycast_hit(const string& scene_id, double mx, double my) {
        int sc_idx = -1;
        const UIElement* sc_elem = nullptr;
        for (const auto& el : elements) {
            if (el.is_scene3d && el.scene3d_index >= 0 && el.scene3d_index < (int)g_scenes3d.size()) {
                if (scene_id.empty() || el.id == scene_id || g_scenes3d[el.scene3d_index].scene_id == scene_id) {
                    sc_idx = el.scene3d_index;
                    sc_elem = &el;
                    break;
                }
            }
        }
        if (sc_idx < 0 || !sc_elem || sc_elem->w <= 0 || sc_elem->h <= 0) return "";
        const Scene3DData& sc = g_scenes3d[sc_idx];

        float nx = ((float)mx - (float)sc_elem->x) / (float)sc_elem->w * 2.0f - 1.0f;
        float ny = 1.0f - ((float)my - (float)sc_elem->y) / (float)sc_elem->h * 2.0f;
        float aspect = (float)sc_elem->w / (float)sc_elem->h;
        float tanHalf = tanf(sc.camera.fov * 0.5f * 3.1415926535f / 180.0f);

        Vec3f zaxis = v3_norm(v3_sub(sc.camera.pos, sc.camera.look));
        Vec3f up = { 0.0f, 1.0f, 0.0f };
        if (fabsf(v3_dot(zaxis, up)) > 0.999f) up = { 0.0f, 0.0f, 1.0f };
        Vec3f xaxis = v3_norm(v3_cross(up, zaxis));
        Vec3f yaxis = v3_cross(zaxis, xaxis);

        Vec3f view_d = { nx * aspect * tanHalf, ny * tanHalf, -1.0f };
        Vec3f world_d = v3_norm({
            xaxis.x * view_d.x + yaxis.x * view_d.y + zaxis.x * view_d.z,
            xaxis.y * view_d.x + yaxis.y * view_d.y + zaxis.y * view_d.z,
            xaxis.z * view_d.x + yaxis.z * view_d.y + zaxis.z * view_d.z
        });
        Vec3f world_o = sc.camera.pos;

        float best_t = 1e9f;
        string best_id;
        constexpr float kD2R = 3.1415926535f / 180.0f;

        for (const auto& obj : sc.objects) {
            if (!obj.visible) continue;
            Vec3f rel_o = v3_sub(world_o, obj.pos);
            float cx = cosf(-obj.rot.x * kD2R), sx = sinf(-obj.rot.x * kD2R);
            float cy = cosf(-obj.rot.y * kD2R), sy = sinf(-obj.rot.y * kD2R);
            float cz = cosf(-obj.rot.z * kD2R), sz = sinf(-obj.rot.z * kD2R);

            auto unrot = [&](Vec3f v) -> Vec3f {
                // Inverse of Rz*Ry*Rx is Rx(-x)*Ry(-y)*Rz(-z)
                Vec3f a = { v.x * cz - v.y * sz, v.x * sz + v.y * cz, v.z };
                Vec3f b = { a.x * cy + a.z * sy, a.y, -a.x * sy + a.z * cy };
                return { b.x, b.y * cx - b.z * sx, b.y * sx + b.z * cx };
            };
            Vec3f lo = unrot(rel_o);
            Vec3f ld = unrot(world_d);
            float sx_inv = (fabsf(obj.scale.x) > 1e-4f) ? (1.0f / obj.scale.x) : 1.0f;
            float sy_inv = (fabsf(obj.scale.y) > 1e-4f) ? (1.0f / obj.scale.y) : 1.0f;
            float sz_inv = (fabsf(obj.scale.z) > 1e-4f) ? (1.0f / obj.scale.z) : 1.0f;
            lo = { lo.x * sx_inv, lo.y * sy_inv, lo.z * sz_inv };
            ld = { ld.x * sx_inv, ld.y * sy_inv, ld.z * sz_inv };

            float hit_t = -1.0f;
            if (obj.kind == "sphere") {
                float A = v3_dot(ld, ld);
                float B = 2.0f * v3_dot(lo, ld);
                float C = v3_dot(lo, lo) - 0.25f;
                float disc = B * B - 4.0f * A * C;
                if (disc >= 0.0f) {
                    float sq = sqrtf(disc);
                    float t0 = (-B - sq) / (2.0f * A);
                    float t1 = (-B + sq) / (2.0f * A);
                    hit_t = (t0 > 0.0f) ? t0 : t1;
                }
            } else {
                const MeshData3D& mesh = get_or_build_mesh(obj.kind, obj.mesh_path);
                float tmin = 0.0f, tmax = 1e9f;
                float loA[3] = { lo.x, lo.y, lo.z };
                float ldA[3] = { ld.x, ld.y, ld.z };
                float mnA[3] = { mesh.bbox_min.x, mesh.bbox_min.y, mesh.bbox_min.z };
                float mxA[3] = { mesh.bbox_max.x, mesh.bbox_max.y, mesh.bbox_max.z };
                bool ok = true;
                for (int ax = 0; ax < 3; ++ax) {
                    if (fabsf(ldA[ax]) < 1e-6f) {
                        if (loA[ax] < mnA[ax] || loA[ax] > mxA[ax]) { ok = false; break; }
                    } else {
                        float t1 = (mnA[ax] - loA[ax]) / ldA[ax];
                        float t2 = (mxA[ax] - loA[ax]) / ldA[ax];
                        if (t1 > t2) swap(t1, t2);
                        tmin = max(tmin, t1);
                        tmax = min(tmax, t2);
                        if (tmin > tmax) { ok = false; break; }
                    }
                }
                if (ok && tmin >= 0.0f) hit_t = tmin;
            }
            if (hit_t > 0.0f && hit_t < best_t) {
                best_t = hit_t;
                best_id = obj.id;
            }
        }
        return best_id;
    }

    bool load_rgba_image(const string& path, int& out_w, int& out_h, vector<uint32_t>& out_bgra) {
#if defined(_WIN32)
        if (path.empty()) return false;
        wstring wp = utf8_to_wstring(path);
        Bitmap bmp(wp.c_str());
        if (bmp.GetLastStatus() != Ok) return false;
        out_w = (int)bmp.GetWidth();
        out_h = (int)bmp.GetHeight();
        if (out_w <= 0 || out_h <= 0) return false;
        BitmapData bd = {};
        Rect rc(0, 0, out_w, out_h);
        if (bmp.LockBits(&rc, ImageLockModeRead, PixelFormat32bppARGB, &bd) != Ok) return false;
        out_bgra.resize((size_t)out_w * (size_t)out_h);
        const uint8_t* src = static_cast<const uint8_t*>(bd.Scan0);
        for (int y = 0; y < out_h; ++y) {
            std::memcpy(&out_bgra[(size_t)y * (size_t)out_w], src + (size_t)y * (size_t)bd.Stride, (size_t)out_w * 4);
        }
        bmp.UnlockBits(&bd);
        return true;
#else
        (void)path; (void)out_w; (void)out_h; (void)out_bgra;
        return false;
#endif
    }
}

bool CpuLegacyRenderer::initialize(HWND hwnd, int width, int height) {
    (void)hwnd; (void)width; (void)height;
    return true;
}

void CpuLegacyRenderer::resize(int width, int height) {
    (void)width; (void)height;
}

bool CpuLegacyRenderer::render_frame(const GuiRenderState& state, void* native_paint_ctx) {
    GrassGUI::render_legacy_frame_internal(state, native_paint_ctx);
    return true;
}

void CpuLegacyRenderer::shutdown() {}
