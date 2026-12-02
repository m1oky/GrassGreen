# `!proc!` Library — OS Process Management (v5.0)

- `proc_find(name)` — Searches for a running process by executable name and returns its PID (or `-1` if not found).
- `proc_kill(pid)` — Terminates a process by numeric PID (returns `1` on success).
- `proc_mem(pid)` — Returns the memory usage (MB) of the given PID.
- `proc_exists(pid)` — Checks whether a process with `pid` is currently running (`1` or `0`).
- `proc_list()` — Returns a string listing all active OS processes.
