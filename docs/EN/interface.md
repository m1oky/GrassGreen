# `!interface!` Library — Reactive Vector GUI Engine (VD+ / VD++, v5.0)

> **Status:** GrassGreen v5.0 Graphical Stack (`!interface!`, `!vd!`, `!vd+!`, `!vd++!`)  
> **Purpose:** Build high-performance reactive desktop applications, system monitors, audio synthesizers, IDEs, and OS shells with zero external GUI frameworks.  
> **Style:** Modern CSS-grade vector rendering: subpixel anti-aliased rounding, linear gradients, box shadows, frosted glass (`blur` / `backdrop_blur` / Aero/Mica), neon glow, SVG vectors, video playback, tooltips, custom cursors, customizable headers, and 2.5D/3D scene objects.  
> **Note:** For direct pixel framebuffer rendering and screen capture (DXGI / X11 MIT-SHM / LFB), see [`!display!`](display.md).

---

## 1. Reactive Data Binding & Widget ID API

In GrassGreen v5.0, widgets feature two-way binding with `take` variables and dynamic manipulation via `id(...)`:

### Widget Manipulation Functions
- `set_text(widget_id, value)` — dynamically updates text on a `label`, `button`, `enter`, or `checkbox`. Numbers and expressions convert automatically and redraw without flicker.
- `get_text(widget_id)` — reads the current string from an `enter` field or widget into a `take` variable.
- `set_val(widget_id, number | string)` — sets a numeric or string widget value (`progress` `0..100`, `slider` `min..max`, `checkbox` `1`/`0`, `enter` text).
- `get_val(widget_id)` — returns the numeric (`double`) value of a `progress`, `slider`, `checkbox`, or `enter`.
- `set_color(widget_id, hex)` — changes text color dynamically.
- `set_bg(widget_id, hex)` — changes background or button color dynamically.
- `set_visible(widget_id, bool)` — controls widget visibility.
- `hide(widget_id)` / `show(widget_id)` — shorthand visibility helpers.
- `is_checked(widget_id)` — returns `true` / `false` for a checkbox.
- `vdpp_info()` — returns active VD++ renderer backend info.

### Variable Interpolation `{var}`
Strings such as `label "Used RAM: {ram_used} MB"` automatically interpolate local/global `take` variables as well as `!hardware!` metrics (`{hw_cpu_cores}`, `{hw_cpu_threads}`, `{hw_cpu_freq}`, `{hw_ram_used}`, `{hw_ram_total}`).

---

## 2. Non-Blocking Timer: `every(ms)`

For real-time dashboards and animations, `every(milliseconds)` runs on the native 60 FPS message loop (`WM_TIMER`) without freezing mouse or keyboard input:

```grass
every(1000) {
    take ram = ram_used_mb();
    set_text("ram_lbl", "RAM: " + to_str(ram) + " MB");
    set_val("ram_progress", (ram * 100) / ram_total_mb());

    if (ram > 4000) {
        set_color("ram_lbl", "#ef4444");
    } else {
        set_color("ram_lbl", "#22c55e");
    }
}
```

---

## 3. Event Handlers & Sound Binding

### `on_click` and `on_change` Blocks
```grass
button "Run Analysis" {
    id(btn_start);
    tooltip("Click to start background test");
    cursor("pointer");
    click-sound(false);

    on_click {
        counter = counter + 1;
        set_text("status_lbl", "Clicks: " + to_str(counter));
        set_bg("btn_start", "#15803d");
    }
}

slider(0, 100, 50) {
    id(volume_slider);
    on_change {
        take cur_vol = get_val("volume_slider");
        set_text("vol_lbl", "Volume: " + to_str(cur_vol) + "%");
    }
}
```

### Sound & Procedural Synth Binding
- Declarative widget directives: `click-synth(waveform, freq_hz, duration_ms, volume)`, `click-sound("path.wav" | true | false)`, `hover-synth(...)`, `hover-sound(...)`.
- Programmatic binding: `bind_synth(target_id, waveform, freq_hz, duration_ms, volume)`, `bind_sound(target_id, "path.wav")` (supports `"all"` / `"buttons"`), and `attach_sound(func_name, ...)`.
- Audio calls inside UI callbacks execute asynchronously without blocking the 60 FPS render loop.

---

## 4. Persistent Layout Frame & Tabs (`tab`)

Widgets placed directly inside `window { ... }` outside `tab` blocks remain visible across all tabs; `click-switch("tab_name")` or `switch("tab_name")` / `switch_tab("tab_name")` switches the active tab:

```grass
window {
    label "My Application" { window-ob(20, 20); size(200, 30); }
    button "Tab 1" { window-ob(20, 60); click-switch("tab1"); }
    button "Tab 2" { window-ob(130, 60); click-switch("tab2"); }

    tab "tab1" {
        label "Tab 1 Content" { window-ob(20, 110); }
    }

    tab "tab2" {
        label "Tab 2 Content" { window-ob(20, 110); }
    }
}
```

---

## 5. Widgets, Effects & UX Modifiers

- **Widgets:** `progress(percent)`, `slider(min, max, default)`, `checkbox("Label")`, `list` / `scroll-box` (`add_item`, `clear_list`, `get_selected`), `label`, `button`, `enter`.
- **UX Modifiers:** `tooltip("...")`, `cursor("pointer" | "text" | "default" | "none")`, `disabled(true | false)`.
- **Window & VD++ Effects:** `auto_size_display()`, `border-radius-app(r)`, `header("emerald" | "native" | "glass" | "modern" | "none")`, `fullscreen()`, `surface("freestanding")`, `blur(radius)`, `backdrop_blur(radius)`, `blur_passes(n)`, `blur_noise(val)`, `blur_vibrancy(val)`, `blur_tint(hex)`.

---

## 6. Complete Example: Reactive Task Manager

```grass
!GrassGreen!
!interface!
!hardware!

int main() {
    take counter = 0;

    window {
        title("GrassGreen Task Manager v5.0");
        size(640, 520);
        theme("dark");
        border-radius-app(12);

        label "System Monitor" {
            window-ob(30, 20);
            size(300, 26);
            text-color(#22c55e);
            font-size(18);
            font-weight("bold");
        }

        checkbox "Auto-refresh" {
            id(chk_refresh);
            window-ob(450, 20);
            size(160, 24);
            val("1");
            cursor("pointer");
        }

        button "Metrics" {
            window-ob(30, 60);
            size(120, 32);
            click-switch("metrics");
            click-sound(false);
            cursor("pointer");
        }

        button "Processes" {
            window-ob(160, 60);
            size(120, 32);
            click-switch("procs");
            click-sound(false);
            cursor("pointer");
        }

        tab "metrics" {
            label "Memory: {hw_ram_used} MB / {hw_ram_total} MB" {
                id(ram_lbl);
                window-ob(30, 110);
                size(580, 24);
                font-size(14);
            }

            progress(50) {
                id(ram_bar);
                window-ob(30, 140);
                size(580, 20);
                tooltip("RAM Utilization");
            }

            button "Flush Cache" {
                id(btn_flush);
                window-ob(30, 180);
                size(200, 36);
                cursor("pointer");
                click-sound(false);
                on_click {
                    set_text("btn_flush", "Flushed!");
                    set_bg("btn_flush", "#2563eb");
                }
            }
        }

        tab "procs" {
            list {
                id(plist);
                window-ob(30, 110);
                size(580, 220);
                item("grassc.exe - 14 MB");
                item("GrassVM.Core - 38 MB");
                item("System Daemon - 2 MB");
            }

            button "Add Process" {
                window-ob(30, 345);
                size(180, 34);
                cursor("pointer");
                click-sound(false);
                on_click {
                    add_item("plist", "Worker Task #" + to_str(counter));
                }
            }
        }

        every(1000) {
            counter = counter + 1;
            take used = ram_used_mb();
            take tot = ram_total_mb();
            if (tot > 0) {
                take pct = (used * 100) / tot;
                set_val("ram_bar", pct);
                if (pct > 80) {
                    set_color("ram_lbl", "#ef4444");
                } else {
                    set_color("ram_lbl", "#22c55e");
                }
            }
        }

        show();
    }
    return 0;
}
```
