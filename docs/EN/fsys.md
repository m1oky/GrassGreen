# `!fsys!` Library — Filesystem & Binary I/O (v5.0)

- `fs_mkdir(path)` — Creates a new directory (returns `1` on success, `0` on failure).
- `fs_is_dir(path)` — Checks whether `path` is a directory (`1` or `0`).
- `fs_size(path)` — Returns file size in bytes.
- `fs_copy(src, dst)` — Copies file `src` to `dst` (`1` on success, `0` on failure).
- `fs_list(path)` — Lists all files and subdirectories inside `path`.
- `fs_read(path)` — Reads the entire text contents of a file into a string.
- `fs_write(path, text)` — Writes a string to a file (overwriting if it exists).
- `fs_append(path, text)` — Appends a string to the end of a file.
- `fs_delete(path)` / `fs_remove(path)` — Deletes a file from disk.
- `fs_exists(path)` — Checks whether a file or directory exists at `path`.
- `fs_read_bytes(path)` — Reads a binary file into a byte array (`0..255`) without encoding conversion or null-byte truncation.
- `fs_write_bytes(path, byte_array)` — Writes a byte array directly to a binary file (useful for emitting bytecode or executables).
