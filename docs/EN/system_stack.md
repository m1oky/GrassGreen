# Systems Programming Stack in GrassGreen v5.1.0 (`system_stack.md`)

Starting with **v5.0–v5.1.0**, GrassGreen provides a low-level systems programming stack for operating systems, hardware drivers, hybrid kernel modules, and native C/C++ shared libraries:

- Direct C/C++/NASM binary interoperability (`extern "C"` / `export "C"` and `extern "C++"` / `export "C++"`).
- C++ ABI modes (`--cpp-abi <msvc|mingw|itanium>`) for class layout, vtables, name mangling, and `sret` lowering.
- Shared library compilation (`--shared`, `--dll`, `--so`) for PE32+ `.dll` and ELF64 `.so`.
- Exact binary memory layout control (`packed struct`, fixed-width integers, typed `ptr<T>`, `usize`, `volatile`).
- Inline assembly (`asm { ... }`) and x86-64 CPU/I/O intrinsics (`!baremetal!` / `!asm!`).
- Direct emission of COFF Win64 (`.obj`) and ELF SysV64 (`.o`) object files with overridable `weak` kernel hooks.

---

## 1. Direct C / C++ / NASM Interop (`extern "C"` & `export "C"`)

In `--native` (and `--native --freestanding`), as well as for standard C runtime symbols in `-r` (GrassVM), GrassGreen supports direct linking using the platform C ABI (Microsoft x64 `win64` and System V AMD64 `sysv64`).

### Importing External Functions & Symbols: `extern "C"`

Supports single declarations, `extern "C" { ... }` blocks, **external global linker symbols**, and **variadic C functions (`...`)**:

```grass
extern "C" {
    u64 c_linker_tag;                                  // External global symbol
    i32 c_verify_and_update(ptr<PackedHeader> h, i32 delta);
    i32 c_sum_varargs(i32 n, ...);                     // Variadic C function (stdarg)
}

extern "C" ptr<u8> malloc(usize size);
extern "C" void free(ptr<u8> p);
```

### Exporting Functions to C / C++ / NASM: `export "C"`

The `export "C"` modifier emits an unmangled global C-ABI symbol callable directly from C bootloaders, OS kernels, or NASM assembly stubs:

```grass
export "C" u64 kernel_main(u64 fake_mmio_addr, u64 do_ports) {
    // Entry point callable directly from C or assembly bootloader
    return 0;
}
```

### C++ ABI Interop (`extern "C++"` & `export "C++"`)

GrassGreen v5.1.0 supports C++ ABI name mangling, namespaces, references, virtual tables, and `sret` calling conventions via `--cpp-abi <msvc|mingw|itanium>` and `--shared` (`--dll` / `--so`):

```grass
extern "C++" {
    namespace Engine::Audio {
        int mix_values(const int& a, int& b, int&& out_val);
        class Synth {
        public:
            Synth(int sr);
            virtual ~Synth();
            virtual int eval(int x) const;
        };
    }
}

export "C++" {
    namespace Engine::Math {
        int add_ref(const int& a, int b) {
            return a + b;
        }
    }
}
```

```bash
grg --native --shared --cpp-abi mingw lib.grass -o lib.dll
grg --native --so --target=linux --cpp-abi itanium lib.grass -o lib.so
```

---

## 2. Systems Types, `packed struct`, `ptr<T>`, and `volatile`

### Fixed-Width Integer Types & Pointers

| Type | Size | Description |
| :--- | :--- | :--- |
| `u8`, `u16`, `u32`, `u64` | 1 / 2 / 4 / 8 bytes | Unsigned fixed-width integers (also `uint8_t`..`uint64_t`) |
| `i8`, `i16`, `i32`, `i64` | 1 / 2 / 4 / 8 bytes | Signed fixed-width integers (also `int8_t`..`int64_t`) |
| `usize` | 8 bytes (x64) / 4 bytes (x32) | Unsigned pointer-sized integer (`size_t`) |
| `ptr<T>` | 8 bytes (x64) | Typed pointer to `T` (supports `(ptr<T>)addr` casts, `*p` dereference, `p[i]` indexing, and `p + offset` pointer arithmetic) |
| `volatile` | Qualifier | Prevents register caching or reordering of reads/writes (essential for MMIO registers and hardware buffers) |

### Packed Structures (`packed struct`)

`packed struct` enforces 1-byte field alignment **with zero padding**, matching `#pragma pack(push, 1)` in C/C++ and `__attribute__((packed))` in GCC/Clang:

```grass
packed struct GdtEntry {
    u16 limit_low;
    u16 base_low;
    u8  base_mid;
    u8  access;
    u8  gran;
    u8  base_high;
}; // sizeof(GdtEntry) == 8 bytes

packed struct PackedHeader {
    u8  magic;
    u32 flags;
    u16 count;
    u64 addr;
}; // sizeof(PackedHeader) == 1 + 4 + 2 + 8 = 15 bytes
```

### Using `volatile`, `ptr<T>`, and `asm { ... }`

```grass
volatile u32 g_mmio_shadow = 0;

export "C" void write_mmio_and_fence(u64 mmio_base) {
    volatile ptr<u32> reg = (ptr<u32>)mmio_base;
    reg[0] = (u32)0xDEADBEEF;
    reg[1] = (u32)0xCAFEBABE;
    u32 v = *reg;

    // Inline assembly block
    asm {
        "cli";
        "nop";
    }
}
```

> GrassGreen supports both block form (`asm { "cli"; "nop"; }` / `asm { cli; sti; }`) and string form (`asm("...")`). Under `--native --freestanding`, instructions are encoded directly into x86-64 machine code.

---

## 3. Low-Level CPU & I/O Intrinsics (`!baremetal!` / `!asm!`)

In `--freestanding` and `--native --freestanding` modes, these intrinsics lower directly to x86-64 machine instructions with zero libc or external assembler dependencies:

### Port I/O Intrinsics

| Intrinsic | x86-64 Instruction | Signature | Description |
| :--- | :--- | :--- | :--- |
| `inb(port)` | `in al, dx` | `(int port) -> int` (`u8`) | Reads an 8-bit byte from an I/O port (aliases: `port_in8`, `io_in8`). |
| `outb(port, val)` | `out dx, al` | `(int port, int val) -> void` | Writes an 8-bit byte to an I/O port (aliases: `port_out8`, `io_out8`). |
| `inw(port)` | `in ax, dx` | `(int port) -> int` (`u16`) | Reads a 16-bit word from an I/O port (aliases: `port_in16`, `io_in16`). |
| `outw(port, val)` | `out dx, ax` | `(int port, int val) -> void` | Writes a 16-bit word to an I/O port (aliases: `port_out16`, `io_out16`). |
| `ind(port)` | `in eax, dx` | `(int port) -> int` (`u32`) | Reads a 32-bit dword from an I/O port (aliases: `inl`, `port_in32`, `io_in32`). |
| `outd(port, val)` | `out dx, eax` | `(int port, int val) -> void` | Writes a 32-bit dword to an I/O port (aliases: `outl`, `port_out32`, `io_out32`). |
| `io_wait()` | `out 0x80, al` | `() -> void` | Short hardware I/O delay (~1–4 µs) via a dummy write to diagnostic port `0x80`. |

### Interrupts & CPU Execution Control

| Intrinsic | x86-64 Instruction | Signature | Description |
| :--- | :--- | :--- | :--- |
| `cli()` | `cli` | `() -> void` | Clears interrupt flag (`RFLAGS.IF = 0`), disabling maskable hardware interrupts (alias: `cpu_cli`). |
| `sti()` | `sti` | `() -> void` | Sets interrupt flag (`RFLAGS.IF = 1`), enabling maskable hardware interrupts (alias: `cpu_sti`). |
| `hlt()` | `hlt` | `() -> void` | Halts CPU execution until the next external interrupt (aliases: `cpu_hlt`, `cpu_halt`). |
| `nop()` | `nop` | `() -> void` | CPU no-operation instruction. |
| `pause()` | `pause` | `() -> void` | Spin-wait loop hint reducing power consumption and pipeline misprediction penalties. |

### Control Registers, Descriptor Tables, TLB & CPU Identification

| Intrinsic | x86-64 Instruction | Signature | Description |
| :--- | :--- | :--- | :--- |
| `read_cr0()` / `write_cr0(val)` | `mov rax, cr0` / `mov cr0, rax` | `() -> u64` / `(u64 val) -> void` | Reads or writes control register `CR0` (PE, PG, WP, NE flags). |
| `read_cr2()` / `write_cr2(val)` | `mov rax, cr2` / `mov cr2, rax` | `() -> u64` / `(u64 val) -> void` | Reads or writes `CR2` (linear faulting address on `#PF` Page Fault). |
| `read_cr3()` / `write_cr3(val)` | `mov rax, cr3` / `mov cr3, rax` | `() -> u64` / `(u64 val) -> void` | Reads or writes the `PML4` page-table base physical address (address space switch). |
| `read_cr4()` / `write_cr4(val)` | `mov rax, cr4` / `mov cr4, rax` | `() -> u64` / `(u64 val) -> void` | Reads or writes `CR4` (PAE, PGE, OSFXSR, OSXMMEXCPT flags). |
| `lgdt(gdtr_ptr)` | `lgdt [ptr]` | `(u64 / ptr<void> gdtr_ptr) -> void` | Loads the Global Descriptor Table Register (`GDTR`). |
| `lidt(idtr_ptr)` | `lidt [ptr]` | `(u64 / ptr<void> idtr_ptr) -> void` | Loads the Interrupt Descriptor Table Register (`IDTR`). |
| `ltr(selector)` | `ltr ax` | `(int selector) -> void` | Loads the Task Register (`TR`) with a TSS segment selector (e.g. `0x28`). |
| `invlpg(vaddr)` | `invlpg [vaddr]` | `(u64 / ptr<void> vaddr) -> void` | Invalidates the TLB entry for virtual page `vaddr`. |
| `rdtsc()` | `rdtsc` | `() -> u64` | Reads the 64-bit Time-Stamp Counter (`EDX:EAX`). |
| `cpuid(leaf, subleaf, out_ptr)` | `cpuid` | `(int leaf, int subleaf, ptr<u32> out_ptr) -> void` | Executes `CPUID` with `EAX=leaf`, `ECX=subleaf` and writes `[EAX, EBX, ECX, EDX]` into `u32[4]` at `out_ptr`. |

---

## 4. Building a Hybrid Kernel (C + GrassGreen `--freestanding --emit-obj`) & Overriding `weak` Symbols

### Step 1. GrassGreen Kernel Module (`kernel_mod.grass`)

```grass
!baremetal!
!display!

packed struct IdtPtr {
    u16 limit;
    u64 base;
};

export "C" u64 gg_kernel_init(u64 gdtr_addr, u64 idtr_addr, ptr<void> backbuf, ptr<u32> cpuid_buf) {
    // 1. Read CPUID and timestamp counter
    u64 t0 = rdtsc();
    cpuid(0, 0, cpuid_buf);

    // 2. Load descriptor tables and verify control registers
    lgdt(gdtr_addr);
    lidt(idtr_addr);
    u64 cr3 = read_cr3();
    write_cr3(cr3);
    invlpg(0x1000);

    // 3. Allocate a 4 KB kernel page and heap buffer (overridable from C)
    u64 page = alloc_page();
    ptr<u8> buf = alloc(64);
    if (page == 0 || buf == nullptr) {
        return 1;
    }
    buf[0] = (u8)0x55;
    free(buf);
    free_page(page);

    // 4. Initialize !display! from Multiboot2 info
    if (!display.attach((ptr<void>)mb_fb_addr(), backbuf, mb_fb_width(), mb_fb_height(), mb_fb_pitch())) {
        return 2;
    }
    display.clear(display.rgb(10, 20, 30));
    display.text(16, 16, "Hybrid C + GrassGreen Kernel v5.0", display.rgb(34, 197, 94));
    display.show();

    u64 t1 = rdtsc();
    return (t1 >= t0) ? 0 : 3;
}
```

### Step 2. Overriding `weak` Symbols in C (`kernel_entry.c`)

In `--freestanding --emit-obj` mode, GrassGreen marks built-in default symbols `grass_alloc`, `grass_free`, `alloc_page`, `free_page`, `grass_multiboot_info`, and `mb_fb_*` as **weak**. Defining strong symbols with the same names in C lets the linker resolve them directly to your kernel's allocators and bootloader tables:

```c
#include <stdint.h>
#include <stddef.h>

typedef struct GrassMultibootInfo {
    uint64_t fb_addr;
    uint32_t fb_width;
    uint32_t fb_height;
    uint32_t fb_pitch;
    uint8_t  fb_bpp;
    uint8_t  pad[3];
    uint64_t mem_kb;
} GrassMultibootInfo;

// Strong definition overrides the weak default table in .obj/.o
GrassMultibootInfo grass_multiboot_info = {0};

// Strong definitions override the weak bump/page allocators
uint8_t* grass_alloc(size_t size) { /* your slab/kmalloc */ return 0; }
void     grass_free(uint8_t* p)     { /* your kfree */ (void)p; }
uint64_t alloc_page(void)           { /* your PMM alloc_page */ return 0; }
void     free_page(uint64_t addr)   { /* your PMM free_page */ (void)addr; }

extern uint64_t gg_kernel_init(uint64_t gdtr, uint64_t idtr, void* backbuf, uint32_t* cpuid_buf);
```

### Step 3. Build Commands (COFF Win64 & ELF SysV64)

```bash
# Option A: COFF Win64 (.obj) — link with MinGW-w64 / LLD / MSVC
grg --native --freestanding --abi win64 --emit-obj kernel_mod.obj kernel_mod.grass
x86_64-w64-mingw32-gcc -ffreestanding -nostdlib -O2 -c kernel_entry.c -o kernel_entry.obj
x86_64-w64-mingw32-ld -e kmain kernel_entry.obj kernel_mod.obj -o kernel.bin

# Option B: ELF SysV64 (.o) — standard pipeline for QEMU / GRUB / RWQos on Linux/x86_64
grg --native --freestanding --abi sysv64 --emit-obj kernel_mod.o kernel_mod.grass
gcc -ffreestanding -mcmodel=kernel -mno-red-zone -O2 -c kernel_entry.c -o kernel_entry.o
ld -T linker.ld -nostdlib kernel_entry.o kernel_mod.o -o rwqos_kernel.elf
```
