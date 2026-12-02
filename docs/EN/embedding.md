# Embedding GrassVM in C and C++ (`libgrassvm` C-API, v5.0)

The `libgrassvm` shared library (`grassvm.dll` / `grassvm.lib` on Windows, `libgrassvm.so` on Linux) embeds the GrassGreen v5.0 virtual machine directly into native C/C++ applications, game engines, and system tools.

---

## Header Interface (`include/grassvm.h`)

- `grg_vm_create()` — creates an isolated virtual machine instance.
- `grg_vm_destroy(vm)` — destroys a VM instance and frees its resources.
- `grg_vm_load_file(vm, path)` — compiles and executes a `.grass` source file.
- `grg_vm_eval(vm, code)` — compiles and executes a GrassGreen code string at runtime.
- `grg_vm_set_int(vm, name, val)` — binds a 64-bit integer variable in global script scope.
- `grg_vm_set_str(vm, name, val)` — binds a string variable in global script scope.
- `grg_vm_call(vm, func_name)` — invokes a GrassGreen function by name.
- `grg_vm_get_error(vm)` — retrieves the last runtime or compilation error message.

---

## C++ Embedding Example

```cpp
#include <iostream>
#include "grassvm.h"

int main() {
    GrgVM* vm = grg_vm_create();
    if (!vm) return 1;

    grg_vm_set_int(vm, "external_factor", 42);
    grg_vm_set_str(vm, "app_version", "v5.0");

    const char* script =
        "!GrassGreen!\n"
        "int main() {\n"
        "    gout << \"Factor: \" << external_factor << endl;\n"
        "    return 0;\n"
        "}\n";

    if (grg_vm_eval(vm, script) != 0) {
        std::cerr << "Script error: " << grg_vm_get_error(vm) << std::endl;
    }

    grg_vm_destroy(vm);
    return 0;
}
```
