# `!gfx3d!` Module — 3D Graphics & Rendering (v5.0)

The `!gfx3d!` module provides a 3D graphics engine for GrassGreen featuring a built-in software rasterizer, Z-buffering, dynamic lighting, and direct framebuffer binding for bare-metal targets.

---

## Scene, Window & Camera

- `g3d_window(w, h, title)` — creates a 3D graphics window.
- `g3d_is_open()` — returns `1` while the window remains open.
- `g3d_clear(r, g, b)` — clears the color and depth buffers.
- `g3d_present()` — presents the rendered frame.
- `g3d_dt()` — frame delta time in seconds.
- `g3d_camera(pos_v3, target_v3, fov)` — sets camera position, target, and field of view.
- `g3d_bind_framebuffer(addr, w, h, pitch)` — binds directly to a Bare-Metal framebuffer.

---

## Meshes & Models

- `g3d_cube(size)` — generates a cube mesh.
- `g3d_sphere(radius, segments)` — generates a sphere mesh.
- `g3d_plane(w, d)` — creates a horizontal ground plane.
- `g3d_load_obj(path)` — loads Wavefront `.obj` 3D models.
- `g3d_set_color(mesh, r, g, b)` — sets mesh color.
- `g3d_transform(mesh, pos_v3, rot_v3, scale_v3)` — sets world translation, rotation, and scale.
- `g3d_draw(mesh)` — draws a mesh into the active scene.

---

## Lighting & Effects

- `g3d_dir_light(dir_v3, r, g, b, intensity)` — directional sunlight.
- `g3d_point_light(pos_v3, r, g, b, range)` — point light source.
- `g3d_fog(r, g, b, density)` — atmospheric fog.
- `g3d_skybox(top_rgb, bottom_rgb)` — gradient skybox.
