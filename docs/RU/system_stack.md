# Системное программирование в GrassGreen v5.1.0 (`system_stack.md`)

Начиная с версий **v5.0–v5.1.0**, GrassGreen предоставляет низкоуровневый системный стек для разработки операционных систем, драйверов, гибридных модулей ядра и разделяемых библиотек C/C++:

- Прямой бинарный интероп C/C++/NASM (`extern "C"` / `export "C"` и `extern "C++"` / `export "C++"`).
- Режимы C++ ABI (`--cpp-abi <msvc|mingw|itanium>`) для раскладки классов, таблиц vtable, манглирования имён и `sret`.
- Сборка разделяемых библиотек (`--shared`, `--dll`, `--so`) в формате PE32+ `.dll` и ELF64 `.so`.
- Точное бинарное размещение данных в памяти (`packed struct`, фиксированные целые типы, `ptr<T>`, `usize`, `volatile`).
- Встроенный ассемблер (`asm { ... }`) и x86-64 CPU/I/O-интринсики (`!baremetal!` / `!asm!`).
- Генерация объектных файлов COFF Win64 (`.obj`) и ELF SysV64 (`.o`) со `weak`-хуками ядра.

---

## 1. Прямой C / C++ / NASM интероп (`extern "C"` и `export "C"`)

В режиме `--native` (и `--native --freestanding`), а также для стандартных функций libc в `-r` (GrassVM), поддерживается прямое связывание по стандартному C ABI (Microsoft x64 `win64` и System V AMD64 `sysv64`).

### Импорт внешних функций и символов: `extern "C"`

Поддерживаются одиночные объявления, блочная форма `extern "C" { ... }`, **внешние глобальные символы** и **вариативные C-функции (`...`)**:

```grass
extern "C" {
    u64 c_linker_tag;                                  // Внешняя глобальная переменная линковщика
    i32 c_verify_and_update(ptr<PackedHeader> h, i32 delta);
    i32 c_sum_varargs(i32 n, ...);                     // Вариативная C-функция (stdarg)
}

extern "C" ptr<u8> malloc(usize size);
extern "C" void free(ptr<u8> p);
```

### Экспорт функций в C/C++/NASM: `export "C"`

Модификатор `export "C"` помечает функцию как глобальный символ без искажения имени (unmangled C ABI symbol), доступный для вызова из C-загрузчика, ядра ОС или NASM-стаба:

```grass
export "C" u64 kernel_main(u64 fake_mmio_addr, u64 do_ports) {
    // Точка входа, вызываемая напрямую из C или ассемблерного загрузчика
    return 0;
}
```

### Интероп с C++ ABI (`extern "C++"` и `export "C++"`)

GrassGreen v5.1.0 поддерживает манглирование C++, пространства имён, ссылки, виртуальные таблицы и передачу структур (`sret`) с флагом `--cpp-abi <msvc|mingw|itanium>` и сборку в `.dll`/`.so` через `--shared` (`--dll` / `--so`):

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

## 2. Типы системного уровня, `packed struct`, `ptr<T>` и `volatile`

### Фиксированные целочисленные типы и указатели

| Тип | Размер | Описание |
| :--- | :--- | :--- |
| `u8`, `u16`, `u32`, `u64` | 1 / 2 / 4 / 8 байт | Беззнаковые целые фиксированной ширины (также `uint8_t`..`uint64_t`) |
| `i8`, `i16`, `i32`, `i64` | 1 / 2 / 4 / 8 байт | Знаковые целые фиксированной ширины (также `int8_t`..`int64_t`) |
| `usize` | 8 байт (x64) / 4 байта (x32) | Беззнаковый размерный тип (`size_t`) |
| `ptr<T>` | 8 байт (x64) | Типизированный указатель на тип `T` (поддерживает приведение `(ptr<T>)addr`, разыменование `*p`, индексацию `p[i]` и адресную арифметику `p + offset`) |
| `volatile` | Квалификатор | Запрещает оптимизатору кэшировать или переупорядочивать чтения/записи (критично для MMIO-регистров и аппаратных буферов) |

### Упакованные структуры `packed struct`

Ключевое слово `packed struct` задаёт плотную упаковку полей с выравниванием **1 байт (без паддинга)** — полностью эквивалентно `#pragma pack(push, 1)` в C/C++ и `__attribute__((packed))` в GCC/Clang:

```grass
packed struct GdtEntry {
    u16 limit_low;
    u16 base_low;
    u8  base_mid;
    u8  access;
    u8  gran;
    u8  base_high;
}; // sizeof(GdtEntry) == 8 байт

packed struct PackedHeader {
    u8  magic;
    u32 flags;
    u16 count;
    u64 addr;
}; // sizeof(PackedHeader) == 1 + 4 + 2 + 8 = 15 байт
```

### Работа с `volatile`, указателями `ptr<T>` и `asm { ... }`

```grass
volatile u32 g_mmio_shadow = 0;

export "C" void write_mmio_and_fence(u64 mmio_base) {
    volatile ptr<u32> reg = (ptr<u32>)mmio_base;
    reg[0] = (u32)0xDEADBEEF;
    reg[1] = (u32)0xCAFEBABE;
    u32 v = *reg;

    // Встроенный ассемблерный блок
    asm {
        "cli";
        "nop";
    }
}
```

> В GrassGreen поддерживается как блочная форма `asm { "cli"; "nop"; }` / `asm { cli; sti; }`, так и строковая `asm("...")`. В режиме `--native --freestanding` инструкции транслируются напрямую в машинный код x86-64.

---

## 3. Низкоуровневые CPU- и I/O-интринсики (`!baremetal!` / `!asm!`)

В режиме `--freestanding` и `--native --freestanding` следующие функции компилируются напрямую в машинные инструкции x86-64 без вызовов libc и внешних ассемблеров:

### Аппаратные порты ввода-вывода (Port I/O)

| Интринсик | Инструкция x86-64 | Параметры / Возврат | Описание |
| :--- | :--- | :--- | :--- |
| `inb(port)` | `in al, dx` | `(int port) -> int` (`u8`) | Чтение 8-битного байта из порта I/O (алиасы: `port_in8`, `io_in8`). |
| `outb(port, val)` | `out dx, al` | `(int port, int val) -> void` | Запись 8-битного байта в порт I/O (алиасы: `port_out8`, `io_out8`). |
| `inw(port)` | `in ax, dx` | `(int port) -> int` (`u16`) | Чтение 16-битного слова из порта I/O (алиасы: `port_in16`, `io_in16`). |
| `outw(port, val)` | `out dx, ax` | `(int port, int val) -> void` | Запись 16-битного слова в порт I/O (алиасы: `port_out16`, `io_out16`). |
| `ind(port)` | `in eax, dx` | `(int port) -> int` (`u32`) | Чтение 32-битного двойного слова из порта I/O (алиасы: `inl`, `port_in32`, `io_in32`). |
| `outd(port, val)` | `out dx, eax` | `(int port, int val) -> void` | Запись 32-битного двойного слова в порт I/O (алиасы: `outl`, `port_out32`, `io_out32`). |
| `io_wait()` | `out 0x80, al` | `() -> void` | Короткая аппаратная задержка (~1–4 мкс) через фиктивную запись в диагностический порт `0x80`. |

### Прерывания и управление выполнением CPU

| Интринсик | Инструкция x86-64 | Параметры / Возврат | Описание |
| :--- | :--- | :--- | :--- |
| `cli()` | `cli` | `() -> void` | Запрет маскируемых аппаратных прерываний (`RFLAGS.IF = 0`; алиас `cpu_cli`). |
| `sti()` | `sti` | `() -> void` | Разрешение маскируемых аппаратных прерываний (`RFLAGS.IF = 1`; алиас `cpu_sti`). |
| `hlt()` | `hlt` | `() -> void` | Остановка процессора до следующего внешнего прерывания (алиасы: `cpu_hlt`, `cpu_halt`). |
| `nop()` | `nop` | `() -> void` | Пустая инструкция процессора. |
| `pause()` | `pause` | `() -> void` | Подсказка процессору в spin-wait циклах (снижает энергопотребление и задержку выхода из цикла). |

### Управляющие регистры, таблицы дескрипторов, TLB и идентификация CPU

| Интринсик | Инструкция x86-64 | Параметры / Возврат | Описание |
| :--- | :--- | :--- | :--- |
| `read_cr0()` / `write_cr0(val)` | `mov rax, cr0` / `mov cr0, rax` | `() -> u64` / `(u64 val) -> void` | Чтение и запись регистра `CR0` (флаги PE, PG, WP, NE). |
| `read_cr2()` / `write_cr2(val)` | `mov rax, cr2` / `mov cr2, rax` | `() -> u64` / `(u64 val) -> void` | Чтение и запись `CR2` (линейный адрес последнего `#PF` Page Fault). |
| `read_cr3()` / `write_cr3(val)` | `mov rax, cr3` / `mov cr3, rax` | `() -> u64` / `(u64 val) -> void` | Чтение и запись базового адреса таблицы страниц `PML4` (смена адресного пространства). |
| `read_cr4()` / `write_cr4(val)` | `mov rax, cr4` / `mov cr4, rax` | `() -> u64` / `(u64 val) -> void` | Чтение и запись `CR4` (флаги PAE, PGE, OSFXSR, OSXMMEXCPT). |
| `lgdt(gdtr_ptr)` | `lgdt [ptr]` | `(u64 / ptr<void> gdtr_ptr) -> void` | Загрузка регистра глобальной таблицы дескрипторов `GDTR`. |
| `lidt(idtr_ptr)` | `lidt [ptr]` | `(u64 / ptr<void> idtr_ptr) -> void` | Загрузка регистра таблицы дескрипторов прерываний `IDTR`. |
| `ltr(selector)` | `ltr ax` | `(int selector) -> void` | Загрузка регистра задачи `TR` (Task State Segment selector, например `0x28`). |
| `invlpg(vaddr)` | `invlpg [vaddr]` | `(u64 / ptr<void> vaddr) -> void` | Инвалидация записи TLB для виртуальной страницы по адресу `vaddr`. |
| `rdtsc()` | `rdtsc` | `() -> u64` | Чтение 64-битного счётчика тактов процессора (`EDX:EAX`). |
| `cpuid(leaf, subleaf, out_ptr)` | `cpuid` | `(int leaf, int subleaf, ptr<u32> out_ptr) -> void` | Вызов инструкции `CPUID` с `EAX=leaf`, `ECX=subleaf` и записью 4 регистров `[EAX, EBX, ECX, EDX]` в массив `u32[4]` по адресу `out_ptr`. |

---

## 4. Сборка гибридного ядра (C + GrassGreen `--freestanding --emit-obj`) и переопределение `weak`-символов

### Шаг 1. Модуль ядра на GrassGreen (`kernel_mod.grass`)

```grass
!baremetal!
!display!

packed struct IdtPtr {
    u16 limit;
    u64 base;
};

export "C" u64 gg_kernel_init(u64 gdtr_addr, u64 idtr_addr, ptr<void> backbuf, ptr<u32> cpuid_buf) {
    // 1. Чтение CPUID и счётчика тактов
    u64 t0 = rdtsc();
    cpuid(0, 0, cpuid_buf);

    // 2. Загрузка таблиц и проверка управляющих регистров
    lgdt(gdtr_addr);
    lidt(idtr_addr);
    u64 cr3 = read_cr3();
    write_cr3(cr3);
    invlpg(0x1000);

    // 3. Выделение 4 КБ страницы и памяти из кучи (может быть переопределено в C!)
    u64 page = alloc_page();
    ptr<u8> buf = alloc(64);
    if (page == 0 || buf == nullptr) {
        return 1;
    }
    buf[0] = (u8)0x55;
    free(buf);
    free_page(page);

    // 4. Инициализация дисплея по данным Multiboot2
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

### Шаг 2. Переопределение `weak`-символов на стороне C (`kernel_entry.c`)

В объектном файле `--freestanding --emit-obj` компилятор GrassGreen помечает встроенные реализации `grass_alloc`, `grass_free`, `alloc_page`, `free_page`, `grass_multiboot_info` и `mb_fb_*` флагом **weak**. Достаточно объявить одноимённые сильные функции/структуры в C — линковщик автоматически выберет вашу реализацию:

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

// Сильное определение переопределяет weak-таблицу из .obj/.o
GrassMultibootInfo grass_multiboot_info = {0};

// Сильные определения переопределяют weak bump-аллокатор кучи и страниц
uint8_t* grass_alloc(size_t size) { /* ваш slab/kmalloc */ return 0; }
void     grass_free(uint8_t* p)     { /* ваш kfree */ (void)p; }
uint64_t alloc_page(void)           { /* ваш PMM alloc_page */ return 0; }
void     free_page(uint64_t addr)   { /* ваш PMM free_page */ (void)addr; }

extern uint64_t gg_kernel_init(uint64_t gdtr, uint64_t idtr, void* backbuf, uint32_t* cpuid_buf);
```

### Шаг 3. Команды сборки (COFF Win64 и ELF SysV64)

```bash
# Вариант А: COFF Win64 (.obj) — линковка через MinGW-w64 / LLD / MSVC
grg --native --freestanding --abi win64 --emit-obj kernel_mod.obj kernel_mod.grass
x86_64-w64-mingw32-gcc -ffreestanding -nostdlib -O2 -c kernel_entry.c -o kernel_entry.obj
x86_64-w64-mingw32-ld -e kmain kernel_entry.obj kernel_mod.obj -o kernel.bin

# Вариант Б: ELF SysV64 (.o) — стандартный конвейер для QEMU / GRUB / RWQos на Linux/x86_64
grg --native --freestanding --abi sysv64 --emit-obj kernel_mod.o kernel_mod.grass
gcc -ffreestanding -mcmodel=kernel -mno-red-zone -O2 -c kernel_entry.c -o kernel_entry.o
ld -T linker.ld -nostdlib kernel_entry.o kernel_mod.o -o rwqos_kernel.elf
```
