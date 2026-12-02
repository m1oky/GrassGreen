# Universal `!ffi!` Module Specification (v5.0)

The `!ffi!` module provides a dynamic Foreign Function Interface (FFI) for calling native shared libraries (`.dll` on Windows, `.so` on Linux) over the C ABI without recompiling GrassVM.

*(For static/object-level C linking in `--native` and `--freestanding` modes, use `extern "C"` and `export "C"` — see [system_stack.md](system_stack.md).)*

### Including the Module
```grass
!GrassGreen!
!ffi!
```

### API Functions

- `ffi_open(lib_name)` — Loads a shared library into the process (`LoadLibraryA` on Windows, `dlopen` on Linux). Returns a 64-bit handle or `0` on failure.
- `ffi_sym(lib_handle, func_name)` — Resolves an exported C symbol (`GetProcAddress` / `dlsym`).
- `ffi_call(func_ptr, args_array)` — Invokes the native function at `func_ptr` with arguments from `args_array`:
  - Supports 0 to 10 arguments (numbers, pointers, buffers, C strings).
  - Strings are automatically passed as null-terminated `const char*`.
  - Numeric arrays are converted to contiguous `uint8_t*` buffers.
  - Numbers are passed as 64-bit `uintptr_t` values.
  - Returns the integer/pointer return value (`RAX` / `EAX`).
- `ffi_close(lib_handle)` — Unloads the library (`FreeLibrary` / `dlclose`).

### Example: Calling Windows API Functions

```grass
!GrassGreen!
!ffi!

int main() {
    take kernel32 = ffi_open("kernel32.dll");
    if (kernel32 != 0) {
        take get_tick = ffi_sym(kernel32, "GetTickCount");
        if (get_tick != 0) {
            take uptime = ffi_call(get_tick, []);
            gout << "Uptime: " << uptime << " ms" << endl;
        }
        ffi_close(kernel32);
    }

    take user32 = ffi_open("user32.dll");
    if (user32 != 0) {
        take msgbox = ffi_sym(user32, "MessageBoxA");
        if (msgbox != 0) {
            ffi_call(msgbox, [0, "Hello from GrassGreen v5.0 FFI!", "System Window", 0]);
        }
        ffi_close(user32);
    }

    return 0;
}
```
