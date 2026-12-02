# `!math3d!` Module — 3D Math & Linear Algebra (v5.0)

The `!math3d!` module provides high-performance 3D math primitives for graphics, games, and simulations with zero OS dependencies (supporting Windows, Linux, and Bare-Metal).

---

## Vector Operations (`Vec3`)

- `v3_create(x, y, z)` — constructs a `Vec3` vector.
- `v3_add(a, b)` — component-wise vector addition `(x, y, z)`.
- `v3_sub(a, b)` — subtracts vector `b` from `a`.
- `v3_mul(a, scalar)` — scales a vector by a scalar.
- `v3_dot(a, b)` — dot product.
- `v3_cross(a, b)` — cross product (surface normal).
- `v3_length(a)` — Euclidean vector length.
- `v3_normalize(a)` — normalizes a vector to unit length.
- `v3_lerp(a, b, t)` — linear interpolation with factor `t` in `[0..1]`.

---

## Matrix Transformations (`mat4`)

- `m4_identity()` — creates a `4×4` identity matrix.
- `m4_translate(v3)` — translation matrix.
- `m4_rotate(angle_rad, axis_v3)` — rotation matrix around an arbitrary axis (angle in radians).
- `m4_scale(v3)` — scaling matrix.
- `m4_look_at(eye, target, up)` — camera view matrix.
- `m4_perspective(fov_rad, aspect, near, far)` — perspective projection matrix.
- `m4_mul(m1, m2)` — multiplies two `4×4` matrices.
