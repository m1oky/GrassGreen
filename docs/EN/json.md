# `!json!` Library — JSON Parsing & Serialization (v5.0)

- `json_get(json_str, path)` — Extracts a value by key or nested path (e.g. `"status"` or `"user.name"`).
- `json_set(json_str, key, value)` — Adds or updates a field in a JSON string.
- `json_valid(json_str)` — Validates JSON syntax (returns `1` or `0`).
- `json_minify(json_str)` — Strips whitespace and newlines from a JSON string.
- `json_clear()` — Resets the internal JSON builder buffer.
- `json_add(key, value)` — Appends a string field to the object being built.
- `json_add_num(key, number)` — Appends a numeric field to the object being built.
- `json_build()` — Finalizes and returns the built JSON string.
- `json_parse(json_str)` — Parses a JSON string into runtime structures.
- `json_stringify(val)` — Serializes a value or struct into JSON text.
