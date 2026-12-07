#include "media/gui_engine.h"
#include "baremetal/GrassHAL.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#include <map>
#include <string>
std::map<std::string, std::wstring> variables_cache;

namespace {

std::string read_all_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    assert(in.is_open());
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void test_located_mode_and_selection() {
    std::cout << "[test] --gui-located mode, source_loc, Z-order & hit-test...\n";
    GrassGUI::set_located_mode(true);
    GrassGUI::reset();
    assert(GrassGUI::is_located_mode() == true); // mode persists across reset()

    GrassGUI::exec_command("size(800, 600)");

    GrassGUI::exec_command("begin_container(panel, box_a)");
    GrassGUI::exec_command("source_loc(10, !!dummy.grass!!)");
    GrassGUI::exec_command("window-ob(40, 60)");
    GrassGUI::exec_command("size(300, 220)");

    GrassGUI::exec_command("button !!Click Me!!");
    GrassGUI::exec_command("id(btn_child)");
    GrassGUI::exec_command("source_loc(14, !!dummy.grass!!)");
    GrassGUI::exec_command("window-ob(20, 140)");
    GrassGUI::exec_command("size(160, 40)");
    GrassGUI::exec_command("end_elem");

    GrassGUI::exec_command("label !!Centered!!");
    GrassGUI::exec_command("id(lbl_mid)");
    GrassGUI::exec_command("window-ob(10, 20)");
    GrassGUI::exec_command("size(120, 24)");
    GrassGUI::exec_command("middle");
    GrassGUI::exec_command("end_elem");

    GrassGUI::exec_command("end_container");

    GrassGUI::exec_command("begin_container(panel, box_b)");
    GrassGUI::exec_command("source_loc(25, !!dummy.grass!!)");
    GrassGUI::exec_command("window-ob(200, 100)");
    GrassGUI::exec_command("size(180, 120)");
    GrassGUI::exec_command("end_container");

    // Alt passthrough should NOT intercept mouse down
    assert(GrassGUI::inspector_handle_mouse_down(65, 210, false, true) == false);

    // Hit-test at (65, 210) -> inside btn_child (40+20=60..220, 60+140=200..240)
    int h = -1;
    int hit_child = GrassGUI::inspector_hit_test(65, 210, &h);
    assert(hit_child == 1);
    assert(h == -1);

    // Hit-test at (220, 110) -> box_b overlaps box_a and was created later, so box_b wins
    int hit_b = GrassGUI::inspector_hit_test(220, 110, nullptr);
    assert(hit_b == 3);

    // Increase box_a Z-index (including descendants) -> box_a should now be on top of box_b
    assert(GrassGUI::inspector_adjust_z(0, 2));
    int hit_after_z = GrassGUI::inspector_hit_test(220, 110, nullptr);
    assert(hit_after_z == 0);
}

void test_drag_snap_resize_and_nudge() {
    std::cout << "[test] Dragging (local_x/local_y + descendants), Shift snap, 8-handle resize & arrow nudge...\n";
    GrassGUI::set_located_mode(true);
    GrassGUI::reset();
    GrassGUI::exec_command("size(800, 600)");

    GrassGUI::exec_command("begin_container(panel, card_1)");
    GrassGUI::exec_command("window-ob(100, 100)");
    GrassGUI::exec_command("size(240, 180)");

    GrassGUI::exec_command("label !!Aligned Title!!");
    GrassGUI::exec_command("id(lbl_center)");
    GrassGUI::exec_command("window-ob(10, 16)");
    GrassGUI::exec_command("size(100, 24)");
    GrassGUI::exec_command("middle");
    GrassGUI::exec_command("end_elem");

    GrassGUI::exec_command("button !!Action!!");
    GrassGUI::exec_command("id(btn_1)");
    GrassGUI::exec_command("window-ob(20, 80)");
    GrassGUI::exec_command("size(120, 36)");
    GrassGUI::exec_command("end_elem");
    GrassGUI::exec_command("end_container");

    // Sibling panel at x=400, y=103 for magnetic snap test
    GrassGUI::exec_command("begin_container(panel, card_2)");
    GrassGUI::exec_command("window-ob(400, 103)");
    GrassGUI::exec_command("size(200, 180)");
    GrassGUI::exec_command("end_container");

    // 1. Select & drag card_1 by (+30, +25) without snap
    assert(GrassGUI::inspector_handle_mouse_down(110, 150, false, false));
    assert(GrassGUI::inspector_get_selected_index() == 0);
    assert(GrassGUI::inspector_handle_mouse_move(140, 175, false, false));
    assert(GrassGUI::inspector_handle_mouse_up());

    int x = 0, y = 0, w = 0, h = 0;
    assert(GrassGUI::get_element_rect("card_1", x, y, w, h));
    assert(x == 130 && y == 125 && w == 240 && h == 180);
    // Child button must have moved with container while preserving local_x/local_y
    assert(GrassGUI::get_element_rect("btn_1", x, y, w, h));
    assert(x == 150 && y == 205);

    // 2. Drag btn_1 inside card_1 -> updates btn_1 local_x / local_y relative to card_1
    assert(GrassGUI::inspector_handle_mouse_down(160, 215, false, false));
    assert(GrassGUI::inspector_get_selected_index() == 2);
    assert(GrassGUI::inspector_handle_mouse_move(175, 225, false, false));
    assert(GrassGUI::inspector_handle_mouse_up());
    assert(GrassGUI::get_element_rect("btn_1", x, y, w, h));
    assert(x == 165 && y == 215);

    // 3. Arrow key nudge on selected btn_1 (+5 -> +1, then +10 with Shift-style call)
    assert(GrassGUI::inspector_nudge_selected(1, -2));
    assert(GrassGUI::get_element_rect("btn_1", x, y, w, h));
    assert(x == 166 && y == 213);

    // 4. Drag card_1 with Shift near y=103 (magnetic snap to card_2 top edge)
    assert(GrassGUI::inspector_handle_mouse_down(140, 135, false, false));
    assert(GrassGUI::inspector_get_selected_index() == 0);
    assert(GrassGUI::inspector_handle_mouse_move(140, 114, true, false)); // raw y = 125 + (114-135) = 104, within 6px of 103
    assert(GrassGUI::inspector_handle_mouse_up());
    assert(GrassGUI::get_element_rect("card_1", x, y, w, h));
    assert(y == 103); // Magnetic snap aligned card_1 top to card_2 top!

    // 5. Resize card_1 via bottom-right handle (handle 4 at x+w, y+h)
    int br_x = x + w, br_y = y + h;
    int hit_h = -1;
    assert(GrassGUI::inspector_hit_test(br_x, br_y, &hit_h) == 0);
    assert(hit_h == 4);
    assert(GrassGUI::inspector_handle_mouse_down(br_x, br_y, false, false));
    assert(GrassGUI::inspector_handle_mouse_move(br_x + 60, br_y + 40, false, false));
    assert(GrassGUI::inspector_handle_mouse_up());
    assert(GrassGUI::get_element_rect("card_1", x, y, w, h));
    assert(w == 300 && h == 220);

    // Aligned child lbl_center (middle) must have re-centered inside new width 300!
    int lx = 0, ly = 0, lw = 0, lh = 0;
    assert(GrassGUI::get_element_rect("lbl_center", lx, ly, lw, lh));
    assert(lx == x + (300 - 100) / 2);

    // 6. 2.5D element Z-depth check
    GrassGUI::exec_command("begin_container(panel, card_25d)");
    GrassGUI::exec_command("window-ob(40, 380)");
    GrassGUI::exec_command("size(160, 80)");
    GrassGUI::exec_command("rotate-y(15)");
    GrassGUI::exec_command("depth(20)");
    GrassGUI::exec_command("end_container");
    assert(GrassGUI::inspector_adjust_z(4, 1));
    GrassGUI::inspector_set_selected_index(4);
    std::string snip25 = GrassGUI::inspector_generate_snippet(false);
    assert(snip25.find("z-index(1);") != std::string::npos);
    assert(snip25.find("depth(30);") != std::string::npos);
}

void test_snippet_and_save_to_source() {
    std::cout << "[test] Ctrl+C snippet generation & Ctrl+S safe source patching with .bak...\n";
    const std::string tmp_path = "tests/_tmp_gui_located_save.grass";
    const std::string bak_path = tmp_path + ".bak";
    std::remove(tmp_path.c_str());
    std::remove(bak_path.c_str());

    const std::string initial_src =
        "!GrassGreen!\n"
        "!vd++!\n"
        "int main() {\n"
        "    window {\n"
        "        size-top(800, 600);\n"
        "        panel(main_card) {\n"
        "            window-ob(50, 60);\n"
        "            size(300, 200);\n"
        "            button(inner_btn) {\n"
        "                window-ob(20, 30);\n"
        "                size(120, 40);\n"
        "                name(\"Save Test\");\n"
        "                on_click {\n"
        "                    set_text(\"inner_btn\", \"Clicked\");\n"
        "                }\n"
        "            }\n"
        "        }\n"
        "    }\n"
        "    return 0;\n"
        "}\n";

    {
        std::ofstream out(tmp_path, std::ios::binary);
        assert(out.is_open());
        out.write(initial_src.data(), (std::streamsize)initial_src.size());
    }

    GrassGUI::set_located_mode(true);
    GrassGUI::reset();
    GrassGUI::set_source_file_hint(tmp_path);
    GrassGUI::exec_command("size(800, 600)");

    GrassGUI::exec_command("begin_container(panel, main_card)");
    GrassGUI::exec_command("source_loc(6, !!" + tmp_path + "!!)");
    GrassGUI::exec_command("window-ob(50, 60)");
    GrassGUI::exec_command("size(300, 200)");

    GrassGUI::exec_command("button !!Save Test!!");
    GrassGUI::exec_command("id(inner_btn)");
    GrassGUI::exec_command("source_loc(9, !!" + tmp_path + "!!)");
    GrassGUI::exec_command("window-ob(20, 30)");
    GrassGUI::exec_command("size(120, 40)");
    GrassGUI::exec_command("end_elem");
    GrassGUI::exec_command("end_container");

    // Move main_card to (90, 110) and adjust inner_btn size + Z
    GrassGUI::inspector_set_selected_index(0);
    assert(GrassGUI::inspector_nudge_selected(40, 50));

    GrassGUI::inspector_set_selected_index(1);
    assert(GrassGUI::inspector_nudge_selected(12, 8));
    assert(GrassGUI::inspector_adjust_z(1, 3));

    std::string snippet = GrassGUI::inspector_generate_snippet(false);
    assert(snippet.find("button(inner_btn)") != std::string::npos);
    assert(snippet.find("window-ob(32, 38);") != std::string::npos);
    assert(snippet.find("z-index(3);") != std::string::npos);

    std::string summary;
    assert(GrassGUI::inspector_save_to_source(summary, true));

    std::string bak_content = read_all_file(bak_path);
    assert(bak_content == initial_src);

    std::string saved = read_all_file(tmp_path);
    assert(saved.find("window-ob(90, 110);") != std::string::npos);
    assert(saved.find("window-ob(32, 38);") != std::string::npos);
    assert(saved.find("z-index(3);") != std::string::npos);
    // Ensure on_click body and unrelated text are completely intact
    assert(saved.find("set_text(\"inner_btn\", \"Clicked\");") != std::string::npos);

    std::remove(tmp_path.c_str());
    std::remove(bak_path.c_str());
}

void test_hud_overlay_renderers() {
    std::cout << "[test] HUD overlay rendering on CpuLegacyRenderer & GpuVdppRenderer...\n";
    GrassGUI::set_located_mode(true);
    GrassGUI::reset();

    std::vector<UIElement> elems;
    UIElement p;
    p.type = "panel"; p.id = "hud_panel"; p.is_container = true;
    p.x = 60; p.y = 50; p.local_x = 60; p.local_y = 50; p.w = 280; p.h = 180;
    p.radius = 14; p.has_custom_btn_color = true; p.btn_color = RGB(24, 34, 56);
    elems.push_back(p);

    UIElement b;
    b.type = "button"; b.id = "hud_btn"; b.parent_idx = 0; b.text = L"Inspect";
    b.x = 84; b.y = 140; b.local_x = 24; b.local_y = 90; b.w = 180; b.h = 44;
    b.radius = 12; b.inspector_modified = true; b.z_index = 2;
    elems.push_back(b);

    InspectorSnapLine sl{ true, 60, 0, 360 };
    std::vector<InspectorSnapLine> snaps = { sl };

    GuiRenderState state{};
    state.width = 640;
    state.height = 360;
    state.bg_color = RGB(10, 14, 24);
    state.elements = &elems;
    state.gui_located_mode = true;
    state.inspector_hovered_idx = 0;
    state.inspector_selected_idx = 1;
    state.inspector_drag_mode = 1;
    state.inspector_snap_active = true;
    state.inspector_toast_text = "Copied markup to clipboard!";
    state.inspector_toast_alpha = 1.0f;
    state.inspector_snap_lines = &snaps;

    GrassHAL::set_freestanding(true);
    {
        CpuLegacyRenderer cpu;
        assert(cpu.initialize(nullptr, state.width, state.height));
        state.active_surface_mode = SurfaceMode::Freestanding;
        assert(cpu.render_frame(state, nullptr));
        cpu.shutdown();
    }
    GrassHAL::set_freestanding(false);

#ifdef _WIN32
    state.active_surface_mode = SurfaceMode::Windowed;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"GuiLocatedHudTestWnd";
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"GuiLocatedHudTest", WS_OVERLAPPEDWINDOW,
                                100, 100, 640, 360, nullptr, nullptr, wc.hInstance, nullptr);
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

        // Selection border at (84, 140) should be green-ish (#22C55E)
        uint32_t* dibPx = static_cast<uint32_t*>(dibBits);
        assert(dibPx != nullptr);
        uint32_t handlePx = dibPx[140 * state.width + 84];
        assert(((handlePx >> 8) & 0xFFu) > 150u);

        SelectObject(dibDC, oldBmp);
        DeleteObject(hBmp);
        DeleteDC(dibDC);
        ReleaseDC(nullptr, screenDC);
    }

    GpuVdppRenderer gpu;
    if (gpu.initialize(hwnd, state.width, state.height)) {
        assert(gpu.render_frame(state, nullptr));
        gpu.shutdown();
        std::cout << "  -> D3D11 GpuVdppRenderer rendered --gui-located HUD overlay.\n";
    }
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
#endif
}

} // namespace

int main() {
    test_located_mode_and_selection();
    test_drag_snap_resize_and_nudge();
    test_snippet_and_save_to_source();
    test_hud_overlay_renderers();
    std::cout << "ALL --gui-located INSPECTOR TESTS PASSED!\n";
    return 0;
}
