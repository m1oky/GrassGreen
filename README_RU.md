[English](README.md) | [Русский](README_RU.md) · Документация: [docs/EN/](docs/EN/library.md) | [docs/RU/](docs/RU/library.md)

# GrassGreen (G&G) — Версия 5.1.0

GrassGreen — компилируемый язык программирования системного уровня с C++-подобным синтаксисом и автономным тулчейном (`grassc` / `grg`, без зависимостей от LLVM или внешних ассемблеров). Из одного исходного файла `.grass` компилятор поддерживает следующие целевые режимы:

- **GrassVM (`-r`) и x86-64 JIT (`--jit`):** байт-кодная виртуальная машина с табличной диспетчеризацией (`computed goto`), 64-битным NaN-boxing, C API `libgrassvm` (`grassvm.dll`) и JIT-компилятором циклов x86-64 (SSE2).
- **Нативный AOT (`--native`):** SSA-оптимизатор `GrassIR`, аллокатор регистров Linear Scan и прямая генерация PE32+ (`.exe`, `.dll`), ELF64 (исполняемые файлы, `.so`), COFF (`.obj`) и ELF (`.o`).
- **Совместимость с ABI C и C++:** `extern "C"` / `export "C"`, `extern "C++"` / `export "C++"` с выбором `--cpp-abi <msvc|mingw|itanium>`, раскладкой классов/vtable/sret и сборкой разделяемых библиотек `--shared` (`--dll` / `--so`).
- **Bare-Metal и образы ОС:** `--freestanding`, `--kernel`, `--multiboot`, `--iso`, `--sys`, инлайн-ассемблер `asm { ... }`, интринсики CPU/портов x86-64 и Multiboot 1/2 LFB.
- **Графика и интерфейс (`!vd++!` / `!interface!`, `!display!`):** векторный композитор с бэкендами `Direct3D 11`, `OpenGL 3.3+` и `Software FB`, 11 стеклянных материалов, 2.5D/3D-сцены, загрузка кастомных SFNT-шрифтов и визуальный редактор разметки `--gui-located`.

Репозиторий: [github.com/m1oky/GrassGreen](https://github.com/m1oky/GrassGreen) · Сайт: [grassgreen.info](https://grassgreen.info)

---

## Архитектура компилятора и режимы сборки

| Компонент | Назначение |
| :--- | :--- |
| `grassc` / `grg` | CLI-драйвер, лексер/парсер, семантический анализатор (`GrassSema`), компилятор байт-кода, упаковщик автономных `.exe`. |
| `grassvm` (`grassvm.dll` / `.lib`) | Интерпретатор байт-кода (`-r`), оптимизатор (`-O2` / `-O3`), JIT x86-64 (`--jit`), FFI (`!ffi!`) и встраиваемый C API. |
| Нативный SSA-бэкенд (`--native`) | `GrassASTLowerer` -> SSA `GrassIR` -> проходы оптимизации (инлайнинг, LICM, развертывание циклов, векторизация SSE2/AVX2) -> `GrassX86Encoder` -> `GrassObjWriter` (PE/COFF) / `GrassElfWriter` (ELF64). |
| Мост C++ ABI (`--cpp-abi`) | `calling_conv`, `layout`, `itanium_mangler`, `msvc_mangler` (`third_party/cppabi-kit` + `cpp_abi_bridge`). Поддерживаются режимы `msvc`, `mingw` и `itanium`. |

### Основные команды CLI

```bash
# Только синтаксический и семантический анализ
grg --check app.grass

# Сборка байт-кода (.grassc) и запуск в GrassVM
grg -c app.grass -o app.grassc
grg -r app.grass

# Нативная AOT-компиляция (Windows PE32+ / Linux ELF64)
grg --native app.grass -o app.exe
grg --native --target=linux app.grass -o app

# Сборка разделяемых библиотек (.dll / .so) с экспортами C / C++ ABI
grg --native --shared --cpp-abi mingw lib.grass -o lib.dll
grg --native --so --target=linux --cpp-abi itanium lib.grass -o lib.so

# Объектные модули для ядер C/C++ (--freestanding --emit-obj)
grg --native --freestanding --abi win64 --emit-obj mod.obj mod.grass
grg --native --freestanding --abi sysv64 --emit-obj mod.o mod.grass

# Бинарное ядро (.bin) и загрузочный ISO-образ
grg --kernel --multiboot kernel.grass -o kernel.bin
grg --iso kernel.grass -o os.iso
```

### Работа с C++ ABI (`extern "C++"` / `export "C++"`)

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

---

## Графический движок `!vd++!` (`!interface!`)

`!vd++!` выполняет отрисовку скруглённых SDF-примитивов, градиентов, теней, 2.5D-панелей, 3D-сцен (`scene3d`) и стеклянных материалов через три бэкенда:

- **Windows:** `Direct3D 11` + DirectComposition (`GpuVdppRenderer`), с fallback на GDI+ (`CpuLegacyRenderer`).
- **Linux:** `OpenGL 3.3+` (динамический GLX/EGL), с программным fallback на X11.
- **Freestanding / Headless:** `Software FB` (`GrassHAL::g_software_fb`, `CpuLegacyRenderer`).

### Таблица 11 стеклянных материалов

| № | Материал | Пресет (`glass-preset`) | Основные параметры и значения по умолчанию |
| :--- | :--- | :--- | :--- |
| 1 | **Frosted** | `"frosted"` | Размытие Dual Kawase (`18 px`, 3–4 прохода), тинт `#181E2C` @ `0.35`, внутренний блик `0.30`, шум `0.02`. |
| 2 | **Acrylic** | `"acrylic"` | Размытие `28 px`, выравнивание яркости (`luminosity-opacity` `0.25`), тинт `0.42`, микрошум 1×1 px `0.045`. |
| 3 | **Mica** | `"mica"` | Широкое размытие `40 px`, яркость `0.55`, тинт `0.58`, кэширование статики фона (`invalidate_mica_cache`). |
| 4 | **Smoked** | `"smoked"` | Плотное размытие `6 px`, тёмный тинт `#090D12` @ `0.62`, vibrancy `1.15`, блик фаски `0.85`. |
| 5 | **Liquid** | `"liquid"` (`liquid;`) | Размытие `8 px`, тинт `0.08`, преломление кромки `0.35` (фаска `18 px`), дисперсия `0.022`, блик от курсора `0.75`. |
| 6 | **Fluted** | `"fluted"` | Волновое искажение каннелюр (`flute-frequency` `22`, `flute-amplitude` `0.45`, `flute-angle` `0`), блик граней `0.65`. |
| 7 | **Prism** | `"prism"` | Размытие `4 px`, фаска `22 px`, спектральное расщепление RGB `0.045`, преломление `0.42`, блик `0.85`. |
| 8 | **Frostbite** | `"frostbite"` | Размытие `16 px`, кристаллический иней по краям (`#D8F1FF` @ `0.24`), зона оттаивания вокруг курсора (`thaw-radius` `95 px`). |
| 9 | **CRT / Scanline** | `"crt"` (`"scanline"`) | Бочкообразная дисторсия (`crt-curvature` `0.18`), горизонтальные сканлайны, маска RGB-апертуры, виньетка. |
| 10 | **Hex-Mesh** | `"hex-mesh"` | Экранная гексагональная сетка (`hex-scale` `16 px`), подсвечивается вблизи курсора (`specular` `0.85`). |
| 11 | **Depth-Layered** | `"depth-layered"` | Двухслойная подложка с физическим параллаксом (`parallax-depth` `14 px`), внутренняя фаска, рамка `1.2 px`. |

### Пример DSL и рантайм-функций

```grass
!GrassGreen!
!vd++!

int main() {
    load_font("Inter", "assets/Inter-Regular.ttf");

    window {
        size(960, 600);
        title("GrassGreen !vd++!");
        bg(#090D16);
        header("glass");
        border-radius-app(16);
        font("Inter");

        panel(main_card) {
            size(480, 320);
            align(center);
            corner-radius(20);
            glass-preset("liquid");
            blur-radius(8);
            glass-refraction(0.36, 18);
            glass-dispersion(0.024);
            glass-specular(0.90);

            label(lbl_title) {
                window-ob(24, 24);
                size(432, 32);
                font-file("assets/Inter-Bold.ttf");
                font-size(20);
                name("Liquid Glass");
            }

            button(btn_toggle) {
                window-ob(24, 248);
                size(200, 42);
                corner-radius(12);
                name("Обновить параметры");
                on_click {
                    set_glass_blur("main_card", 16.0);
                    set_glass_refraction("main_card", 0.44, 22.0);
                }
            }
        }
    }
    return 0;
}
```

- **Центрирование и ресайз:** корневые контейнеры с `align(center)` (или `center-x` / `center-y`) при изменении размера окна всегда центрируются по клиентской области `(win_w - w) / 2, (win_h - h) / 2`, а дочерние элементы масштабируются пропорционально.
- **Кастомные шрифты:** `load_font(alias, path)` и `font-file("path/to/font.ttf")` загружают шрифты `.ttf`/`.otf`/`.ttc` (SFNT) с поиском относительно текущей директории, папки `.grass`-скрипта или директории исполняемого файла.
- **Рантайм-функции стекла:** `set_glass`, `set_glass_style`, `set_glass_blur`, `set_glass_tint`, `set_glass_border`, `set_glass_highlight`, `set_glass_noise`, `set_glass_luminosity`, `set_glass_refraction`, `set_glass_dispersion`, `set_glass_specular`, `set_glass_flute`, `invalidate_mica_cache`.

### Визуальный редактор разметки (`grg --gui-located`)

Запуск GUI-скрипта или скомпилированного приложения с флагом `--gui-located` открывает встроенный инспектор разметки:

```bash
grg --gui-located -r examples/demo_vdpp_frosted_glass.grass
```

- **Выделение и перемещение:** перетаскивание виджетов и контейнеров мышью (дочерние элементы сдвигаются вместе с родителем; удержание `Alt` передаёт клики в обычный UI).
- **Изменение размера:** 8 маркеров (4 угловых и 4 по сторонам).
- **Сетка и выравнивание:** удержание `Shift` при перемещении/ресайзе включает привязку к сетке 8 px и магнитным направляющим соседних элементов; стрелки сдвигают элемент на 1 px (`Shift + стрелки` — на 10 px).
- **Слои Z:** клавиши `[` и `]` уменьшают/увеличивают `z-index` (или `depth` для 2.5D-элементов).
- **Экспорт и сохранение:** `Ctrl+C` (`Ctrl+Shift+C` для всех элементов) копирует готовую разметку GrassGreen DSL в буфер обмена; `Ctrl+S` обновляет `window-ob`, `size`, `z-index` и `depth` в исходном `.grass`-файле с созданием резервной копии `.bak`.

---

## Сборка, тесты и запуск примеров

### Сборка тулчейна (Windows)

Требуется компилятор MinGW-w64 `g++` (C++20) и Python 3 (или MSVC `cl.exe` через `build.bat`):

```cmd
python tools/fast_build.py
```

Результат сборки: `bin\grassc.exe`, `bin\grg.exe`, `bin\gpm.exe`, `bin\grassvm.dll`, `bin\grassvm.lib`.

### Сборка тулчейна (Linux)

```bash
chmod +x build.sh && ./build.sh
```

### Запуск тестов и проверка примеров

```cmd
:: Модульные тесты GUI и инспектора
tests\test_vdpp_glass.exe
tests\test_gui_located.exe

:: Проверка компиляции примеров без запуска окон
bin\grg.exe --check examples\demo_vdpp_frosted_glass.grass
bin\grg.exe -c examples\demo_vdpp_liquid_glass.grass -o build_tmp.grassc
bin\grg.exe --native examples\demo_vdpp_glass_pack1.grass -o build_tmp.exe

:: Интерактивный запуск GUI-примера
bin\grg.exe -r examples\demo_vdpp_liquid_glass.grass
```

---

## Каталог документации

| Раздел | English | Русский |
| :--- | :--- | :--- |
| Каталог стандартных библиотек | [docs/EN/library.md](docs/EN/library.md) | [docs/RU/library.md](docs/RU/library.md) |
| Графический движок (`!vd++!` / `!interface!`) | [docs/EN/interface.md](docs/EN/interface.md) | [docs/RU/interface.md](docs/RU/interface.md) |
| Системный стек (`extern "C"` / `"C++"`, `packed struct`) | [docs/EN/system_stack.md](docs/EN/system_stack.md) | [docs/RU/system_stack.md](docs/RU/system_stack.md) |
| Вывод графики и захват экрана (`!display!`) | [docs/EN/display.md](docs/EN/display.md) | [docs/RU/display.md](docs/RU/display.md) |
| Bare-Metal и ОС (`!baremetal!`) | [docs/EN/baremetal.md](docs/EN/baremetal.md) | [docs/RU/baremetal.md](docs/RU/baremetal.md) |
| Внутренняя архитектура компилятора | — | [ARCHITECTURE.md](ARCHITECTURE.md) |
