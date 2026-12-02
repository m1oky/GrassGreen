# `!2DGraphics!` Module — 2D Engine & Sprite Animation (v5.0)

The `!2DGraphics!` module (aliases: `!2d!`, `!gfx2d!`) provides a cross-platform 2D engine for games, visualizations, and interactive interfaces with hardware-backed presentation on Windows and Linux as well as a software framebuffer for Bare-Metal.

*(For zero-allocation SIMD/SSE2 pixel rendering and desktop screen capture in v5.0, see [`!display!`](display.md).)*

---

## Window, Loop & Input

- `g2d_window(w, h, title)` — creates a graphics window at the given resolution.
- `g2d_is_open()` — returns `1` while the window remains open.
- `g2d_clear(r, g, b)` — clears the screen with an RGB color (`0.0..1.0`).
- `g2d_present()` — presents the rendered frame.
- `g2d_dt()` — frame delta time in seconds.
- `g2d_key_down(key)` — checks key state (`"SPACE"`, `"ENTER"`, `"UP"`, `"DOWN"`, `"LEFT"`, `"RIGHT"`, `"W"`, `"A"`, `"S"`, `"D"`).
- `g2d_mouse_x()` / `g2d_mouse_y()` — current mouse cursor coordinates in the window.
- `g2d_mouse_btn(btn)` — checks mouse button state (`0` = left, `1` = right).
- `g2d_bind_framebuffer(addr, w, h, pitch)` — binds directly to a Bare-Metal framebuffer.
- `g2d_rect(x, y, w, h, color)`, `g2d_circle(x, y, r, color)`, `g2d_line(x1, y1, x2, y2, color)`, `g2d_text(x, y, str, size, color)`, `g2d_close()`.

---

## Textures & Sprites

- `g2d_load_tex(path)` — loads an image texture.
- `g2d_draw_sprite(tex, x, y, w, h, angle, alpha)` — draws a sprite centered at `(x, y)` with scale, rotation, and `alpha` `[0..1]`.
- `g2d_draw_frame(tex, fx, fy, fw, fh, x, y, w, h)` — draws a sub-rectangle frame from a sprite sheet.

---

## Camera & Effects

- `g2d_cam_set(x, y, zoom, angle)` — positions the 2D camera in world space.
- `g2d_cam_shake(intensity, duration)` — triggers screen shake.
- `g2d_emit_particles(x, y, count, color, speed, lifetime)` — emits particles.
- `g2d_update_particles(dt)` — advances active particles.

---

## Example

```grass
!GrassGreen!
!2DGraphics!

int main() {
    g2d_window(800, 600, "GrassGreen 2D Demo");
    take player_x = 400.0;
    take player_y = 300.0;

    while (g2d_is_open()) {
        take dt = g2d_dt();

        if (g2d_key_down("LEFT"))  { player_x -= 200.0 * dt; }
        if (g2d_key_down("RIGHT")) { player_x += 200.0 * dt; }
        if (g2d_key_down("UP"))    { player_y -= 200.0 * dt; }
        if (g2d_key_down("DOWN"))  { player_y += 200.0 * dt; }

        if (g2d_key_down("SPACE")) {
            g2d_emit_particles(player_x, player_y, 20, 16776960, 150.0, 0.8);
            g2d_cam_shake(5.0, 0.2);
        }

        g2d_update_particles(dt);

        g2d_clear(0.1, 0.1, 0.15);
        g2d_draw_sprite(0, player_x, player_y, 32.0, 32.0, 0.0, 1.0);
        g2d_present();
    }
    return 0;
}
```
