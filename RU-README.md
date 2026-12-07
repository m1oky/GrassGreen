<div align="center">

<img src="logo.svg" alt="GrassGreen Logo" width="112" />

# GrassGreen (G&G)

**Компилируемый системный язык программирования с C++-синтаксисом, собственным нативным x86-64 бэкендом, детерминированным RAII и полным циклом bare-metal разработки ОС — без зависимости от LLVM.**

[English](README.md) | [Русский (актуальная версия 5.1.0)](README_RU.md) · [Официальный сайт](https://grassgreen.info) | [Архитектура](ARCHITECTURE.md) | [Документация](docs/RU/library.md)

![Version](https://img.shields.io/badge/version-5.1.0-00b359?style=flat-square)
![Standard](https://img.shields.io/badge/core-C%2B%2B20-0d1117?style=flat-square&labelColor=161b22&color=00b359)
![Targets](https://img.shields.io/badge/targets-Windows%20%7C%20Linux%20%7C%20Bare--Metal-161b22?style=flat-square)
![Backend](https://img.shields.io/badge/backend-Native%20x86--64%20%2B%20VM%2FJIT-161b22?style=flat-square)
![License](https://img.shields.io/badge/license-MIT-00b359?style=flat-square)

<br />

<img src="https://readme-typing-svg.demolab.com?font=JetBrains+Mono&weight=600&size=16&duration=2800&pause=900&color=00FF88&background=0D1117&center=true&vCenter=true&width=760&height=52&lines=grg+--native+-O3+app.grass+-o+app.exe+%7C+%D0%9D%D0%B0%D1%82%D0%B8%D0%B2%D0%BD%D1%8B%D0%B9+x86-64+PE32%2B%2FELF;grg+--kernel+--multiboot+os.grass+-o+os.bin+%7C+Bare-Metal+%D1%8F%D0%B4%D1%80%D0%BE+%D0%9E%D0%A1;grg+--iso+os.grass+-o+os.iso+%7C+%D0%97%D0%B0%D0%B3%D1%80%D1%83%D0%B7%D0%BE%D1%87%D0%BD%D1%8B%D0%B9+El+Torito+ISO;C%2B%2B-%D1%81%D0%B8%D0%BD%D1%82%D0%B0%D0%BA%D1%81%D0%B8%D1%81+%7C+%D0%94%D0%B5%D1%82%D0%B5%D1%80%D0%BC%D0%B8%D0%BD%D0%B8%D1%80%D0%BE%D0%B2%D0%B0%D0%BD%D0%BD%D1%8B%D0%B9+RAII+%7C+%D0%91%D0%B5%D0%B7+LLVM" alt="Демонстрация команд GrassGreen" />

</div>

---

## Содержание

- [Что такое GrassGreen](#что-такое-grassgreen)
- [Для кого этот язык и зачем он нужен](#для-кого-этот-язык-и-зачем-он-нужен)
- [Нововведения версий 4.4.0 и 4.3.0](#нововведения-версий-440-и-430)
- [Обзор архитектуры](#обзор-архитектуры)
- [Быстрый старт](#быстрый-старт)
- [Примеры кода](#примеры-кода)
- [Установка и сборка](#установка-и-сборка)
- [Команды компилятора (`grg`)](#команды-компилятора-grg)
- [Пакетный менеджер (`gpm`) и встраивание в C/C++](#пакетный-менеджер-gpm-и-встраивание-в-cc)
- [Каталог стандартных библиотек](#каталог-стандартных-библиотек)
- [Поддержка IDE (Visual Studio и VS Code)](#поддержка-ide-visual-studio-и-vs-code)
- [Индекс документации](#индекс-документации)
- [Лицензия](#лицензия)

---

## Что такое GrassGreen

**GrassGreen (G&G)** — компилируемый язык программирования системного и прикладного уровня, написанный с нуля на C++20. Язык сочетает привычный синтаксис в стиле C++ с полностью автономным инструментарием (`grg` / `grassc`), которому не требуются LLVM, внешние ассемблеры (NASM/GAS) и сторонние линковщики.

Из одного исходного файла `.grass` компилятор поддерживает три целевые модели исполнения:

1. **Нативный машинный код (`--native`):** Компиляция через собственное SSA-представление (`GrassIR`), проходы оптимизаций, аллокатор регистров Linear Scan и энкодер x86-64 напрямую в автономные исполняемые файлы PE32+ (`.exe`), ELF64, объектные файлы COFF (`.obj`) или плоские бинарники (`.bin`).
2. **Высокопроизводительная VM и x86-64 JIT (`grg` / `--jit`):** Исполнение байт-кода с прямой табличной диспетчеризацией (`computed goto`), 64-битным NaN-boxing, Arena Allocator и нативным JIT-компилятором x86-64 (SSE2) для горячих циклов.
3. **Разработка под голое железо и ОС (`--kernel`, `--multiboot`, `--iso`, `--sys`):** Сборка автономного freestanding-кода со встроенным ассемблером x86-64, MMIO и Port I/O, драйвером клавиатуры PS/2 и генерацией загрузочного `.iso` образа (El Torito) для QEMU, VirtualBox или реального ПК.

---

## Для кого этот язык и зачем он нужен

| Аудитория | Какие задачи решает GrassGreen |
| --- | --- |
| **Разработчики ОС и системного ПО** | Избавляет от сложной связки кросс-компиляторов, скриптов линковщика, стабов на NASM и `grub-mkrescue`. Ядро, драйверы и загрузочный `.iso` собираются на одном языке одной командой. |
| **Создатели десктопных утилит и игр** | Из коробки включает векторный GUI-движок (`VD+`), синтезатор звука, 2D- и 3D-графику, физику XPBD, сетевой стек, JSON, встроенную БД (`GSE`) и бинарный файловый I/O. |
| **Авторы компиляторов и DSL** | Готов к самохостингу: двоичное чтение/запись байтов, побитовая упаковка, универсальный C FFI (`!ffi!`), аргументы CLI и декларативный движок создания языков (`!langgen!`). |
| **C/C++ инженеры и исследователи компиляторов** | Прозрачная модульная кодовая база на C++20 (`ARCHITECTURE.md`) со своим AST, SSA IR, энкодером x86-64 и генераторами PE/ELF, а также встраиваемой библиотекой `libgrassvm`. |

---

## Нововведения версий 4.4.0 и 4.3.0

### Версия 4.4.0 — Полное ООП, типизированные указатели, детерминированный RAII и модульное ядро
- **Полноценное ООП (`class`, `struct`, `enum`):** Поддержка классов и C-ABI структур в нативном бэкенде и VM, одиночное наследование, виртуальные методы и таблицы vtable, `override`, конструкторы, деструкторы, `this`, динамическое выделение и освобождение (`new` / `delete`).
- **Двухрежимная модель памяти и детерминированный RAII:**
  - *Автоматический режим RAII:* Отслеживание ресурсов на уровне областей видимости с автоматическим вызовом деструкторов и освобождением буферов при выходе из блока и раннем `return` без пауз сборщика мусора.
  - *Прямой системный режим:* Ручное управление памятью и железом (`alloc`, `free`, `realloc`, сырые указатели, MMIO).
- **Типизированные указатели и аудит безопасности:** Полная поддержка `T*`, `&`, `*`, адресной арифметики с масштабированием по `sizeof(T)` (`ptr + i`, `ptr[i]`, `p2 - p1`), операторов `p->field`, `p->method()` и `nullptr` в GrassVM и `--native` бэкенде Win64/ELF64 (устранено 17 дефектов компилятора и ABI — см. [BUGS.md](BUGS.md)).
- **Модульная архитектура компилятора:** Монолитные исходники разделены на чистые подсистемы `src/cli/`, `src/frontend/`, `src/native/`, `src/vm/`, `src/baremetal/`, `src/runtime/` и `src/media/` (подробнее в [ARCHITECTURE.md](ARCHITECTURE.md)).
- **Обновлённые расширения IDE (`v4.4.0`):** Обновлены пакет для VS Code (`grassgreen-4.4.0.vsix`) и нативное расширение Visual Studio 2022/2026 (`GrassGreen-VS`) с подсветкой ООП, автозакрытием скобок, индексацией символов проекта, панелью ошибок в реальном времени и контекстным IntelliSense.

### Версия 4.3.0 — Самохостинг, Bare-Metal TUI/VFS и FFI
- **Инструменты для самохостинга:** Бинарный I/O (`fs_read_bytes`, `fs_write_bytes`), аргументы командной строки (`cli_args()`), побитовые операторы (`&`, `|`, `^`, `~`, `<<`, `>>`), упаковка little-endian (`pack_u16`, `pack_u32`, `pack_u64`), глобальные объявления `take` и официальный тип `void` / `void*`.
- **Универсальный FFI (`!ffi!`):** Динамическая загрузка нативных C-библиотек (`LoadLibraryA` / `dlopen`), поиск символов (`ffi_sym`) и прямой вызов C-функций (`ffi_call`).
- **Движок создания языков и DSL (`!langgen!`):** Создание собственного языка или интерпретатора за 15–20 строк по шаблонам правил (`{id}`, `{num}`, `{str}`, `{expr}`, `{block}`).
- **Автономная среда голого железа (`!baremetal!`):** 16 цветов VGA + подбор ближайшего цвета по HEX, защита текста от очистки (`not_clear`), декодированный ввод `read_key()`, TUI-виджеты (`draw_box`, `menu`, `progress_bar`), управление питанием ACPI (`reboot()`, `poweroff()`) и виртуальная/физическая RamFS (`virtual_struct` / `physical_struct`).
- **3D-графика и физика XPBD (`!gfx3d!`, `!math3d!`, `!physics!`):** Переносимый программный 3D-растеризатор с Z-буфером, загрузкой `.obj`, динамическим освещением, привязкой к линейному видеобуферу и физикой твёрдых тел и ткани XPBD.

---

## Обзор архитектуры

```text
  [Исходный код .grass]
           |
           v
  Лексер и Парсер ---> Семантический анализ (GrassSema: типы, модули, RAII, ООП)
           |
           +----------------------------------------+
           |                                        |
           v                                        v
  GrassIR (SSA IR)                          Компилятор байт-кода
   - Mem2Reg и доминаторы                    - Свёртка констант и слияние опкодов
   - LICM, инлайнинг, развёртка циклов       - VM с табличной диспетчеризацией
   - Векторизация SSE2 / AVX2                - 64-битный NaN-boxing и Arena Allocator
   - Аллокатор регистров Linear Scan         - Нативный x86-64 SSE2 JIT (--jit)
           |                                        |
           v                                        v
  Нативный энкодер x86-64 / x86             Упаковщик (-emit-exe)
   - Win64 PE32+ (.exe) / COFF (.obj)        - Автономный исполняемый файл с VM
   - Linux ELF64 (.o / бинарник)             - Встраиваемая библиотека libgrassvm
   - Bare-Metal (.bin / .sys / .iso)
```

Полная карта директорий и модулей приведена в [ARCHITECTURE.md](ARCHITECTURE.md).

---

## Быстрый старт

Создайте файл `hello.grass`:

```cpp
!GrassGreen!

class Greeter {
    string name;

    void greet() {
        gout << "Привет из GrassGreen 4.4.0, " << this.name << "!" << endl;
    }
}

int main() {
    Greeter g;
    g.name = "Разработчик";
    g.greet();
    return 0;
}
```

Мгновенный запуск в виртуальной машине:
```bash
grg hello.grass
```

Компиляция напрямую в нативный исполняемый файл x86-64 (без VM):
```bash
grg --native -O3 hello.grass -o hello.exe
```

Сборка в автономный исполняемый файл на базе VM:
```bash
grg -O3 -emit-exe hello.grass -o hello.exe
```

---

## Примеры кода

### 1. Типизированные указатели, ООП и криптография (`!CoreMath!`)

```cpp
!GrassGreen!
!CoreMath!

struct Player {
    take name;
    int hp;

    void damage(int amount) {
        this.hp -= amount;
        if (this.hp < 0) {
            this.hp = 0;
        }
    }
}

int main() {
    Player hero;
    hero.name = "Knight";
    hero.hp = 100;

    int* hp_ptr = &hero.hp;
    *hp_ptr = 120;
    hero.damage(35);

    gout << hero.name << " HP: " << hero.hp << endl;
    gout << "SHA-256: " << sha256("GrassGreen-4.4.0") << endl;
    return 0;
}
```

### 2. Bare-Metal ядро ОС со встроенным ассемблером и сборкой ISO

```cpp
!GrassGreen!
!asm!
!keyboard!
!baremetal!

int main() {
    cli();
    color("#00FF88");
    gout << "GrassGreen Bare-Metal Kernel v4.4.0" << endl;
    gout << "Введите имя пользователя: ";

    take user = kbd_read_line();
    gout << "Добро пожаловать в GrassOS, " << user << "!" << endl;

    asm {
        sti
        hlt
    }
    return 0;
}
```

Сборка и запуск в QEMU одной командой:
```bash
# Бинарное ядро Multiboot (.bin)
grg --kernel --multiboot kernel.grass -o kernel.bin
qemu-system-x86_64 -kernel kernel.bin -serial stdio

# Готовый загрузочный образ ISO (El Torito No-Emulation)
grg --iso kernel.grass -o os.iso
qemu-system-x86_64 -cdrom os.iso
```

### 3. Векторный графический интерфейс (`!interface!` — движок VD+)

```cpp
!GrassGreen!
!interface!

int main() {
    window {
        auto_size_display();
        border-radius-app(16);
        header("emerald");
        title("GrassGreen VD+ Studio");
        size(720, 480);
        theme("dark");
        clock();

        tab = "Главная" {
            label "Векторный интерфейс GrassGreen VD+" {
                window-ob(50, 40);
                size(620, 36);
                middle();
                text-color("#00ff88");
            }

            button "Открыть настройки ->" {
                window-ob(200, 160);
                size(320, 48);
                middle();
                switch("Настройки");
            }
        }

        tab = "Настройки" {
            label "Панель настроек" {
                window-ob(50, 40);
                size(620, 36);
                middle();
            }

            button "<- Назад" {
                window-ob(200, 160);
                size(320, 48);
                middle();
                switch("Главная");
            }
        }
    }
    return 0;
}
```

### 4. Системная многопоточность (`!thread!`)

```cpp
!GrassGreen!
!thread!

take compute_sum(take n) {
    take total = 0;
    for (take i = 1; i <= n; i++) {
        total = total + i;
    }
    return total;
}

int main() {
    take worker = thread(compute_sum, 1000000);
    take result = thread_join(worker);
    gout << "Сумма в системном потоке: " << result << endl;
    return 0;
}
```

---

## Установка и сборка

### Вариант 1. Установщик Windows (`setup.exe`)
1. Запустите `setup.exe` из корня репозитория (или со страницы [GitHub Releases](https://github.com/m1oky/GrassGreen/releases)).
2. Выберите каталог установки (по умолчанию `C:\GrassGreen`) и нажмите **Установить**.
3. Установщик развернёт `grg.exe`, `grassc.exe`, `gpm.exe`, зарегистрирует ассоциации и иконки файлов `.grass` / `.gdb`, а также добавит компилятор в `PATH`.

Тихая установка без окон:
```cmd
setup.exe /silent
```

### Вариант 2. Универсальный установщик Linux (`install.sh`)
Поддерживает Arch Linux / Manjaro (`pacman`), Ubuntu / Debian (`apt`), Fedora (`dnf`), openSUSE (`zypper`), Alpine (`apk`) и Void (`xbps`):
```bash
chmod +x install.sh
./install.sh
```

### Вариант 3. Сборка из исходников

Требуется компилятор с поддержкой C++20 (MSVC, MinGW-w64 GCC или Linux GCC).

**Windows:**
```cmd
build.bat
```
*(При наличии Python автоматически запускает параллельную сборку через `tools/fast_build.py`, иначе использует MSVC `/MP` или `g++`.)*

**Linux:**
```bash
chmod +x build.sh
./build.sh
```
Собирает `bin/grassc`, `bin/grg`, `bin/gpm` и разделяемую библиотеку `bin/libgrassvm.so`.

---

## Команды компилятора (`grg`)

Компилятор вызывается командой `grg [опции] <файл.grass>` (алиас: `grassc`).

| Категория | Флаг | Действие |
| --- | --- | --- |
| **Запуск и VM** | `grg <файл.grass>` | Скомпилировать и сразу запустить в GrassVM |
| | `-r`, `--run`, `./!` | Явный запуск в GrassVM после компиляции |
| | `-o <файл>` | Задать путь и имя выходного файла |
| | `-c` | Собрать чистый байт-код (`.grassc`) без обёртки |
| | `-emit-exe` | Упаковать байт-код в автономный исполняемый файл (PE / ELF) |
| | `--jit` | Принудительно включить нативный x86-64 JIT для циклов |
| | `-O0`, `-O1`, `-O2`, `-O3` | Уровень оптимизации (по умолчанию `-O2`; `-O3` включает авто-JIT) |
| **Нативный бэкенд** | `--native` | Скомпилировать напрямую в нативный машинный код x86-64 (без VM) |
| | `--emit-ir` | Вывести текстовый дамп SSA `GrassIR` до и после оптимизаций |
| | `--emit-obj <путь>` | Сохранить объектный файл COFF (`.obj`) или ELF (`.o`) |
| | `--emit-bin <путь>` | Сохранить плоский бинарный образ ядра (`.bin`) |
| | `--arch <x64\|x32>` | Целевая архитектура процессора (по умолчанию `x64`) |
| | `--abi <режим>` | Соглашение о вызовах: `win64`, `sysv64`, `cdecl32`, `baremetal64`, `baremetal32` |
| | `--base-addr <hex>` | Базовый адрес загрузки ядра (по умолчанию `0x100000`) |
| **Bare-Metal и ОС** | `--freestanding` | Автономный режим ядра без libc и рантайма C++ |
| | `--multiboot` | Генерация заголовка Multiboot 1/2 и стаба Protected Mode (GRUB / QEMU) |
| | `--kernel` | Сборка в чистый бинарный файл ядра ОС (`.bin`) |
| | `--sys` | Компиляция драйверов устройств и модулей ядра (`.sys`) |
| | `--iso` | Создание готового загрузочного `.iso` образа (El Torito No-Emulation) |
| **Диагностика** | `--check` | Только синтаксический и семантический анализ без кодогенерации |
| | `--no-sema` | Отключить статический семантический анализ перед сборкой |
| | `--dump-ast` | Вывести дерево разбора (AST) и раскладку C-ABI структур |
| | `-S` | Вывести читаемый дизассемблер байт-кода |
| | `--time` | Замерить время каждого этапа компиляции в миллисекундах |
| **Общие** | `--ru` / `--en` | Переключить язык сообщений компилятора (русский / английский) |
| | `-V`, `--version` | Показать версию компилятора |
| | `-h`, `--help` | Показать полную справку |

---

## Пакетный менеджер (`gpm`) и встраивание в C/C++

### Пакетный менеджер `gpm`
Управление многофайловыми проектами (`import "module.grass";`) и зависимостями через `grass.cfg`:

```bash
gpm init my_app        # Создать каркас проекта (grass.cfg, src/main.grass, libs/, build/)
gpm install my_lib     # Установить библиотеку в libs/ и прописать в grass.cfg
gpm build              # Собрать проект по параметрам из grass.cfg
gpm run                # Собрать и запустить проект
gpm create my_lib      # Создать шаблон пакета для публикации
```

### Встраивание GrassVM в C/C++ (`libgrassvm`)
Подключите `include/grassvm.h` и линкуйтесь с `grassvm.lib` / `grassvm.dll` (Windows) или `libgrassvm.so` (Linux):

```cpp
#include "grassvm.h"

int main() {
    GrgVM* vm = grg_vm_create();
    grg_vm_set_int(vm, "scale", 42);
    grg_vm_eval(vm, "!GrassGreen!\nint main() { gout << scale << endl; return 0; }");
    grg_vm_destroy(vm);
    return 0;
}
```

Подробная документация: [docs/embedding.md](docs/embedding.md) и [docs/gpm.md](docs/gpm.md).

---

## Каталог стандартных библиотек

Модули подключаются в начале `.grass`-файла директивой `!ИмяМодуля!`.

| № | Директива | Раздел | Возможности |
| --- | --- | --- | --- |
| 1 | `!GrassGreen!` | Ядро | Управляющие конструкции, `gout`/`gin`, строки, динамические массивы, ООП, базовые типы |
| 2 | `!memory!` | Ядро | Heap/Arena аллокатор, упаковка байтов (`pack_u16`/`u32`/`u64`), мониторинг ОЗУ |
| 3 | `!time!` | Ядро | Высокоточные системные часы, профилирование (`start_time`/`stop_time`) |
| 4 | `!random!` | Ядро | Генерация псевдослучайных чисел и строк |
| 5 | `!FastMath!` | Математика | Быстрая тригонометрия, корни, интерполяция `lerp`, округление |
| 6 | `!CoreMath!` | Математика | Математика высокой точности, SHA-256, `pow_mod`, `gcd`, симулятор квантовых вентилей |
| 7 | `!math3d!` | Математика | 3D линейная алгебра: векторы `vec3` и матрицы `mat4` (Win/Linux/Bare-Metal) |
| 8 | `!interface!` | Медиа | Векторный GUI-движок VD+: скругление окон, вкладки, темы, DPI-адаптация, часы |
| 9 | `!audio!` | Медиа | Нативный синтез волн (синус, меандр, пила, треугольник, шум) и WAV |
| 10 | `!2DGraphics!` | Медиа | 2D-холст, двойная буферизация, примитивы, спрайты, опрос клавиатуры |
| 11 | `!gfx3d!` | Медиа | Программный 3D-растеризатор, Z-буфер, загрузка `.obj`, освещение, прямой framebuffer |
| 12 | `!physics!` | Медиа | Физика XPBD реального времени: твёрдые тела, разрушаемость, ткань, raycast |
| 13 | `!fsys!` | Система | Файловая система и двоичный I/O (`fs_read_bytes`, `fs_write_bytes`) |
| 14 | `!sys!` | Система | Диагностика ОС, `cli_args()`, буфер обмена, данные монитора и CPU |
| 15 | `!proc!` | Система | Поиск процессов по имени/PID, чтение памяти, завершение процессов |
| 16 | `!thread!` | Система | Потоки ОС (`thread`, `async`), `thread_join`, системные мьютексы |
| 17 | `!ffi!` | Система | Универсальный C FFI: `ffi_open`, `ffi_sym`, `ffi_call`, `ffi_close` |
| 18 | `!langgen!` | Метапрог. | Декларативный движок создания собственных языков и DSL по шаблонам правил |
| 19 | `!database!` | Данные | Встроенная Key-Value база данных GSE (`.gdb`, таблицы, шифрование) |
| 20 | `!json!` | Данные | Парсинг, построение, валидация и сжатие JSON |
| 21 | `!GrassNet!` | Сеть | Сокеты TCP/IP, запросы HTTP/HTTPS, DNS, ping, сокет-сервер |
| 22 | `!GrassWeb!` | Сеть | Декларативный веб-фронтенд и генератор страниц |
| 23 | `!tg!` | Сеть | Создание Telegram-ботов через HTTP Bot API |
| 24 | `!mmio!` | Низк. ур. | Физическая память MMIO, порты x86 (`in`/`out`), барьеры памяти, `volatile` |
| 25 | `!asm!` | Низк. ур. | Встроенный ассемблер x86/x86-64 (`CR0`–`CR4`, `cli`/`sti`/`hlt`, порты) |
| 26 | `!keyboard!` | Низк. ур. | Контроллер клавиатуры PS/2 (`0x60`/`0x64`), скан-коды, построчный ввод |
| 27 | `!hardware!` | Низк. ур. | Аппаратный опрос ПК: CPUID, ядра, кэш, ОЗУ, BIOS, шина PCI |
| 28 | `!baremetal!` | Низк. ур. | Окружение голого железа: цвета VGA/HEX, `not_clear`, TUI-виджеты, ACPI, RamFS/VFS |

---

## Поддержка IDE (Visual Studio и VS Code)

### Visual Studio Code (`grassgreen-4.4.0.vsix`)
Находится в `.vscode/extension/` и `bin/`:
- Подсветка TextMate для всех ключевых слов, конструкций ООП (`class`, `struct`, `enum`, `new`, `delete`), директив модулей, ассемблерных вставок и VD+ GUI.
- Фирменные векторные иконки для `.grass` и `.gdb`.
- Встроенный IntelliSense, сниппеты и горячие клавиши: `F5` (компиляция и запуск), `Ctrl+Shift+B` (сборка `.exe`), команда сборки Multiboot-ядра.

Установка через терминал:
```bash
code --install-extension .vscode/extension/grassgreen-4.4.0.vsix
```

### Visual Studio 2022 / 2026 (`GrassGreen-VS`)
Нативное MEF/VSIX-расширение в каталоге `GrassGreen-VS/`:
- Подсветка синтаксиса и анализ ошибок в реальном времени (подчёркивания и интеграция с Error List).
- Умное автозакрытие скобок, индексация символов проекта и автодополнение с учётом подключённых модулей и членов классов/структур после точки.
- Прямые горячие клавиши сборки и запуска (`F5`, `Ctrl+F5`, `Ctrl+Shift+B`).

---

## Индекс документации

Подробные справочники по каждому модулю находятся в каталоге `docs/`:

- **Ядро и инструменты:** [`main.md`](docs/main.md) · [`library.md`](docs/library.md) · [`gpm.md`](docs/gpm.md) · [`embedding.md`](docs/embedding.md) · [`languages.md`](docs/languages.md) · [`ARCHITECTURE.md`](ARCHITECTURE.md) · [`BUGS.md`](BUGS.md)
- **Система и метапрограммирование:** [`ffi.md`](docs/ffi.md) · [`langgen.md`](docs/langgen.md) · [`memory.md`](docs/memory.md) · [`thread.md`](docs/thread.md) · [`fsys.md`](docs/fsys.md) · [`sys.md`](docs/sys.md) · [`proc.md`](docs/proc.md) · [`time.md`](docs/time.md)
- **Bare-Metal и ОС:** [`baremetal.md`](docs/baremetal.md) · [`asm.md`](docs/asm.md) · [`mmio.md`](docs/mmio.md) · [`keyboard.md`](docs/keyboard.md) · [`hardware.md`](docs/hardware.md)
- **Графика, звук и физика:** [`interface.md`](docs/interface.md) · [`audio.md`](docs/audio.md) · [`2DGraphics.md`](docs/2DGraphics.md) · [`gfx3d.md`](docs/gfx3d.md) · [`math3d.md`](docs/math3d.md) · [`physics.md`](docs/physics.md)
- **Математика, данные и сеть:** [`fastmath.md`](docs/fastmath.md) · [`coremath.md`](docs/coremath.md) · [`random.md`](docs/random.md) · [`gdb.md`](docs/gdb.md) · [`json.md`](docs/json.md) · [`GrassNet.md`](docs/GrassNet.md) · [`WEB.md`](docs/WEB.md) · [`tg.md`](docs/tg.md)

---

## Лицензия

GrassGreen распространяется под лицензией [MIT](LICENSE).