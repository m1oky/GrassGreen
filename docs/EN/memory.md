# `!memory!` Library — Memory Management (v5.0)

- `memory_usit()` — Returns the process's current memory consumption (in MB).
- `memory_separ()` — Reallocates and defragments memory blocks.
- `memory_auto()` — Automatically tunes the Arena Allocator pool size.
- `memory_clean()` — Immediately resets the memory arena and reclaims unused allocations.
- `memory_free()` — Queries installed and available system RAM.
- `memory_alloc(bytes)` — Allocates a contiguous raw byte buffer of `bytes` size.
- `memory_free_block(id)` — Releases a buffer allocated by `memory_alloc` by its handle.
- `memory_dump()` — Prints a diagnostic snapshot of the VM stack and live variables.
- `memory_limit(mb)` — Sets a hard memory cap (MB) for the process.
- `pack_u16(val)` — Packs a 16-bit integer into a 2-byte little-endian array.
- `pack_u32(val)` — Packs a 32-bit integer into a 4-byte little-endian array.
- `pack_u64(val)` — Packs a 64-bit integer into an 8-byte little-endian array.

> **v5.0 Note:** For native and bare-metal raw memory access, use `alloc(size)`, `free(ptr)`, `realloc(ptr, size)`, `memcpy`, `memset`, `ptr<T>`, plus weak kernel allocators `alloc_page()` / `free_page()` and `grass_alloc` / `grass_free`. See [system_stack.md](system_stack.md) and [baremetal.md](baremetal.md).
