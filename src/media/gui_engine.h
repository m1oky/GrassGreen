#ifndef GRASS_GUI_ENGINE_H
#define GRASS_GUI_ENGINE_H

#if defined(_WIN32)
#include <windows.h>
#else
#include <cstdint>
typedef void* HWND;
typedef uint32_t COLORREF;
#ifndef RGB
#define RGB(r,g,b) ((COLORREF)(((uint8_t)(r)|((uint16_t)((uint8_t)(g))<<8))|(((uint32_t)((uint8_t)(b))<<16))))
#endif
#ifndef GetRValue
#define GetRValue(rgb) ((uint8_t)(rgb))
#define GetGValue(rgb) ((uint8_t)(((uint16_t)(rgb)) >> 8))
#define GetBValue(rgb) ((uint8_t)((rgb)>>16))
#endif
#endif
#include <string>
#include <vector>
#include <map>
#include <functional>
#include <cstdint>
#include <memory>
#include <cmath>

// Режимы поверхности отображения (Universal Surface Engine)
enum class SurfaceMode {
    Auto,           // Авто-определение (Windows/Linux -> Windowed, Freestanding -> Freestanding)
    Windowed,       // Нативная коробка ОС с заголовком и кнопками Win32, BitBlt из виртуального буфера
    Freestanding,   // Голый фреймбуфер без ОС, прямая запись в VESA/GOP через GrassMMIO
    Borderless      // Кастомный оверлей без системной рамки, изумрудные элементы и эффект стекла
};

// Стили оформления заголовка / шапки окна (VD+ Header System)
enum class HeaderStyle {
    Modern,         // Тонкая темная шапка с минималистичными кнопками и заголовком (по умолчанию при скруглении)
    Dots,           // Стиль macOS: 3 цветные круглые точки (красная, желтая, зеленая) с hover-эффектами
    Minimal,        // Синоним Dots
    Glass,          // Акриловое матовое стекло (Glassmorphism) с отражением и разделителем (окно остается сплошным)
    Emerald,        // Фирменный градиент GrassGreen с изумрудным неоновым свечением
    Native,         // Классическая системная рамка Windows 98/Win32
    None            // Без шапки (frameless). Окно свободно перетаскивается за любую пустую область!
};

// Структура частицы для динамического фонового свечения
struct Particle {
    float x = 0.0f;
    float y = 0.0f;
    float vx = 0.0f;
    float vy = 0.0f;
    float size = 3.0f;
    float alpha = 120.0f;
    float base_alpha = 120.0f;
    float pulse_speed = 0.05f;
    float pulse_t = 0.0f;
};

// Структура элемента интерфейса GrassGreen UI (VD+ Compositor)
struct UIElement {
    std::string type;          // "button", "label", "enter", "icon", "video", "svg"
    std::string id;            // ID или имя элемента (id / name)
    std::wstring text;         // Текст элемента
    int x = 0, y = 0;          // Координаты (window-ob)
    int orig_y = 0;            // Исходный Y для анимации сдвига (slide-up)
    int orig_design_x = -1;
    int orig_design_y = -1;
    int orig_design_w = -1;
    int orig_design_h = -1;
    int orig_design_f_size = -1;
    int orig_design_radius = -1;
    int w = 160, h = 38;       // Размеры (size, size-top)
    int align = 0;             // 0 - нет, 1 - middle, 2 - left, 3 - right
    
    std::string tab_name = "main"; // Вкладка, к которой привязан элемент (Tabs System)

    COLORREF txt_color = RGB(244, 244, 245); // Цвет текста (text-color, default Zinc 100)
    COLORREF btn_color = RGB(22, 163, 74);   // Цвет кнопки/блока (button-color, default Emerald 600)
    bool has_custom_btn_color = false;

    int f_size = 15;                       // Размер шрифта (font-size)
    std::wstring f_style = L"Segoe UI";    // Шрифт (font-style)
    bool font_bold = true;                 // Жирный шрифт (font-weight: bold)
    int radius = 0;                        // Скругление углов в px (0 по умолчанию для текстов, 8 для кнопок и инпутов)
    int pad = 12;                          // Внутренний отступ текста (pad)
    bool has_shadow = false;               // Тень элемента (shadow)
    int shadow_blur = 12;                  // Радиус размытия тени
    COLORREF shadow_color = RGB(0, 0, 0);  // Цвет тени
    bool is_glass = false;                 // Эффект матового стекла (glass)
    
    // VD+ (Video Graphics Plus) Стилизация уровня CSS
    bool has_gradient = false;             // CSS Линейный градиент (gradient)
    COLORREF grad_color1 = RGB(34, 197, 94); // Начальный цвет градиента
    COLORREF grad_color2 = RGB(21, 128, 61); // Конечный цвет градиента
    float grad_angle = 90.0f;              // Угол градиента (в градусах)

    bool has_border = false;               // CSS Рамка (border)
    int border_width = 1;                  // Толщина рамки
    COLORREF border_color = RGB(39, 39, 42); // Цвет рамки (#27272a)

    bool has_glow = false;                 // Неоновое свечение (glow)
    int glow_radius = 8;                   // Радиус свечения
    COLORREF glow_color = RGB(34, 197, 94); // Цвет свечения (#22c55e)

    bool has_hover_color = false;          // Цвет при наведении (hover-color)
    COLORREF hover_color = RGB(74, 222, 128); // #4ade80

    bool has_active_color = false;         // Цвет при клике (active-color)
    COLORREF active_color = RGB(21, 128, 61); // #15803d

    std::wstring placeholder = L"";        // Подсказка для поля ввода (placeholder)
    COLORREF placeholder_color = RGB(113, 113, 122); // Zinc 500
    bool is_focused = false;               // Активен ли фокус ввода
    size_t caret_pos = 0;                  // Позиция каретки
    bool is_pressed = false;               // Нажата ли кнопка прямо сейчас

    // CSS Анимации (fade-in, slide-up, pulse, glow)
    bool animated = false;                 // Анимация активна
    std::string anim_type = "";            // "fade-in", "slide-up", "pulse", "glow"
    int anim_duration = 300;               // Длительность анимации (мс)
    float anim_progress = 1.0f;            // 0.0 .. 1.0
    float pulse_phase = 0.0f;              // Текущая фаза пульсации
    int alpha = 255;                       // Текущая прозрачность для анимации

    // Действия и события
    bool has_click_action = false;         // Связка (click-ob)
    std::string target_input_id;
    std::string target_label_id;
    bool trigger_clear_on_click = false;   // Очистка при клике (clear)

    bool has_tab_switch = false;           // Переключение вкладки (click-switch / switch)
    std::string target_tab_name;

    bool has_switch_event = false;         // Переключение файла экрана (switch)
    std::string switch_target;

    bool has_run_action = false;           // Запуск внешнего .exe (run)
    std::string run_target;

    std::wstring media_path;               // Путь к фото/видео/svg (icon, video, svg)
    bool is_svg = false;                   // Флаг векторного SVG
    HWND hwnd = NULL;                      // Дескриптор дочернего окна (если используется)
    bool is_hovered = false;
    bool is_placeholder = true;

    // Виджет часов (Clock Widget)
    bool is_clock = false;                 // Флаг виджета часов
    std::string clock_format = "HH:mm:ss"; // Формат времени ("HH:mm:ss", "HH:mm", "date", "datetime")

    // Видимость и доступность (Reactive State)
    bool is_visible = true;                // Видимость элемента (set_visible / hide / show)
    bool is_disabled = false;              // Блокировка элемента (disabled)
    std::wstring tooltip = L"";            // Всплывающая подсказка (tooltip)
    std::string cursor_type = "default";   // Курсор мыши: "default", "pointer", "text"

    // Звук клика (по умолчанию выключен)
    bool click_sound = false;              // click-sound(true|false)

    // Звуки и процедурный синтез клика/наведения
    bool has_click_synth = false;
    std::string click_synth_wave = "sine";
    double click_synth_freq = 440.0;
    int click_synth_dur = 100;
    double click_synth_vol = 80.0;

    bool has_click_sound_file = false;
    std::string click_sound_file = "";

    bool has_hover_synth = false;
    std::string hover_synth_wave = "sine";
    double hover_synth_freq = 600.0;
    int hover_synth_dur = 50;
    double hover_synth_vol = 50.0;

    bool has_hover_sound_file = false;
    std::string hover_sound_file = "";

    // Шаблонный исходный текст для повторной интерполяции {var}
    std::wstring template_text = L"";

    // Новые виджеты
    // Progress
    double progress_val = 0.0;             // Значение прогресса 0..100
    
    // Slider
    double slider_min = 0.0;               // Мин. значение
    double slider_max = 100.0;             // Макс. значение
    double slider_val = 0.0;               // Текущее значение
    bool is_slider_dragging = false;       // Зажат ли ползунок

    // Checkbox
    bool is_checked = false;               // Флаг чекбокса

    // List / Scroll-box
    std::vector<std::wstring> list_items;  // Элементы списка
    int list_selected_idx = -1;            // Выбранный элемент (-1 если нет)
    int list_scroll_y = 0;                 // Смещение прокрутки (px)

    // Коллбэки байткода VM и нативного режима (--native)
    typedef void (*NativeCallbackFn)(void);
    uint32_t on_click_ip = 0;              // Точка входа on_click (VM)
    uint32_t on_change_ip = 0;             // Точка входа on_change (VM)
    NativeCallbackFn native_on_click = nullptr;   // Нативный колбэк on_click
    NativeCallbackFn native_on_change = nullptr;  // Нативный колбэк on_change

    // Контейнеры и матовое стекло !vd++! (Hyprland Dual Kawase Blur)
    bool is_container = false;             // panel / card / group
    uint8_t bg_alpha = 255;                // Альфа-канал заливки
    float backdrop_blur = 0.0f;            // backdrop-blur(radius)
    bool has_blur_tint = false;
    uint8_t blur_tint_r = 13;
    uint8_t blur_tint_g = 17;
    uint8_t blur_tint_b = 23;
    uint8_t blur_tint_a = 0;
    int blur_passes = 3;                   // 1..6
    float blur_noise = 0.02f;              // 0.0..1.0
    float blur_vibrancy = 1.2f;            // 0.5..2.0

    // 2.5D трансформации и перспектива (!vd++!)
    int parent_idx = -1;
    float perspective = 900.0f;
    float rot_x = 0.0f;
    float rot_y = 0.0f;
    float rot_z = 0.0f;
    float depth_z = 0.0f;
    float hover_tilt_max = 0.0f;
    float cur_tilt_x = 0.0f;
    float cur_tilt_y = 0.0f;
    float target_tilt_x = 0.0f;
    float target_tilt_y = 0.0f;
    bool has_25d_transform() const {
        return std::fabs(rot_x) > 0.01f || std::fabs(rot_y) > 0.01f || std::fabs(rot_z) > 0.01f ||
               std::fabs(depth_z) > 0.01f || std::fabs(cur_tilt_x) > 0.01f || std::fabs(cur_tilt_y) > 0.01f ||
               std::fabs(target_tilt_x) > 0.01f || std::fabs(target_tilt_y) > 0.01f;
    }

    // 3D Сцена (scene3d) (!vd++!)
    bool is_scene3d = false;
    int scene3d_index = -1;
};

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Scene3DCamera {
    Vec3f pos{ 0.0f, 3.0f, 8.0f };
    Vec3f look{ 0.0f, 0.0f, 0.0f };
    float fov = 55.0f;
    float near_z = 0.1f;
    float far_z = 200.0f;
    bool orbit_enabled = false;
    bool orbit_init = false;
    float orbit_yaw = 0.0f;
    float orbit_pitch = 0.3f;
    float orbit_dist = 8.5f;
};

struct Scene3DSun {
    Vec3f dir{ -0.45f, -1.0f, -0.35f };
    uint8_t r = 255;
    uint8_t g = 250;
    uint8_t b = 235;
    float intensity = 1.15f;
    bool shadows = true;
};

struct Scene3DLight {
    std::string id = "light";
    Vec3f pos{ 0.0f, 4.0f, 0.0f };
    uint8_t r = 255;
    uint8_t g = 255;
    uint8_t b = 255;
    float range = 22.0f;
    float intensity = 1.2f;
};

struct Scene3DObject {
    std::string id;
    std::string kind = "cube"; // cube, sphere, plane, cylinder, torus, cone, mesh
    std::string mesh_path;
    Vec3f pos{ 0.0f, 0.0f, 0.0f };
    Vec3f rot{ 0.0f, 0.0f, 0.0f };
    Vec3f scale{ 1.0f, 1.0f, 1.0f };
    Vec3f spin{ 0.0f, 0.0f, 0.0f };
    uint8_t r = 100;
    uint8_t g = 220;
    uint8_t b = 130;
    uint8_t a = 255;
    std::string texture_path;
    float metal = 0.15f;
    float rough = 0.45f;
    uint8_t emit_r = 0;
    uint8_t emit_g = 0;
    uint8_t emit_b = 0;
    float emit_power = 0.0f;
    bool wireframe = false;
    bool is_glass3d = false;
    float glass_opacity = 0.35f;
    float glass_ior = 1.45f;
    bool visible = true;
};

struct Scene3DData {
    std::string scene_id = "default";
    Scene3DCamera camera;
    uint8_t sky_top_r = 18;
    uint8_t sky_top_g = 28;
    uint8_t sky_top_b = 58;
    uint8_t sky_bot_r = 8;
    uint8_t sky_bot_g = 10;
    uint8_t sky_bot_b = 18;
    bool has_fog = false;
    uint8_t fog_r = 12;
    uint8_t fog_g = 16;
    uint8_t fog_b = 26;
    float fog_start = 16.0f;
    float fog_end = 60.0f;
    uint8_t amb_r = 45;
    uint8_t amb_g = 52;
    uint8_t amb_b = 70;
    float amb_intensity = 0.35f;
    Scene3DSun sun;
    std::vector<Scene3DLight> lights;
    std::vector<Scene3DObject> objects;
};

struct UI25DQuad {
    float sx[4]; // TL, TR, BR, BL
    float sy[4];
    float sz[4];
    float sw[4]; // perspective 1/(D - z) scaled by D
};

inline void project_25d_point(
    float px, float py, float cx, float cy,
    float rx_deg, float ry_deg, float rz_deg, float dz, float persp_dist,
    float& out_x, float& out_y, float& out_z, float& out_w
) {
    constexpr float kDegToRad = 3.1415926535f / 180.0f;
    float dx = px - cx;
    float dy = py - cy;
    float pz = 0.0f;

    float cz = cosf(rz_deg * kDegToRad), sz = sinf(rz_deg * kDegToRad);
    float x1 = dx * cz - dy * sz;
    float y1 = dx * sz + dy * cz;
    float z1 = pz;

    float cyr = cosf(ry_deg * kDegToRad), syr = sinf(ry_deg * kDegToRad);
    float x2 = x1 * cyr + z1 * syr;
    float y2 = y1;
    float z2 = -x1 * syr + z1 * cyr;

    float cxr = cosf(rx_deg * kDegToRad), sxr = sinf(rx_deg * kDegToRad);
    float x3 = x2;
    float y3 = y2 * cxr - z2 * sxr;
    float z3 = y2 * sxr + z2 * cxr + dz;

    float D = (persp_dist > 120.0f) ? persp_dist : 120.0f;
    float denom = D - z3;
    if (denom < 40.0f) denom = 40.0f;
    float sc = D / denom;
    out_x = cx + x3 * sc;
    out_y = cy + y3 * sc;
    out_z = z3;
    out_w = sc;
}

inline UI25DQuad compute_element_25d_quad(const UIElement& e, const std::vector<UIElement>* all_elems = nullptr) {
    UI25DQuad q{};
    float corners[4][2] = {
        { (float)e.x, (float)e.y },
        { (float)(e.x + e.w), (float)e.y },
        { (float)(e.x + e.w), (float)(e.y + e.h) },
        { (float)e.x, (float)(e.y + e.h) }
    };
    float cx = e.x + e.w * 0.5f;
    float cy = e.y + e.h * 0.5f;
    float rx = e.rot_x + e.cur_tilt_x;
    float ry = e.rot_y + e.cur_tilt_y;
    float rz = e.rot_z;
    float dz = e.depth_z;
    float persp = e.perspective;
    if (e.parent_idx >= 0 && all_elems && e.parent_idx < (int)all_elems->size()) {
        const UIElement& par = (*all_elems)[e.parent_idx];
        if (par.has_25d_transform()) {
            cx = par.x + par.w * 0.5f;
            cy = par.y + par.h * 0.5f;
            rx += par.rot_x + par.cur_tilt_x;
            ry += par.rot_y + par.cur_tilt_y;
            rz += par.rot_z;
            dz += par.depth_z;
            if (par.perspective > 120.0f) persp = par.perspective;
        }
    }
    for (int i = 0; i < 4; ++i) {
        project_25d_point(corners[i][0], corners[i][1], cx, cy, rx, ry, rz, dz, persp, q.sx[i], q.sy[i], q.sz[i], q.sw[i]);
    }
    return q;
}

struct MeshVertex3D {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
};

struct MeshData3D {
    std::vector<MeshVertex3D> vertices;
    std::vector<uint32_t> indices;
    Vec3f bbox_min{ -0.5f, -0.5f, -0.5f };
    Vec3f bbox_max{ 0.5f, 0.5f, 0.5f };
    bool valid = false;
};

struct Mat4f {
    float m[16]; // row-major: row * 4 + col
};

inline bool point_in_25d_quad(float mx, float my, const UI25DQuad& q) {
    bool pos = false, neg = false;
    for (int i = 0; i < 4; ++i) {
        int j = (i + 1) & 3;
        float cross = (q.sx[j] - q.sx[i]) * (my - q.sy[i]) - (q.sy[j] - q.sy[i]) * (mx - q.sx[i]);
        if (cross > 0.0f) pos = true;
        else if (cross < 0.0f) neg = true;
    }
    return !(pos && neg);
}

// Параметры матового стекла окна/виджета (vd++ Hyprland Blur)
struct GlassBlurParams {
    float blur_radius = 0.0f;              // blur(radius) в пикселях
    int   blur_passes = 3;                 // blur-passes(1..6)
    float blur_noise = 0.02f;              // blur-noise(0.0..1.0)
    float blur_vibrancy = 1.2f;            // blur-vibrancy(0.5..2.0)
    uint8_t tint_r = 13;                   // blur-tint("#RRGGBBAA")
    uint8_t tint_g = 17;
    uint8_t tint_b = 23;
    uint8_t tint_a = 0;
    bool  has_tint = false;
};

enum class GuiRendererKind {
    Auto,
    CpuLegacy,
    GpuVdpp
};

struct GuiRenderState {
    HWND hwnd = nullptr;
    int width = 640;
    int height = 480;
    COLORREF bg_color = RGB(9, 9, 11);
    uint8_t bg_alpha = 255;
    bool window_is_glass = false;
    int app_border_radius = 0;
    int win_border_width = 0;
    COLORREF win_border_color = RGB(39, 39, 42);
    HeaderStyle header_style = HeaderStyle::Modern;
    COLORREF header_bg_color = RGB(15, 23, 42);
    bool has_custom_header_color = false;
    COLORREF header_txt_color = RGB(244, 244, 245);
    int header_bar_height = 38;
    std::string header_buttons_mode = "all";
    std::string header_buttons_pos = "auto";
    int header_buttons_offset = 0;
    std::string header_title_align = "auto";
    std::wstring window_title;
    bool is_modern_frameless = false;
    bool is_maximized = false;
    int cursor_x = 0;
    int cursor_y = 0;
    GlassBlurParams window_blur;
    bool particles_active = false;
    COLORREF particle_color = RGB(34, 197, 94);
    float caret_pulse_phase = 0.0f;
    std::wstring hovered_tooltip;
    int tooltip_x = 0;
    int tooltip_y = 0;
    const std::vector<Particle>* particles = nullptr;
    const std::vector<UIElement>* elements = nullptr;
    const std::vector<Scene3DData>* scenes3d = nullptr;
    float time_sec = 0.0f;
    std::string active_tab = "main";
    std::wstring bg_image_path;
    void* bg_image_ptr = nullptr;
    SurfaceMode active_surface_mode = SurfaceMode::Windowed;
    uint64_t freestanding_fb_addr = 0;
    int freestanding_fb_pitch = 0;
};

// Абстрактный интерфейс рендерера UI (CPU legacy vs GPU vd++)
class IGuiRenderer {
public:
    virtual ~IGuiRenderer() = default;
    virtual const char* name() const = 0;
    virtual bool is_gpu_accelerated() const = 0;
    virtual bool initialize(HWND hwnd, int width, int height) = 0;
    virtual void resize(int width, int height) = 0;
    virtual bool render_frame(const GuiRenderState& state, void* native_paint_ctx = nullptr) = 0;
    virtual void shutdown() = 0;
};

// Программный рендерер (!vd+!, !interface!, --freestanding / !baremetal!, фолбэк)
class CpuLegacyRenderer final : public IGuiRenderer {
public:
    const char* name() const override { return "CpuLegacyRenderer"; }
    bool is_gpu_accelerated() const override { return false; }
    bool initialize(HWND hwnd, int width, int height) override;
    void resize(int width, int height) override;
    bool render_frame(const GuiRenderState& state, void* native_paint_ctx = nullptr) override;
    void shutdown() override;
};

// Аппаратно-ускоренный GPU-рендерер (!vd++!: D3D11 + DWM/DXGI на Windows, OpenGL 3.3+ на Linux)
class GpuVdppRenderer final : public IGuiRenderer {
public:
    GpuVdppRenderer();
    ~GpuVdppRenderer() override;
    const char* name() const override;
    bool is_gpu_accelerated() const override { return true; }
    bool initialize(HWND hwnd, int width, int height) override;
    void resize(int width, int height) override;
    bool render_frame(const GuiRenderState& state, void* native_paint_ctx = nullptr) override;
    void shutdown() override;
    void invalidate_backdrop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct TimerEntry {
    int interval_ms = 1000;
    uint32_t callback_ip = 0;
    void (*native_callback)(void) = nullptr;
    uint64_t last_tick = 0;
};

namespace GrassGUI {
    // Управление режимом поверхности отображения (surface)
    void set_surface_mode(const std::string& mode);
    void set_surface_mode(SurfaceMode mode);
    SurfaceMode get_surface_mode();
    SurfaceMode resolve_active_mode();
    std::string get_surface_mode_name();

    // Стили и кастомизация шапки окна (header)
    void set_header_style(const std::string& style);
    void set_header_style(HeaderStyle style);
    HeaderStyle get_header_style();
    void set_header_color(COLORREF col);
    void set_header_text_color(COLORREF col);
    void set_header_height(int h);
    void set_header_buttons(const std::string& mode); // "all", "close", "none", "left", "right"
    void set_header_buttons_pos(const std::string& pos); // "left", "right", "center"
    std::string get_header_buttons_pos();
    void set_header_buttons_offset(int offset);
    int get_header_buttons_offset();
    void set_header_title_align(const std::string& align); // "left", "center", "right"
    std::string get_header_title_align();

    // Кастомная рамка всего окна
    void set_window_border(int width, COLORREF col);

    // Управление графическим движком VD+ / VD++
    void set_vd_plus(bool enable);
    bool is_vd_plus_enabled();
    void set_renderer_kind(GuiRendererKind kind);
    void set_renderer_kind(const std::string& engine_name);
    GuiRendererKind get_renderer_kind();
    std::string get_active_renderer_name();
    bool is_gpu_renderer_active();

    // Параметры матового стекла !vd++! (Hyprland Blur)
    void set_window_blur(float radius);
    void set_window_blur_passes(int passes);
    void set_window_blur_noise(float amount);
    void set_window_blur_vibrancy(float factor);
    void set_window_blur_tint(const std::string& rgba_or_args);
    GlassBlurParams get_window_blur_params();

    // Вспомогательные функции отрисовки для рендереров
    void render_legacy_frame_internal(const GuiRenderState& state, void* native_paint_ctx);
    void render_gpu_text_and_media_overlay(const GuiRenderState& state, uint32_t* bgra_pixels, int width, int height);
    bool is_element_visible_in_state(const UIElement& elem, const std::string& active_tab);

    // High-DPI и автоматическая адаптация дисплея (auto_size_display)
    void enable_high_dpi_awareness();
    float get_dpi_scale();
    void auto_size_display(bool enable = true);
    bool is_auto_size_display_enabled();

    // Скругление углов всего окна приложения (border-radius-app)
    void set_app_border_radius(int radius);
    int get_app_border_radius();

    // Настройка фреймбуфера для режима Freestanding (VESA / GOP physical memory)
    void set_freestanding_framebuffer(uint64_t physical_addr, int width, int height, int pitch);
    uint64_t get_freestanding_framebuffer_addr();

    // Система вкладок (Tabs System: tab / switch)
    void set_current_tab(const std::string& tab_name);
    std::string get_current_tab();
    void switch_tab(const std::string& tab_name);

    // Система фоновых живых частиц (Particle Engine)
    void enable_particles(int count = 35, COLORREF col = RGB(34, 197, 94), float speed = 1.0f);
    bool are_particles_enabled();
    void update_particles_for_size(int w, int h);

    // Режим полного экрана / максимизации (fullscreen / fullscrean)
    void set_fullscreen(bool enable = true);
    bool is_fullscreen();

    // Автоматическое центрирование всех элементов (layout center / align-all)
    void set_auto_center_elements(bool enable = true);
    bool is_auto_center_enabled();

    // Z-Index и слои окон (Z-Order, активация при клике, поверх всех окон)
    void set_window_topmost(bool topmost);
    bool is_window_topmost();
    void set_window_z_index(int z);
    int get_window_z_index();
    void bring_window_to_front();

    // Полный сброс состояния интерфейса
    void reset();

    // Обмен переменными между виртуальной машиной GrassGreen и GUI
    void set_variable(const std::string& name, const std::string& val);
    std::string get_input_value(const std::string& element_id);

    // Реактивное управление элементами по ID (Dynamic Widget API)
    void set_text(const std::string& id, const std::string& val);
    std::string get_text(const std::string& id);
    void set_val(const std::string& id, double val);
    void set_val(const std::string& id, const std::string& val);
    double get_val(const std::string& id);
    std::string get_val_str(const std::string& id);
    void set_color(const std::string& id, const std::string& hex);
    void set_bg(const std::string& id, const std::string& hex);
    void set_visible(const std::string& id, bool visible);
    bool is_checked(const std::string& id);
    void add_list_item(const std::string& id, const std::string& text);
    void clear_list(const std::string& id);
    std::string get_list_selected(const std::string& id);
    bool has_element(const std::string& id);
    void refresh_elements();

    // Проверка активности GUI окна
    bool is_window_active();

    // Привязка звуков и синтеза (Sound & Synth Binding)
    void bind_synth(const std::string& target_id, const std::string& waveform, double freq_hz, int duration_ms, double volume);
    void bind_sound(const std::string& target_id, const std::string& filepath);

    // Интеграция с виртуальной машиной GrassGreen и нативным рантаймом (--native)
    typedef std::function<void(uint32_t callback_ip)> VMCallbackRunner;
    void set_vm_callback_runner(VMCallbackRunner runner);
    void add_timer(int interval_ms, uint32_t callback_ip);
    void set_native_on_click(void (*fn)(void));
    void set_native_on_change(void (*fn)(void));
    void add_native_timer(int interval_ms, void (*fn)(void));
    void invalidate_backdrop_cache();

    // Построчное выполнение команд разметки interface.txt
    void exec_command(const std::string& raw_line);

    // Запуск UI из массива строк (например, из блока кода в ВМ)
    int run_from_lines(const std::vector<std::string>& lines);

    // Запуск UI напрямую из .grass файла
    int run_from_file(const std::string& filepath);

    // Отрисовка и запуск цикла событий текущего настроенного окна
    int show_window();

    // Императивное 3D & 2.5D API (!vd++!)
    int mouse_x();
    int mouse_y();
    void obj_pos(const std::string& id, double x, double y, double z);
    void obj_rot(const std::string& id, double rx, double ry, double rz);
    void obj_scale(const std::string& id, double sx, double sy, double sz);
    void obj_color(const std::string& id, const std::string& hex);
    void obj_visible(const std::string& id, bool visible);
    void cam_pos(double x, double y, double z);
    void cam_look(double x, double y, double z);
    void cam_fov(double fov);
    void light_pos(const std::string& id, double x, double y, double z);
    void light_color(const std::string& id, const std::string& hex);
    std::string raycast_hit(const std::string& scene_id, double mx, double my);

    // Общие 3D хелперы для GPU бэкендов и CPU software Z-buffer
    const MeshData3D& get_or_build_mesh(const std::string& kind, const std::string& mesh_path);
    Mat4f mat4_identity();
    Mat4f mat4_mul(const Mat4f& a, const Mat4f& b);
    Mat4f build_object_matrix(const Scene3DObject& obj);
    Mat4f build_view_matrix(const Vec3f& eye, const Vec3f& target, const Vec3f& up);
    Mat4f build_proj_matrix(float fov_deg, float aspect, float near_z, float far_z);
    Mat4f build_ortho_matrix(float l, float r, float b, float t, float zn, float zf);
    void transform_point4(const Mat4f& m, float x, float y, float z, float w, float out[4]);
    bool load_rgba_image(const std::string& path, int& out_w, int& out_h, std::vector<uint32_t>& out_bgra);
}

#endif // GRASS_GUI_ENGINE_H
