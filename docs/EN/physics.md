# `!physics!` Module — Position-Based Physics (XPBD, v5.0)

The `!physics!` module implements a portable real-time physics engine based on Extended Position-Based Dynamics (XPBD). It has no OS dependencies and runs identically on Windows, Linux, and Bare-Metal.

---

## World Creation & Stepping

- `phys_world(gravity_y)` — creates a physics world with gravity `gravity_y` (e.g. `-9.81`) and returns `world_id`.
- `phys_step(world, dt, substeps)` — advances the simulation using `substeps` solver iterations for stability.

---

## Rigid Bodies, Cloth & Destruction

- `phys_box(world, pos_vec3, size_vec3, material, break_force)` — creates a box body (`"static"`, `"steel"`, `"wood"`, `"rubber"`, `"glass"`). When `break_force > 0`, strong impacts fracture the body.
- `phys_sphere(world, pos_vec3, radius, material)` — creates a physical sphere with restitution.
- `phys_cloth(world, pos_vec3, width, height, segments)` — creates a constraint-based cloth/flag mesh.
- `phys_link(world, body_a, body_b, stiffness, break_force)` — connects two bodies with a distance constraint.

---

## Control & Queries

- `phys_impulse(body, force_vec3)` — applies an instantaneous impulse to a body.
- `phys_raycast(world, origin_vec3, dir_vec3, max_dist)` — casts a ray and tests intersection against world bodies.
- `phys_get_pos(body)` — returns current body position `[x, y, z]`.
- `phys_get_rot(body)` — returns current body rotation angles `[rx, ry, rz]`.
- `phys_set_pos(body, pos_vec3)` / `phys_set_vel(body, vel_vec3)` — explicitly sets body position or velocity.
