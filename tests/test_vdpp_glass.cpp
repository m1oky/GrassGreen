#include "media/gui_engine.h"
#include "baremetal/GrassHAL.h"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

inline uint8_t px_r(uint32_t c) { return static_cast<uint8_t>((c >> 16) & 0xFF); }
inline uint8_t px_g(uint32_t c) { return static_cast<uint8_t>((c >> 8) & 0xFF); }
inline uint8_t px_b(uint32_t c) { return static_cast<uint8_t>(c & 0xFF); }
inline uint32_t pack_argb(uint8_t a, uint8_t r, uint8_t g, uint8_t b) {
    return (static_cast<uint32_t>(a) << 24) |
           (static_cast<uint32_t>(r) << 16) |
           (static_cast<uint32_t>(g) << 8) |
           static_cast<uint32_t>(b);
}

void test_glass_material_and_dsl() {
    std::cout << "[test] GlassMaterial API & DSL commands...\n";
    GrassGUI::reset();

    assert(GrassGUI::parse_glass_preset("frosted") == GlassPreset::Frosted);
    assert(GrassGUI::parse_glass_preset("FROSTED_GLASS") == GlassPreset::Frosted);
    assert(GrassGUI::parse_glass_preset("acrylic") == GlassPreset::Acrylic);
    assert(GrassGUI::parse_glass_preset("ACRYLIC_GLASS") == GlassPreset::Acrylic);
    assert(GrassGUI::parse_glass_preset("liquid") == GlassPreset::Liquid);
    assert(GrassGUI::parse_glass_preset("mica") == GlassPreset::Mica);
    assert(GrassGUI::parse_glass_preset("smoked") == GlassPreset::Smoked);
    assert(GrassGUI::parse_glass_preset("fluted") == GlassPreset::Fluted);
    assert(GrassGUI::parse_glass_preset("prism") == GlassPreset::Prism);
    assert(GrassGUI::parse_glass_preset("none") == GlassPreset::None);

    GlassStyle st = GlassStyle::frosted(24.0f, RGB(18, 28, 48), 0.35f, RGB(255, 255, 255), 1.0f, 0.32f);
    assert(st.is_active());
    assert(st.preset == GlassPreset::Frosted);
    assert(std::fabs(st.blur_radius - 24.0f) < 1e-4f);
    assert(std::fabs(st.tint_opacity - 0.35f) < 1e-4f);
    assert(std::fabs(st.border_width - 1.0f) < 1e-4f);
    assert(std::fabs(st.inner_highlight - 0.32f) < 1e-4f);

    GlassStyle acr = GlassStyle::acrylic();
    assert(acr.is_active());
    assert(acr.preset == GlassPreset::Acrylic);
    assert(std::fabs(acr.blur_radius - 28.0f) < 1e-4f);
    assert(std::fabs(acr.noise - 0.045f) < 1e-4f);
    assert(std::fabs(acr.noise_intensity - 0.045f) < 1e-4f);
    assert(std::fabs(acr.noise_scale - 1.0f) < 1e-4f);
    assert(std::fabs(acr.luminosity_opacity - 0.25f) < 1e-4f);

    GrassGUI::exec_command("begin_container(panel)");
    GrassGUI::exec_command("id(card_a)");
    GrassGUI::exec_command("window-ob(40, 40)");
    GrassGUI::exec_command("size(320, 200)");
    GrassGUI::exec_command("glass-preset(\"frosted\")");
    GrassGUI::exec_command("blur-radius(28)");
    GrassGUI::exec_command("tint-color(#18243c)");
    GrassGUI::exec_command("tint-opacity(0.42)");
    GrassGUI::exec_command("border-color(#FFFFFF)");
    GrassGUI::exec_command("border-width(1)");
    GrassGUI::exec_command("inner-highlight(0.36)");
    GrassGUI::exec_command("corner-radius(18)");
    GrassGUI::exec_command("label");
    GrassGUI::exec_command("id(lbl_child)");
    GrassGUI::exec_command("window-ob(20, 24)");
    GrassGUI::exec_command("size(200, 30)");
    GrassGUI::exec_command("text(\"Child Text\")");
    GrassGUI::exec_command("end_elem");
    GrassGUI::exec_command("end_container");

    GlassMaterial got = GrassGUI::get_element_glass("card_a");
    assert(got.is_active());
    assert(got.preset == GlassPreset::Frosted);
    assert(std::fabs(got.blur_radius - 28.0f) < 1e-4f);
    assert(std::fabs(got.tint_opacity - 0.42f) < 1e-4f);
    assert(std::fabs(got.border_width - 1.0f) < 1e-4f);
    assert(std::fabs(got.inner_highlight - 0.36f) < 1e-4f);
    assert(got.tint_color == RGB(0x18, 0x24, 0x3c));
    assert(got.border_color == RGB(0xFF, 0xFF, 0xFF));

    // Compact glass-style command & setters
    GrassGUI::exec_command("begin_container(card)");
    GrassGUI::exec_command("id(card_b)");
    GrassGUI::exec_command("window-ob(400, 60)");
    GrassGUI::exec_command("size(240, 140)");
    GrassGUI::exec_command("glass-style(frosted, 32, #f8fafc, 0.25, #e2e8f0, 1, 0.45)");
    GrassGUI::exec_command("end_container");
    GlassMaterial got_b = GrassGUI::get_element_glass("card_b");
    assert(got_b.is_active());
    assert(std::fabs(got_b.blur_radius - 32.0f) < 1e-4f);
    assert(std::fabs(got_b.tint_opacity - 0.25f) < 1e-4f);
    assert(std::fabs(got_b.inner_highlight - 0.45f) < 1e-4f);

    GrassGUI::set_element_glass_blur("card_b", 16.0f);
    GrassGUI::set_element_glass_tint("card_b", "#102030", 0.55f);
    GrassGUI::set_element_glass_border("card_b", "#AABBCC", 1.5f);
    GrassGUI::set_element_glass_highlight("card_b", 0.22f);
    got_b = GrassGUI::get_element_glass("card_b");
    assert(std::fabs(got_b.blur_radius - 16.0f) < 1e-4f);
    assert(got_b.tint_color == RGB(0x10, 0x20, 0x30));
    assert(std::fabs(got_b.tint_opacity - 0.55f) < 1e-4f);
    assert(got_b.border_color == RGB(0xAA, 0xBB, 0xCC));
    assert(std::fabs(got_b.border_width - 1.5f) < 1e-4f);
    assert(std::fabs(got_b.inner_highlight - 0.22f) < 1e-4f);

    assert(GrassGUI::has_element("card_a"));
    assert(GrassGUI::has_element("lbl_child"));
    assert(GrassGUI::has_element("card_b"));

    // Move container (shifts descendants) and resize without losing material state
    GrassGUI::set_pos("card_a", 100, 90);
    GrassGUI::set_size("card_a", 360, 220);
    GlassMaterial after_move = GrassGUI::get_element_glass("card_a");
    assert(after_move.is_active());
    assert(std::fabs(after_move.blur_radius - 28.0f) < 1e-4f);

    // Acrylic DSL commands & setters
    GrassGUI::exec_command("begin_container(panel)");
    GrassGUI::exec_command("id(card_acrylic)");
    GrassGUI::exec_command("window-ob(40, 260)");
    GrassGUI::exec_command("size(300, 180)");
    GrassGUI::exec_command("glass-preset(\"acrylic\")");
    GrassGUI::exec_command("glass-noise(0.06, 2.0)");
    GrassGUI::exec_command("luminosity-opacity(0.32)");
    GrassGUI::exec_command("end_container");
    GlassMaterial got_acr = GrassGUI::get_element_glass("card_acrylic");
    assert(got_acr.is_active());
    assert(got_acr.preset == GlassPreset::Acrylic);
    assert(std::fabs(got_acr.blur_radius - 28.0f) < 1e-4f);
    assert(std::fabs(got_acr.noise - 0.06f) < 1e-4f);
    assert(std::fabs(got_acr.noise_intensity - 0.06f) < 1e-4f);
    assert(std::fabs(got_acr.noise_scale - 2.0f) < 1e-4f);
    assert(std::fabs(got_acr.luminosity_opacity - 0.32f) < 1e-4f);

    GrassGUI::set_element_glass_noise("card_acrylic", 0.05f, 1.0f);
    GrassGUI::set_element_glass_luminosity("card_acrylic", 0.25f);
    got_acr = GrassGUI::get_element_glass("card_acrylic");
    assert(std::fabs(got_acr.noise - 0.05f) < 1e-4f);
    assert(std::fabs(got_acr.noise_scale - 1.0f) < 1e-4f);
    assert(std::fabs(got_acr.luminosity_opacity - 0.25f) < 1e-4f);
    GrassGUI::reset();
}

void test_software_frosted_glass_quality() {
    std::cout << "[test] Software Frosted Glass pipeline (edge padding, blur, rounded mask, highlight, border)...\n";
    GrassGUI::FrostedGlassSoftwareScratch scratch;

    // 1) Screen-edge padding test: solid cyan (0, 220, 255) under card at (0, 0)
    // With edge-clamped padded capture, edge pixels must NOT go dark!
    {
        const int W = 320, H = 240;
        std::vector<uint32_t> fb(W * H, pack_argb(255, 0, 220, 255));
        GlassMaterial mat = GlassStyle::frosted(28.0f, RGB(0, 0, 0), 0.0f, RGB(255, 255, 255), 0.0f, 0.0f);
        mat.border_opacity = 0.0f;
        mat.noise = 0.0f;
        mat.vibrancy = 1.0f;

        GrassGUI::apply_frosted_glass_software(
            fb.data(), W, H, W,
            0.0f, 0.0f, 160.0f, 120.0f, 0.0f, mat, scratch);

        uint32_t corner_in = fb[2 * W + 2];
        assert(px_g(corner_in) >= 210 && px_b(corner_in) >= 245);
        assert(px_r(corner_in) <= 10);
    }

    // 2) Blur smoothing over high-frequency vertical black/white stripes (4px period)
    {
        const int W = 400, H = 240;
        std::vector<uint32_t> fb(W * H);
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                bool white = ((x / 2) % 2) == 0;
                fb[y * W + x] = white ? pack_argb(255, 255, 255, 255) : pack_argb(255, 0, 0, 0);
            }
        }
        GlassMaterial mat = GlassStyle::frosted(24.0f, RGB(128, 128, 128), 0.0f, RGB(255, 255, 255), 0.0f, 0.0f);
        mat.border_opacity = 0.0f;
        mat.noise = 0.0f;
        mat.vibrancy = 1.0f;

        GrassGUI::apply_frosted_glass_software(
            fb.data(), W, H, W,
            60.0f, 40.0f, 240.0f, 140.0f, 20.0f, mat, scratch);

        // Interior pixels should all converge near mid-gray (~127) with very narrow spread
        int min_l = 255, max_l = 0;
        for (int x = 100; x < 260; ++x) {
            int l = px_r(fb[110 * W + x]);
            if (l < min_l) min_l = l;
            if (l > max_l) max_l = l;
        }
        assert(min_l >= 95 && max_l <= 165);
        assert((max_l - min_l) <= 25);

        // Rounded corner pixel outside corner_radius=20 circle must remain untouched!
        // At (60 + 2, 40 + 2), distance from corner arc center (80, 60) is sqrt(18^2 + 18^2) = 25.45 > 20
        uint32_t expected_outer = ((62 / 2) % 2 == 0) ? pack_argb(255, 255, 255, 255) : pack_argb(255, 0, 0, 0);
        assert(fb[42 * W + 62] == expected_outer);
    }

    // 3) Inner highlight & 1px border test over neutral dark slate (40, 44, 52)
    {
        const int W = 320, H = 240;
        std::vector<uint32_t> fb(W * H, pack_argb(255, 40, 44, 52));
        GlassMaterial mat = GlassStyle::frosted(16.0f, RGB(40, 44, 52), 0.0f, RGB(255, 255, 255), 1.0f, 0.55f);
        mat.border_opacity = 0.70f;
        mat.noise = 0.0f;
        mat.vibrancy = 1.0f;

        GrassGUI::apply_frosted_glass_software(
            fb.data(), W, H, W,
            40.0f, 40.0f, 200.0f, 140.0f, 12.0f, mat, scratch);

        int top_border_r = px_r(fb[40 * W + 140]);
        int top_inner_r  = px_r(fb[42 * W + 140]);
        int mid_inner_r  = px_r(fb[110 * W + 140]);
        int bot_inner_r  = px_r(fb[170 * W + 140]);
        assert(top_border_r > top_inner_r);
        assert(top_inner_r > mid_inner_r);
        assert(mid_inner_r >= bot_inner_r);
    }

    // 4) Downsampled blur throughput benchmark (3 cards @ 24-32px on 1280x720)
    {
        const int W = 1280, H = 720;
        std::vector<uint32_t> fb(W * H, pack_argb(255, 32, 96, 192));
        GlassMaterial m1 = GlassStyle::frosted(24.0f, RGB(20, 28, 44), 0.35f, RGB(255, 255, 255), 1.0f, 0.32f);
        GlassMaterial m2 = GlassStyle::frosted(32.0f, RGB(240, 245, 255), 0.25f, RGB(255, 255, 255), 1.0f, 0.38f);
        GlassMaterial m3 = GlassStyle::frosted(28.0f, RGB(30, 18, 48), 0.38f, RGB(220, 230, 255), 1.0f, 0.30f);

        // Warm up scratch buffer
        GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 60.0f, 80.0f, 340.0f, 220.0f, 18.0f, m1, scratch);

        const int kFrames = 20;
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kFrames; ++i) {
            GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W,  60.0f, 80.0f, 340.0f, 220.0f, 18.0f, m1, scratch);
            GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 450.0f, 80.0f, 340.0f, 220.0f, 18.0f, m2, scratch);
            GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 840.0f, 80.0f, 340.0f, 220.0f, 18.0f, m3, scratch);
        }
        auto t1 = std::chrono::steady_clock::now();
        double ms_per_frame = std::chrono::duration<double, std::milli>(t1 - t0).count() / kFrames;
        std::cout << "  -> 1280x720 software 3-card Frosted Glass (blur 24-32px): " << ms_per_frame << " ms/frame\n";
        assert(ms_per_frame < 25.0);
    }
}

void setup_demo_scene_for_renderer(std::vector<UIElement>& elems, float phase) {
    elems.clear();

    // Background vivid gradient block
    UIElement bg_block;
    bg_block.type = "panel";
    bg_block.id = "bg_orb";
    bg_block.is_container = true;
    bg_block.x = static_cast<int>(100 + 80.0f * std::sin(phase));
    bg_block.y = 60;
    bg_block.w = 220;
    bg_block.h = 180;
    bg_block.radius = 28;
    bg_block.has_gradient = true;
    bg_block.grad_color1 = RGB(255, 64, 128);
    bg_block.grad_color2 = RGB(64, 196, 255);
    bg_block.grad_angle = 45.0f;
    elems.push_back(bg_block);

    // Background high-contrast label that MUST blur behind glass card
    UIElement bg_text;
    bg_text.type = "label";
    bg_text.id = "bg_lbl";
    bg_text.text = L"VIVID BACKDROP TEXT";
    bg_text.x = 120;
    bg_text.y = 140;
    bg_text.w = 280;
    bg_text.h = 40;
    bg_text.f_size = 20;
    bg_text.txt_color = RGB(255, 255, 0);
    elems.push_back(bg_text);

    // Frosted Glass card over the orb & backdrop text
    UIElement card;
    card.type = "panel";
    card.id = "glass_card";
    card.is_container = true;
    card.is_glass = true;
    card.x = 140;
    card.y = 90;
    card.w = 320;
    card.h = 180;
    card.radius = 18;
    card.glass = GlassStyle::frosted(24.0f, RGB(24, 34, 56), 0.35f, RGB(255, 255, 255), 1.0f, 0.35f);
    elems.push_back(card);

    // Crisp child label inside Frosted Glass card (parent_idx = 2)
    UIElement child_lbl;
    child_lbl.type = "label";
    child_lbl.id = "fg_lbl";
    child_lbl.parent_idx = 2;
    child_lbl.text = L"Frosted Glass Card";
    child_lbl.x = 164;
    child_lbl.y = 114;
    child_lbl.w = 240;
    child_lbl.h = 32;
    child_lbl.f_size = 18;
    child_lbl.txt_color = RGB(255, 255, 255);
    elems.push_back(child_lbl);
}

void test_cpu_and_gpu_renderers() {
    std::cout << "[test] CpuLegacyRenderer & D3D11 GpuVdppRenderer multi-frame render...\n";

    std::vector<UIElement> elems;
    setup_demo_scene_for_renderer(elems, 0.0f);

    GuiRenderState state;
    state.width = 640;
    state.height = 360;
    state.bg_color = RGB(12, 18, 30);
    state.elements = &elems;
    state.is_modern_frameless = false;
    state.header_bar_height = 0;

    // 1) CpuLegacyRenderer in Freestanding framebuffer mode
    GrassHAL::set_freestanding(true);
    {
        CpuLegacyRenderer cpu;
        assert(cpu.initialize(nullptr, state.width, state.height));
        state.active_surface_mode = SurfaceMode::Freestanding;
        assert(cpu.render_frame(state, nullptr));
        assert(GrassHAL::g_software_fb.pixels.size() == static_cast<size_t>(state.width * state.height));

        // Verify background region around (x=110, y=75) isn't background solid clear color
        uint32_t bg_sample = GrassHAL::g_software_fb.pixels[75 * state.width + 110];
        // Verify glass card interior around (x=220, y=150) has blurred/tinted colors
        uint32_t glass_sample = GrassHAL::g_software_fb.pixels[150 * state.width + 220];
        assert(bg_sample != pack_argb(255, 12, 18, 30));
        assert(glass_sample != pack_argb(255, 12, 18, 30));
        cpu.shutdown();
    }
    GrassHAL::set_freestanding(false);

#ifdef _WIN32
    // 2) Windows GpuVdppRenderer (D3D11) offscreen hidden window render test
    state.active_surface_mode = SurfaceMode::Windowed;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"VdppGlassTestWnd";
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"VdppGlassTest",
        WS_OVERLAPPEDWINDOW, 100, 100, 640, 360,
        nullptr, nullptr, wc.hInstance, nullptr);
    assert(hwnd != nullptr);

    {
        state.hwnd = hwnd;

        // 2a) Windows GDI+ CpuLegacyRenderer (DIB HDC) render test
        HDC screenDC = GetDC(nullptr);
        HDC dibDC = CreateCompatibleDC(screenDC);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = state.width;
        bmi.bmiHeader.biHeight = -state.height;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* dibBits = nullptr;
        HBITMAP hBmp = CreateDIBSection(dibDC, &bmi, DIB_RGB_COLORS, &dibBits, nullptr, 0);
        HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(dibDC, hBmp));

        CpuLegacyRenderer cpu_gdi;
        assert(cpu_gdi.initialize(hwnd, state.width, state.height));
        assert(cpu_gdi.render_frame(state, dibDC));
        cpu_gdi.shutdown();

        uint32_t* dibPx = static_cast<uint32_t*>(dibBits);
        assert(dibPx != nullptr);
        assert((dibPx[150 * state.width + 220] & 0x00FFFFFFu) != 0x000C121Eu);

        SelectObject(dibDC, oldBmp);
        DeleteObject(hBmp);
        DeleteDC(dibDC);
        ReleaseDC(nullptr, screenDC);

        // 2b) Windows D3D11 GpuVdppRenderer render test (5 animated frames)
        GpuVdppRenderer gpu;
        bool init_ok = gpu.initialize(hwnd, state.width, state.height);
        if (init_ok) {
            for (int f = 0; f < 5; ++f) {
                setup_demo_scene_for_renderer(elems, f * 0.4f);
                state.time_sec = f * 0.016f;
                assert(gpu.render_frame(state, nullptr));
            }
            gpu.shutdown();
            std::cout << "  -> D3D11 GpuVdppRenderer initialized and rendered 5 animated glass frames.\n";
        } else {
            std::cout << "  -> D3D11 device unavailable in headless environment; CpuLegacyRenderer fallback verified.\n";
        }
    }
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
#endif
}

void test_acrylic_software_and_d3d11() {
    std::cout << "[test] Acrylic Glass (micro-noise variance, channel bounds, luminosity, CPU & D3D11)...\n";
    GrassGUI::FrostedGlassSoftwareScratch scratch;

    // 1) Micro-noise variance on a uniform background + channel bounds check
    {
        const int W = 256, H = 200;
        std::vector<uint32_t> fb(W * H, pack_argb(255, 120, 140, 160));
        GlassMaterial mat = GlassMaterial::acrylic(28.0f, RGB(24, 30, 44), 0.42f, RGB(255, 255, 255), 0.0f, 0.0f, 0.05f, 1.0f, 0.25f);
        mat.border_opacity = 0.0f;
        GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 20.0f, 20.0f, 200.0f, 150.0f, 12.0f, mat, scratch);

        double sum_r = 0.0, sum_r2 = 0.0;
        int min_r = 255, max_r = 0, count = 0;
        for (int y = 40; y < 140; ++y) {
            for (int x = 40; x < 180; ++x) {
                uint32_t c = fb[y * W + x];
                int r = px_r(c);
                int g = px_g(c);
                int b = px_b(c);
                assert(r >= 0 && r <= 255);
                assert(g >= 0 && g <= 255);
                assert(b >= 0 && b <= 255);
                sum_r += r;
                sum_r2 += static_cast<double>(r) * r;
                if (r < min_r) min_r = r;
                if (r > max_r) max_r = r;
                ++count;
            }
        }
        double mean = sum_r / count;
        double var = (sum_r2 / count) - (mean * mean);
        assert(var > 1.0); // Micro-noise produces real per-pixel variance
        assert(max_r - min_r >= 4 && max_r - min_r <= 24); // Bounded micro-grain, no banding/overflow
        std::cout << "  -> Acrylic micro-noise variance=" << var << " (range " << min_r << ".." << max_r << ")\n";
    }

    // 2) Extreme bright/dark channel clamping check (0 and 255 inputs with strong noise & highlight)
    {
        const int W = 160, H = 120;
        std::vector<uint32_t> fb(W * H, pack_argb(255, 255, 255, 255));
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W / 2; ++x) fb[y * W + x] = pack_argb(255, 0, 0, 0);
        }
        GlassMaterial mat = GlassMaterial::acrylic(20.0f, RGB(255, 255, 255), 0.15f, RGB(255, 255, 255), 1.0f, 0.5f, 0.08f, 1.0f, 0.30f);
        GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 10.0f, 10.0f, 140.0f, 100.0f, 10.0f, mat, scratch);
        for (uint32_t c : fb) {
            assert(((c >> 24) & 0xFFu) == 255u);
        }
    }

    // 3) CPU Freestanding + D3D11 Acrylic render test
    GrassHAL::set_freestanding(true);
    std::vector<UIElement> elems;
    {
        UIElement bgShape;
        bgShape.type = "card";
        bgShape.id = "bg_orb";
        bgShape.x = 120; bgShape.y = 80; bgShape.w = 180; bgShape.h = 180;
        bgShape.radius = 90;
        bgShape.has_custom_btn_color = true;
        bgShape.btn_color = RGB(236, 72, 153);
        bgShape.bg_alpha = 255;
        elems.push_back(bgShape);

        UIElement acrCard;
        acrCard.type = "card";
        acrCard.id = "acr_card";
        acrCard.is_container = true;
        acrCard.x = 160; acrCard.y = 60; acrCard.w = 300; acrCard.h = 220;
        acrCard.radius = 16;
        acrCard.glass = GlassMaterial::acrylic(28.0f, RGB(24, 30, 44), 0.42f, RGB(255, 255, 255), 1.0f, 0.45f, 0.045f, 1.0f, 0.25f);
        acrCard.is_glass = true;
        acrCard.backdrop_blur = 28.0f;
        elems.push_back(acrCard);
    }

    GuiRenderState state{};
    state.width = 640;
    state.height = 360;
    state.bg_color = RGB(12, 18, 30);
    state.elements = &elems;

    {
        CpuLegacyRenderer cpu;
        assert(cpu.initialize(nullptr, state.width, state.height));
        state.active_surface_mode = SurfaceMode::Freestanding;
        assert(cpu.render_frame(state, nullptr));
        uint32_t sample = GrassHAL::g_software_fb.pixels[150 * state.width + 240];
        assert(sample != pack_argb(255, 12, 18, 30));
        cpu.shutdown();
    }
    GrassHAL::set_freestanding(false);

#ifdef _WIN32
    state.active_surface_mode = SurfaceMode::Windowed;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"VdppAcrylicTestWnd";
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"VdppAcrylicTest", WS_OVERLAPPEDWINDOW, 100, 100, 640, 360, nullptr, nullptr, wc.hInstance, nullptr);
    assert(hwnd != nullptr);
    state.hwnd = hwnd;
    GpuVdppRenderer gpu;
    if (gpu.initialize(hwnd, state.width, state.height)) {
        for (int f = 0; f < 3; ++f) {
            state.time_sec = f * 0.016f;
            assert(gpu.render_frame(state, nullptr));
        }
        gpu.shutdown();
        std::cout << "  -> D3D11 GpuVdppRenderer rendered 3 Acrylic frames.\n";
    }
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
#endif
}

void test_liquid_glass_material_and_renderers() {
    std::cout << "[test] Liquid Glass (DSL, edge refraction, chromatic dispersion, cursor highlight, CPU & D3D11)...\n";
    GrassGUI::reset();

    assert(GrassGUI::parse_glass_preset("liquid") == GlassPreset::Liquid);
    assert(GrassGUI::parse_glass_preset("LIQUID_GLASS") == GlassPreset::Liquid);
    assert(GrassGUI::parse_glass_preset("liquid-glass") == GlassPreset::Liquid);

    GlassMaterial liq = GlassMaterial::liquid();
    assert(liq.is_active());
    assert(liq.preset == GlassPreset::Liquid);
    assert(liq.blur_radius >= 6.0f && liq.blur_radius <= 10.0f);
    assert(liq.tint_opacity >= 0.06f && liq.tint_opacity <= 0.12f);
    assert(liq.refraction_strength >= 0.25f && liq.refraction_strength <= 0.45f);
    assert(liq.edge_thickness >= 14.0f && liq.edge_thickness <= 22.0f);
    assert(liq.chromatic_aberration >= 0.015f && liq.chromatic_aberration <= 0.03f);
    assert(liq.specular_intensity > 0.2f);

    GrassGUI::exec_command("begin_container(panel)");
    GrassGUI::exec_command("id(card_liq)");
    GrassGUI::exec_command("window-ob(50, 50)");
    GrassGUI::exec_command("size(300, 180)");
    GrassGUI::exec_command("glass-preset(\"liquid\")");
    GrassGUI::exec_command("glass-refraction(0.40, 20)");
    GrassGUI::exec_command("glass-dispersion(0.025)");
    GrassGUI::exec_command("glass-specular(0.85)");
    GrassGUI::exec_command("end_container");

    GlassMaterial got_liq = GrassGUI::get_element_glass("card_liq");
    assert(got_liq.is_active());
    assert(got_liq.preset == GlassPreset::Liquid);
    assert(std::fabs(got_liq.refraction_strength - 0.40f) < 1e-4f);
    assert(std::fabs(got_liq.edge_thickness - 20.0f) < 1e-4f);
    assert(std::fabs(got_liq.chromatic_aberration - 0.025f) < 1e-4f);
    assert(std::fabs(got_liq.specular_intensity - 0.85f) < 1e-4f);

    GrassGUI::set_element_glass_refraction("card_liq", 0.32f, 16.0f);
    GrassGUI::set_element_glass_dispersion("card_liq", 0.02f);
    GrassGUI::set_element_glass_specular("card_liq", 0.90f);
    got_liq = GrassGUI::get_element_glass("card_liq");
    assert(std::fabs(got_liq.refraction_strength - 0.32f) < 1e-4f);
    assert(std::fabs(got_liq.edge_thickness - 16.0f) < 1e-4f);
    assert(std::fabs(got_liq.chromatic_aberration - 0.02f) < 1e-4f);
    assert(std::fabs(got_liq.specular_intensity - 0.90f) < 1e-4f);
    GrassGUI::reset();

    // 1) Software Liquid Glass: edge refraction & chromatic dispersion on high-contrast boundary,
    //    while keeping the flat center sharp and unshifted without rainbow artifacts.
    GrassGUI::FrostedGlassSoftwareScratch scratch;
    {
        const int W = 360, H = 220;
        std::vector<uint32_t> fb(W * H);
        // Left side (x < 68): bright white; middle-left to right (x >= 68): deep navy;
        // also a crisp vertical high-contrast stripe in the card center at x = 180 (180..181 white, 182.. navy)
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                if (x < 68) {
                    fb[y * W + x] = pack_argb(255, 255, 255, 255);
                } else if (x >= 180 && x < 186) {
                    fb[y * W + x] = pack_argb(255, 160, 160, 160);
                } else {
                    fb[y * W + x] = pack_argb(255, 10, 14, 24);
                }
            }
        }
        GlassMaterial mat = GlassMaterial::liquid(0.0f, RGB(255, 255, 255), 0.0f, RGB(255, 255, 255), 0.0f, 0.0f, 0.45f, 20.0f, 0.03f, 0.0f);
        mat.border_opacity = 0.0f;
        mat.vibrancy = 1.0f;

        // Card spans x=[60..300], y=[30..190].
        // Left bevel (x=60..80) crosses the sharp boundary at x=68:
        // At px=63, unrefracted would be white (255); refracted shifts inward (+x) past x=68 into dark (10, 14, 24)!
        // And around the refracted boundary, R and B channels split (dispersion)!
        GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 60.0f, 30.0f, 240.0f, 160.0f, 16.0f, mat, scratch, nullptr, -10000.0f, -10000.0f);

        uint32_t bevel_px = fb[110 * W + 63];
        // Refraction pulls dark interior pixels outward to x=63 (so brightness drops strongly from 255)
        assert(px_g(bevel_px) < 160);

        // Verify chromatic dispersion splits R and B across the bevel boundary
        bool found_dispersion = false;
        for (int x = 60; x < 76; ++x) {
            uint32_t c = fb[110 * W + x];
            if (std::abs(static_cast<int>(px_r(c)) - static_cast<int>(px_b(c))) >= 20) {
                found_dispersion = true;
                break;
            }
        }
        assert(found_dispersion);

        // Center of card (x=182, y=110) must stay neutral gray with zero rainbow dispersion and unshifted stripe!
        uint32_t center_stripe = fb[110 * W + 182];
        assert(px_r(center_stripe) >= 145 && px_g(center_stripe) >= 145 && px_b(center_stripe) >= 145);
        assert(std::abs(static_cast<int>(px_r(center_stripe)) - static_cast<int>(px_b(center_stripe))) <= 2);
        uint32_t center_dark = fb[110 * W + 175];
        assert(px_r(center_dark) <= 20 && px_g(center_dark) <= 25 && px_b(center_dark) <= 35);
    }

    // 2) Cursor-reactive specular highlight check
    {
        const int W = 320, H = 220;
        std::vector<uint32_t> fb_tl(W * H, pack_argb(255, 20, 28, 46));
        std::vector<uint32_t> fb_br(W * H, pack_argb(255, 20, 28, 46));
        GlassMaterial mat = GlassMaterial::liquid(6.0f, RGB(240, 248, 255), 0.08f, RGB(255, 255, 255), 1.0f, 0.45f, 0.35f, 18.0f, 0.02f, 1.1f);

        // Cursor near top-left rim vs cursor near bottom-right rim
        GrassGUI::apply_frosted_glass_software(fb_tl.data(), W, H, W, 60.0f, 40.0f, 200.0f, 140.0f, 20.0f, mat, scratch, nullptr, 68.0f, 48.0f);
        GrassGUI::apply_frosted_glass_software(fb_br.data(), W, H, W, 60.0f, 40.0f, 200.0f, 140.0f, 20.0f, mat, scratch, nullptr, 252.0f, 172.0f);

        int tl_when_tl = px_r(fb_tl[45 * W + 70]) + px_g(fb_tl[45 * W + 70]) + px_b(fb_tl[45 * W + 70]);
        int tl_when_br = px_r(fb_br[45 * W + 70]) + px_g(fb_br[45 * W + 70]) + px_b(fb_br[45 * W + 70]);
        int br_when_br = px_r(fb_br[174 * W + 248]) + px_g(fb_br[174 * W + 248]) + px_b(fb_br[174 * W + 248]);
        int br_when_tl = px_r(fb_tl[174 * W + 248]) + px_g(fb_tl[174 * W + 248]) + px_b(fb_tl[174 * W + 248]);
        assert(tl_when_tl > tl_when_br);
        assert(br_when_br > br_when_tl);
    }

    // 3) CPU Freestanding + GDI+ DIB + D3D11 Liquid Glass render test (panel + liquid button)
    GrassHAL::set_freestanding(true);
    std::vector<UIElement> elems;
    {
        UIElement bgOrb;
        bgOrb.type = "panel";
        bgOrb.id = "bg_orb";
        bgOrb.is_container = true;
        bgOrb.x = 90; bgOrb.y = 70; bgOrb.w = 240; bgOrb.h = 190;
        bgOrb.radius = 95;
        bgOrb.has_gradient = true;
        bgOrb.grad_color1 = RGB(244, 63, 94);
        bgOrb.grad_color2 = RGB(56, 189, 248);
        bgOrb.grad_angle = 45.0f;
        elems.push_back(bgOrb);

        UIElement liqCard;
        liqCard.type = "panel";
        liqCard.id = "liq_card";
        liqCard.is_container = true;
        liqCard.is_glass = true;
        liqCard.x = 140; liqCard.y = 60; liqCard.w = 320; liqCard.h = 200;
        liqCard.radius = 24;
        liqCard.glass = GlassMaterial::liquid();
        elems.push_back(liqCard);

        UIElement liqBtn;
        liqBtn.type = "button";
        liqBtn.id = "liq_btn";
        liqBtn.parent_idx = 1;
        liqBtn.is_glass = true;
        liqBtn.text = L"Liquid Action";
        liqBtn.x = 170; liqBtn.y = 185; liqBtn.w = 200; liqBtn.h = 46;
        liqBtn.radius = 23;
        liqBtn.glass = GlassMaterial::liquid(6.0f, RGB(240, 248, 255), 0.10f, RGB(255, 255, 255), 1.0f, 0.65f, 0.40f, 16.0f, 0.024f, 0.90f);
        elems.push_back(liqBtn);
    }

    GuiRenderState state{};
    state.width = 640;
    state.height = 360;
    state.bg_color = RGB(12, 18, 30);
    state.elements = &elems;
    state.cursor_x = 180;
    state.cursor_y = 90;

    {
        CpuLegacyRenderer cpu;
        assert(cpu.initialize(nullptr, state.width, state.height));
        state.active_surface_mode = SurfaceMode::Freestanding;
        assert(cpu.render_frame(state, nullptr));
        uint32_t sample = GrassHAL::g_software_fb.pixels[120 * state.width + 200];
        assert(sample != pack_argb(255, 12, 18, 30));
        cpu.shutdown();
    }
    GrassHAL::set_freestanding(false);

#ifdef _WIN32
    state.active_surface_mode = SurfaceMode::Windowed;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"VdppLiquidTestWnd";
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"VdppLiquidTest", WS_OVERLAPPEDWINDOW, 100, 100, 640, 360, nullptr, nullptr, wc.hInstance, nullptr);
    assert(hwnd != nullptr);
    state.hwnd = hwnd;

    {
        HDC screenDC = GetDC(nullptr);
        HDC dibDC = CreateCompatibleDC(screenDC);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = state.width;
        bmi.bmiHeader.biHeight = -state.height;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* dibBits = nullptr;
        HBITMAP hBmp = CreateDIBSection(dibDC, &bmi, DIB_RGB_COLORS, &dibBits, nullptr, 0);
        HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(dibDC, hBmp));
        CpuLegacyRenderer cpu_gdi;
        assert(cpu_gdi.initialize(hwnd, state.width, state.height));
        assert(cpu_gdi.render_frame(state, dibDC));
        cpu_gdi.shutdown();
        uint32_t* dibPx = static_cast<uint32_t*>(dibBits);
        assert(dibPx != nullptr);
        assert((dibPx[120 * state.width + 200] & 0x00FFFFFFu) != 0x000C121Eu);
        SelectObject(dibDC, oldBmp);
        DeleteObject(hBmp);
        DeleteDC(dibDC);
        ReleaseDC(nullptr, screenDC);
    }

    GpuVdppRenderer gpu;
    if (gpu.initialize(hwnd, state.width, state.height)) {
        for (int f = 0; f < 4; ++f) {
            state.cursor_x = 150 + f * 70;
            state.cursor_y = 80 + f * 30;
            state.time_sec = f * 0.016f;
            assert(gpu.render_frame(state, nullptr));
        }
        gpu.shutdown();
        std::cout << "  -> D3D11 GpuVdppRenderer rendered 4 Liquid Glass frames with cursor motion.\n";
    }
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
#endif
}

void test_layout_text_clipping_and_opaque_window() {
    std::cout << "[Test 6] Relative container layout, alignment, set_pos/set_size, name/text & clipping...\n";
    GrassGUI::reset();
    GrassGUI::exec_command("size(1000, 600)");
    GrassGUI::exec_command("color(#121826)");

    GrassGUI::exec_command("begin_container(panel)");
    GrassGUI::exec_command("id(parent_box)");
    GrassGUI::exec_command("window-ob(100, 80)");
    GrassGUI::exec_command("size(320, 200)");

    GrassGUI::exec_command("label !!!!");
    GrassGUI::exec_command("id(child_rel)");
    GrassGUI::exec_command("window-ob(22, 24)");
    GrassGUI::exec_command("size(200, 30)");
    GrassGUI::exec_command("name(!!Child Rel Text!!)");
    GrassGUI::exec_command("end_elem");

    GrassGUI::exec_command("label !!!!");
    GrassGUI::exec_command("id(child_centered)");
    GrassGUI::exec_command("window-ob(10, 70)");
    GrassGUI::exec_command("size(120, 28)");
    GrassGUI::exec_command("middle");
    GrassGUI::exec_command("text(!!Centered Inside Parent!!)");
    GrassGUI::exec_command("end_elem");

    GrassGUI::exec_command("button !!!!");
    GrassGUI::exec_command("id(child_btn)");
    GrassGUI::exec_command("window-ob(22, 130)");
    GrassGUI::exec_command("size(116, 40)");
    GrassGUI::exec_command("name(!!- Blur (8px)!!)");
    GrassGUI::exec_command("end_elem");

    GrassGUI::exec_command("end_container");

    int x = 0, y = 0, w = 0, h = 0;
    assert(GrassGUI::get_element_rect("parent_box", x, y, w, h));
    assert(x == 100 && y == 80 && w == 320 && h == 200);

    // Relative coordinates summed strictly with parent
    assert(GrassGUI::get_element_rect("child_rel", x, y, w, h));
    assert(x == 122 && y == 104 && w == 200 && h == 30);
    assert(GrassGUI::get_text("child_rel") == "Child Rel Text");

    // Centered strictly inside parent_box (100 + (320 - 120) / 2 = 200), NOT window (1000 - 120)/2 = 440
    assert(GrassGUI::get_element_rect("child_centered", x, y, w, h));
    assert(x == 200 && y == 150);
    assert(GrassGUI::get_text("child_centered") == "Centered Inside Parent");

    // Parentheses inside button name preserved
    assert(GrassGUI::get_text("child_btn") == "- Blur (8px)");

    // set_pos on parent shifts all children without double offset or reset
    GrassGUI::set_pos("parent_box", 140, 110);
    assert(GrassGUI::get_element_rect("child_rel", x, y, w, h));
    assert(x == 162 && y == 134);
    assert(GrassGUI::get_element_rect("child_centered", x, y, w, h));
    assert(x == 240 && y == 180);

    // set_pos on child takes parent-relative coords
    GrassGUI::set_pos("child_rel", 12, 18);
    assert(GrassGUI::get_element_rect("child_rel", x, y, w, h));
    assert(x == 152 && y == 128);

    // set_size on container re-centers aligned children cleanly within updated parent width
    GrassGUI::set_size("parent_box", 400, 220);
    assert(GrassGUI::get_element_rect("child_centered", x, y, w, h));
    assert(x == 140 + (400 - 120) / 2);

    // Verify freestanding / CPU DIB opaque background & child container clipping
    const int tw = 480, th = 280;
    GrassHAL::set_freestanding(true);
    GrassHAL::g_software_fb.init(tw, th, pack_argb(255, 12, 18, 30));

    UIElement p;
    p.type = "panel"; p.is_container = true;
    p.x = 40; p.y = 40; p.w = 180; p.h = 120;
    p.btn_color = RGB(24, 30, 44); p.bg_alpha = 255; p.radius = 12;

    UIElement c;
    c.type = "label"; c.parent_idx = 0;
    c.x = 50; c.y = 50; c.w = 320; c.h = 30;
    c.f_size = 18; c.txt_color = RGB(255, 255, 255); c.alpha = 255;
    c.text = L"WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW";

    std::vector<UIElement> elems = { p, c };
    GuiRenderState st{};
    st.width = tw;
    st.height = th;
    st.bg_color = RGB(12, 18, 30);
    st.bg_alpha = 255;
    st.window_is_glass = false;
    st.elements = &elems;

    {
        CpuLegacyRenderer cpu;
        assert(cpu.initialize(nullptr, tw, th));
        st.active_surface_mode = SurfaceMode::Freestanding;
        assert(cpu.render_frame(st, nullptr));
        // Outside parent container (x=260, y=64) must remain opaque bg_color without text spill
        uint32_t outside_px = GrassHAL::g_software_fb.pixels[64 * tw + 260];
        assert((outside_px & 0xFF000000u) == 0xFF000000u);
        assert(((outside_px >> 16) & 0xFFu) <= 22 && ((outside_px >> 8) & 0xFFu) <= 28 && (outside_px & 0xFFu) <= 38);
        cpu.shutdown();
    }
    GrassHAL::set_freestanding(false);
    GrassGUI::reset();
    std::cout << "  -> Layout, alignment, set_pos/set_size, name/text & clipping assertions passed.\n";
}

void test_mica_smoked_fluted_prism_materials() {
    std::cout << "[test] Mica, Smoked, Fluted & Prism Glass (factories, DSL, mica_cache, Software FB & D3D11)...\n";
    GrassGUI::reset();

    // 1. Factory defaults
    GlassMaterial m_mica = GlassMaterial::mica();
    assert(m_mica.is_active() && m_mica.preset == GlassPreset::Mica);
    assert(m_mica.blur_radius >= 30.0f && m_mica.luminosity_opacity >= 0.45f);

    GlassMaterial m_smoked = GlassMaterial::smoked();
    assert(m_smoked.is_active() && m_smoked.preset == GlassPreset::Smoked);
    assert(m_smoked.tint_color == RGB(0x09, 0x0D, 0x12));
    assert(std::fabs(m_smoked.tint_opacity - 0.62f) < 1e-4f);
    assert(std::fabs(m_smoked.blur_radius - 6.0f) < 1e-4f);
    assert(std::fabs(m_smoked.vibrancy - 1.15f) < 1e-4f);
    assert(std::fabs(m_smoked.border_width - 1.0f) < 1e-4f);

    GlassMaterial m_fluted = GlassMaterial::fluted();
    assert(m_fluted.is_active() && m_fluted.preset == GlassPreset::Fluted);
    assert(m_fluted.flute_frequency >= 10.0f && m_fluted.flute_amplitude > 0.1f);

    GlassMaterial m_prism = GlassMaterial::prism();
    assert(m_prism.is_active() && m_prism.preset == GlassPreset::Prism);
    assert(std::fabs(m_prism.chromatic_aberration - 0.045f) < 1e-4f);
    assert(std::fabs(m_prism.edge_thickness - 22.0f) < 1e-4f);

    // 2. DSL commands
    GrassGUI::exec_command("begin_container(panel)");
    GrassGUI::exec_command("id(p_mica)");
    GrassGUI::exec_command("window-ob(20, 20)");
    GrassGUI::exec_command("size(260, 140)");
    GrassGUI::exec_command("glass-preset(\"mica\")");
    GrassGUI::exec_command("corner-radius(14)");
    GrassGUI::exec_command("end_container");
    assert(GrassGUI::get_element_glass("p_mica").preset == GlassPreset::Mica);

    GrassGUI::exec_command("begin_container(panel)");
    GrassGUI::exec_command("id(p_smoked)");
    GrassGUI::exec_command("window-ob(300, 20)");
    GrassGUI::exec_command("size(260, 140)");
    GrassGUI::exec_command("glass-preset(\"smoked\")");
    GrassGUI::exec_command("corner-radius(14)");
    GrassGUI::exec_command("end_container");
    GlassMaterial g_smoked = GrassGUI::get_element_glass("p_smoked");
    assert(g_smoked.preset == GlassPreset::Smoked);
    assert(g_smoked.tint_color == RGB(0x09, 0x0D, 0x12));
    assert(std::fabs(g_smoked.tint_opacity - 0.62f) < 1e-4f);

    GrassGUI::exec_command("begin_container(panel)");
    GrassGUI::exec_command("id(p_fluted)");
    GrassGUI::exec_command("window-ob(20, 180)");
    GrassGUI::exec_command("size(260, 140)");
    GrassGUI::exec_command("glass-preset(\"fluted\")");
    GrassGUI::exec_command("flute-frequency(20)");
    GrassGUI::exec_command("flute-amplitude(0.55)");
    GrassGUI::exec_command("flute-angle(0.15)");
    GrassGUI::exec_command("corner-radius(14)");
    GrassGUI::exec_command("end_container");
    GlassMaterial g_fluted = GrassGUI::get_element_glass("p_fluted");
    assert(g_fluted.preset == GlassPreset::Fluted);
    assert(std::fabs(g_fluted.flute_frequency - 20.0f) < 1e-4f);
    assert(std::fabs(g_fluted.flute_amplitude - 0.55f) < 1e-4f);
    assert(std::fabs(g_fluted.flute_angle - 0.15f) < 1e-4f);

    GrassGUI::exec_command("begin_container(panel)");
    GrassGUI::exec_command("id(p_prism)");
    GrassGUI::exec_command("window-ob(300, 180)");
    GrassGUI::exec_command("size(260, 140)");
    GrassGUI::exec_command("glass-preset(\"prism\")");
    GrassGUI::exec_command("corner-radius(14)");
    GrassGUI::exec_command("end_container");
    GlassMaterial g_prism = GrassGUI::get_element_glass("p_prism");
    assert(g_prism.preset == GlassPreset::Prism);
    assert(std::fabs(g_prism.chromatic_aberration - 0.045f) < 1e-4f);
    assert(std::fabs(g_prism.edge_thickness - 22.0f) < 1e-4f);

    // 3. Software FB tests
    const int W = 320, H = 200;
    GrassGUI::FrostedGlassSoftwareScratch scratch;

    // 3a. Mica cache test: second render uses cached blurred backdrop until invalidated
    std::vector<uint32_t> fb(W * H, pack_argb(255, 30, 120, 210));
    GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 20.0f, 20.0f, 240.0f, 140.0f, 12.0f, m_mica, scratch, nullptr, -10000.0f, -10000.0f, "mica_card");
    assert(scratch.mica_cache.count("mica_card") == 1 && scratch.mica_cache["mica_card"].valid);
    uint32_t mica_c1 = fb[90 * W + 140];

    // Change background to bright red, render WITHOUT invalidation -> cache hit keeps bluish mica backdrop
    std::fill(fb.begin(), fb.end(), pack_argb(255, 240, 20, 20));
    GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 20.0f, 20.0f, 240.0f, 140.0f, 12.0f, m_mica, scratch, nullptr, -10000.0f, -10000.0f, "mica_card");
    uint32_t mica_c2 = fb[90 * W + 140];
    assert(mica_c1 == mica_c2);

    // Invalidate cache -> now recomputes from red background
    GrassGUI::invalidate_mica_cache("mica_card");
    std::fill(fb.begin(), fb.end(), pack_argb(255, 240, 20, 20));
    GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 20.0f, 20.0f, 240.0f, 140.0f, 12.0f, m_mica, scratch, nullptr, -10000.0f, -10000.0f, "mica_card");
    uint32_t mica_c3 = fb[90 * W + 140];
    assert(px_r(mica_c3) > px_b(mica_c3) + 15);

    // 3b. Smoked glass test: dark center, brighter sharp top-left bevel
    std::fill(fb.begin(), fb.end(), pack_argb(255, 180, 190, 200));
    GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 20.0f, 20.0f, 240.0f, 140.0f, 12.0f, m_smoked, scratch);
    uint32_t smoked_center = fb[90 * W + 140];
    uint32_t smoked_top_edge = fb[21 * W + 140];
    assert(px_r(smoked_center) < 90 && px_g(smoked_center) < 95 && px_b(smoked_center) < 105);
    assert(px_r(smoked_top_edge) > px_r(smoked_center) + 20);

    // 3c. Fluted glass test: diagonal/vertical wave distortion across a horizontal color gradient/step
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            uint8_t v = (x < 140) ? 20 : 235;
            fb[y * W + x] = pack_argb(255, v, v, v);
        }
    }
    GlassMaterial fluted_diag = GlassMaterial::fluted(4.0f, RGB(230, 240, 255), 0.12f, RGB(255, 255, 255), 1.0f, 0.35f, 16.0f, 0.65f, 0.2f, 0.65f);
    GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 20.0f, 20.0f, 240.0f, 140.0f, 12.0f, fluted_diag, scratch);
    // Neighboring pixels along a row near the step must show non-zero variation from flutes
    int fluted_diffs = 0;
    for (int x = 35; x < 235; ++x) {
        if (std::abs((int)px_g(fb[90 * W + x]) - (int)px_g(fb[90 * W + x + 1])) > 2) {
            ++fluted_diffs;
        }
    }
    assert(fluted_diffs >= 6);

    // 3d. Prism glass test: clean undistorted center + strong RGB dispersion on bevel
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            // High contrast horizontal & vertical step inside bevel (x=28, y=28) and uniform neutral gray in center
            bool checker = ((x < 32 && y < 32) || (x > 240));
            uint8_t v = checker ? 245 : 30;
            if (x > 80 && x < 200 && y > 55 && y < 125) v = 128; // uniform center
            fb[y * W + x] = pack_argb(255, v, v, v);
        }
    }
    GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 20.0f, 20.0f, 240.0f, 140.0f, 12.0f, m_prism, scratch, nullptr, 30.0f, 30.0f);
    uint32_t prism_center = fb[90 * W + 140];
    // Center has minimal tint on neutral gray (128): R, G, B stay close together (undistorted)
    assert(std::abs((int)px_r(prism_center) - (int)px_b(prism_center)) <= 15);
    // Bevel near step (x=29..36, y=28) has RGB dispersion or spectral iridescence
    int max_chroma = 0;
    for (int x = 24; x <= 40; ++x) {
        uint32_t p = fb[28 * W + x];
        int cdiff = std::max({ std::abs((int)px_r(p) - (int)px_g(p)),
                               std::abs((int)px_g(p) - (int)px_b(p)),
                               std::abs((int)px_r(p) - (int)px_b(p)) });
        max_chroma = std::max(max_chroma, cdiff);
    }
    assert(max_chroma >= 12);

    // 4. D3D11 GpuVdppRenderer multi-frame render with Mica, Smoked, Fluted, Prism
#if defined(_WIN32)
    {
        WNDCLASSEXA wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "GrassVdppPack1TestWnd";
        RegisterClassExA(&wc);

        HWND hwnd = CreateWindowExA(0, wc.lpszClassName, "Pack1Test", WS_OVERLAPPEDWINDOW,
                                    0, 0, 640, 360, nullptr, nullptr, wc.hInstance, nullptr);
        assert(hwnd != nullptr);

        GpuVdppRenderer gpu;
        if (gpu.initialize(hwnd, 640, 360)) {
            std::vector<UIElement> els(4);
            els[0].type = "panel"; els[0].is_container = true; els[0].id = "g_mica";
            els[0].x = 20; els[0].y = 20; els[0].w = 280; els[0].h = 150; els[0].radius = 16;
            els[0].glass = GlassMaterial::mica();

            els[1].type = "panel"; els[1].is_container = true; els[1].id = "g_smoked";
            els[1].x = 340; els[1].y = 20; els[1].w = 280; els[1].h = 150; els[1].radius = 16;
            els[1].glass = GlassMaterial::smoked();

            els[2].type = "panel"; els[2].is_container = true; els[2].id = "g_fluted";
            els[2].x = 20; els[2].y = 190; els[2].w = 280; els[2].h = 150; els[2].radius = 16;
            els[2].glass = GlassMaterial::fluted();

            els[3].type = "panel"; els[3].is_container = true; els[3].id = "g_prism";
            els[3].x = 340; els[3].y = 190; els[3].w = 280; els[3].h = 150; els[3].radius = 16;
            els[3].glass = GlassMaterial::prism();

            GuiRenderState st{};
            st.width = 640; st.height = 360;
            st.bg_color = RGB(14, 22, 38); st.bg_alpha = 255;
            st.elements = &els;
            st.active_surface_mode = SurfaceMode::Windowed;

            for (int f = 0; f < 4; ++f) {
                st.time_sec = 0.016f * (float)f;
                st.cursor_x = 360 + f * 35;
                st.cursor_y = 220 + f * 12;
                assert(gpu.render_frame(st, nullptr));
            }
            GrassGUI::invalidate_mica_cache();
            assert(gpu.render_frame(st, nullptr));
            gpu.shutdown();
            std::cout << "  -> D3D11 GpuVdppRenderer rendered Mica, Smoked, Fluted & Prism frames.\n";
        }
        DestroyWindow(hwnd);
        UnregisterClassA(wc.lpszClassName, wc.hInstance);
    }
#endif

    GrassGUI::reset();
}

void test_frostbite_crt_hex_depth_materials() {
    std::cout << "[test] Frostbite, CRT, Hex-Mesh & Depth-Layered Glass (factories, DSL, Software FB & D3D11)...\n";
    GrassGUI::reset();

    // 1. Preset parsing & factories
    assert(GrassGUI::parse_glass_preset("frostbite") == GlassPreset::Frostbite);
    assert(GrassGUI::parse_glass_preset("frostbite_glass") == GlassPreset::Frostbite);
    assert(GrassGUI::parse_glass_preset("crt") == GlassPreset::Crt);
    assert(GrassGUI::parse_glass_preset("scanline") == GlassPreset::Crt);
    assert(GrassGUI::parse_glass_preset("hex-mesh") == GlassPreset::HexMesh);
    assert(GrassGUI::parse_glass_preset("hexmesh") == GlassPreset::HexMesh);
    assert(GrassGUI::parse_glass_preset("depth-layered") == GlassPreset::DepthLayered);
    assert(GrassGUI::parse_glass_preset("depth") == GlassPreset::DepthLayered);

    GlassMaterial m_frost = GlassMaterial::frostbite();
    assert(m_frost.preset == GlassPreset::Frostbite && m_frost.is_active());
    assert(m_frost.tint_color == RGB(216, 241, 255));
    assert(std::fabs(m_frost.thaw_radius - 95.0f) < 1e-4f);

    GlassMaterial m_crt = GlassMaterial::crt();
    assert(m_crt.preset == GlassPreset::Crt && m_crt.is_active());
    assert(std::fabs(m_crt.crt_curvature - 0.18f) < 1e-4f);

    GlassMaterial m_hex = GlassMaterial::hex_mesh();
    assert(m_hex.preset == GlassPreset::HexMesh && m_hex.is_active());
    assert(std::fabs(m_hex.hex_scale - 16.0f) < 1e-4f);

    GlassMaterial m_depth = GlassMaterial::depth_layered();
    assert(m_depth.preset == GlassPreset::DepthLayered && m_depth.is_active());
    assert(std::fabs(m_depth.parallax_depth - 14.0f) < 1e-4f);

    // 2. DSL commands & setters
    GrassGUI::exec_command("begin_container(panel)");
    GrassGUI::exec_command("id(p_frost)");
    GrassGUI::exec_command("window-ob(10, 10)");
    GrassGUI::exec_command("size(220, 140)");
    GrassGUI::exec_command("glass-preset(\"frostbite\")");
    GrassGUI::exec_command("thaw-radius(110)");
    GrassGUI::exec_command("end_container");
    GlassMaterial got_frost = GrassGUI::get_element_glass("p_frost");
    assert(got_frost.preset == GlassPreset::Frostbite);
    assert(std::fabs(got_frost.thaw_radius - 110.0f) < 1e-4f);

    GrassGUI::exec_command("begin_container(panel)");
    GrassGUI::exec_command("id(p_crt)");
    GrassGUI::exec_command("window-ob(240, 10)");
    GrassGUI::exec_command("size(220, 140)");
    GrassGUI::exec_command("glass-preset(\"scanline\")");
    GrassGUI::exec_command("crt-curvature(0.24)");
    GrassGUI::exec_command("end_container");
    GlassMaterial got_crt = GrassGUI::get_element_glass("p_crt");
    assert(got_crt.preset == GlassPreset::Crt);
    assert(std::fabs(got_crt.crt_curvature - 0.24f) < 1e-4f);

    GrassGUI::exec_command("begin_container(panel)");
    GrassGUI::exec_command("id(p_hex)");
    GrassGUI::exec_command("window-ob(10, 160)");
    GrassGUI::exec_command("size(220, 140)");
    GrassGUI::exec_command("glass-preset(\"hex-mesh\")");
    GrassGUI::exec_command("hex-scale(20)");
    GrassGUI::exec_command("end_container");
    GlassMaterial got_hex = GrassGUI::get_element_glass("p_hex");
    assert(got_hex.preset == GlassPreset::HexMesh);
    assert(std::fabs(got_hex.hex_scale - 20.0f) < 1e-4f);

    GrassGUI::exec_command("begin_container(panel)");
    GrassGUI::exec_command("id(p_depth)");
    GrassGUI::exec_command("window-ob(240, 160)");
    GrassGUI::exec_command("size(220, 140)");
    GrassGUI::exec_command("glass-preset(\"depth-layered\")");
    GrassGUI::exec_command("parallax-depth(18)");
    GrassGUI::exec_command("end_container");
    GlassMaterial got_depth = GrassGUI::get_element_glass("p_depth");
    assert(got_depth.preset == GlassPreset::DepthLayered);
    assert(std::fabs(got_depth.parallax_depth - 18.0f) < 1e-4f);

    GrassGUI::set_element_glass_thaw_radius("p_frost", 80.0f);
    GrassGUI::set_element_glass_crt_curvature("p_crt", 0.15f);
    GrassGUI::set_element_glass_hex_scale("p_hex", 14.0f);
    GrassGUI::set_element_glass_parallax_depth("p_depth", 12.0f);
    assert(std::fabs(GrassGUI::get_element_glass("p_frost").thaw_radius - 80.0f) < 1e-4f);
    assert(std::fabs(GrassGUI::get_element_glass("p_crt").crt_curvature - 0.15f) < 1e-4f);
    assert(std::fabs(GrassGUI::get_element_glass("p_hex").hex_scale - 14.0f) < 1e-4f);
    assert(std::fabs(GrassGUI::get_element_glass("p_depth").parallax_depth - 12.0f) < 1e-4f);

    // 3. Software FB tests
    const int W = 320, H = 200;
    GrassGUI::FrostedGlassSoftwareScratch scratch;
    std::vector<uint32_t> fb(W * H);

    // 3a. Frostbite: frozen edge has cold tint/crystals; thawed region near cursor stays closer to dark background
    std::fill(fb.begin(), fb.end(), pack_argb(255, 24, 30, 42));
    GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 20.0f, 20.0f, 240.0f, 140.0f, 12.0f, m_frost, scratch, nullptr, 50.0f, 90.0f);
    uint32_t frost_thawed = fb[90 * W + 50];
    uint32_t frost_frozen = fb[24 * W + 240];
    assert(px_b(frost_frozen) > px_b(frost_thawed) + 15);

    // 3b. CRT: scanlines + RGB aperture grille + vignette
    std::fill(fb.begin(), fb.end(), pack_argb(255, 160, 160, 160));
    GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 20.0f, 20.0f, 240.0f, 140.0f, 4.0f, m_crt, scratch);
    uint32_t crt_r0 = fb[90 * W + 138]; // x % 3 == 0 -> R boosted
    uint32_t crt_g0 = fb[90 * W + 139]; // x % 3 == 1 -> G boosted
    uint32_t crt_b0 = fb[90 * W + 140]; // x % 3 == 2 -> B boosted
    uint32_t crt_row_odd = fb[91 * W + 139]; // adjacent row -> darker scanline
    assert(px_r(crt_r0) > px_g(crt_r0) + 10);
    assert(px_g(crt_g0) > px_r(crt_g0) + 10);
    assert(px_b(crt_b0) > px_g(crt_b0) + 10);
    assert(px_g(crt_g0) > px_g(crt_row_odd) + 10);

    // 3c. Hex-Mesh: cursor proximity brightens hex cells around mousePos
    std::fill(fb.begin(), fb.end(), pack_argb(255, 20, 28, 40));
    GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 20.0f, 20.0f, 240.0f, 140.0f, 12.0f, m_hex, scratch, nullptr, 80.0f, 90.0f);
    int near_b_sum = 0, far_b_sum = 0;
    for (int y = 78; y <= 102; ++y) {
        for (int x = 68; x <= 92; ++x) near_b_sum += px_b(fb[y * W + x]);
        for (int x = 220; x <= 244; ++x) far_b_sum += px_b(fb[y * W + x]);
    }
    assert(near_b_sum > far_b_sum + 2000);

    // 3d. Depth-Layered: cursor left vs cursor right shifts backdrop via physical parallax
    auto fill_step_bg = [&]() {
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                uint8_t v = (x < 140) ? 25 : 230;
                fb[y * W + x] = pack_argb(255, v, v, v);
            }
        }
    };
    fill_step_bg();
    GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 20.0f, 20.0f, 240.0f, 140.0f, 12.0f, m_depth, scratch, nullptr, 20.0f, 90.0f);
    uint32_t depth_left = fb[90 * W + 140];
    fill_step_bg();
    GrassGUI::apply_frosted_glass_software(fb.data(), W, H, W, 20.0f, 20.0f, 240.0f, 140.0f, 12.0f, m_depth, scratch, nullptr, 260.0f, 90.0f);
    uint32_t depth_right = fb[90 * W + 140];
    assert(std::abs((int)px_g(depth_left) - (int)px_g(depth_right)) >= 40);

    // 4. D3D11 GpuVdppRenderer multi-frame render with Frostbite, Crt, HexMesh, DepthLayered
#if defined(_WIN32)
    {
        WNDCLASSEXA wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "GrassVdppPack2TestWnd";
        RegisterClassExA(&wc);

        HWND hwnd = CreateWindowExA(0, wc.lpszClassName, "Pack2Test", WS_OVERLAPPEDWINDOW,
                                    0, 0, 640, 360, nullptr, nullptr, wc.hInstance, nullptr);
        assert(hwnd != nullptr);

        GpuVdppRenderer gpu;
        if (gpu.initialize(hwnd, 640, 360)) {
            std::vector<UIElement> els(4);
            els[0].type = "panel"; els[0].is_container = true; els[0].id = "g_frostbite";
            els[0].x = 20; els[0].y = 20; els[0].w = 280; els[0].h = 150; els[0].radius = 16;
            els[0].glass = GlassMaterial::frostbite();

            els[1].type = "panel"; els[1].is_container = true; els[1].id = "g_crt";
            els[1].x = 340; els[1].y = 20; els[1].w = 280; els[1].h = 150; els[1].radius = 6;
            els[1].glass = GlassMaterial::crt();

            els[2].type = "panel"; els[2].is_container = true; els[2].id = "g_hexmesh";
            els[2].x = 20; els[2].y = 190; els[2].w = 280; els[2].h = 150; els[2].radius = 14;
            els[2].glass = GlassMaterial::hex_mesh();

            els[3].type = "panel"; els[3].is_container = true; els[3].id = "g_depth";
            els[3].x = 340; els[3].y = 190; els[3].w = 280; els[3].h = 150; els[3].radius = 14;
            els[3].glass = GlassMaterial::depth_layered();

            GuiRenderState st{};
            st.width = 640; st.height = 360;
            st.bg_color = RGB(14, 22, 38); st.bg_alpha = 255;
            st.elements = &els;
            st.active_surface_mode = SurfaceMode::Windowed;

            for (int f = 0; f < 4; ++f) {
                st.time_sec = 0.016f * (float)f;
                st.cursor_x = 80 + f * 120;
                st.cursor_y = 90 + f * 45;
                assert(gpu.render_frame(st, nullptr));
            }
            gpu.shutdown();
            std::cout << "  -> D3D11 GpuVdppRenderer rendered Frostbite, Crt, HexMesh & DepthLayered frames.\n";
        }
        DestroyWindow(hwnd);
        UnregisterClassA(wc.lpszClassName, wc.hInstance);
    }
#endif

    GrassGUI::reset();
}

void test_window_resize_hit_zones_and_crisp_text() {
    std::cout << "[test] Window resize hit zones (16x16 corners, 10px edges) & crisp integer text...\n";
    GrassGUI::reset();
    GrassGUI::exec_command("window-header(glass, right, default)");
    const int W = 800, H = 600;

    // 1) 16x16 corners
    assert(GrassGUI::hit_test_window_frame(0, 0, W, H, false, true) == GrassGUI::WindowHitZone::TopLeft);
    assert(GrassGUI::hit_test_window_frame(15, 15, W, H, false, true) == GrassGUI::WindowHitZone::TopLeft);
    assert(GrassGUI::hit_test_window_frame(0, H - 16, W, H, false, true) == GrassGUI::WindowHitZone::BottomLeft);
    assert(GrassGUI::hit_test_window_frame(15, H - 1, W, H, false, true) == GrassGUI::WindowHitZone::BottomLeft);
    assert(GrassGUI::hit_test_window_frame(W - 1, H - 1, W, H, false, true) == GrassGUI::WindowHitZone::BottomRight);
    assert(GrassGUI::hit_test_window_frame(W - 16, H - 16, W, H, false, true) == GrassGUI::WindowHitZone::BottomRight);
    // Outer top-right corner outside close button (close button is x:[W-42..W-6], y:[4..34])
    assert(GrassGUI::hit_test_window_frame(W - 2, 2, W, H, false, true) == GrassGUI::WindowHitZone::TopRight);
    // Inside close button -> must NOT be overlapped by resize zone
    assert(GrassGUI::hit_test_window_frame(W - 12, 10, W, H, false, true) == GrassGUI::WindowHitZone::Client);

    // 2) 10px edges
    assert(GrassGUI::hit_test_window_frame(9, 200, W, H, false, true) == GrassGUI::WindowHitZone::Left);
    assert(GrassGUI::hit_test_window_frame(10, 200, W, H, false, true) == GrassGUI::WindowHitZone::Client);
    assert(GrassGUI::hit_test_window_frame(W - 10, 200, W, H, false, true) == GrassGUI::WindowHitZone::Right);
    assert(GrassGUI::hit_test_window_frame(W - 11, 200, W, H, false, true) == GrassGUI::WindowHitZone::Client);
    assert(GrassGUI::hit_test_window_frame(300, 9, W, H, false, true) == GrassGUI::WindowHitZone::Top);
    assert(GrassGUI::hit_test_window_frame(300, 10, W, H, false, true) == GrassGUI::WindowHitZone::Caption);
    assert(GrassGUI::hit_test_window_frame(300, H - 10, W, H, false, true) == GrassGUI::WindowHitZone::Bottom);
    assert(GrassGUI::hit_test_window_frame(300, H - 11, W, H, false, true) == GrassGUI::WindowHitZone::Client);

    // 3) Maximized window disables resize borders (header top becomes Caption, left edge becomes Client)
    assert(GrassGUI::hit_test_window_frame(0, 0, W, H, true, true) == GrassGUI::WindowHitZone::Caption);
    assert(GrassGUI::hit_test_window_frame(5, 200, W, H, true, true) == GrassGUI::WindowHitZone::Client);

    // 4) Crisp small text (<16px) overlay rasterization & integer pixel snapping
    {
        std::vector<UIElement> els(1);
        els[0].type = "label";
        els[0].id = "small_txt";
        els[0].x = 12; els[0].y = 14; els[0].w = 180; els[0].h = 24;
        els[0].f_size = 11;
        els[0].txt_color = RGB(255, 255, 255);
        els[0].text = L"Crisp 11px Label";

        GuiRenderState st{};
        st.width = 240; st.height = 64;
        st.bg_color = RGB(16, 20, 28); st.bg_alpha = 255;
        st.elements = &els;
        st.active_surface_mode = SurfaceMode::Windowed;

        std::vector<uint32_t> px((size_t)st.width * (size_t)st.height, 0u);
        GrassGUI::render_gpu_text_and_media_overlay(st, px.data(), st.width, st.height);
        int non_zero_alpha = 0;
        for (uint32_t c : px) {
            if (((c >> 24) & 0xFFu) > 0) ++non_zero_alpha;
        }
        assert(non_zero_alpha > 20);
    }

    GrassGUI::reset();
}

void test_custom_font_loading_and_rendering() {
    std::cout << "[test] Custom font loading (.ttf/.otf) & rendering...\n";
    GrassGUI::reset();

    assert(!GrassGUI::load_font("MissingFont", "nonexistent_custom_font_12345.ttf"));

    const char* candidates[] = {
#if defined(_WIN32)
        "C:\\Windows\\Fonts\\consola.ttf",
        "C:\\Windows\\Fonts\\arial.ttf",
        "C:\\Windows\\Fonts\\segoeui.ttf",
#else
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
#endif
    };
    std::string found_font;
    for (const char* cand : candidates) {
        std::FILE* fp = std::fopen(cand, "rb");
        if (fp) {
            std::fclose(fp);
            found_font = cand;
            break;
        }
    }

    if (!found_font.empty()) {
        assert(GrassGUI::load_font("CustomTestFont", found_font));

        // DSL inheritance: window -> panel -> label
        GrassGUI::exec_command("font(\"CustomTestFont\")");
        GrassGUI::exec_command("begin_container(panel)");
        GrassGUI::exec_command("id(font_panel)");
        GrassGUI::exec_command("label \"Inherited Custom Font\"");
        GrassGUI::exec_command("id(lbl_inherited)");
        GrassGUI::exec_command("end_elem");
        GrassGUI::exec_command("label \"Direct Font File\"");
        GrassGUI::exec_command("id(lbl_direct)");
        GrassGUI::exec_command("font-file(\"" + found_font + "\")");
        GrassGUI::exec_command("end_elem");
        GrassGUI::exec_command("end_container");

        std::vector<UIElement> els(2);
        els[0].type = "label";
        els[0].id = "custom_alias_lbl";
        els[0].x = 12; els[0].y = 10; els[0].w = 220; els[0].h = 28;
        els[0].f_size = 16;
        els[0].f_style = L"CustomTestFont";
        els[0].txt_color = RGB(255, 255, 255);
        els[0].text = L"CustomTestFont 123";

        els[1].type = "button";
        els[1].id = "custom_path_btn";
        els[1].x = 12; els[1].y = 44; els[1].w = 220; els[1].h = 34;
        els[1].f_size = 15;
        els[1].f_style = std::wstring(found_font.begin(), found_font.end());
        els[1].txt_color = RGB(240, 253, 244);
        els[1].text = L"Direct Path Button";

        GuiRenderState st{};
        st.width = 260; st.height = 96;
        st.bg_color = RGB(16, 20, 28); st.bg_alpha = 255;
        st.elements = &els;
        st.active_surface_mode = SurfaceMode::Windowed;

        std::vector<uint32_t> px((size_t)st.width * (size_t)st.height, 0u);
        GrassGUI::render_gpu_text_and_media_overlay(st, px.data(), st.width, st.height);
        int non_zero_alpha = 0;
        for (uint32_t c : px) {
            if (((c >> 24) & 0xFFu) > 0) ++non_zero_alpha;
        }
        assert(non_zero_alpha > 20);
    }

    GrassGUI::reset();
}

void test_responsive_scaling_and_centering() {
    std::cout << "[test] Responsive scaling & hierarchical centering (1280x720 <-> 1920x1080)...\n";
    GrassGUI::reset();
    GrassGUI::exec_command("size(1280, 720)");

    GrassGUI::exec_command("begin_container(panel)");
    GrassGUI::exec_command("id(center_panel)");
    GrassGUI::exec_command("size(480, 320)");
    GrassGUI::exec_command("align(center)");

    GrassGUI::exec_command("label !!Header!!");
    GrassGUI::exec_command("id(child_rel)");
    GrassGUI::exec_command("window-ob(20, 24)");
    GrassGUI::exec_command("size(200, 32)");
    GrassGUI::exec_command("end_elem");

    GrassGUI::exec_command("button !!Action!!");
    GrassGUI::exec_command("id(child_mid)");
    GrassGUI::exec_command("size(140, 40)");
    GrassGUI::exec_command("middle");
    GrassGUI::exec_command("end_elem");

    GrassGUI::exec_command("end_container");

    int x = 0, y = 0, w = 0, h = 0;
    assert(GrassGUI::get_element_rect("center_panel", x, y, w, h));
    assert(x == 400 && y == 200 && w == 480 && h == 320);

    assert(GrassGUI::get_element_rect("child_rel", x, y, w, h));
    assert(x == 420 && y == 224 && w == 200 && h == 32);

    assert(GrassGUI::get_element_rect("child_mid", x, y, w, h));
    assert(x == 570 && y == 340 && w == 140 && h == 40);

    // Resize up to 1920x1080 (1.5x)
    GrassGUI::apply_responsive_scaling(1920, 1080);
    assert(GrassGUI::get_element_rect("center_panel", x, y, w, h));
    assert(x == 600 && y == 300 && w == 720 && h == 480);

    assert(GrassGUI::get_element_rect("child_rel", x, y, w, h));
    assert(x == 630 && y == 336 && w == 300 && h == 48);

    assert(GrassGUI::get_element_rect("child_mid", x, y, w, h));
    assert(x == 855 && y == 510 && w == 210 && h == 60);

    // Resize to asymmetric 2560x1080: centered container stays strictly centered in 0..2560 x 0..1080
    GrassGUI::apply_responsive_scaling(2560, 1080);
    assert(GrassGUI::get_element_rect("center_panel", x, y, w, h));
    assert(x == 920 && y == 300 && w == 720 && h == 480);

    assert(GrassGUI::get_element_rect("child_rel", x, y, w, h));
    assert(x == 950 && y == 336 && w == 300 && h == 48);

    assert(GrassGUI::get_element_rect("child_mid", x, y, w, h));
    assert(x == 1175 && y == 510 && w == 210 && h == 60);

    // Repeated resize cycles back to 1280x720 must have zero rounding drift
    GrassGUI::apply_responsive_scaling(1600, 900);
    GrassGUI::apply_responsive_scaling(1920, 1080);
    GrassGUI::apply_responsive_scaling(1280, 720);

    assert(GrassGUI::get_element_rect("center_panel", x, y, w, h));
    assert(x == 400 && y == 200 && w == 480 && h == 320);

    assert(GrassGUI::get_element_rect("child_rel", x, y, w, h));
    assert(x == 420 && y == 224 && w == 200 && h == 32);

    assert(GrassGUI::get_element_rect("child_mid", x, y, w, h));
    assert(x == 570 && y == 340 && w == 140 && h == 40);

    // Root container with explicit window-ob + align(center) must still center strictly on client area
    GrassGUI::reset();
    GrassGUI::exec_command("size(1280, 720)");
    GrassGUI::exec_command("begin_container(panel)");
    GrassGUI::exec_command("id(root_with_pos)");
    GrassGUI::exec_command("window-ob(40, 60)");
    GrassGUI::exec_command("size(800, 500)");
    GrassGUI::exec_command("align(center)");
    GrassGUI::exec_command("button !!Btn!!");
    GrassGUI::exec_command("id(btn_in_root)");
    GrassGUI::exec_command("window-ob(20, 30)");
    GrassGUI::exec_command("size(120, 40)");
    GrassGUI::exec_command("end_elem");
    GrassGUI::exec_command("end_container");

    assert(GrassGUI::get_element_rect("root_with_pos", x, y, w, h));
    assert(x == 240 && y == 110 && w == 800 && h == 500);
    assert(GrassGUI::get_element_rect("btn_in_root", x, y, w, h));
    assert(x == 260 && y == 140);

    GrassGUI::apply_responsive_scaling(1920, 1080);
    assert(GrassGUI::get_element_rect("root_with_pos", x, y, w, h));
    assert(x == 360 && y == 165 && w == 1200 && h == 750);
    assert(GrassGUI::get_element_rect("btn_in_root", x, y, w, h));
    assert(x == 390 && y == 210);

    GrassGUI::apply_responsive_scaling(2560, 1080);
    assert(GrassGUI::get_element_rect("root_with_pos", x, y, w, h));
    assert(x == 680 && y == 165 && w == 1200 && h == 750);

    GrassGUI::reset();
}

} // namespace

int main() {
    test_glass_material_and_dsl();
    test_software_frosted_glass_quality();
    test_cpu_and_gpu_renderers();
    test_acrylic_software_and_d3d11();
    test_liquid_glass_material_and_renderers();
    test_layout_text_clipping_and_opaque_window();
    test_mica_smoked_fluted_prism_materials();
    test_frostbite_crt_hex_depth_materials();
    test_window_resize_hit_zones_and_crisp_text();
    test_custom_font_loading_and_rendering();
    test_responsive_scaling_and_centering();
    std::cout << "ALL VDPP GLASS MATERIAL TESTS PASSED (PACK 1 + PACK 2)!\n";
    return 0;
}
