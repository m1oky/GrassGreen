# Библиотека `!interface!` — Векторный GUI-движок (VD+ / !vd++!, v5.1.0)

> **Статус:** Графический стек GrassGreen v5.1.0 (`!interface!`, `!vd!`, `!vd+!`, `!vd++!`)  
> **Бэкенды:** Direct3D 11 + DirectComposition (Windows), OpenGL 3.3+ (Linux), Software FB (Freestanding / Headless)  
> **Возможности:** Скруглённые SDF-примитивы, линейные градиенты, тени, 11 стеклянных материалов, кастомные SFNT-шрифты, 2.5D-панели, 3D-сцены (`scene3d`), вкладки, таймеры `every(ms)`, привязка звука `!audio!` и визуальный редактор `--gui-located`.  
> **Примечание:** Для прямого попиксельного вывода и захвата экрана (DXGI / X11 MIT-SHM / LFB) используйте библиотеку [`!display!`](display.md).

---

## 1. Реактивность, двусторонняя связь с переменными `take` и API по ID

В GrassGreen v5.0 виджеты обладают полноценной двусторонней связью с переменными `take` и поддерживают динамическое управление по их `id(...)`:

### Функции манипуляции виджетами
- `set_text(widget_id, value)` — динамически меняет отображаемый текст у `label`, `button`, `enter` или `checkbox`. Числа, строки и результаты выражений автоматически конвертируются в текст, и окно мгновенно перерисовывается без мерцания.
- `get_text(widget_id)` — возвращает текущую строку из поля `enter` или текст любого другого виджета в переменную `take`.
- `set_val(widget_id, number | string)` — устанавливает числовое или строковое значение виджета:
  - `progress` — процент заполнения (`0..100`).
  - `slider` — положение ползунка в заданном диапазоне `min..max`.
  - `checkbox` — состояние флага (`1`/`0` или `true`/`false`).
  - `enter` — значение поля ввода.
- `get_val(widget_id)` — возвращает числовое значение (`double`): процент для `progress`, позицию для `slider`, `1` или `0` для `checkbox`, либо число из `enter`.
- `set_color(widget_id, hex)` — динамически меняет цвет текста элемента (например, подсветка красным `#ef4444` при критической нагрузке RAM > 80%).
- `set_bg(widget_id, hex)` — динамически меняет цвет фона или кнопки.
- `set_visible(widget_id, bool)` — управление видимостью элемента.
- `hide(widget_id)` / `show(widget_id)` — удобные функции для скрытия и отображения элементов по ID.
- `is_checked(widget_id)` — возвращает логическое значение (`true` / `false`), отмечен ли чекбокс.
- `vdpp_info()` — возвращает информацию об активном бэкенде рендеринга VD++.

### Интерполяция переменных `{var}`
Внутри строк `label "Использовано RAM: {ram_used} МБ"` или заголовков автоматически подставляются актуальные значения локальных и глобальных переменных `take`, а также системные метрики `!hardware!`:
- `{hw_cpu_cores}` — количество физических ядер CPU.
- `{hw_cpu_threads}` — количество логических потоков CPU.
- `{hw_cpu_freq}` — текущая тактовая частота процессора в МГц.
- `{hw_ram_used}` — объем занятой оперативной памяти в МБ.
- `{hw_ram_total}` — общий объем оперативной памяти в МБ.

---

## 2. Неблокирующий таймер обновлений: `every(ms)`

Для мониторинга системных ресурсов в реальном времени (Диспетчер задач, графики, таймеры) реализован неблокирующий блок `every(milliseconds)`:

```grass
every(1000) {
    take ram = ram_used_mb();
    set_text("ram_lbl", "RAM: " + to_str(ram) + " МБ");
    set_val("ram_progress", (ram * 100) / ram_total_mb());
    
    if (ram > 4000) {
        set_color("ram_lbl", "#ef4444");
    } else {
        set_color("ram_lbl", "#22c55e");
    }
}
```
- Интегрирован в нативный 60 FPS цикл сообщений Win32 (`WM_TIMER`).
- Не подвешивает интерфейс и окно, ввод мыши и клавиатуры остается отзывчивым.
- Имеет прямой доступ на чтение и запись к переменным родительской области видимости.

---

## 3. Обработчики событий и звук кнопок

### Блоки `on_click` и `on_change`
Для выполнения логики по нажатию используется явный блок `on_click`:

```grass
button "Запустить анализ" {
    id(btn_start);
    tooltip("Нажмите для запуска фонового теста");
    cursor("pointer");
    click-sound(false); // Отключение звука клика

    on_click {
        counter = counter + 1;
        set_text("status_lbl", "Выполнено кликов: " + to_str(counter));
        set_bg("btn_start", "#15803d");
    }
}
```

Для полей ввода и слайдеров поддерживается блок `on_change`:
```grass
slider(0, 100, 50) {
    id(volume_slider);
    on_change {
        take cur_vol = get_val("volume_slider");
        set_text("vol_lbl", "Громкость: " + to_str(cur_vol) + "%");
    }
}
```

### Настройка звука кнопок и прямая привязка синтеза (Sound & Synth Binding)

В GrassGreen v5.0 звук и процедурный синтез привязываются напрямую к элементам UI без ручной настройки потоков:

#### Декларативные директивы внутри виджетов:
- `click-synth(waveform, freq_hz, duration_ms, volume)` — воспроизводит процедурный синтез звуковой волны напрямую при клике по кнопке (например, `click-synth("sine", 440, 150, 80)`).
- `click-sound("path/to/sound.wav")` — проигрывание аудиофайла при клике. Также поддерживается `click-sound(true)` (дефолтный щелчок) и `click-sound(false)` (выключение).
- `hover-synth(waveform, freq_hz, duration_ms, volume)` — воспроизведение синтезированного звука при наведении курсора мыши на виджет.
- `hover-sound("path/to/hover.wav")` — проигрывание аудиофайла при наведении мыши.

```grass
button "Нота До (C)" {
    id(btn_c);
    size(100, 50);
    click-synth("sine", 261.63, 180, 85);
    hover-synth("sine", 523.25, 30, 40);
    tooltip("Нажмите для воспроизведения ноты До");
    on_click {
        set_text("status_lbl", "Сыграна нота До");
    }
}
```

#### Программное связывание из кода GrassGreen:
- `bind_synth(target_id, waveform, freq_hz, duration_ms, volume)` — привязывает синтез к элементу по ID, либо ко всем кнопкам сразу при передаче `"all"` или `"buttons"`.
- `bind_sound(target_id, "path.wav")` — привязывает аудиофайл к элементу по ID, либо ко всем кнопкам (`"all"` / `"buttons"`).
- `attach_sound(func_name, waveform, freq_hz, duration_ms, volume)` — привязывает синтез волны к вызову конкретной функции.

```grass
// Установить стандартный звук клика для всех кнопок окна
bind_synth("buttons", "square", 880, 40, 30);

// Привязать звук к функции сохранения
attach_sound(save_data, "triangle", 587, 80, 70);
```

> **Примечание:** Все вызовы аудио внутри GUI-потока (включая `synth_play` и `tone` внутри `on_click` и пользовательских функций) выполняются неблокирующе в фоновом режиме, сохраняя плавный 60 FPS рендеринг окна.

---

## 4. Постоянный каркас и переключение вкладок (`tab`)

Элементы, объявленные непосредственно внутри блока `window { ... }` вне директив `tab`, образуют **постоянный каркас интерфейса** (Persistent Layout Frame):
- Они остаются видимыми при переключении любых вкладок (шапка, статус-бар, боковое меню, кнопки вкладок).
- Директива `tab "name" { ... }` изолирует элементы только для соответствующей вкладки.
- Переключение вкладок производится через `click-switch("tab_name")` у кнопки или функцию `switch("tab_name")` / `switch_tab("tab_name")`.

```grass
window {
    // Этот заголовок будет виден ВСЕГДА:
    label "Моя программа" { window-ob(20, 20); size(200, 30); }
    button "Вкладка 1" { window-ob(20, 60); click-switch("tab1"); }
    button "Вкладка 2" { window-ob(130, 60); click-switch("tab2"); }

    tab "tab1" {
        label "Контент вкладки 1" { window-ob(20, 110); }
    }

    tab "tab2" {
        label "Контент вкладки 2" { window-ob(20, 110); }
    }
}
```

---

## 5. Виджеты, эффекты и UX-модификаторы

### Виджеты
- `progress(percent)` — современный прогресс-бар с градиентным заполнением и отображением процентов.
- `slider(min, max, default)` — интерактивный ползунок для настройки параметров.
- `checkbox("Текст надписи")` — флажок с плавной анимацией отметки.
- `list` / `scroll-box` — прокручиваемый список элементов с поддержкой выбора и прокрутки колесиком мыши (`add_item(list_id, text)`, `clear_list(list_id)`, `get_selected(list_id)`).

### UX-модификаторы и эффекты окна
- `tooltip("Текст")` — всплывающая подсказка при наведении курсора мыши.
- `cursor("pointer" | "text" | "default" | "none")` — смена системного курсора мыши при наведении.
- `disabled(true | false)` — блокировка элемента.
- `auto_size_display()`, `border-radius-app(r)`, `header("emerald" | "native" | "glass" | "modern" | "dots" | "none")`, `fullscreen()`, `surface("freestanding")`.
- Эффекты стекла и размытия (`!vd++!`): `blur(radius)`, `backdrop-blur(radius)`, `blur-passes(n)`, `blur-noise(val)`, `blur-vibrancy(val)`, `blur-tint(hex)`.
- **Центрирование и адаптивный ресайз:** `align(center)` (`center-x`, `center-y`, `middle`, `left`, `right`). Корневые контейнеры с `align(center)` при изменении размера окна центрируются по клиентской области `(win_w - w) / 2, (win_h - h) / 2`, а дочерние элементы масштабируются пропорционально.

### Кастомные шрифты (`load_font` и `font-file`)

- `load_font(alias_name, file_path)` — загружает `.ttf`, `.otf` или `.ttc` под псевдонимом `alias_name` для использования через `font("alias_name")` или `font-style("alias_name")`.
- `font-file("path/to/font.ttf")` — загружает и применяет SFNT-шрифт напрямую к окну или виджету. Поиск пути выполняется относительно рабочей директории, каталога `.grass`-скрипта или каталога исполняемого файла.

### 11 стеклянных материалов (`!vd++!`)

| Материал | Пресет | Директивы DSL и параметры |
| :--- | :--- | :--- |
| **Frosted** | `"frosted"` | `blur-radius`, `tint-color`, `tint-opacity`, `border-color`, `border-width`, `inner-highlight` |
| **Acrylic** | `"acrylic"` | `blur-radius`, `glass-noise(intensity, scale)`, `luminosity-opacity(val)`, `tint-color`, `tint-opacity` |
| **Mica** | `"mica"` (`mica;`) | Кэшированная подложка (`blur` 40 px, `luminosity` 0.55); обновление через `invalidate_mica_cache(id)` |
| **Smoked** | `"smoked"` (`smoked;`) | Плотное размытие (6 px), тёмный тинт `#090D12` @ `0.62`, `glass-specular`, фаска 1 px |
| **Liquid** | `"liquid"` (`liquid;`) | `glass-refraction(strength, edge_px)`, `glass-dispersion(val)`, `glass-specular(val)` |
| **Fluted** | `"fluted"` (`fluted;`) | `flute-frequency(n)`, `flute-amplitude(val)`, `flute-angle(rad)`, `glass-specular` |
| **Prism** | `"prism"` (`prism;`) | `glass-refraction`, `glass-dispersion` (по умолчанию 0.045), `glass-specular` |
| **Frostbite** | `"frostbite"` | Кристаллический иней по краям с оттаиванием у курсора (`thaw-radius(px)`) |
| **CRT / Scanline** | `"crt"` / `"scanline"` | Бочкообразная дисторсия (`crt-curvature(val)`), сканлайны, RGB-маска, виньетка |
| **Hex-Mesh** | `"hex-mesh"` | Экранная гексагональная сетка (`hex-scale(px)`), подсветка у курсора |
| **Depth-Layered** | `"depth-layered"` | Двухслойный параллакс-эффект (`parallax-depth(px)`), внутренняя фаска |

**Рантайм-функции:** `set_glass`, `set_glass_style`, `set_glass_blur`, `set_glass_tint`, `set_glass_border`, `set_glass_highlight`, `set_glass_noise`, `set_glass_luminosity`, `set_glass_refraction`, `set_glass_dispersion`, `set_glass_specular`, `set_glass_flute`, `invalidate_mica_cache`.

### Визуальный редактор разметки (`grg --gui-located`)

Запуск любого GUI-скрипта командой `grg --gui-located -r app.grass` включает интерактивный инспектор разметки:
- Перетаскивание виджетов и контейнеров (дочерние элементы перемещаются вместе с контейнером; удержание `Alt` пропускает клики в обычный UI).
- 8 маркеров изменения размера (4 угла + 4 стороны).
- Удержание `Shift` при перемещении/ресайзе включает привязку к сетке 8 px и направляющим соседних элементов; стрелки сдвигают на 1 px (`Shift + стрелки` — на 10 px).
- `[` и `]` изменяют `z-index` (или `depth` у 2.5D-элементов).
- `Ctrl+C` (`Ctrl+Shift+C` для всех элементов) копирует DSL-разметку в буфер обмена; `Ctrl+S` сохраняет обновлённые `window-ob`, `size`, `z-index` и `depth` в исходный `.grass`-файл (с резервной копией `.bak`).

---

## 6. Полный пример: Реактивный Диспетчер задач

```grass
!GrassGreen!
!interface!
!hardware!

int main() {
    take counter = 0;

    window {
        title("Диспетчер задач GrassGreen v5.0");
        size(640, 520);
        theme("dark");
        border-radius-app(12);

        // Постоянная шапка
        label "Системный монитор" {
            window-ob(30, 20);
            size(300, 26);
            text-color(#22c55e);
            font-size(18);
            font-weight("bold");
        }

        checkbox "Авто-обновление" {
            id(chk_refresh);
            window-ob(450, 20);
            size(160, 24);
            val("1");
            cursor("pointer");
        }

        button "Метрики" {
            window-ob(30, 60);
            size(120, 32);
            click-switch("metrics");
            click-sound(false);
            cursor("pointer");
        }

        button "Процессы" {
            window-ob(160, 60);
            size(120, 32);
            click-switch("procs");
            click-sound(false);
            cursor("pointer");
        }

        // Вкладка Метрик
        tab "metrics" {
            label "Память: {hw_ram_used} МБ из {hw_ram_total} МБ" {
                id(ram_lbl);
                window-ob(30, 110);
                size(580, 24);
                font-size(14);
            }

            progress(50) {
                id(ram_bar);
                window-ob(30, 140);
                size(580, 20);
                tooltip("Загрузка RAM");
            }

            button "Сбросить кэш" {
                id(btn_flush);
                window-ob(30, 180);
                size(200, 36);
                cursor("pointer");
                click-sound(false);
                on_click {
                    set_text("btn_flush", "Очищено!");
                    set_bg("btn_flush", "#2563eb");
                }
            }
        }

        // Вкладка Процессов
        tab "procs" {
            list {
                id(plist);
                window-ob(30, 110);
                size(580, 220);
                item("grassc.exe - 14 МБ");
                item("GrassVM.Core - 38 МБ");
                item("System Daemon - 2 МБ");
            }

            button "Добавить процесс" {
                window-ob(30, 345);
                size(180, 34);
                cursor("pointer");
                click-sound(false);
                on_click {
                    add_item("plist", "Worker Task #" + to_str(counter));
                }
            }
        }

        // Фоновый реактивный таймер
        every(1000) {
            counter = counter + 1;
            take used = ram_used_mb();
            take tot = ram_total_mb();
            if (tot > 0) {
                take pct = (used * 100) / tot;
                set_val("ram_bar", pct);
                if (pct > 80) {
                    set_color("ram_lbl", "#ef4444");
                } else {
                    set_color("ram_lbl", "#22c55e");
                }
            }
        }

        show();
    }
    return 0;
}
```
