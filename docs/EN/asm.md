# `!asm!` Library — Built-in Kernel Inline Assembler (v5.0)

The `!asm!` library provides low-level access to the x86-64 architecture, hardware interrupts, I/O ports, system control registers (`CR0`–`CR4`), descriptor tables, and inline assembly blocks with zero external assembler dependencies (no NASM or GAS required).

---

## Including the Library

```grass
!GrassGreen!
!asm!

int main() {
    // Inline assembly and direct kernel intrinsics
    return 0;
}
```

---

## 1. Hardware Interrupts & CPU Control

| Function | Description |
|---|---|
| `cli()` | Clears interrupt flag (`CLI`), disabling maskable hardware interrupts. |
| `sti()` | Sets interrupt flag (`STI`), enabling maskable hardware interrupts. |
| `hlt()` | Halts CPU execution until the next external interrupt (`HLT`). |
| `pause()` | Spin-wait optimization hint (`PAUSE`). |
| `nop()` | CPU no-operation (`NOP`). |
| `lgdt(gdtr_ptr)` | Loads the Global Descriptor Table Register (`LGDT`). |
| `lidt(idtr_ptr)` | Loads the Interrupt Descriptor Table Register (`LIDT`). |
| `ltr(selector)` | Loads the Task Register (`LTR`) with a TSS selector. |
| `invlpg(addr)` | Flushes the TLB entry for virtual address `addr` (`INVLPG`). |
| `rdtsc()` | Reads the 64-bit CPU Time-Stamp Counter (`RDTSC`). |
| `cpuid(leaf, subleaf, out_ptr)` | Executes `CPUID` and writes `[EAX, EBX, ECX, EDX]` into `ptr<u32>` at `out_ptr`. |

---

## 2. I/O Ports

Direct communication with motherboard controllers (PS/2 keyboard, PIT timer, COM ports, PCI):

| Function | Description |
|---|---|
| `in(port)` / `inb(port)` / `in8(port)` | Reads an 8-bit byte from an x86 I/O port (`IN AL, DX`). |
| `inw(port)` / `in16(port)` | Reads a 16-bit word from an x86 I/O port (`IN AX, DX`). |
| `ind(port)` / `inl(port)` / `in32(port)` | Reads a 32-bit dword from an x86 I/O port (`IN EAX, DX`). |
| `out(port, val)` / `outb(port, val)` / `out8(port, val)` | Writes an 8-bit byte to an x86 I/O port (`OUT DX, AL`). |
| `outw(port, val)` / `out16(port, val)` | Writes a 16-bit word to an x86 I/O port (`OUT DX, AX`). |
| `outd(port, val)` / `outl(port, val)` / `out32(port, val)` | Writes a 32-bit dword to an x86 I/O port (`OUT DX, EAX`). |
| `io_wait()` | Short I/O bus wait (`OUT 0x80, AL`). |

---

## 3. System Control & CPU Registers

| Function | Description |
|---|---|
| `read_cr0()` / `write_cr0(val)` | Reads or writes control register `CR0` (PG, WP, PE flags). |
| `read_cr2()` / `write_cr2(val)` | Reads or writes `CR2` (Page Fault linear address). |
| `read_cr3()` / `write_cr3(val)` | Reads or writes the root page-table physical address (`PML4` / Page Directory). |
| `read_cr4()` / `write_cr4(val)` | Reads or writes `CR4` (PAE, PSE, OSFXSR flags). |
| `read_rflags()` / `write_rflags(val)` | Reads or writes `RFLAGS`. |
| `cpuid_eax(leaf)` / `cpuid_ebx(leaf)` / `cpuid_ecx(leaf)` / `cpuid_edx(leaf)` | Reads individual `CPUID` output registers in VM mode. |

---

## 4. Inline Assembly Blocks

Supports both block syntax `asm { ... }` (including quoted strings `"cli"; "nop";` in `--native --freestanding`) and string syntax `asm("...")`:

```grass
!GrassGreen!
!asm!

int main() {
    // Block inline assembly
    asm {
        cli
        xor eax, eax
        mov eax, cr0
        or eax, 1
        mov cr0, eax
        sti
    }

    // Single-line assembly string
    asm("nop; pause; rdtsc;");

    // Emit raw machine bytes
    asm_bytes("90 90 C3");

    // Dump generated machine code hex
    take hex = asm_machine_hex();
    gout << "Machine code: " << hex << endl;
    return 0;
}
```

---

## Benefits of the Built-in Assembler

- **Zero Dependencies:** No need to install NASM, Yasm, GAS, or LLVM MC.
- **Dual Mode:**
  - In `--freestanding` and `--native --freestanding`, executes directly on bare-metal CPU or inside QEMU.
  - Under hosted OS execution, safely emulates privileged registers without triggering Ring 3 protection faults on Windows/Linux.
- See [system_stack.md](system_stack.md) for the complete v5.0 native systems programming guide.
