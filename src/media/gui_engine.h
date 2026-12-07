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
#include <unordered_map>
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

// Пресеты стеклянных материалов (!vd++! Glass Material System)
enum class GlassPreset : uint8_t {
    None = 0,
    Frosted = 1,
    Acrylic = 2,
    Liquid = 3,
    Mica = 4,
    Smoked = 5,
    Fluted = 6,
    Prism = 7,
    Frostbite = 8,
    Crt = 9,
    HexMesh = 10,
    DepthLayered = 11
};

// Расширяемая структура параметров материала стекла (GlassStyle / GlassMaterial)
struct GlassMaterial {
    GlassPreset preset = GlassPreset::None;
    float blur_radius = 0.0f;                   // Радиус размытия в пикселях (0.0f..64.0f)
    COLORREF tint_color = RGB(24, 30, 44);      // Цвет тонировки подложки
    float tint_opacity = 0.35f;                 // Прозрачность тонирующего слоя (0.0f..1.0f)
    COLORREF border_color = RGB(255, 255, 255); // Цвет тонкой фаски/рамки
    float border_width = 1.0f;                  // Толщина рамки (по умолчанию 1.0 px)
    float border_opacity = 0.22f;               // Прозрачность рамки (0.0f..1.0f)
    float inner_highlight = 0.30f;              // Мягкий верхний/внутренний световой блик (0.0f..1.0f)
    COLORREF highlight_color = RGB(255, 255, 255); // Цвет внутреннего блика
    int   blur_passes = 3;                      // Число проходов Dual Kawase (1..6)
    union {
        float noise = 0.02f;                    // Зернистость стекла (0.0f..1.0f)
        float noise_intensity;                  // Синоним для совместимости (0.0f..1.0f)
    };
    float noise_scale = 1.0f;                   // Размер зерна шума в экранных пикселях (>= 0.5f, по умолчанию 1.0f)
    float luminosity_opacity = 0.0f;            // Слой выравнивания яркости подложки перед тинтом (0.0f..1.0f)
    float vibrancy = 1.2f;                      // Насыщенность размытой подложки (0.5f..2.0f)
    float refraction_strength = 0.0f;           // Сила преломления/искажения UV вдоль фаски контура (Liquid Glass)
    float edge_thickness = 0.0f;                // Ширина выпуклой кромки/фаски линзы в пикселях (Liquid Glass)
    float chromatic_aberration = 0.0f;          // Расщепление R/G/B каналов на изогнутой фаске (Liquid / Prism Glass)
    float specular_intensity = 0.0f;            // Яркость глянцевого зеркального блика на кромке и от курсора
    float flute_frequency = 0.0f;               // Частота каннелюр (число полос на панель, Fluted Glass)
    float flute_amplitude = 0.0f;               // Амплитуда волнового искажения UV подложки (Fluted Glass)
    float flute_angle = 0.0f;                   // Угол наклона каннелюр в радианах (0 = вертикально, Fluted Glass)
    float thaw_radius = 0.0f;                   // Радиус «оттаивания» вокруг курсора (Frostbite Glass, px)
    float crt_curvature = 0.0f;                 // Бочкообразная дисторсия кинескопной линзы (CRT Glass)
    float hex_scale = 0.0f;                     // Размер соты гексагональной сетки в пикселях (Hex-Mesh Glass)
    float parallax_depth = 0.0f;                // Глубина физического параллакса в пикселях (Depth-Layered Glass)
    bool  has_custom_blur = false;
    bool  has_custom_tint = false;
    bool  has_custom_border = false;
    bool  has_custom_noise = false;
    bool  has_custom_luminosity = false;
    bool  has_custom_refraction = false;
    bool  has_custom_edge_thickness = false;
    bool  has_custom_dispersion = false;
    bool  has_custom_specular = false;
    bool  has_custom_highlight = false;
    bool  has_custom_flute = false;
    bool  has_custom_thaw = false;
    bool  has_custom_crt = false;
    bool  has_custom_hex = false;
    bool  has_custom_parallax = false;

    bool is_active() const {
        return preset != GlassPreset::None || blur_radius > 0.01f;
    }

    static GlassMaterial frosted(
        float radius = 18.0f,
        COLORREF tint = RGB(24, 30, 44),
        float opacity = 0.35f,
        COLORREF border = RGB(255, 255, 255),
        float border_w = 1.0f,
        float highlight = 0.30f
    ) {
        GlassMaterial m;
        m.preset = GlassPreset::Frosted;
        m.blur_radius = (radius < 0.0f) ? 0.0f : ((radius > 64.0f) ? 64.0f : radius);
        m.tint_color = tint;
        m.tint_opacity = (opacity < 0.0f) ? 0.0f : ((opacity > 1.0f) ? 1.0f : opacity);
        m.border_color = border;
        m.border_width = (border_w < 0.0f) ? 0.0f : border_w;
        m.border_opacity = 0.24f;
        m.inner_highlight = (highlight < 0.0f) ? 0.0f : ((highlight > 1.0f) ? 1.0f : highlight);
        m.highlight_color = RGB(255, 255, 255);
        m.blur_passes = (m.blur_radius >= 24.0f) ? 4 : 3;
        m.noise = 0.02f;
        m.noise_scale = 1.0f;
        m.luminosity_opacity = 0.0f;
        m.vibrancy = 1.2f;
        m.has_custom_blur = true;
        m.has_custom_tint = true;
        m.has_custom_border = false;
        m.has_custom_noise = false;
        m.has_custom_luminosity = false;
        m.has_custom_highlight = true;
        return m;
    }

    static GlassMaterial acrylic(
        float radius = 28.0f,
        COLORREF tint = RGB(24, 30, 44),
        float opacity = 0.42f,
        COLORREF border = RGB(255, 255, 255),
        float border_w = 1.0f,
        float highlight = 0.42f,
        float noise_int = 0.045f,
        float noise_sc = 1.0f,
        float lum_opacity = 0.25f
    ) {
        GlassMaterial m;
        m.preset = GlassPreset::Acrylic;
        m.blur_radius = (radius < 0.0f) ? 0.0f : ((radius > 64.0f) ? 64.0f : radius);
        m.tint_color = tint;
        m.tint_opacity = (opacity < 0.0f) ? 0.0f : ((opacity > 1.0f) ? 1.0f : opacity);
        m.border_color = border;
        m.border_width = (border_w < 0.0f) ? 0.0f : border_w;
        m.border_opacity = 0.28f;
        m.inner_highlight = (highlight < 0.0f) ? 0.0f : ((highlight > 1.0f) ? 1.0f : highlight);
        m.highlight_color = RGB(255, 255, 255);
        m.blur_passes = (m.blur_radius >= 24.0f) ? 4 : 3;
        m.noise = (noise_int < 0.0f) ? 0.0f : ((noise_int > 1.0f) ? 1.0f : noise_int);
        m.noise_scale = (noise_sc < 0.5f) ? 0.5f : ((noise_sc > 16.0f) ? 16.0f : noise_sc);
        m.luminosity_opacity = (lum_opacity < 0.0f) ? 0.0f : ((lum_opacity > 1.0f) ? 1.0f : lum_opacity);
        m.vibrancy = 1.15f;
        m.has_custom_blur = true;
        m.has_custom_tint = true;
        m.has_custom_border = false;
        m.has_custom_noise = true;
        m.has_custom_luminosity = true;
        m.has_custom_highlight = true;
        return m;
    }

    static GlassMaterial liquid(
        float radius = 8.0f,
        COLORREF tint = RGB(240, 248, 255),
        float opacity = 0.08f,
        COLORREF border = RGB(255, 255, 255),
        float border_w = 1.0f,
        float highlight = 0.55f,
        float refraction = 0.35f,
        float edge_thick = 18.0f,
        float dispersion = 0.022f,
        float specular = 0.75f
    ) {
        GlassMaterial m;
        m.preset = GlassPreset::Liquid;
        m.blur_radius = (radius < 0.0f) ? 0.0f : ((radius > 64.0f) ? 64.0f : radius);
        m.tint_color = tint;
        m.tint_opacity = (opacity < 0.0f) ? 0.0f : ((opacity > 1.0f) ? 1.0f : opacity);
        m.border_color = border;
        m.border_width = (border_w < 0.0f) ? 0.0f : border_w;
        m.border_opacity = 0.38f;
        m.inner_highlight = (highlight < 0.0f) ? 0.0f : ((highlight > 1.0f) ? 1.0f : highlight);
        m.highlight_color = RGB(255, 255, 255);
        m.blur_passes = (m.blur_radius >= 16.0f) ? 3 : 2;
        m.noise = 0.0f;
        m.noise_scale = 1.0f;
        m.luminosity_opacity = 0.0f;
        m.vibrancy = 1.28f;
        m.refraction_strength = (refraction < 0.0f) ? 0.0f : ((refraction > 1.5f) ? 1.5f : refraction);
        m.edge_thickness = (edge_thick < 0.0f) ? 0.0f : ((edge_thick > 64.0f) ? 64.0f : edge_thick);
        m.chromatic_aberration = (dispersion < 0.0f) ? 0.0f : ((dispersion > 0.25f) ? 0.25f : dispersion);
        m.specular_intensity = (specular < 0.0f) ? 0.0f : ((specular > 2.0f) ? 2.0f : specular);
        m.has_custom_blur = true;
        m.has_custom_tint = true;
        m.has_custom_border = false;
        m.has_custom_noise = true;
        m.has_custom_luminosity = true;
        m.has_custom_refraction = true;
        m.has_custom_edge_thickness = true;
        m.has_custom_dispersion = true;
        m.has_custom_specular = true;
        m.has_custom_highlight = true;
        return m;
    }

    static GlassMaterial mica(
        float radius = 40.0f,
        COLORREF tint = RGB(28, 34, 46),
        float opacity = 0.58f,
        COLORREF border = RGB(255, 255, 255),
        float border_w = 1.0f,
        float highlight = 0.24f,
        float lum_opacity = 0.55f
    ) {
        GlassMaterial m;
        m.preset = GlassPreset::Mica;
        m.blur_radius = (radius < 0.0f) ? 0.0f : ((radius > 64.0f) ? 64.0f : radius);
        m.tint_color = tint;
        m.tint_opacity = (opacity < 0.0f) ? 0.0f : ((opacity > 1.0f) ? 1.0f : opacity);
        m.border_color = border;
        m.border_width = (border_w < 0.0f) ? 0.0f : border_w;
        m.border_opacity = 0.16f;
        m.inner_highlight = (highlight < 0.0f) ? 0.0f : ((highlight > 1.0f) ? 1.0f : highlight);
        m.highlight_color = RGB(255, 255, 255);
        m.blur_passes = (m.blur_radius >= 24.0f) ? 4 : 3;
        m.noise = 0.015f;
        m.noise_scale = 1.0f;
        m.luminosity_opacity = (lum_opacity < 0.0f) ? 0.0f : ((lum_opacity > 1.0f) ? 1.0f : lum_opacity);
        m.vibrancy = 1.08f;
        m.has_custom_blur = true;
        m.has_custom_tint = true;
        m.has_custom_border = false;
        m.has_custom_noise = true;
        m.has_custom_luminosity = true;
        m.has_custom_highlight = true;
        return m;
    }

    static GlassMaterial smoked(
        float radius = 6.0f,
        COLORREF tint = RGB(9, 13, 18),
        float opacity = 0.62f,
        COLORREF border = RGB(220, 232, 248),
        float border_w = 1.0f,
        float highlight = 0.68f,
        float specular = 0.85f
    ) {
        GlassMaterial m;
        m.preset = GlassPreset::Smoked;
        m.blur_radius = (radius < 0.0f) ? 0.0f : ((radius > 64.0f) ? 64.0f : radius);
        m.tint_color = tint;
        m.tint_opacity = (opacity < 0.0f) ? 0.0f : ((opacity > 1.0f) ? 1.0f : opacity);
        m.border_color = border;
        m.border_width = (border_w < 0.0f) ? 0.0f : border_w;
        m.border_opacity = 0.48f;
        m.inner_highlight = (highlight < 0.0f) ? 0.0f : ((highlight > 1.0f) ? 1.0f : highlight);
        m.highlight_color = RGB(255, 255, 255);
        m.blur_passes = (m.blur_radius >= 16.0f) ? 3 : 2;
        m.noise = 0.01f;
        m.noise_scale = 1.0f;
        m.luminosity_opacity = 0.0f;
        m.vibrancy = 1.15f;
        m.specular_intensity = (specular < 0.0f) ? 0.0f : ((specular > 2.0f) ? 2.0f : specular);
        m.has_custom_blur = true;
        m.has_custom_tint = true;
        m.has_custom_border = false;
        m.has_custom_noise = true;
        m.has_custom_luminosity = true;
        m.has_custom_specular = true;
        m.has_custom_highlight = true;
        return m;
    }

    static GlassMaterial fluted(
        float radius = 6.0f,
        COLORREF tint = RGB(230, 240, 255),
        float opacity = 0.14f,
        COLORREF border = RGB(255, 255, 255),
        float border_w = 1.0f,
        float highlight = 0.35f,
        float frequency = 22.0f,
        float amplitude = 0.45f,
        float angle_rad = 0.0f,
        float specular = 0.65f
    ) {
        GlassMaterial m;
        m.preset = GlassPreset::Fluted;
        m.blur_radius = (radius < 0.0f) ? 0.0f : ((radius > 64.0f) ? 64.0f : radius);
        m.tint_color = tint;
        m.tint_opacity = (opacity < 0.0f) ? 0.0f : ((opacity > 1.0f) ? 1.0f : opacity);
        m.border_color = border;
        m.border_width = (border_w < 0.0f) ? 0.0f : border_w;
        m.border_opacity = 0.28f;
        m.inner_highlight = (highlight < 0.0f) ? 0.0f : ((highlight > 1.0f) ? 1.0f : highlight);
        m.highlight_color = RGB(255, 255, 255);
        m.blur_passes = (m.blur_radius >= 16.0f) ? 3 : 2;
        m.noise = 0.0f;
        m.noise_scale = 1.0f;
        m.luminosity_opacity = 0.0f;
        m.vibrancy = 1.18f;
        m.specular_intensity = (specular < 0.0f) ? 0.0f : ((specular > 2.0f) ? 2.0f : specular);
        m.flute_frequency = (frequency < 1.0f) ? 1.0f : ((frequency > 128.0f) ? 128.0f : frequency);
        m.flute_amplitude = (amplitude < 0.0f) ? 0.0f : ((amplitude > 2.0f) ? 2.0f : amplitude);
        m.flute_angle = angle_rad;
        m.has_custom_blur = true;
        m.has_custom_tint = true;
        m.has_custom_border = false;
        m.has_custom_noise = true;
        m.has_custom_luminosity = true;
        m.has_custom_specular = true;
        m.has_custom_highlight = true;
        m.has_custom_flute = true;
        return m;
    }

    static GlassMaterial prism(
        float radius = 4.0f,
        COLORREF tint = RGB(242, 248, 255),
        float opacity = 0.08f,
        COLORREF border = RGB(255, 255, 255),
        float border_w = 1.0f,
        float highlight = 0.50f,
        float refraction = 0.42f,
        float edge_thick = 22.0f,
        float dispersion = 0.045f,
        float specular = 0.85f
    ) {
        GlassMaterial m;
        m.preset = GlassPreset::Prism;
        m.blur_radius = (radius < 0.0f) ? 0.0f : ((radius > 64.0f) ? 64.0f : radius);
        m.tint_color = tint;
        m.tint_opacity = (opacity < 0.0f) ? 0.0f : ((opacity > 1.0f) ? 1.0f : opacity);
        m.border_color = border;
        m.border_width = (border_w < 0.0f) ? 0.0f : border_w;
        m.border_opacity = 0.36f;
        m.inner_highlight = (highlight < 0.0f) ? 0.0f : ((highlight > 1.0f) ? 1.0f : highlight);
        m.highlight_color = RGB(255, 255, 255);
        m.blur_passes = (m.blur_radius >= 16.0f) ? 3 : 2;
        m.noise = 0.0f;
        m.noise_scale = 1.0f;
        m.luminosity_opacity = 0.0f;
        m.vibrancy = 1.25f;
        m.refraction_strength = (refraction < 0.0f) ? 0.0f : ((refraction > 1.5f) ? 1.5f : refraction);
        m.edge_thickness = (edge_thick < 0.0f) ? 0.0f : ((edge_thick > 64.0f) ? 64.0f : edge_thick);
        m.chromatic_aberration = (dispersion < 0.0f) ? 0.0f : ((dispersion > 0.25f) ? 0.25f : dispersion);
        m.specular_intensity = (specular < 0.0f) ? 0.0f : ((specular > 2.0f) ? 2.0f : specular);
        m.has_custom_blur = true;
        m.has_custom_tint = true;
        m.has_custom_border = false;
        m.has_custom_noise = true;
        m.has_custom_luminosity = true;
        m.has_custom_refraction = true;
        m.has_custom_edge_thickness = true;
        m.has_custom_dispersion = true;
        m.has_custom_specular = true;
        m.has_custom_highlight = true;
        return m;
    }

    static GlassMaterial frostbite(
        float radius = 16.0f,
        COLORREF tint = RGB(216, 241, 255),
        float opacity = 0.24f,
        COLORREF border = RGB(224, 246, 255),
        float border_w = 1.0f,
        float highlight = 0.46f,
        float thaw_rad = 95.0f,
        float refraction = 0.28f
    ) {
        GlassMaterial m;
        m.preset = GlassPreset::Frostbite;
        m.blur_radius = (radius < 0.0f) ? 0.0f : ((radius > 64.0f) ? 64.0f : radius);
        m.tint_color = tint;
        m.tint_opacity = (opacity < 0.0f) ? 0.0f : ((opacity > 1.0f) ? 1.0f : opacity);
        m.border_color = border;
        m.border_width = (border_w < 0.0f) ? 0.0f : border_w;
        m.border_opacity = 0.42f;
        m.inner_highlight = (highlight < 0.0f) ? 0.0f : ((highlight > 1.0f) ? 1.0f : highlight);
        m.highlight_color = RGB(235, 249, 255);
        m.blur_passes = (m.blur_radius >= 24.0f) ? 4 : 3;
        m.noise = 0.025f;
        m.noise_scale = 1.0f;
        m.luminosity_opacity = 0.0f;
        m.vibrancy = 1.18f;
        m.refraction_strength = (refraction < 0.0f) ? 0.0f : ((refraction > 1.5f) ? 1.5f : refraction);
        m.thaw_radius = (thaw_rad < 8.0f) ? 8.0f : ((thaw_rad > 400.0f) ? 400.0f : thaw_rad);
        m.specular_intensity = 0.72f;
        m.has_custom_blur = true;
        m.has_custom_tint = true;
        m.has_custom_border = false;
        m.has_custom_noise = true;
        m.has_custom_luminosity = true;
        m.has_custom_refraction = true;
        m.has_custom_specular = true;
        m.has_custom_highlight = true;
        m.has_custom_thaw = true;
        return m;
    }

    static GlassMaterial crt(
        float radius = 4.0f,
        COLORREF tint = RGB(12, 22, 18),
        float opacity = 0.16f,
        COLORREF border = RGB(160, 210, 195),
        float border_w = 1.0f,
        float highlight = 0.38f,
        float curvature = 0.18f
    ) {
        GlassMaterial m;
        m.preset = GlassPreset::Crt;
        m.blur_radius = (radius < 0.0f) ? 0.0f : ((radius > 64.0f) ? 64.0f : radius);
        m.tint_color = tint;
        m.tint_opacity = (opacity < 0.0f) ? 0.0f : ((opacity > 1.0f) ? 1.0f : opacity);
        m.border_color = border;
        m.border_width = (border_w < 0.0f) ? 0.0f : border_w;
        m.border_opacity = 0.36f;
        m.inner_highlight = (highlight < 0.0f) ? 0.0f : ((highlight > 1.0f) ? 1.0f : highlight);
        m.highlight_color = RGB(220, 250, 240);
        m.blur_passes = (m.blur_radius >= 16.0f) ? 3 : 2;
        m.noise = 0.015f;
        m.noise_scale = 1.0f;
        m.luminosity_opacity = 0.0f;
        m.vibrancy = 1.15f;
        m.crt_curvature = (curvature < 0.0f) ? 0.0f : ((curvature > 1.0f) ? 1.0f : curvature);
        m.has_custom_blur = true;
        m.has_custom_tint = true;
        m.has_custom_border = false;
        m.has_custom_noise = true;
        m.has_custom_luminosity = true;
        m.has_custom_highlight = true;
        m.has_custom_crt = true;
        return m;
    }

    static GlassMaterial hex_mesh(
        float radius = 12.0f,
        COLORREF tint = RGB(14, 24, 38),
        float opacity = 0.30f,
        COLORREF border = RGB(110, 210, 255),
        float border_w = 1.0f,
        float highlight = 0.40f,
        float hex_sc = 16.0f,
        float specular = 0.85f
    ) {
        GlassMaterial m;
        m.preset = GlassPreset::HexMesh;
        m.blur_radius = (radius < 0.0f) ? 0.0f : ((radius > 64.0f) ? 64.0f : radius);
        m.tint_color = tint;
        m.tint_opacity = (opacity < 0.0f) ? 0.0f : ((opacity > 1.0f) ? 1.0f : opacity);
        m.border_color = border;
        m.border_width = (border_w < 0.0f) ? 0.0f : border_w;
        m.border_opacity = 0.40f;
        m.inner_highlight = (highlight < 0.0f) ? 0.0f : ((highlight > 1.0f) ? 1.0f : highlight);
        m.highlight_color = RGB(160, 230, 255);
        m.blur_passes = (m.blur_radius >= 24.0f) ? 4 : 3;
        m.noise = 0.01f;
        m.noise_scale = 1.0f;
        m.luminosity_opacity = 0.0f;
        m.vibrancy = 1.22f;
        m.hex_scale = (hex_sc < 4.0f) ? 4.0f : ((hex_sc > 64.0f) ? 64.0f : hex_sc);
        m.specular_intensity = (specular < 0.0f) ? 0.0f : ((specular > 2.0f) ? 2.0f : specular);
        m.has_custom_blur = true;
        m.has_custom_tint = true;
        m.has_custom_border = false;
        m.has_custom_noise = true;
        m.has_custom_luminosity = true;
        m.has_custom_specular = true;
        m.has_custom_highlight = true;
        m.has_custom_hex = true;
        return m;
    }

    static GlassMaterial depth_layered(
        float radius = 14.0f,
        COLORREF tint = RGB(220, 236, 255),
        float opacity = 0.16f,
        COLORREF border = RGB(240, 248, 255),
        float border_w = 1.2f,
        float highlight = 0.52f,
        float parallax = 14.0f,
        float specular = 0.80f
    ) {
        GlassMaterial m;
        m.preset = GlassPreset::DepthLayered;
        m.blur_radius = (radius < 0.0f) ? 0.0f : ((radius > 64.0f) ? 64.0f : radius);
        m.tint_color = tint;
        m.tint_opacity = (opacity < 0.0f) ? 0.0f : ((opacity > 1.0f) ? 1.0f : opacity);
        m.border_color = border;
        m.border_width = (border_w < 0.0f) ? 0.0f : border_w;
        m.border_opacity = 0.44f;
        m.inner_highlight = (highlight < 0.0f) ? 0.0f : ((highlight > 1.0f) ? 1.0f : highlight);
        m.highlight_color = RGB(255, 255, 255);
        m.blur_passes = (m.blur_radius >= 24.0f) ? 4 : 3;
        m.noise = 0.01f;
        m.noise_scale = 1.0f;
        m.luminosity_opacity = 0.0f;
        m.vibrancy = 1.22f;
        m.parallax_depth = (parallax < 0.0f) ? 0.0f : ((parallax > 48.0f) ? 48.0f : parallax);
        m.specular_intensity = (specular < 0.0f) ? 0.0f : ((specular > 2.0f) ? 2.0f : specular);
        m.has_custom_blur = true;
        m.has_custom_tint = true;
        m.has_custom_border = false;
        m.has_custom_noise = true;
        m.has_custom_luminosity = true;
        m.has_custom_specular = true;
        m.has_custom_highlight = true;
        m.has_custom_parallax = true;
        return m;
    }
};
using GlassStyle = GlassMaterial;

// Структура элемента интерфейса GrassGreen UI (VD+ Compositor)
struct UIElement {
    std::string type;          // "button", "label", "enter", "icon", "video", "svg"
    std::string id;            // ID или имя элемента (id / name)
    std::wstring text;         // Текст элемента
    int x = 0, y = 0;          // Координаты (window-ob)
    int local_x = 0, local_y = 0; // Координаты относительно родителя (или окна)
    bool has_pos_set = false;  // Был ли явно задан window-ob/pos
    int orig_y = 0;            // Исходный Y для анимации сдвига (slide-up)
    int orig_design_x = -1;
    int orig_design_y = -1;
    int orig_design_w = -1;
    int orig_design_h = -1;
    int orig_design_f_size = -1;
    int orig_design_radius = -1;
    int w = 160, h = 38;       // Размеры (size, size-top)
    int align = 0;             // 0 - нет, 1 - middle, 2 - left, 3 - right
    bool align_center_x = false; // Явное горизонтальное центрирование (center-x / align(center))
    bool align_center_y = false; // Явное вертикальное центрирование (center-y / align(center))
    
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
    GlassMaterial glass;                   // Расширяемый материал стекла (GlassStyle / GlassMaterial)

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

    // Слой отрисовки и метаданные исходного кода (--gui-located)
    int z_index = 0;
    std::string source_file;
    int source_line = 0;
    bool inspector_modified = false;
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

struct InspectorSnapLine {
    bool vertical = false;
    int pos = 0;
    int start = 0;
    int end = 0;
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

    // Интерактивный инспектор разметки (--gui-located)
    bool gui_located_mode = false;
    int inspector_hovered_idx = -1;
    int inspector_selected_idx = -1;
    int inspector_drag_mode = 0;
    int inspector_active_handle = -1;
    bool inspector_snap_active = false;
    bool inspector_alt_passthrough = false;
    std::string inspector_toast_text;
    float inspector_toast_alpha = 0.0f;
    const std::vector<InspectorSnapLine>* inspector_snap_lines = nullptr;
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
    struct MicaSoftwareCacheEntry {
        std::vector<uint32_t> blurred_ds;
        int dw = 0, dh = 0, ds = 1;
        int cap_x0 = 0, cap_y0 = 0, cap_w = 0, cap_h = 0;
        int rx = 0, ry = 0, rw = 0, rh = 0;
        float blur_rad = -1.0f;
        int passes = 0;
        uint64_t generation = 0;
        bool valid = false;
    };

    struct FrostedGlassSoftwareScratch {
        std::vector<uint32_t> capture;
        std::vector<uint32_t> ds_a;
        std::vector<uint32_t> ds_b;
        std::unordered_map<std::string, MicaSoftwareCacheEntry> mica_cache;
    };

    void invalidate_mica_cache(const std::string& id = "");
    uint64_t get_mica_cache_generation();

    GlassPreset parse_glass_preset(const std::string& name);
    GlassMaterial resolve_glass_material(const UIElement& elem);
    void apply_frosted_glass_software(
        uint32_t* fb, int fb_w, int fb_h, int fb_stride_px,
        float rx, float ry, float rw, float rh, float corner_radius,
        const GlassMaterial& mat,
        FrostedGlassSoftwareScratch& scratch,
        const UI25DQuad* quad25d = nullptr,
        float cursor_x = -10000.0f, float cursor_y = -10000.0f,
        const char* cache_key = nullptr
    );
    void render_legacy_frame_internal(const GuiRenderState& state, void* native_paint_ctx);
    void render_gpu_text_and_media_overlay(const GuiRenderState& state, uint32_t* bgra_pixels, int width, int height);
    void render_gpu_text_and_media_overlay_slice(
        const GuiRenderState& state, uint32_t* bgra_pixels, int width, int height,
        size_t elem_begin, size_t elem_end, bool include_header, bool include_tooltip
    );
    void render_gpu_text_and_media_overlay_list(
        const GuiRenderState& state, uint32_t* bgra_pixels, int width, int height,
        const size_t* indices, size_t count, bool include_header, bool include_tooltip
    );
    std::vector<size_t> get_sorted_element_indices(const std::vector<UIElement>& elems);
    bool is_element_visible_in_state(const UIElement& elem, const std::string& active_tab);

    // Визуальный инспектор и редактор разметки (--gui-located)
    void set_located_mode(bool enable);
    bool is_located_mode();
    void set_source_file_hint(const std::string& path);
    std::string get_source_file_hint();
    int inspector_hit_test(int mx, int my, int* out_handle = nullptr);
    bool inspector_handle_mouse_down(int mx, int my, bool shift_held, bool alt_held);
    bool inspector_handle_mouse_move(int mx, int my, bool shift_held, bool alt_held);
    bool inspector_handle_mouse_up();
    bool inspector_nudge_selected(int dx, int dy);
    bool inspector_adjust_z(int idx, int delta);
    int inspector_get_selected_index();
    void inspector_set_selected_index(int idx);
    int inspector_get_hovered_index();
    std::string inspector_generate_snippet(bool all_modified = false);
    bool inspector_save_to_source(std::string& out_summary, bool create_backup = true);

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

    // Загрузка пользовательского файла шрифта (.ttf / .otf) под заданным алиасом
    bool load_font(const std::string& alias_name, const std::string& file_path);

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
    void set_pos(const std::string& id, int x, int y);
    void set_size(const std::string& id, int w, int h);
    void apply_responsive_scaling(int new_w, int new_h);
    void set_visible(const std::string& id, bool visible);

    // Управление материалом стекла виджета (!vd++! Glass Material API)
    void set_element_glass(const std::string& id, const GlassMaterial& mat);
    GlassMaterial get_element_glass(const std::string& id);
    void set_element_glass_preset(const std::string& id, GlassPreset preset);
    void set_element_glass_blur(const std::string& id, float blur_radius);
    void set_element_glass_tint(const std::string& id, COLORREF tint_color, float tint_opacity);
    void set_element_glass_tint(const std::string& id, const std::string& hex, float tint_opacity);
    void set_element_glass_border(const std::string& id, COLORREF border_color, float border_width, float border_opacity = 1.0f);
    void set_element_glass_border(const std::string& id, const std::string& hex, float border_width);
    void set_element_glass_highlight(const std::string& id, float inner_highlight);
    void set_element_glass_noise(const std::string& id, float noise_intensity, float noise_scale = 1.0f);
    void set_element_glass_luminosity(const std::string& id, float luminosity_opacity);
    void set_element_glass_refraction(const std::string& id, float refraction_strength, float edge_thickness = -1.0f);
    void set_element_glass_dispersion(const std::string& id, float chromatic_aberration);
    void set_element_glass_specular(const std::string& id, float specular_intensity);
    void set_element_glass_flute(const std::string& id, float frequency, float amplitude, float angle_rad = 0.0f);
    void set_element_glass_thaw_radius(const std::string& id, float thaw_radius);
    void set_element_glass_crt_curvature(const std::string& id, float curvature);
    void set_element_glass_hex_scale(const std::string& id, float hex_scale);
    void set_element_glass_parallax_depth(const std::string& id, float parallax_depth);
    bool is_checked(const std::string& id);
    void add_list_item(const std::string& id, const std::string& text);
    void clear_list(const std::string& id);
    std::string get_list_selected(const std::string& id);
    bool has_element(const std::string& id);
    bool get_element_rect(const std::string& id, int& x, int& y, int& w, int& h);
    void refresh_elements();

    // Проверка активности GUI окна
    bool is_window_active();

    // Зоны хит-теста рамки окна (10px края, 16x16 углы, с исключением системных кнопок)
    enum class WindowHitZone {
        Client = 0,
        Caption,
        Left,
        Right,
        Top,
        Bottom,
        TopLeft,
        TopRight,
        BottomLeft,
        BottomRight
    };
    WindowHitZone hit_test_window_frame(int px, int py, int cw, int ch, bool is_maximized, bool is_frameless = true);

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
