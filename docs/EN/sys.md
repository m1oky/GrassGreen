# `!sys!` Library — OS Integration & System Info (v5.0)

- `clip_set(text)` — Copies `text` to the OS system clipboard.
- `clip_get()` — Reads text from the OS system clipboard.
- `screen_w()` — Returns primary monitor width in pixels.
- `screen_h()` — Returns primary monitor height in pixels.
- `pc_name()` — Returns the current machine hostname.
- `user_name()` — Returns the active OS username.
- `cpu_cores()` — Returns the logical CPU core count.
- `ram_total_mb()` — Returns total physical RAM in MB.
- `ram_free_mb()` — Returns available free RAM in MB.
- `ram_used_mb()` — Returns used RAM in MB.
- `get_env(name)` / `set_env(name, value)` — Reads or sets an OS environment variable (e.g. `"PATH"`, `"TEMP"`, `"USERPROFILE"`).
- `uptime_sec()` — Returns OS uptime in seconds.
- `cli_args()` — Returns the command-line arguments passed to the process.
