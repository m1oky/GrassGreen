# `!keyboard!` Library (PS/2 Keyboard Controller, v5.0)

The **`!keyboard!`** library (aliases: `!kbd!`, `!ps2!`, `!PS2Keyboard!`) provides built-in, hardware-independent tooling for communicating with the 8042 PS/2 keyboard controller (I/O ports `0x60` and `0x64`).

It eliminates low-level boilerplate: port polling, PS/2 Set 1 scancode decoding, modifier tracking (Shift, Caps Lock, Ctrl, Alt), and line input with Backspace editing require only a few lines of code.

Works both in standalone bare-metal kernels and inside GrassVM.

---

## Including the Library

```grass
!GrassGreen!
!keyboard!

int main() {
    // Keyboard handling code
    return 0;
}
```

---

## Function Reference

### 1. Low-Level Controller Polling
- **`kbd_has_key()`** / **`kbd_available()`** `-> bool`
  Checks whether a scancode is ready in the controller output buffer (bit 0 of port `0x64` status register). Returns `1` if a key is available, `0` otherwise. Non-blocking.
- **`kbd_read_scancode()`** `-> u8`
  Reads a scancode byte from data port `0x60` (Make code on press, Break code with bit `0x80` on release). Returns `0` if the buffer is empty.
- **`kbd_get_scancode()`** `-> u8`
  Blocking read: waits for a physical key press and returns its Make scancode.

### 2. Scancode Translation & Key Names
- **`kbd_scancode_to_char(take scancode)`** `-> string`
  Converts an 8-bit PS/2 Set 1 scancode into an ASCII character respecting Shift and Caps Lock state.
- **`kbd_scancode_name(take scancode)`** `-> string`
  Returns a human-readable key name (e.g. `"Enter"`, `"Backspace"`, `"Escape"`, `"LeftShift"`, `"Space"`, `"F1"`).

### 3. High-Level Text Input
- **`kbd_getc()`** `-> string`
  Blocking read of a single character from the keyboard.
- **`kbd_poll()`** `-> string`
  Non-blocking poll: returns the pressed character string, or `""` if no key was pressed.
- **`kbd_read_line()`** `-> string`
  Reads a line up to Enter (`\n`) with automatic console echo and Backspace handling.

### 4. Modifier State
- **`kbd_is_shift()`** `-> bool` — true if Left or Right Shift is held.
- **`kbd_is_caps()`** `-> bool` — true if Caps Lock is active.
- **`kbd_is_ctrl()`** `-> bool` — true if Ctrl is held.
- **`kbd_is_alt()`** `-> bool` — true if Alt is held.
- **`kbd_is_key_pressed(take scancode)`** `-> bool` — true if the given scancode is currently pressed.

### 5. 8042 Controller Commands
- **`kbd_leds(take caps, take num, take scroll)`** `-> void`
  Controls keyboard LEDs by sending command `0xED` to the controller.
- **`kbd_reset()`** `-> void`
  Sends software keyboard reset command `0xFF`.
- **`kbd_self_test()`** `-> bool`
  Runs controller self-test (command `0xAA`). Returns `1` on success (`0x55`).

---

## Example

```grass
!GrassGreen!
!keyboard!

int main() {
    gout << "=== PS/2 KEYBOARD TEST ===" << endl;
    gout << "Enter your name: ";

    // Line input with Backspace support
    take name = kbd_read_line();
    gout << "Hello, " << name << "!" << endl;

    gout << "Press any key to exit..." << endl;
    take sc = kbd_get_scancode();
    take key_name = kbd_scancode_name(sc);
    gout << "Pressed key: " << key_name << " (code 0x" << sc << ")" << endl;

    return 0;
}
```
