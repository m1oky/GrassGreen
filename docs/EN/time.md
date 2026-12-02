# `!time!` Library — System Clock & High-Resolution Profiling (v5.0)

- `start_time()` — Starts the elapsed execution timer.
- `stop_time()` — Stops the timer and returns elapsed milliseconds (`float`).
- `conclus_time()` — Returns a formatted elapsed time string (e.g. `"5.42 ms"`).
- `clock_ms()` / `now_ms()` / `time_now_ms()` — Current monotonic system time in milliseconds.
- `time_now_us()` — High-resolution monotonic timestamp in microseconds.
- `sleep_ms(ms)` / `time_sleep(ms)` / `time_delay_ms(ms)` — Sleeps for `ms` milliseconds.
- `time()` — Current UNIX timestamp in seconds.
- `get_date()` — Current date string in `"YYYY-MM-DD"` format.
- `get_time_str()` — Current time string in `"HH:MM:SS"` format.
