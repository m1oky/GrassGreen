# `!thread!` (`!async!`) Library — Multithreading & Synchronization (v5.0)

- `thread(fn, ...args)` — Spawns an OS thread executing `fn(args...)` and returns a thread handle.
- `async(fn, ...args)` — Launches an asynchronous task returning a thread handle.
- `async fn(...args);` — Fire-and-forget background task launch.
- `thread_join(t)` — Waits for thread `t` to finish and returns its computed result.
- `thread_detach(t)` — Detaches thread `t` to run independently in the background.
- `thread_id()` — Returns the current thread's OS Thread ID (TID).
- `thread_sleep(ms)` — Suspends the current thread for `ms` milliseconds.
- `mutex_create()` — Creates a new OS mutex for protecting shared data.
- `mutex_lock(m)` — Acquires mutex `m`.
- `mutex_unlock(m)` — Releases mutex `m`.
- `mutex_destroy(m)` — Destroys mutex `m` and frees its handle.
