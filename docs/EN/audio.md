# `!audio!` Library — High-Performance Audio Engine & Synthesizer (v5.0)

> **Status:** Included in the GrassGreen v5.0 standard library suite  
> **Purpose:** Procedural PCM wave synthesis (44.1 kHz, 16-bit) with zero external asset files and playback of `.wav`, `.mp3`, `.ogg`, and `.mid` tracks with zero external dependencies.

---

## 1. Including the Library

```grass
!GrassGreen!
!audio!

int main() {
    // Audio code here
    return 0;
}
```

---

## 2. Procedural Wave Synthesis

Synthesizes audio in RAM at 44,100 Hz with automatic 5 ms envelope smoothing to avoid clicks:

### `tone(freq_hz, duration_ms, volume = 80)`
Generates a pure sine tone at `freq_hz` for `duration_ms` at `volume` (`0.0..100.0`, default `80.0`):
```grass
tone(440, 500);
tone(880, 250, 80);
```

### `beep(freq_hz = 750, duration_ms = 300)`
Plays a short system/UI alert tone:
```grass
beep(1000, 150);
```

### `synth_play(waveform, freq_hz, duration_ms, volume = 80)`
Synthesizes custom waveforms (`"sine"`, `"square"` / `"8bit"` / `"retro"`, `"triangle"` / `"tri"`, `"sawtooth"` / `"saw"`):
```grass
synth_play("square", 523, 120, 90);
synth_play("sawtooth", 110, 400, 85);
synth_play("triangle", 659, 250, 70);
```

---

## 3. Audio File Playback

Supports `.mp3`, `.wav`, `.mid`, and `.ogg`:

- `sound_play("path/to/sound.mp3", loop = 0)` — starts playback (`loop = 1` to loop continuously). Returns `1` on success, `0` on failure.
- `sound_stop()` — stops playback and releases the audio handle.
- `sound_pause()` — pauses playback.
- `sound_resume()` — resumes paused playback.
- `sound_volume(percent)` — sets playback volume (`0..100`).
- `sound_is_playing()` — returns `1` if playing, `0` otherwise.

---

## 4. Non-Blocking Playback & `!interface!` Integration (VD+ Engine)

In GrassGreen v5.0, the audio engine integrates seamlessly with reactive VD+ GUIs:
- **Non-blocking UI execution:** `synth_play`, `tone`, `beep`, and file playback invoked from `on_click`, `on_change`, or `every` run asynchronously without stalling the 60 FPS UI thread.
- **Polyphonic synthesis:** multiple voices can play simultaneously.
- `attach_sound(func_name, waveform, freq_hz, duration_ms, volume = 80)` — triggers synthesis whenever `func_name` is called.
- `bind_synth(target_id, waveform, freq_hz, duration_ms, volume = 80)` — binds synthesis to a widget ID (or `"all"` / `"buttons"`).
- `bind_sound(target_id, "path/to/sound.wav")` — binds an audio file to widget clicks.

```grass
!GrassGreen!
!interface!
!audio!

fun play_chord() {
    synth_play("sawtooth", 261.63, 200, 75);
    synth_play("sawtooth", 329.63, 200, 70);
    synth_play("sawtooth", 392.00, 200, 65);
}

int main() {
    attach_sound(play_chord, "square", 523, 60, 50);
    bind_synth("buttons", "sine", 440, 50, 40);

    window {
        title("GrassGreen Virtual Synthesizer v5.0");
        size(500, 320);

        button "Note C4" {
            window-ob(30, 40);
            size(120, 50);
            click-synth("sine", 261.63, 160, 85);
            hover-synth("sine", 523.25, 30, 40);
        }

        button "Play Chord" {
            window-ob(170, 40);
            size(160, 50);
            on_click {
                play_chord();
            }
        }

        show();
    }
    return 0;
}
```
