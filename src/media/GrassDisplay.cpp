// =============================================================================
// GrassGreen v5.0 — High-Speed Direct Display & Screen Capture Engine (!display!)
// Backends:
//   1. GRASS_FREESTANDING : Bare-metal / RWQos LFB + RAM backbuf (SSE2 streaming)
//   2. _WIN32             : Cached DIBSection + BitBlt; DXGI Desktop Duplication + GDI fallback
//   3. __linux__          : X11 MIT-SHM (dlopen) + XImage fallback; /dev/fb0 mmap fallback
// =============================================================================

#include "media/GrassDisplay.h"

#if defined(__SSE2__) || defined(_M_X64) || defined(__x86_64__)
#if defined(GRASS_FREESTANDING) && !defined(_MM_MALLOC_H_INCLUDED)
#define _MM_MALLOC_H_INCLUDED
#endif
#include <emmintrin.h>
#define GRASS_HAS_SSE2 1
#else
#define GRASS_HAS_SSE2 0
#endif

#if defined(GRASS_FREESTANDING)
// No OS headers, no CRT, no exceptions, no RTTI
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <stdlib.h>
#elif defined(__linux__)
#include <dlfcn.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/ipc.h>
#include <sys/mman.h>
#include <sys/shm.h>
#include <unistd.h>
#endif

namespace GrassDisplay {

// =============================================================================
// 1. Common State & Zero-Allocation Dirty Tracking
// =============================================================================

static constexpr int32_t kMaxDirtyRows = 8192;
static constexpr int32_t kDirtyWords   = kMaxDirtyRows / 64;

struct DisplayState {
    uint8_t* lfb          = nullptr; // Write-only MMIO / mmap LFB (NEVER read in freestanding)
    uint8_t* backbuf      = nullptr; // Cached RAM framebuffer
    int32_t  width        = 0;
    int32_t  height       = 0;
    int32_t  pitch        = 0;       // Bytes per scanline
    bool     is_open      = false;
    bool     attached     = false;
    bool     owns_backbuf = false;

    // Dirty bounding box + per-row bitset (zero allocations)
    bool     dirty_any    = false;
    int32_t  dirty_x0     = 0;
    int32_t  dirty_y0     = 0;
    int32_t  dirty_x1     = 0;
    int32_t  dirty_y1     = 0;
    uint64_t dirty_bits[kDirtyWords] = {};
};

static DisplayState g_st;

static inline int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static inline void reset_dirty() {
    if (!g_st.dirty_any) return;
    int32_t y0 = clamp_i32(g_st.dirty_y0, 0, kMaxDirtyRows);
    int32_t y1 = clamp_i32(g_st.dirty_y1, 0, kMaxDirtyRows);
    int32_t w0 = y0 >> 6;
    int32_t w1 = (y1 + 63) >> 6;
    if (w1 > kDirtyWords) w1 = kDirtyWords;
    for (int32_t w = w0; w < w1; ++w) {
        g_st.dirty_bits[w] = 0;
    }
    g_st.dirty_any = false;
    g_st.dirty_x0 = 0;
    g_st.dirty_y0 = 0;
    g_st.dirty_x1 = 0;
    g_st.dirty_y1 = 0;
}

static inline void mark_dirty(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > g_st.width) x1 = g_st.width;
    if (y1 > g_st.height) y1 = g_st.height;
    if (x0 >= x1 || y0 >= y1) return;

    if (!g_st.dirty_any) {
        g_st.dirty_any = true;
        g_st.dirty_x0 = x0;
        g_st.dirty_y0 = y0;
        g_st.dirty_x1 = x1;
        g_st.dirty_y1 = y1;
    } else {
        if (x0 < g_st.dirty_x0) g_st.dirty_x0 = x0;
        if (y0 < g_st.dirty_y0) g_st.dirty_y0 = y0;
        if (x1 > g_st.dirty_x1) g_st.dirty_x1 = x1;
        if (y1 > g_st.dirty_y1) g_st.dirty_y1 = y1;
    }

    int32_t ry0 = y0;
    int32_t ry1 = (y1 > kMaxDirtyRows) ? kMaxDirtyRows : y1;
    if (ry0 >= ry1) return;

    int32_t w0 = ry0 >> 6;
    int32_t w1 = (ry1 - 1) >> 6;
    if (w0 == w1) {
        uint64_t m_lo = (~0ULL) << (ry0 & 63);
        uint32_t end_bit = static_cast<uint32_t>(ry1 & 63);
        uint64_t m_hi = (end_bit == 0) ? (~0ULL) : ((1ULL << end_bit) - 1ULL);
        g_st.dirty_bits[w0] |= (m_lo & m_hi);
    } else {
        g_st.dirty_bits[w0] |= ((~0ULL) << (ry0 & 63));
        for (int32_t w = w0 + 1; w < w1; ++w) {
            g_st.dirty_bits[w] = ~0ULL;
        }
        uint32_t end_bit = static_cast<uint32_t>(ry1 & 63);
        uint64_t m_hi = (end_bit == 0) ? (~0ULL) : ((1ULL << end_bit) - 1ULL);
        g_st.dirty_bits[w1] |= m_hi;
    }
}

static inline bool is_row_dirty(int32_t y) {
    if (y < 0) return false;
    if (y >= kMaxDirtyRows) return g_st.dirty_any && y >= g_st.dirty_y0 && y < g_st.dirty_y1;
    return (g_st.dirty_bits[y >> 6] & (1ULL << (y & 63))) != 0;
}

// =============================================================================
// 2. SIMD / SSE2 & 64-bit Block Pixel Pipeline (No CRT dependencies)
// =============================================================================

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize("no-tree-loop-distribute-patterns")
#endif

static inline void fast_fill_u32(uint32_t* dst, size_t count, uint32_t color) {
    if (!dst || count == 0) return;

#if GRASS_HAS_SSE2
    while (count > 0 && (reinterpret_cast<uintptr_t>(dst) & 15u) != 0) {
        *dst++ = color;
        --count;
    }
    if (count >= 4) {
        const __m128i v = _mm_set1_epi32(static_cast<int>(color));
        while (count >= 16) {
            _mm_store_si128(reinterpret_cast<__m128i*>(dst + 0), v);
            _mm_store_si128(reinterpret_cast<__m128i*>(dst + 4), v);
            _mm_store_si128(reinterpret_cast<__m128i*>(dst + 8), v);
            _mm_store_si128(reinterpret_cast<__m128i*>(dst + 12), v);
            dst += 16;
            count -= 16;
        }
        while (count >= 4) {
            _mm_store_si128(reinterpret_cast<__m128i*>(dst), v);
            dst += 4;
            count -= 4;
        }
    }
#else
    uint64_t c64 = (static_cast<uint64_t>(color) << 32) | color;
    if (count >= 2 && (reinterpret_cast<uintptr_t>(dst) & 7u) == 0) {
        uint64_t* d64 = reinterpret_cast<uint64_t*>(dst);
        while (count >= 2) {
            *d64++ = c64;
            count -= 2;
        }
        dst = reinterpret_cast<uint32_t*>(d64);
    }
#endif
    while (count > 0) {
        *dst++ = color;
        --count;
    }
}

static inline void fast_copy_u32(uint32_t* dst, const uint32_t* src, size_t count) {
    if (!dst || !src || count == 0 || dst == src) return;

#if GRASS_HAS_SSE2
    while (count > 0 && (reinterpret_cast<uintptr_t>(dst) & 15u) != 0) {
        *dst++ = *src++;
        --count;
    }
    if ((reinterpret_cast<uintptr_t>(src) & 15u) == 0) {
        while (count >= 16) {
            __m128i v0 = _mm_load_si128(reinterpret_cast<const __m128i*>(src + 0));
            __m128i v1 = _mm_load_si128(reinterpret_cast<const __m128i*>(src + 4));
            __m128i v2 = _mm_load_si128(reinterpret_cast<const __m128i*>(src + 8));
            __m128i v3 = _mm_load_si128(reinterpret_cast<const __m128i*>(src + 12));
            _mm_store_si128(reinterpret_cast<__m128i*>(dst + 0), v0);
            _mm_store_si128(reinterpret_cast<__m128i*>(dst + 4), v1);
            _mm_store_si128(reinterpret_cast<__m128i*>(dst + 8), v2);
            _mm_store_si128(reinterpret_cast<__m128i*>(dst + 12), v3);
            src += 16;
            dst += 16;
            count -= 16;
        }
        while (count >= 4) {
            __m128i v0 = _mm_load_si128(reinterpret_cast<const __m128i*>(src));
            _mm_store_si128(reinterpret_cast<__m128i*>(dst), v0);
            src += 4;
            dst += 4;
            count -= 4;
        }
    } else {
        while (count >= 16) {
            __m128i v0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + 0));
            __m128i v1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + 4));
            __m128i v2 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + 8));
            __m128i v3 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + 12));
            _mm_store_si128(reinterpret_cast<__m128i*>(dst + 0), v0);
            _mm_store_si128(reinterpret_cast<__m128i*>(dst + 4), v1);
            _mm_store_si128(reinterpret_cast<__m128i*>(dst + 8), v2);
            _mm_store_si128(reinterpret_cast<__m128i*>(dst + 12), v3);
            src += 16;
            dst += 16;
            count -= 16;
        }
        while (count >= 4) {
            __m128i v0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src));
            _mm_store_si128(reinterpret_cast<__m128i*>(dst), v0);
            src += 4;
            dst += 4;
            count -= 4;
        }
    }
#endif
    while (count > 0) {
        *dst++ = *src++;
        --count;
    }
}

static inline void fast_move_u32(uint32_t* dst, const uint32_t* src, size_t count) {
    if (!dst || !src || count == 0 || dst == src) return;
    if (dst < src || dst >= src + count) {
        fast_copy_u32(dst, src, count);
        return;
    }
    // Overlapping backward copy (dst > src)
    uint32_t* d = dst + count;
    const uint32_t* s = src + count;
#if GRASS_HAS_SSE2
    while (count > 0 && (reinterpret_cast<uintptr_t>(d) & 15u) != 0) {
        *--d = *--s;
        --count;
    }
    while (count >= 16) {
        d -= 16;
        s -= 16;
        __m128i v3 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s + 12));
        __m128i v2 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s + 8));
        __m128i v1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s + 4));
        __m128i v0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s + 0));
        _mm_store_si128(reinterpret_cast<__m128i*>(d + 12), v3);
        _mm_store_si128(reinterpret_cast<__m128i*>(d + 8), v2);
        _mm_store_si128(reinterpret_cast<__m128i*>(d + 4), v1);
        _mm_store_si128(reinterpret_cast<__m128i*>(d + 0), v0);
        count -= 16;
    }
    while (count >= 4) {
        d -= 4;
        s -= 4;
        __m128i v0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s));
        _mm_store_si128(reinterpret_cast<__m128i*>(d), v0);
        count -= 4;
    }
#endif
    while (count > 0) {
        *--d = *--s;
        --count;
    }
}

static inline void fast_stream_to_lfb_row(void* lfb_dst, const void* ram_src, size_t pixel_count) {
    if (!lfb_dst || !ram_src || pixel_count == 0) return;
    volatile uint32_t* d32 = reinterpret_cast<volatile uint32_t*>(lfb_dst);
    const uint32_t* s32 = reinterpret_cast<const uint32_t*>(ram_src);

#if GRASS_HAS_SSE2
    while (pixel_count > 0 && (reinterpret_cast<uintptr_t>(d32) & 15u) != 0) {
        *d32++ = *s32++;
        --pixel_count;
    }
    if ((reinterpret_cast<uintptr_t>(s32) & 15u) == 0) {
        while (pixel_count >= 16) {
            __m128i v0 = _mm_load_si128(reinterpret_cast<const __m128i*>(s32 + 0));
            __m128i v1 = _mm_load_si128(reinterpret_cast<const __m128i*>(s32 + 4));
            __m128i v2 = _mm_load_si128(reinterpret_cast<const __m128i*>(s32 + 8));
            __m128i v3 = _mm_load_si128(reinterpret_cast<const __m128i*>(s32 + 12));
            _mm_stream_si128(reinterpret_cast<__m128i*>(const_cast<uint32_t*>(d32 + 0)), v0);
            _mm_stream_si128(reinterpret_cast<__m128i*>(const_cast<uint32_t*>(d32 + 4)), v1);
            _mm_stream_si128(reinterpret_cast<__m128i*>(const_cast<uint32_t*>(d32 + 8)), v2);
            _mm_stream_si128(reinterpret_cast<__m128i*>(const_cast<uint32_t*>(d32 + 12)), v3);
            s32 += 16;
            d32 += 16;
            pixel_count -= 16;
        }
        while (pixel_count >= 4) {
            __m128i v0 = _mm_load_si128(reinterpret_cast<const __m128i*>(s32));
            _mm_stream_si128(reinterpret_cast<__m128i*>(const_cast<uint32_t*>(d32)), v0);
            s32 += 4;
            d32 += 4;
            pixel_count -= 4;
        }
    } else {
        while (pixel_count >= 16) {
            __m128i v0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s32 + 0));
            __m128i v1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s32 + 4));
            __m128i v2 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s32 + 8));
            __m128i v3 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s32 + 12));
            _mm_stream_si128(reinterpret_cast<__m128i*>(const_cast<uint32_t*>(d32 + 0)), v0);
            _mm_stream_si128(reinterpret_cast<__m128i*>(const_cast<uint32_t*>(d32 + 4)), v1);
            _mm_stream_si128(reinterpret_cast<__m128i*>(const_cast<uint32_t*>(d32 + 8)), v2);
            _mm_stream_si128(reinterpret_cast<__m128i*>(const_cast<uint32_t*>(d32 + 12)), v3);
            s32 += 16;
            d32 += 16;
            pixel_count -= 16;
        }
        while (pixel_count >= 4) {
            __m128i v0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s32));
            _mm_stream_si128(reinterpret_cast<__m128i*>(const_cast<uint32_t*>(d32)), v0);
            s32 += 4;
            d32 += 4;
            pixel_count -= 4;
        }
    }
#endif
    if (pixel_count >= 2 && (reinterpret_cast<uintptr_t>(d32) & 7u) == 0) {
        volatile uint64_t* d64 = reinterpret_cast<volatile uint64_t*>(const_cast<uint32_t*>(d32));
        while (pixel_count >= 2) {
            uint64_t v = static_cast<uint64_t>(s32[0]) | (static_cast<uint64_t>(s32[1]) << 32);
            *d64++ = v;
            s32 += 2;
            pixel_count -= 2;
        }
        d32 = reinterpret_cast<volatile uint32_t*>(const_cast<uint64_t*>(d64));
    }
    while (pixel_count > 0) {
        *d32++ = *s32++;
        --pixel_count;
    }
}

static inline void stream_lfb_rect(int32_t rx, int32_t ry, int32_t rw, int32_t rh, bool use_dirty_rows) {
    if (!g_st.lfb || !g_st.backbuf || rw <= 0 || rh <= 0) return;
    const size_t pitch = static_cast<size_t>(g_st.pitch);
    const size_t x_off_bytes = static_cast<size_t>(rx) * 4u;

    if (!use_dirty_rows && rx == 0 && rw == g_st.width && g_st.pitch == g_st.width * 4) {
        fast_stream_to_lfb_row(
            g_st.lfb + static_cast<size_t>(ry) * pitch,
            g_st.backbuf + static_cast<size_t>(ry) * pitch,
            static_cast<size_t>(rw) * static_cast<size_t>(rh));
    } else {
        for (int32_t y = ry; y < ry + rh; ++y) {
            if (use_dirty_rows && !is_row_dirty(y)) continue;
            size_t row_off = static_cast<size_t>(y) * pitch + x_off_bytes;
            fast_stream_to_lfb_row(g_st.lfb + row_off, g_st.backbuf + row_off, static_cast<size_t>(rw));
        }
    }
#if GRASS_HAS_SSE2
    _mm_sfence();
#endif
}

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif

// =============================================================================
// 3. Compact 8x8 Bitmap Font (ASCII 0x20..0x7E + Cyrillic А-Я, а-я, Ё, ё)
//    Row-major 8 bytes/glyph, bit 7 = leftmost pixel, bit 0 = rightmost pixel
// =============================================================================

static const uint8_t kFontAscii8x8[95][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // ' ' 0x20
    {0x18,0x18,0x18,0x18,0x18,0x00,0x18,0x00}, // '!'
    {0x66,0x66,0x66,0x00,0x00,0x00,0x00,0x00}, // '"'
    {0x66,0x66,0xFF,0x66,0xFF,0x66,0x66,0x00}, // '#'
    {0x18,0x3E,0x60,0x3C,0x06,0x7C,0x18,0x00}, // '$'
    {0x62,0x64,0x08,0x10,0x26,0x46,0x00,0x00}, // '%'
    {0x38,0x44,0x38,0x54,0x48,0x44,0x3A,0x00}, // '&'
    {0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00}, // '''
    {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00}, // '('
    {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00}, // ')'
    {0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00}, // '*'
    {0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00}, // '+'
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30}, // ','
    {0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00}, // '-'
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, // '.'
    {0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x00}, // '/'
    {0x3C,0x66,0x6E,0x76,0x66,0x66,0x3C,0x00}, // '0'
    {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00}, // '1'
    {0x3C,0x66,0x06,0x1C,0x30,0x60,0x7E,0x00}, // '2'
    {0x3C,0x66,0x06,0x1C,0x06,0x66,0x3C,0x00}, // '3'
    {0x0C,0x1C,0x3C,0x6C,0x7E,0x0C,0x0C,0x00}, // '4'
    {0x7E,0x60,0x7C,0x06,0x06,0x66,0x3C,0x00}, // '5'
    {0x3C,0x60,0x7C,0x66,0x66,0x66,0x3C,0x00}, // '6'
    {0x7E,0x06,0x0C,0x18,0x30,0x30,0x30,0x00}, // '7'
    {0x3C,0x66,0x66,0x3C,0x66,0x66,0x3C,0x00}, // '8'
    {0x3C,0x66,0x66,0x3E,0x06,0x0C,0x38,0x00}, // '9'
    {0x00,0x18,0x18,0x00,0x18,0x18,0x00,0x00}, // ':'
    {0x00,0x18,0x18,0x00,0x18,0x18,0x30,0x00}, // ';'
    {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00}, // '<'
    {0x00,0x00,0x7E,0x00,0x7E,0x00,0x00,0x00}, // '='
    {0x30,0x18,0x0C,0x06,0x0C,0x18,0x30,0x00}, // '>'
    {0x3C,0x66,0x0C,0x18,0x18,0x00,0x18,0x00}, // '?'
    {0x3C,0x66,0x6E,0x6A,0x6E,0x60,0x3C,0x00}, // '@'
    {0x18,0x3C,0x66,0x66,0x7E,0x66,0x66,0x00}, // 'A'
    {0x7C,0x66,0x66,0x7C,0x66,0x66,0x7C,0x00}, // 'B'
    {0x3C,0x66,0x60,0x60,0x60,0x66,0x3C,0x00}, // 'C'
    {0x78,0x6C,0x66,0x66,0x66,0x6C,0x78,0x00}, // 'D'
    {0x7E,0x60,0x60,0x78,0x60,0x60,0x7E,0x00}, // 'E'
    {0x7E,0x60,0x60,0x78,0x60,0x60,0x60,0x00}, // 'F'
    {0x3C,0x66,0x60,0x6E,0x66,0x66,0x3E,0x00}, // 'G'
    {0x66,0x66,0x66,0x7E,0x66,0x66,0x66,0x00}, // 'H'
    {0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, // 'I'
    {0x1E,0x0C,0x0C,0x0C,0x6C,0x6C,0x38,0x00}, // 'J'
    {0x66,0x6C,0x78,0x70,0x78,0x6C,0x66,0x00}, // 'K'
    {0x60,0x60,0x60,0x60,0x60,0x60,0x7E,0x00}, // 'L'
    {0xC6,0xEE,0xFE,0xD6,0xC6,0xC6,0xC6,0x00}, // 'M'
    {0x66,0x76,0x7E,0x7E,0x6E,0x66,0x66,0x00}, // 'N'
    {0x3C,0x66,0x66,0x66,0x66,0x66,0x3C,0x00}, // 'O'
    {0x7C,0x66,0x66,0x7C,0x60,0x60,0x60,0x00}, // 'P'
    {0x3C,0x66,0x66,0x66,0x6A,0x6C,0x36,0x00}, // 'Q'
    {0x7C,0x66,0x66,0x7C,0x6C,0x66,0x66,0x00}, // 'R'
    {0x3C,0x66,0x60,0x3C,0x06,0x66,0x3C,0x00}, // 'S'
    {0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0x00}, // 'T'
    {0x66,0x66,0x66,0x66,0x66,0x66,0x3C,0x00}, // 'U'
    {0x66,0x66,0x66,0x66,0x66,0x3C,0x18,0x00}, // 'V'
    {0xC6,0xC6,0xC6,0xD6,0xFE,0xEE,0xC6,0x00}, // 'W'
    {0x66,0x66,0x3C,0x18,0x3C,0x66,0x66,0x00}, // 'X'
    {0x66,0x66,0x66,0x3C,0x18,0x18,0x18,0x00}, // 'Y'
    {0x7E,0x06,0x0C,0x18,0x30,0x60,0x7E,0x00}, // 'Z'
    {0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0x00}, // '['
    {0x80,0x40,0x20,0x10,0x08,0x04,0x02,0x00}, // '\'
    {0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00}, // ']'
    {0x18,0x3C,0x66,0x00,0x00,0x00,0x00,0x00}, // '^'
    {0x00,0x00,0x00,0x00,0x00,0x00,0xFF,0x00}, // '_'
    {0x30,0x18,0x0C,0x00,0x00,0x00,0x00,0x00}, // '`'
    {0x00,0x00,0x3C,0x06,0x3E,0x66,0x3E,0x00}, // 'a'
    {0x60,0x60,0x7C,0x66,0x66,0x66,0x7C,0x00}, // 'b'
    {0x00,0x00,0x3C,0x66,0x60,0x66,0x3C,0x00}, // 'c'
    {0x06,0x06,0x3E,0x66,0x66,0x66,0x3E,0x00}, // 'd'
    {0x00,0x00,0x3C,0x66,0x7E,0x60,0x3C,0x00}, // 'e'
    {0x1C,0x30,0x7C,0x30,0x30,0x30,0x30,0x00}, // 'f'
    {0x00,0x00,0x3E,0x66,0x66,0x3E,0x06,0x7C}, // 'g'
    {0x60,0x60,0x7C,0x66,0x66,0x66,0x66,0x00}, // 'h'
    {0x18,0x00,0x38,0x18,0x18,0x18,0x3C,0x00}, // 'i'
    {0x0C,0x00,0x1C,0x0C,0x0C,0x6C,0x6C,0x38}, // 'j'
    {0x60,0x60,0x66,0x6C,0x78,0x6C,0x66,0x00}, // 'k'
    {0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, // 'l'
    {0x00,0x00,0xEC,0xFE,0xD6,0xC6,0xC6,0x00}, // 'm'
    {0x00,0x00,0x7C,0x66,0x66,0x66,0x66,0x00}, // 'n'
    {0x00,0x00,0x3C,0x66,0x66,0x66,0x3C,0x00}, // 'o'
    {0x00,0x00,0x7C,0x66,0x66,0x7C,0x60,0x60}, // 'p'
    {0x00,0x00,0x3E,0x66,0x66,0x3E,0x06,0x06}, // 'q'
    {0x00,0x00,0x7C,0x66,0x60,0x60,0x60,0x00}, // 'r'
    {0x00,0x00,0x3E,0x60,0x3C,0x06,0x7C,0x00}, // 's'
    {0x30,0x30,0x7C,0x30,0x30,0x34,0x18,0x00}, // 't'
    {0x00,0x00,0x66,0x66,0x66,0x66,0x3E,0x00}, // 'u'
    {0x00,0x00,0x66,0x66,0x66,0x3C,0x18,0x00}, // 'v'
    {0x00,0x00,0xC6,0xC6,0xD6,0xFE,0x6C,0x00}, // 'w'
    {0x00,0x00,0x66,0x3C,0x18,0x3C,0x66,0x00}, // 'x'
    {0x00,0x00,0x66,0x66,0x66,0x3E,0x06,0x7C}, // 'y'
    {0x00,0x00,0x7E,0x0C,0x18,0x30,0x7E,0x00}, // 'z'
    {0x0E,0x18,0x18,0x70,0x18,0x18,0x0E,0x00}, // '{'
    {0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x00}, // '|'
    {0x70,0x18,0x18,0x0E,0x18,0x18,0x70,0x00}, // '}'
    {0x72,0x9C,0x00,0x00,0x00,0x00,0x00,0x00}  // '~' 0x7E
};

// Cyrillic U+0410..U+044F (А..Я, а..я)
static const uint8_t kFontCyr8x8[64][8] = {
    {0x18,0x3C,0x66,0x66,0x7E,0x66,0x66,0x00}, // А 0x0410
    {0x7E,0x60,0x60,0x7C,0x66,0x66,0x7C,0x00}, // Б
    {0x7C,0x66,0x66,0x7C,0x66,0x66,0x7C,0x00}, // В
    {0x7E,0x62,0x60,0x60,0x60,0x60,0x60,0x00}, // Г
    {0x1E,0x36,0x36,0x66,0x66,0xFF,0xC3,0x00}, // Д
    {0x7E,0x60,0x60,0x78,0x60,0x60,0x7E,0x00}, // Е
    {0xDB,0xDB,0x7E,0x3C,0x7E,0xDB,0xDB,0x00}, // Ж
    {0x3C,0x66,0x06,0x1C,0x06,0x66,0x3C,0x00}, // З
    {0x66,0x66,0x6E,0x7E,0x76,0x66,0x66,0x00}, // И
    {0x3C,0x00,0x66,0x6E,0x7E,0x76,0x66,0x00}, // Й
    {0x66,0x6C,0x78,0x70,0x78,0x6C,0x66,0x00}, // К
    {0x1E,0x36,0x66,0x66,0x66,0x66,0xC6,0x00}, // Л
    {0xC6,0xEE,0xFE,0xD6,0xC6,0xC6,0xC6,0x00}, // М
    {0x66,0x66,0x66,0x7E,0x66,0x66,0x66,0x00}, // Н
    {0x3C,0x66,0x66,0x66,0x66,0x66,0x3C,0x00}, // О
    {0x7E,0x66,0x66,0x66,0x66,0x66,0x66,0x00}, // П
    {0x7C,0x66,0x66,0x7C,0x60,0x60,0x60,0x00}, // Р
    {0x3C,0x66,0x60,0x60,0x60,0x66,0x3C,0x00}, // С
    {0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0x00}, // Т
    {0x66,0x66,0x66,0x3E,0x06,0x66,0x3C,0x00}, // У
    {0x18,0x7E,0xDB,0xDB,0xDB,0x7E,0x18,0x00}, // Ф
    {0x66,0x66,0x3C,0x18,0x3C,0x66,0x66,0x00}, // Х
    {0x66,0x66,0x66,0x66,0x66,0xFF,0x03,0x00}, // Ц
    {0x66,0x66,0x66,0x3E,0x06,0x06,0x06,0x00}, // Ч
    {0xDB,0xDB,0xDB,0xDB,0xDB,0xDB,0xFF,0x00}, // Ш
    {0xDB,0xDB,0xDB,0xDB,0xDB,0xFF,0x03,0x00}, // Щ
    {0xE0,0x60,0x60,0x7C,0x66,0x66,0x7C,0x00}, // Ъ
    {0xC6,0xC6,0xC6,0xF6,0xDE,0xDE,0xF6,0x00}, // Ы
    {0x60,0x60,0x60,0x7C,0x66,0x66,0x7C,0x00}, // Ь
    {0x3C,0x66,0x06,0x3E,0x06,0x66,0x3C,0x00}, // Э
    {0xCC,0xDE,0xD6,0xF6,0xD6,0xDE,0xCC,0x00}, // Ю
    {0x3E,0x66,0x66,0x3E,0x36,0x66,0x66,0x00}, // Я 0x042F

    {0x00,0x00,0x3C,0x06,0x3E,0x66,0x3E,0x00}, // а 0x0430
    {0x0E,0x30,0x60,0x7C,0x66,0x66,0x3C,0x00}, // б
    {0x00,0x00,0x7C,0x66,0x7C,0x66,0x7C,0x00}, // в
    {0x00,0x00,0x7E,0x62,0x60,0x60,0x60,0x00}, // г
    {0x00,0x00,0x3E,0x36,0x66,0xFF,0xC3,0x00}, // д
    {0x00,0x00,0x3C,0x66,0x7E,0x60,0x3C,0x00}, // е
    {0x00,0x00,0xDB,0x7E,0x3C,0x7E,0xDB,0x00}, // ж
    {0x00,0x00,0x3C,0x66,0x1C,0x66,0x3C,0x00}, // з
    {0x00,0x00,0x66,0x6E,0x7E,0x76,0x66,0x00}, // и
    {0x18,0x00,0x66,0x6E,0x7E,0x76,0x66,0x00}, // й
    {0x00,0x00,0x66,0x6C,0x78,0x6C,0x66,0x00}, // к
    {0x00,0x00,0x3E,0x66,0x66,0x66,0xC6,0x00}, // л
    {0x00,0x00,0xC6,0xEE,0xFE,0xD6,0xC6,0x00}, // м
    {0x00,0x00,0x66,0x66,0x7E,0x66,0x66,0x00}, // н
    {0x00,0x00,0x3C,0x66,0x66,0x66,0x3C,0x00}, // о
    {0x00,0x00,0x7E,0x66,0x66,0x66,0x66,0x00}, // п
    {0x00,0x00,0x7C,0x66,0x66,0x7C,0x60,0x60}, // р
    {0x00,0x00,0x3C,0x66,0x60,0x66,0x3C,0x00}, // с
    {0x00,0x00,0x7E,0x18,0x18,0x18,0x18,0x00}, // т
    {0x00,0x00,0x66,0x66,0x66,0x3E,0x06,0x7C}, // у
    {0x00,0x18,0x7E,0xDB,0xDB,0x7E,0x18,0x18}, // ф
    {0x00,0x00,0x66,0x3C,0x18,0x3C,0x66,0x00}, // х
    {0x00,0x00,0x66,0x66,0x66,0xFF,0x03,0x00}, // ц
    {0x00,0x00,0x66,0x66,0x3E,0x06,0x06,0x00}, // ч
    {0x00,0x00,0xDB,0xDB,0xDB,0xDB,0xFF,0x00}, // ш
    {0x00,0x00,0xDB,0xDB,0xDB,0xFF,0x03,0x00}, // щ
    {0x00,0x00,0xE0,0x60,0x7C,0x66,0x7C,0x00}, // ъ
    {0x00,0x00,0xC6,0xC6,0xF6,0xDE,0xF6,0x00}, // ы
    {0x00,0x00,0x60,0x60,0x7C,0x66,0x7C,0x00}, // ь
    {0x00,0x00,0x3C,0x66,0x3E,0x66,0x3C,0x00}, // э
    {0x00,0x00,0xCC,0xDE,0xF6,0xDE,0xCC,0x00}, // ю
    {0x00,0x00,0x3E,0x66,0x3E,0x36,0x66,0x00}  // я 0x044F
};

static const uint8_t kFontYoUpper[8] = {0x66,0x00,0x7E,0x60,0x78,0x60,0x7E,0x00}; // Ё 0x0401
static const uint8_t kFontYoLower[8] = {0x66,0x00,0x3C,0x66,0x7E,0x60,0x3C,0x00}; // ё 0x0451
static const uint8_t kFontFallback[8] = {0x7E,0x81,0xA5,0x81,0xBD,0x99,0x81,0x7E};

static inline uint32_t next_utf8_codepoint(const char*& p) {
    uint8_t b0 = static_cast<uint8_t>(*p);
    if (b0 == 0) return 0;
    if (b0 < 0x80u) {
        ++p;
        return b0;
    }
    if ((b0 & 0xE0u) == 0xC0u) {
        uint8_t b1 = static_cast<uint8_t>(p[1]);
        if ((b1 & 0xC0u) == 0x80u) {
            p += 2;
            return ((b0 & 0x1Fu) << 6) | (b1 & 0x3Fu);
        }
        ++p;
        return '?';
    }
    if ((b0 & 0xF0u) == 0xE0u) {
        uint8_t b1 = static_cast<uint8_t>(p[1]);
        uint8_t b2 = static_cast<uint8_t>(p[2]);
        if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u) {
            p += 3;
            return ((b0 & 0x0Fu) << 12) | ((b1 & 0x3Fu) << 6) | (b2 & 0x3Fu);
        }
        ++p;
        return '?';
    }
    if ((b0 & 0xF8u) == 0xF0u) {
        uint8_t b1 = static_cast<uint8_t>(p[1]);
        uint8_t b2 = static_cast<uint8_t>(p[2]);
        uint8_t b3 = static_cast<uint8_t>(p[3]);
        if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u) {
            p += 4;
            return ((b0 & 0x07u) << 18) | ((b1 & 0x3Fu) << 12) | ((b2 & 0x3Fu) << 6) | (b3 & 0x3Fu);
        }
        ++p;
        return '?';
    }
    ++p;
    return '?';
}

static inline const uint8_t* lookup_glyph_8x8(uint32_t cp) {
    if (cp >= 0x20u && cp <= 0x7Eu) return kFontAscii8x8[cp - 0x20u];
    if (cp >= 0x0410u && cp <= 0x044Fu) return kFontCyr8x8[cp - 0x0410u];
    if (cp == 0x0401u) return kFontYoUpper;
    if (cp == 0x0451u) return kFontYoLower;
    return kFontFallback;
}

// =============================================================================
// 4. Platform-Specific Backends (Freestanding / Windows / Linux)
// =============================================================================

#if defined(GRASS_FREESTANDING)

static bool platform_init(int32_t w, int32_t h, const char* title) {
    (void)w; (void)h; (void)title;
    // In freestanding, hardware LFB + RAM backbuf must be bound via display.attach()
    return (g_st.backbuf != nullptr && g_st.width > 0 && g_st.height > 0);
}

static void platform_present_rect(int32_t rx, int32_t ry, int32_t rw, int32_t rh, bool use_dirty_rows) {
    stream_lfb_rect(rx, ry, rw, rh, use_dirty_rows);
}

static bool platform_grab_desktop(void* dst_ptr, int32_t x, int32_t y, int32_t w, int32_t h) {
    (void)dst_ptr; (void)x; (void)y; (void)w; (void)h;
    return false;
}

static bool platform_is_open() {
    return true;
}

static void platform_close() {
    g_st.lfb = nullptr;
    g_st.backbuf = nullptr;
    g_st.width = 0;
    g_st.height = 0;
    g_st.pitch = 0;
    g_st.attached = false;
    g_st.owns_backbuf = false;
    g_st.is_open = false;
    reset_dirty();
}

#elif defined(_WIN32)

// Windows State (cached GDI + DXGI Desktop Duplication, zero per-frame allocations)
struct WinBackend {
    HWND      hwnd       = nullptr;
    HDC       wnd_dc     = nullptr;
    HDC       mem_dc     = nullptr;
    HBITMAP   dib_bmp    = nullptr;
    HGDIOBJ   old_bmp    = nullptr;
    void*     dib_bits   = nullptr;
    bool      class_reg  = false;

    // Cached GDI desktop capture resources
    HDC       cap_scr_dc = nullptr;
    HDC       cap_mem_dc = nullptr;
    HBITMAP   cap_bmp    = nullptr;
    HGDIOBJ   cap_old    = nullptr;
    void*     cap_bits   = nullptr;
    int32_t   cap_w      = 0;
    int32_t   cap_h      = 0;

    // Cached DXGI Desktop Duplication resources
    HMODULE                 d3d11_dll      = nullptr;
    ID3D11Device*           d3d_dev        = nullptr;
    ID3D11DeviceContext*    d3d_ctx        = nullptr;
    IDXGIOutputDuplication* dxgi_dup       = nullptr;
    ID3D11Texture2D*        dxgi_staging   = nullptr;
    int32_t                 dxgi_desk_w    = 0;
    int32_t                 dxgi_desk_h    = 0;
    bool                    dxgi_has_frame = false;
    bool                    dxgi_failed    = false;
};

static WinBackend g_win;

// Explicit COM IIDs to avoid extra dxguid link requirement
static const GUID kIID_IDXGIDevice  = { 0x54ec77fa, 0x1377, 0x44e6, { 0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c } };
static const GUID kIID_IDXGIAdapter = { 0x2411e7e1, 0x12ac, 0x4ccf, { 0xbd, 0x14, 0x97, 0x98, 0xe8, 0x53, 0x4d, 0xc0 } };
static const GUID kIID_IDXGIOutput1 = { 0x00cddea8, 0x939b, 0x4b83, { 0xa3, 0x40, 0xa6, 0x85, 0x22, 0x66, 0x66, 0xcc } };
static const GUID kIID_ID3D11Tex2D  = { 0x6f15aaf2, 0xd208, 0x4e89, { 0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c } };

static LRESULT CALLBACK DisplayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CLOSE:
            g_st.is_open = false;
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            g_st.is_open = false;
            g_win.hwnd = nullptr;
            PostQuitMessage(0);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            if (g_win.mem_dc && g_st.width > 0 && g_st.height > 0) {
                int rx = ps.rcPaint.left;
                int ry = ps.rcPaint.top;
                int rw = ps.rcPaint.right - ps.rcPaint.left;
                int rh = ps.rcPaint.bottom - ps.rcPaint.top;
                if (rw > 0 && rh > 0) {
                    BitBlt(hdc, rx, ry, rw, rh, g_win.mem_dc, rx, ry, SRCCOPY);
                }
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static inline void pump_win_messages() {
    if (!g_win.hwnd) return;
    MSG msg;
    while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            g_st.is_open = false;
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

static void release_win_window() {
    if (g_win.mem_dc) {
        if (g_win.old_bmp) {
            SelectObject(g_win.mem_dc, g_win.old_bmp);
            g_win.old_bmp = nullptr;
        }
        DeleteDC(g_win.mem_dc);
        g_win.mem_dc = nullptr;
    }
    if (g_win.dib_bmp) {
        DeleteObject(g_win.dib_bmp);
        g_win.dib_bmp = nullptr;
    }
    g_win.dib_bits = nullptr;
    if (g_win.wnd_dc && g_win.hwnd) {
        ReleaseDC(g_win.hwnd, g_win.wnd_dc);
        g_win.wnd_dc = nullptr;
    }
    if (g_win.hwnd) {
        DestroyWindow(g_win.hwnd);
        g_win.hwnd = nullptr;
    }
}

static void release_win_capture() {
    if (g_win.dxgi_staging) { g_win.dxgi_staging->Release(); g_win.dxgi_staging = nullptr; }
    if (g_win.dxgi_dup)     { g_win.dxgi_dup->Release(); g_win.dxgi_dup = nullptr; }
    if (g_win.d3d_ctx)      { g_win.d3d_ctx->Release(); g_win.d3d_ctx = nullptr; }
    if (g_win.d3d_dev)      { g_win.d3d_dev->Release(); g_win.d3d_dev = nullptr; }
    if (g_win.d3d11_dll)    { FreeLibrary(g_win.d3d11_dll); g_win.d3d11_dll = nullptr; }
    g_win.dxgi_desk_w = 0;
    g_win.dxgi_desk_h = 0;
    g_win.dxgi_has_frame = false;
    g_win.dxgi_failed = false;

    if (g_win.cap_mem_dc) {
        if (g_win.cap_old) {
            SelectObject(g_win.cap_mem_dc, g_win.cap_old);
            g_win.cap_old = nullptr;
        }
        DeleteDC(g_win.cap_mem_dc);
        g_win.cap_mem_dc = nullptr;
    }
    if (g_win.cap_bmp) {
        DeleteObject(g_win.cap_bmp);
        g_win.cap_bmp = nullptr;
    }
    g_win.cap_bits = nullptr;
    if (g_win.cap_scr_dc) {
        ReleaseDC(nullptr, g_win.cap_scr_dc);
        g_win.cap_scr_dc = nullptr;
    }
    g_win.cap_w = 0;
    g_win.cap_h = 0;
}

static bool init_dxgi_duplication() {
    if (g_win.dxgi_dup && g_win.dxgi_staging) return true;
    if (g_win.dxgi_failed) return false;

    if (!g_win.d3d11_dll) {
        g_win.d3d11_dll = LoadLibraryA("d3d11.dll");
        if (!g_win.d3d11_dll) {
            g_win.dxgi_failed = true;
            return false;
        }
    }

    typedef HRESULT(WINAPI* PFN_D3D11CreateDevice)(
        IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT,
        const D3D_FEATURE_LEVEL*, UINT, UINT,
        ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
    auto pD3D11CreateDevice = reinterpret_cast<PFN_D3D11CreateDevice>(
        reinterpret_cast<void*>(GetProcAddress(g_win.d3d11_dll, "D3D11CreateDevice")));
    if (!pD3D11CreateDevice) {
        g_win.dxgi_failed = true;
        return false;
    }

    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = pD3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        levels, 3, D3D11_SDK_VERSION,
        &g_win.d3d_dev, &fl, &g_win.d3d_ctx);
    if (FAILED(hr) || !g_win.d3d_dev || !g_win.d3d_ctx) {
        g_win.dxgi_failed = true;
        return false;
    }

    IDXGIDevice* dxgi_dev = nullptr;
    hr = g_win.d3d_dev->QueryInterface(kIID_IDXGIDevice, reinterpret_cast<void**>(&dxgi_dev));
    if (FAILED(hr) || !dxgi_dev) {
        g_win.dxgi_failed = true;
        return false;
    }

    IDXGIAdapter* dxgi_adapter = nullptr;
    hr = dxgi_dev->GetParent(kIID_IDXGIAdapter, reinterpret_cast<void**>(&dxgi_adapter));
    dxgi_dev->Release();
    if (FAILED(hr) || !dxgi_adapter) {
        g_win.dxgi_failed = true;
        return false;
    }

    IDXGIOutput* dxgi_output = nullptr;
    hr = dxgi_adapter->EnumOutputs(0, &dxgi_output);
    dxgi_adapter->Release();
    if (FAILED(hr) || !dxgi_output) {
        g_win.dxgi_failed = true;
        return false;
    }

    IDXGIOutput1* dxgi_output1 = nullptr;
    hr = dxgi_output->QueryInterface(kIID_IDXGIOutput1, reinterpret_cast<void**>(&dxgi_output1));
    dxgi_output->Release();
    if (FAILED(hr) || !dxgi_output1) {
        g_win.dxgi_failed = true;
        return false;
    }

    hr = dxgi_output1->DuplicateOutput(g_win.d3d_dev, &g_win.dxgi_dup);
    dxgi_output1->Release();
    if (FAILED(hr) || !g_win.dxgi_dup) {
        g_win.dxgi_failed = true;
        return false;
    }

    DXGI_OUTDUPL_DESC ddesc = {};
    g_win.dxgi_dup->GetDesc(&ddesc);
    g_win.dxgi_desk_w = static_cast<int32_t>(ddesc.ModeDesc.Width);
    g_win.dxgi_desk_h = static_cast<int32_t>(ddesc.ModeDesc.Height);

    D3D11_TEXTURE2D_DESC tdesc = {};
    tdesc.Width              = ddesc.ModeDesc.Width;
    tdesc.Height             = ddesc.ModeDesc.Height;
    tdesc.MipLevels          = 1;
    tdesc.ArraySize          = 1;
    tdesc.Format             = ddesc.ModeDesc.Format;
    tdesc.SampleDesc.Count   = 1;
    tdesc.Usage              = D3D11_USAGE_STAGING;
    tdesc.CPUAccessFlags     = D3D11_CPU_ACCESS_READ;

    hr = g_win.d3d_dev->CreateTexture2D(&tdesc, nullptr, &g_win.dxgi_staging);
    if (FAILED(hr) || !g_win.dxgi_staging) {
        g_win.dxgi_dup->Release();
        g_win.dxgi_dup = nullptr;
        g_win.dxgi_failed = true;
        return false;
    }

    g_win.dxgi_has_frame = false;
    return true;
}

static bool grab_desktop_dxgi(uint32_t* dst_u32, int32_t x, int32_t y, int32_t w, int32_t h) {
    if (!init_dxgi_duplication()) return false;

    const int32_t dw = g_win.dxgi_desk_w;
    const int32_t dh = g_win.dxgi_desk_h;
    int32_t sx0 = (x < 0) ? 0 : x;
    int32_t sy0 = (y < 0) ? 0 : y;
    int32_t sx1 = (x + w > dw) ? dw : (x + w);
    int32_t sy1 = (y + h > dh) ? dh : (y + h);
    int32_t cw = sx1 - sx0;
    int32_t ch = sy1 - sy0;

    IDXGIResource* desktop_res = nullptr;
    DXGI_OUTDUPL_FRAME_INFO frame_info = {};
    UINT timeout_ms = g_win.dxgi_has_frame ? 0 : 16;
    HRESULT hr = g_win.dxgi_dup->AcquireNextFrame(timeout_ms, &frame_info, &desktop_res);

    if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) {
        if (g_win.dxgi_staging) { g_win.dxgi_staging->Release(); g_win.dxgi_staging = nullptr; }
        if (g_win.dxgi_dup) { g_win.dxgi_dup->Release(); g_win.dxgi_dup = nullptr; }
        g_win.dxgi_has_frame = false;
        return false;
    }

    if (SUCCEEDED(hr) && desktop_res) {
        ID3D11Texture2D* frame_tex = nullptr;
        hr = desktop_res->QueryInterface(kIID_ID3D11Tex2D, reinterpret_cast<void**>(&frame_tex));
        desktop_res->Release();
        if (SUCCEEDED(hr) && frame_tex) {
            if (cw > 0 && ch > 0) {
                D3D11_BOX box;
                box.left   = static_cast<UINT>(sx0);
                box.top    = static_cast<UINT>(sy0);
                box.front  = 0;
                box.right  = static_cast<UINT>(sx1);
                box.bottom = static_cast<UINT>(sy1);
                box.back   = 1;
                g_win.d3d_ctx->CopySubresourceRegion(g_win.dxgi_staging, 0, static_cast<UINT>(sx0), static_cast<UINT>(sy0), 0, frame_tex, 0, &box);
            }
            frame_tex->Release();
            g_win.dxgi_has_frame = true;
        }
        g_win.dxgi_dup->ReleaseFrame();
    } else if (hr != DXGI_ERROR_WAIT_TIMEOUT) {
        return false;
    }

    if (!g_win.dxgi_has_frame) return false;

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    hr = g_win.d3d_ctx->Map(g_win.dxgi_staging, 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr) || !mapped.pData) return false;

    if (sx0 > x || sy0 > y || cw < w || ch < h) {
        fast_fill_u32(dst_u32, static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    }
    if (cw > 0 && ch > 0) {
        const int32_t dx_off = sx0 - x;
        const int32_t dy_off = sy0 - y;
        const uint8_t* src_base = static_cast<const uint8_t*>(mapped.pData);
        for (int32_t row = 0; row < ch; ++row) {
            const uint32_t* srow = reinterpret_cast<const uint32_t*>(src_base + static_cast<size_t>(sy0 + row) * mapped.RowPitch) + sx0;
            uint32_t* drow = dst_u32 + static_cast<size_t>(dy_off + row) * static_cast<size_t>(w) + dx_off;
            fast_copy_u32(drow, srow, static_cast<size_t>(cw));
        }
    }

    g_win.d3d_ctx->Unmap(g_win.dxgi_staging, 0);
    return true;
}

static bool grab_desktop_gdi(uint32_t* dst_u32, int32_t x, int32_t y, int32_t w, int32_t h) {
    if (!g_win.cap_scr_dc) {
        g_win.cap_scr_dc = GetDC(nullptr);
        if (!g_win.cap_scr_dc) return false;
    }
    if (!g_win.cap_mem_dc) {
        g_win.cap_mem_dc = CreateCompatibleDC(g_win.cap_scr_dc);
        if (!g_win.cap_mem_dc) return false;
    }
    if (!g_win.cap_bmp || w > g_win.cap_w || h > g_win.cap_h) {
        if (g_win.cap_old) {
            SelectObject(g_win.cap_mem_dc, g_win.cap_old);
            g_win.cap_old = nullptr;
        }
        if (g_win.cap_bmp) {
            DeleteObject(g_win.cap_bmp);
            g_win.cap_bmp = nullptr;
        }
        int32_t alloc_w = (w > g_win.cap_w) ? w : g_win.cap_w;
        int32_t alloc_h = (h > g_win.cap_h) ? h : g_win.cap_h;
        if (alloc_w < 1) alloc_w = 1;
        if (alloc_h < 1) alloc_h = 1;

        BITMAPINFO bmi = {};
        bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth       = alloc_w;
        bmi.bmiHeader.biHeight      = -alloc_h; // Top-down
        bmi.bmiHeader.biPlanes      = 1;
        bmi.bmiHeader.biBitCount    = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP bmp = CreateDIBSection(g_win.cap_mem_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bmp || !bits) {
            if (bmp) DeleteObject(bmp);
            return false;
        }
        g_win.cap_bmp  = bmp;
        g_win.cap_bits = bits;
        g_win.cap_w    = alloc_w;
        g_win.cap_h    = alloc_h;
        g_win.cap_old  = SelectObject(g_win.cap_mem_dc, g_win.cap_bmp);
    }

    if (!BitBlt(g_win.cap_mem_dc, 0, 0, w, h, g_win.cap_scr_dc, x, y, SRCCOPY | CAPTUREBLT)) {
        if (!BitBlt(g_win.cap_mem_dc, 0, 0, w, h, g_win.cap_scr_dc, x, y, SRCCOPY)) {
            return false;
        }
    }

    const uint32_t* src_base = static_cast<const uint32_t*>(g_win.cap_bits);
    if (w == g_win.cap_w) {
        fast_copy_u32(dst_u32, src_base, static_cast<size_t>(w) * static_cast<size_t>(h));
    } else {
        for (int32_t row = 0; row < h; ++row) {
            fast_copy_u32(
                dst_u32 + static_cast<size_t>(row) * static_cast<size_t>(w),
                src_base + static_cast<size_t>(row) * static_cast<size_t>(g_win.cap_w),
                static_cast<size_t>(w));
        }
    }
    return true;
}

static bool platform_init(int32_t w, int32_t h, const char* title) {
    release_win_window();

    HINSTANCE hInst = GetModuleHandleA(nullptr);
    const char* cls_name = "GrassDisplayWindowClass";
    if (!g_win.class_reg) {
        WNDCLASSEXA wc = {};
        wc.cbSize        = sizeof(WNDCLASSEXA);
        wc.style         = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
        wc.lpfnWndProc   = DisplayWndProc;
        wc.hInstance     = hInst;
        wc.hCursor       = LoadCursorA(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        wc.lpszClassName = cls_name;
        if (RegisterClassExA(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
            g_win.class_reg = true;
        }
    }

    RECT rc = { 0, 0, w, h };
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    int win_w = rc.right - rc.left;
    int win_h = rc.bottom - rc.top;
    int scr_w = GetSystemMetrics(SM_CXSCREEN);
    int scr_h = GetSystemMetrics(SM_CYSCREEN);
    int win_x = (scr_w > win_w) ? (scr_w - win_w) / 2 : CW_USEDEFAULT;
    int win_y = (scr_h > win_h) ? (scr_h - win_h) / 2 : CW_USEDEFAULT;

    const char* wtitle = (title && title[0] != '\0') ? title : "GrassGreen Display";
    g_win.hwnd = CreateWindowExA(
        0, cls_name, wtitle,
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        win_x, win_y, win_w, win_h,
        nullptr, nullptr, hInst, nullptr);
    if (!g_win.hwnd) return false;

    g_win.wnd_dc = GetDC(g_win.hwnd);
    if (!g_win.wnd_dc) {
        release_win_window();
        return false;
    }
    g_win.mem_dc = CreateCompatibleDC(g_win.wnd_dc);
    if (!g_win.mem_dc) {
        release_win_window();
        return false;
    }

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = w;
    bmi.bmiHeader.biHeight      = -h; // Top-down
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    g_win.dib_bmp = CreateDIBSection(g_win.mem_dc, &bmi, DIB_RGB_COLORS, &g_win.dib_bits, nullptr, 0);
    if (!g_win.dib_bmp || !g_win.dib_bits) {
        release_win_window();
        return false;
    }
    g_win.old_bmp = SelectObject(g_win.mem_dc, g_win.dib_bmp);

    ShowWindow(g_win.hwnd, SW_SHOW);
    UpdateWindow(g_win.hwnd);

    g_st.lfb          = nullptr;
    g_st.backbuf      = static_cast<uint8_t*>(g_win.dib_bits);
    g_st.width        = w;
    g_st.height       = h;
    g_st.pitch        = w * 4;
    g_st.attached     = false;
    g_st.owns_backbuf = false; // Owned by HBITMAP
    g_st.is_open      = true;
    return true;
}

static void platform_present_rect(int32_t rx, int32_t ry, int32_t rw, int32_t rh, bool use_dirty_rows) {
    if (g_st.lfb) {
        stream_lfb_rect(rx, ry, rw, rh, use_dirty_rows);
    }
    if (g_win.hwnd && g_win.wnd_dc && g_win.mem_dc) {
        pump_win_messages();
        if (g_win.hwnd && g_win.wnd_dc && g_win.mem_dc) {
            BitBlt(g_win.wnd_dc, rx, ry, rw, rh, g_win.mem_dc, rx, ry, SRCCOPY);
        }
    }
}

static bool platform_grab_desktop(void* dst_ptr, int32_t x, int32_t y, int32_t w, int32_t h) {
    uint32_t* dst = static_cast<uint32_t*>(dst_ptr);
    if (grab_desktop_dxgi(dst, x, y, w, h)) {
        return true;
    }
    return grab_desktop_gdi(dst, x, y, w, h);
}

static bool platform_is_open() {
    if (g_win.hwnd) {
        pump_win_messages();
        if (!g_win.hwnd) g_st.is_open = false;
    }
    return g_st.is_open;
}

static void platform_close() {
    release_win_window();
    release_win_capture();
    if (g_st.owns_backbuf && g_st.backbuf) {
        free(g_st.backbuf);
    }
    g_st.lfb          = nullptr;
    g_st.backbuf      = nullptr;
    g_st.width        = 0;
    g_st.height       = 0;
    g_st.pitch        = 0;
    g_st.attached     = false;
    g_st.owns_backbuf = false;
    g_st.is_open      = false;
    reset_dirty();
}

#elif defined(__linux__)

// Minimal X11 / MIT-SHM ABI definitions for dlopen (zero compile-time X11 header/lib dependency)
struct GrassXShmSegmentInfo {
    unsigned long shmseg;
    int           shmid;
    char*         shmaddr;
    int           readOnly;
};

struct GrassXImageFuncs {
    void* (*create_image)(void*, void*, unsigned int, int, int, char*, unsigned int, unsigned int, int, int);
    int   (*destroy_image)(void*);
    unsigned long (*get_pixel)(void*, int, int);
    int   (*put_pixel)(void*, int, int, unsigned long);
    void* (*sub_image)(void*, int, int, unsigned int, unsigned int);
    int   (*add_pixel)(void*, long);
};

struct GrassXImage {
    int width, height;
    int xoffset;
    int format;
    char* data;
    int byte_order;
    int bitmap_unit;
    int bitmap_bit_order;
    int bitmap_pad;
    int depth;
    int bytes_per_line;
    int bits_per_pixel;
    unsigned long red_mask;
    unsigned long green_mask;
    unsigned long blue_mask;
    void* obdata;
    GrassXImageFuncs f;
};

struct GrassXWindowAttributes {
    int x, y;
    int width, height;
    int border_width;
    int depth;
    void* visual;
    unsigned long root;
    int c_class;
    int bit_gravity;
    int win_gravity;
    int backing_store;
    unsigned long backing_planes;
    unsigned long backing_pixel;
    int save_under;
    unsigned long colormap;
    int map_installed;
    int map_state;
    long all_event_masks;
    long your_event_mask;
    long do_not_propagate_mask;
    int override_redirect;
    void* screen;
};

struct GrassXEventPad {
    long pad[24];
};

struct LinuxBackend {
    void* lib_x11  = nullptr;
    void* lib_xext = nullptr;
    bool  x_loaded = false;

    void* (*pXOpenDisplay)(const char*) = nullptr;
    int   (*pXCloseDisplay)(void*) = nullptr;
    int   (*pXDefaultScreen)(void*) = nullptr;
    unsigned long (*pXRootWindow)(void*, int) = nullptr;
    void* (*pXDefaultVisual)(void*, int) = nullptr;
    int   (*pXDefaultDepth)(void*, int) = nullptr;
    unsigned long (*pXCreateSimpleWindow)(void*, unsigned long, int, int, unsigned int, unsigned int, unsigned int, unsigned long, unsigned long) = nullptr;
    int   (*pXStoreName)(void*, unsigned long, const char*) = nullptr;
    int   (*pXSelectInput)(void*, unsigned long, long) = nullptr;
    int   (*pXMapWindow)(void*, unsigned long) = nullptr;
    void* (*pXCreateGC)(void*, unsigned long, unsigned long, void*) = nullptr;
    int   (*pXFreeGC)(void*, void*) = nullptr;
    int   (*pXDestroyWindow)(void*, unsigned long) = nullptr;
    int   (*pXPending)(void*) = nullptr;
    int   (*pXNextEvent)(void*, void*) = nullptr;
    unsigned long (*pXInternAtom)(void*, const char*, int) = nullptr;
    int   (*pXSetWMProtocols)(void*, unsigned long, unsigned long*, int) = nullptr;
    int   (*pXFlush)(void*) = nullptr;
    int   (*pXSync)(void*, int) = nullptr;
    GrassXImage* (*pXCreateImage)(void*, void*, unsigned int, int, int, char*, unsigned int, unsigned int, int, int) = nullptr;
    int   (*pXPutImage)(void*, unsigned long, void*, GrassXImage*, int, int, int, int, unsigned int, unsigned int) = nullptr;
    void* (*pXGetSubImage)(void*, unsigned long, int, int, unsigned int, unsigned int, unsigned long, int, GrassXImage*, int, int) = nullptr;
    int   (*pXGetWindowAttributes)(void*, unsigned long, GrassXWindowAttributes*) = nullptr;

    int   (*pXShmQueryExtension)(void*) = nullptr;
    GrassXImage* (*pXShmCreateImage)(void*, void*, unsigned int, int, char*, GrassXShmSegmentInfo*, unsigned int, unsigned int) = nullptr;
    int   (*pXShmAttach)(void*, GrassXShmSegmentInfo*) = nullptr;
    int   (*pXShmDetach)(void*, GrassXShmSegmentInfo*) = nullptr;
    int   (*pXShmPutImage)(void*, unsigned long, void*, GrassXImage*, int, int, int, int, unsigned int, unsigned int, int) = nullptr;
    int   (*pXShmGetImage)(void*, unsigned long, GrassXImage*, int, int, unsigned long) = nullptr;

    // Active X11 window state
    void*         dpy       = nullptr;
    int           screen    = 0;
    unsigned long win       = 0;
    void*         gc        = nullptr;
    unsigned long wm_delete = 0;
    GrassXImage*  ximg      = nullptr;
    bool          use_shm   = false;
    GrassXShmSegmentInfo shm_info = {};

    // Cached X11 desktop capture state
    void*         cap_dpy   = nullptr;
    GrassXImage*  cap_ximg  = nullptr;
    bool          cap_shm   = false;
    GrassXShmSegmentInfo cap_shm_info = {};
    int32_t       cap_w     = 0;
    int32_t       cap_h     = 0;

    // Raw TTY /dev/fb0 fallback state
    int           fb_fd     = -1;
    uint8_t*      fb_mmap   = nullptr;
    size_t        fb_len    = 0;
    int32_t       fb_w      = 0;
    int32_t       fb_h      = 0;
    int32_t       fb_pitch  = 0;
    int32_t       fb_bpp    = 32;
};

static LinuxBackend g_lnx;

static bool load_x11_libs() {
    if (g_lnx.x_loaded) return (g_lnx.lib_x11 != nullptr);
    g_lnx.x_loaded = true;

    const char* disp = getenv("DISPLAY");
    if (!disp || disp[0] == '\0') return false;

    g_lnx.lib_x11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
    if (!g_lnx.lib_x11) return false;

    auto sym = [&](void* lib, const char* name) -> void* { return dlsym(lib, name); };
    g_lnx.pXOpenDisplay         = reinterpret_cast<decltype(g_lnx.pXOpenDisplay)>(sym(g_lnx.lib_x11, "XOpenDisplay"));
    g_lnx.pXCloseDisplay        = reinterpret_cast<decltype(g_lnx.pXCloseDisplay)>(sym(g_lnx.lib_x11, "XCloseDisplay"));
    g_lnx.pXDefaultScreen       = reinterpret_cast<decltype(g_lnx.pXDefaultScreen)>(sym(g_lnx.lib_x11, "XDefaultScreen"));
    g_lnx.pXRootWindow          = reinterpret_cast<decltype(g_lnx.pXRootWindow)>(sym(g_lnx.lib_x11, "XRootWindow"));
    g_lnx.pXDefaultVisual       = reinterpret_cast<decltype(g_lnx.pXDefaultVisual)>(sym(g_lnx.lib_x11, "XDefaultVisual"));
    g_lnx.pXDefaultDepth        = reinterpret_cast<decltype(g_lnx.pXDefaultDepth)>(sym(g_lnx.lib_x11, "XDefaultDepth"));
    g_lnx.pXCreateSimpleWindow  = reinterpret_cast<decltype(g_lnx.pXCreateSimpleWindow)>(sym(g_lnx.lib_x11, "XCreateSimpleWindow"));
    g_lnx.pXStoreName           = reinterpret_cast<decltype(g_lnx.pXStoreName)>(sym(g_lnx.lib_x11, "XStoreName"));
    g_lnx.pXSelectInput         = reinterpret_cast<decltype(g_lnx.pXSelectInput)>(sym(g_lnx.lib_x11, "XSelectInput"));
    g_lnx.pXMapWindow           = reinterpret_cast<decltype(g_lnx.pXMapWindow)>(sym(g_lnx.lib_x11, "XMapWindow"));
    g_lnx.pXCreateGC            = reinterpret_cast<decltype(g_lnx.pXCreateGC)>(sym(g_lnx.lib_x11, "XCreateGC"));
    g_lnx.pXFreeGC              = reinterpret_cast<decltype(g_lnx.pXFreeGC)>(sym(g_lnx.lib_x11, "XFreeGC"));
    g_lnx.pXDestroyWindow       = reinterpret_cast<decltype(g_lnx.pXDestroyWindow)>(sym(g_lnx.lib_x11, "XDestroyWindow"));
    g_lnx.pXPending             = reinterpret_cast<decltype(g_lnx.pXPending)>(sym(g_lnx.lib_x11, "XPending"));
    g_lnx.pXNextEvent           = reinterpret_cast<decltype(g_lnx.pXNextEvent)>(sym(g_lnx.lib_x11, "XNextEvent"));
    g_lnx.pXInternAtom          = reinterpret_cast<decltype(g_lnx.pXInternAtom)>(sym(g_lnx.lib_x11, "XInternAtom"));
    g_lnx.pXSetWMProtocols      = reinterpret_cast<decltype(g_lnx.pXSetWMProtocols)>(sym(g_lnx.lib_x11, "XSetWMProtocols"));
    g_lnx.pXFlush               = reinterpret_cast<decltype(g_lnx.pXFlush)>(sym(g_lnx.lib_x11, "XFlush"));
    g_lnx.pXSync                = reinterpret_cast<decltype(g_lnx.pXSync)>(sym(g_lnx.lib_x11, "XSync"));
    g_lnx.pXCreateImage         = reinterpret_cast<decltype(g_lnx.pXCreateImage)>(sym(g_lnx.lib_x11, "XCreateImage"));
    g_lnx.pXPutImage            = reinterpret_cast<decltype(g_lnx.pXPutImage)>(sym(g_lnx.lib_x11, "XPutImage"));
    g_lnx.pXGetSubImage         = reinterpret_cast<decltype(g_lnx.pXGetSubImage)>(sym(g_lnx.lib_x11, "XGetSubImage"));
    g_lnx.pXGetWindowAttributes = reinterpret_cast<decltype(g_lnx.pXGetWindowAttributes)>(sym(g_lnx.lib_x11, "XGetWindowAttributes"));

    if (!g_lnx.pXOpenDisplay || !g_lnx.pXCreateImage || !g_lnx.pXPutImage) {
        dlclose(g_lnx.lib_x11);
        g_lnx.lib_x11 = nullptr;
        return false;
    }

    g_lnx.lib_xext = dlopen("libXext.so.6", RTLD_LAZY | RTLD_LOCAL);
    if (g_lnx.lib_xext) {
        g_lnx.pXShmQueryExtension = reinterpret_cast<decltype(g_lnx.pXShmQueryExtension)>(sym(g_lnx.lib_xext, "XShmQueryExtension"));
        g_lnx.pXShmCreateImage    = reinterpret_cast<decltype(g_lnx.pXShmCreateImage)>(sym(g_lnx.lib_xext, "XShmCreateImage"));
        g_lnx.pXShmAttach         = reinterpret_cast<decltype(g_lnx.pXShmAttach)>(sym(g_lnx.lib_xext, "XShmAttach"));
        g_lnx.pXShmDetach         = reinterpret_cast<decltype(g_lnx.pXShmDetach)>(sym(g_lnx.lib_xext, "XShmDetach"));
        g_lnx.pXShmPutImage       = reinterpret_cast<decltype(g_lnx.pXShmPutImage)>(sym(g_lnx.lib_xext, "XShmPutImage"));
        g_lnx.pXShmGetImage       = reinterpret_cast<decltype(g_lnx.pXShmGetImage)>(sym(g_lnx.lib_xext, "XShmGetImage"));
    }
    return true;
}

static inline void pump_x11_events() {
    if (!g_lnx.dpy || !g_lnx.pXPending || !g_lnx.pXNextEvent) return;
    GrassXEventPad ev;
    while (g_lnx.pXPending(g_lnx.dpy) > 0) {
        g_lnx.pXNextEvent(g_lnx.dpy, &ev);
        int type = *reinterpret_cast<int*>(&ev);
        if (type == 33 /* ClientMessage */) {
            unsigned long* ldata = reinterpret_cast<unsigned long*>(reinterpret_cast<char*>(&ev) + 56);
            if (g_lnx.wm_delete != 0 && ldata[0] == g_lnx.wm_delete) {
                g_st.is_open = false;
            }
        } else if (type == 17 /* DestroyNotify */) {
            g_st.is_open = false;
        }
    }
}

static void release_linux_window() {
    if (g_lnx.dpy) {
        if (g_lnx.use_shm && g_lnx.pXShmDetach) {
            g_lnx.pXShmDetach(g_lnx.dpy, &g_lnx.shm_info);
            if (g_lnx.pXSync) g_lnx.pXSync(g_lnx.dpy, 0);
        }
        if (g_lnx.ximg) {
            if (!g_lnx.use_shm) {
                g_lnx.ximg->data = nullptr; // We free backbuf ourselves
            }
            if (g_lnx.ximg->f.destroy_image) g_lnx.ximg->f.destroy_image(g_lnx.ximg);
            g_lnx.ximg = nullptr;
        }
        if (g_lnx.use_shm && g_lnx.shm_info.shmaddr && g_lnx.shm_info.shmaddr != reinterpret_cast<char*>(-1)) {
            shmdt(g_lnx.shm_info.shmaddr);
            g_lnx.shm_info.shmaddr = nullptr;
        }
        g_lnx.use_shm = false;
        if (g_lnx.gc && g_lnx.pXFreeGC) { g_lnx.pXFreeGC(g_lnx.dpy, g_lnx.gc); g_lnx.gc = nullptr; }
        if (g_lnx.win && g_lnx.pXDestroyWindow) { g_lnx.pXDestroyWindow(g_lnx.dpy, g_lnx.win); g_lnx.win = 0; }
        if (g_lnx.pXCloseDisplay) g_lnx.pXCloseDisplay(g_lnx.dpy);
        g_lnx.dpy = nullptr;
    }
    if (g_lnx.fb_mmap && g_lnx.fb_mmap != MAP_FAILED) {
        munmap(g_lnx.fb_mmap, g_lnx.fb_len);
        g_lnx.fb_mmap = nullptr;
    }
    if (g_lnx.fb_fd >= 0) {
        ::close(g_lnx.fb_fd);
        g_lnx.fb_fd = -1;
    }
}

static void release_linux_capture() {
    if (g_lnx.cap_dpy) {
        if (g_lnx.cap_shm && g_lnx.pXShmDetach) {
            g_lnx.pXShmDetach(g_lnx.cap_dpy, &g_lnx.cap_shm_info);
            if (g_lnx.pXSync) g_lnx.pXSync(g_lnx.cap_dpy, 0);
        }
        if (g_lnx.cap_ximg) {
            if (g_lnx.cap_ximg->f.destroy_image) g_lnx.cap_ximg->f.destroy_image(g_lnx.cap_ximg);
            g_lnx.cap_ximg = nullptr;
        }
        if (g_lnx.cap_shm && g_lnx.cap_shm_info.shmaddr && g_lnx.cap_shm_info.shmaddr != reinterpret_cast<char*>(-1)) {
            shmdt(g_lnx.cap_shm_info.shmaddr);
            g_lnx.cap_shm_info.shmaddr = nullptr;
        }
        g_lnx.cap_shm = false;
        if (g_lnx.pXCloseDisplay) g_lnx.pXCloseDisplay(g_lnx.cap_dpy);
        g_lnx.cap_dpy = nullptr;
    }
    g_lnx.cap_w = 0;
    g_lnx.cap_h = 0;
}

static bool init_fb0_fallback(int32_t req_w, int32_t req_h) {
    int fd = ::open("/dev/fb0", O_RDWR);
    if (fd < 0) return false;

    struct fb_var_screeninfo vinfo = {};
    struct fb_fix_screeninfo finfo = {};
    if (ioctl(fd, FBIOGET_VSCREENINFO, &vinfo) < 0 ||
        ioctl(fd, FBIOGET_FSCREENINFO, &finfo) < 0) {
        ::close(fd);
        return false;
    }

    if (vinfo.bits_per_pixel != 32 || finfo.smem_len == 0) {
        ::close(fd);
        return false;
    }

    void* map = mmap(nullptr, finfo.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) {
        ::close(fd);
        return false;
    }

    int32_t w = static_cast<int32_t>(vinfo.xres);
    int32_t h = static_cast<int32_t>(vinfo.yres);
    if (req_w > 0 && req_w < w) w = req_w;
    if (req_h > 0 && req_h < h) h = req_h;
    int32_t pitch = static_cast<int32_t>(finfo.line_length);
    if (pitch < w * 4) pitch = w * 4;

    void* ram_buf = nullptr;
    if (posix_memalign(&ram_buf, 16, static_cast<size_t>(pitch) * static_cast<size_t>(h)) != 0 || !ram_buf) {
        munmap(map, finfo.smem_len);
        ::close(fd);
        return false;
    }

    g_lnx.fb_fd    = fd;
    g_lnx.fb_mmap  = static_cast<uint8_t*>(map);
    g_lnx.fb_len   = finfo.smem_len;
    g_lnx.fb_w     = w;
    g_lnx.fb_h     = h;
    g_lnx.fb_pitch = pitch;
    g_lnx.fb_bpp   = static_cast<int32_t>(vinfo.bits_per_pixel);

    g_st.lfb          = g_lnx.fb_mmap;
    g_st.backbuf      = static_cast<uint8_t*>(ram_buf);
    g_st.width        = w;
    g_st.height       = h;
    g_st.pitch        = pitch;
    g_st.attached     = false;
    g_st.owns_backbuf = true;
    g_st.is_open      = true;
    return true;
}

static bool platform_init(int32_t w, int32_t h, const char* title) {
    release_linux_window();
    if (g_st.owns_backbuf && g_st.backbuf) {
        free(g_st.backbuf);
        g_st.backbuf = nullptr;
        g_st.owns_backbuf = false;
    }

    if (load_x11_libs()) {
        void* dpy = g_lnx.pXOpenDisplay(nullptr);
        if (dpy) {
            int scr = g_lnx.pXDefaultScreen(dpy);
            unsigned long root = g_lnx.pXRootWindow(dpy, scr);
            void* vis = g_lnx.pXDefaultVisual(dpy, scr);
            int depth = g_lnx.pXDefaultDepth(dpy, scr);

            unsigned long win = g_lnx.pXCreateSimpleWindow(
                dpy, root, 0, 0, static_cast<unsigned int>(w), static_cast<unsigned int>(h),
                0, 0, 0);
            if (win) {
                const char* wtitle = (title && title[0] != '\0') ? title : "GrassGreen Display";
                if (g_lnx.pXStoreName) g_lnx.pXStoreName(dpy, win, wtitle);
                if (g_lnx.pXSelectInput) g_lnx.pXSelectInput(dpy, win, 0x20000L /* StructureNotifyMask */);
                if (g_lnx.pXInternAtom && g_lnx.pXSetWMProtocols) {
                    g_lnx.wm_delete = g_lnx.pXInternAtom(dpy, "WM_DELETE_WINDOW", 0);
                    if (g_lnx.wm_delete) g_lnx.pXSetWMProtocols(dpy, win, &g_lnx.wm_delete, 1);
                }
                if (g_lnx.pXMapWindow) g_lnx.pXMapWindow(dpy, win);
                void* gc = g_lnx.pXCreateGC ? g_lnx.pXCreateGC(dpy, win, 0, nullptr) : nullptr;

                g_lnx.dpy    = dpy;
                g_lnx.screen = scr;
                g_lnx.win    = win;
                g_lnx.gc     = gc;

                // Try zero-copy MIT-SHM first
                if (g_lnx.pXShmQueryExtension && g_lnx.pXShmCreateImage &&
                    g_lnx.pXShmAttach && g_lnx.pXShmPutImage &&
                    g_lnx.pXShmQueryExtension(dpy)) {
                    GrassXImage* ximg = g_lnx.pXShmCreateImage(
                        dpy, vis, static_cast<unsigned int>(depth), 2 /* ZPixmap */,
                        nullptr, &g_lnx.shm_info, static_cast<unsigned int>(w), static_cast<unsigned int>(h));
                    if (ximg) {
                        size_t shm_bytes = static_cast<size_t>(ximg->bytes_per_line) * static_cast<size_t>(h);
                        int shmid = shmget(IPC_PRIVATE, shm_bytes, IPC_CREAT | 0600);
                        if (shmid >= 0) {
                            char* addr = static_cast<char*>(shmat(shmid, nullptr, 0));
                            shmctl(shmid, IPC_RMID, nullptr);
                            if (addr && addr != reinterpret_cast<char*>(-1)) {
                                g_lnx.shm_info.shmid    = shmid;
                                g_lnx.shm_info.shmaddr  = addr;
                                g_lnx.shm_info.readOnly = 0;
                                ximg->data              = addr;
                                if (g_lnx.pXShmAttach(dpy, &g_lnx.shm_info)) {
                                    if (g_lnx.pXSync) g_lnx.pXSync(dpy, 0);
                                    g_lnx.ximg    = ximg;
                                    g_lnx.use_shm = true;

                                    g_st.lfb          = nullptr;
                                    g_st.backbuf      = reinterpret_cast<uint8_t*>(addr);
                                    g_st.width        = w;
                                    g_st.height       = h;
                                    g_st.pitch        = ximg->bytes_per_line;
                                    g_st.attached     = false;
                                    g_st.owns_backbuf = false;
                                    g_st.is_open      = true;
                                    return true;
                                }
                                shmdt(addr);
                            }
                        }
                        if (ximg->f.destroy_image) ximg->f.destroy_image(ximg);
                    }
                }

                // Fallback to regular XImage
                void* ram_buf = nullptr;
                int32_t pitch = w * 4;
                if (posix_memalign(&ram_buf, 16, static_cast<size_t>(pitch) * static_cast<size_t>(h)) == 0 && ram_buf) {
                    GrassXImage* ximg = g_lnx.pXCreateImage(
                        dpy, vis, static_cast<unsigned int>(depth), 2 /* ZPixmap */, 0,
                        static_cast<char*>(ram_buf), static_cast<unsigned int>(w), static_cast<unsigned int>(h), 32, pitch);
                    if (ximg) {
                        g_lnx.ximg    = ximg;
                        g_lnx.use_shm = false;
                        g_st.lfb          = nullptr;
                        g_st.backbuf      = static_cast<uint8_t*>(ram_buf);
                        g_st.width        = w;
                        g_st.height       = h;
                        g_st.pitch        = ximg->bytes_per_line;
                        g_st.attached     = false;
                        g_st.owns_backbuf = true;
                        g_st.is_open      = true;
                        if (g_lnx.pXSync) g_lnx.pXSync(dpy, 0);
                        return true;
                    }
                    free(ram_buf);
                }
            }
            if (g_lnx.pXCloseDisplay) g_lnx.pXCloseDisplay(dpy);
            g_lnx.dpy = nullptr;
        }
    }

    // Automatic /dev/fb0 fallback when DISPLAY is unset or X11 unavailable
    return init_fb0_fallback(w, h);
}

static void platform_present_rect(int32_t rx, int32_t ry, int32_t rw, int32_t rh, bool use_dirty_rows) {
    if (g_st.lfb) {
        stream_lfb_rect(rx, ry, rw, rh, use_dirty_rows);
    }
    if (g_lnx.dpy && g_lnx.win && g_lnx.gc && g_lnx.ximg) {
        pump_x11_events();
        if (g_lnx.use_shm && g_lnx.pXShmPutImage) {
            g_lnx.pXShmPutImage(
                g_lnx.dpy, g_lnx.win, g_lnx.gc, g_lnx.ximg,
                rx, ry, rx, ry,
                static_cast<unsigned int>(rw), static_cast<unsigned int>(rh), 0);
        } else if (g_lnx.pXPutImage) {
            g_lnx.pXPutImage(
                g_lnx.dpy, g_lnx.win, g_lnx.gc, g_lnx.ximg,
                rx, ry, rx, ry,
                static_cast<unsigned int>(rw), static_cast<unsigned int>(rh));
        }
        if (g_lnx.pXFlush) g_lnx.pXFlush(g_lnx.dpy);
    }
}

static bool platform_grab_desktop(void* dst_ptr, int32_t x, int32_t y, int32_t w, int32_t h) {
    uint32_t* dst = static_cast<uint32_t*>(dst_ptr);
    if (load_x11_libs()) {
        if (!g_lnx.cap_dpy) {
            g_lnx.cap_dpy = g_lnx.pXOpenDisplay(nullptr);
        }
        if (g_lnx.cap_dpy) {
            int scr = g_lnx.pXDefaultScreen(g_lnx.cap_dpy);
            unsigned long root = g_lnx.pXRootWindow(g_lnx.cap_dpy, scr);
            GrassXWindowAttributes attrs = {};
            if (g_lnx.pXGetWindowAttributes && g_lnx.pXGetWindowAttributes(g_lnx.cap_dpy, root, &attrs)) {
                int32_t rw = attrs.width;
                int32_t rh = attrs.height;
                if (!g_lnx.cap_ximg || w > g_lnx.cap_w || h > g_lnx.cap_h) {
                    if (g_lnx.cap_shm && g_lnx.pXShmDetach) {
                        g_lnx.pXShmDetach(g_lnx.cap_dpy, &g_lnx.cap_shm_info);
                        if (g_lnx.pXSync) g_lnx.pXSync(g_lnx.cap_dpy, 0);
                    }
                    if (g_lnx.cap_ximg && g_lnx.cap_ximg->f.destroy_image) {
                        g_lnx.cap_ximg->f.destroy_image(g_lnx.cap_ximg);
                        g_lnx.cap_ximg = nullptr;
                    }
                    if (g_lnx.cap_shm && g_lnx.cap_shm_info.shmaddr && g_lnx.cap_shm_info.shmaddr != reinterpret_cast<char*>(-1)) {
                        shmdt(g_lnx.cap_shm_info.shmaddr);
                        g_lnx.cap_shm_info.shmaddr = nullptr;
                    }
                    g_lnx.cap_shm = false;
                    int32_t alloc_w = (w > g_lnx.cap_w) ? w : g_lnx.cap_w;
                    int32_t alloc_h = (h > g_lnx.cap_h) ? h : g_lnx.cap_h;
                    void* vis = g_lnx.pXDefaultVisual(g_lnx.cap_dpy, scr);
                    int depth = g_lnx.pXDefaultDepth(g_lnx.cap_dpy, scr);

                    if (g_lnx.pXShmQueryExtension && g_lnx.pXShmCreateImage &&
                        g_lnx.pXShmAttach && g_lnx.pXShmGetImage &&
                        g_lnx.pXShmQueryExtension(g_lnx.cap_dpy)) {
                        GrassXImage* ximg = g_lnx.pXShmCreateImage(
                            g_lnx.cap_dpy, vis, static_cast<unsigned int>(depth), 2 /* ZPixmap */,
                            nullptr, &g_lnx.cap_shm_info, static_cast<unsigned int>(alloc_w), static_cast<unsigned int>(alloc_h));
                        if (ximg) {
                            size_t shm_bytes = static_cast<size_t>(ximg->bytes_per_line) * static_cast<size_t>(alloc_h);
                            int shmid = shmget(IPC_PRIVATE, shm_bytes, IPC_CREAT | 0600);
                            if (shmid >= 0) {
                                char* addr = static_cast<char*>(shmat(shmid, nullptr, 0));
                                shmctl(shmid, IPC_RMID, nullptr);
                                if (addr && addr != reinterpret_cast<char*>(-1)) {
                                    g_lnx.cap_shm_info.shmid    = shmid;
                                    g_lnx.cap_shm_info.shmaddr  = addr;
                                    g_lnx.cap_shm_info.readOnly = 0;
                                    ximg->data                  = addr;
                                    if (g_lnx.pXShmAttach(g_lnx.cap_dpy, &g_lnx.cap_shm_info)) {
                                        if (g_lnx.pXSync) g_lnx.pXSync(g_lnx.cap_dpy, 0);
                                        g_lnx.cap_ximg = ximg;
                                        g_lnx.cap_shm  = true;
                                        g_lnx.cap_w    = alloc_w;
                                        g_lnx.cap_h    = alloc_h;
                                    } else {
                                        shmdt(addr);
                                    }
                                }
                            }
                            if (!g_lnx.cap_shm && ximg->f.destroy_image) ximg->f.destroy_image(ximg);
                        }
                    }

                    if (!g_lnx.cap_ximg) {
                        void* buf = malloc(static_cast<size_t>(alloc_w) * static_cast<size_t>(alloc_h) * 4u);
                        if (buf) {
                            g_lnx.cap_ximg = g_lnx.pXCreateImage(
                                g_lnx.cap_dpy, vis, static_cast<unsigned int>(depth), 2, 0,
                                static_cast<char*>(buf), static_cast<unsigned int>(alloc_w), static_cast<unsigned int>(alloc_h), 32, alloc_w * 4);
                            if (g_lnx.cap_ximg) {
                                g_lnx.cap_w = alloc_w;
                                g_lnx.cap_h = alloc_h;
                            } else {
                                free(buf);
                            }
                        }
                    }
                }

                if (g_lnx.cap_ximg) {
                    int32_t sx0 = (x < 0) ? 0 : x;
                    int32_t sy0 = (y < 0) ? 0 : y;
                    int32_t sx1 = (x + w > rw) ? rw : (x + w);
                    int32_t sy1 = (y + h > rh) ? rh : (y + h);
                    int32_t cw = sx1 - sx0;
                    int32_t ch = sy1 - sy0;
                    if (sx0 > x || sy0 > y || cw < w || ch < h) {
                        fast_fill_u32(dst, static_cast<size_t>(w) * static_cast<size_t>(h), 0);
                    }
                    if (cw > 0 && ch > 0) {
                        bool ok = false;
                        if (g_lnx.cap_shm && g_lnx.pXShmGetImage && cw == g_lnx.cap_w && ch == g_lnx.cap_h) {
                            ok = (g_lnx.pXShmGetImage(g_lnx.cap_dpy, root, g_lnx.cap_ximg, sx0, sy0, ~0UL) != 0);
                        } else if (g_lnx.pXGetSubImage) {
                            ok = (g_lnx.pXGetSubImage(g_lnx.cap_dpy, root, sx0, sy0, static_cast<unsigned int>(cw), static_cast<unsigned int>(ch), ~0UL, 2, g_lnx.cap_ximg, 0, 0) != nullptr);
                        }
                        if (ok) {
                            const int32_t dx_off = sx0 - x;
                            const int32_t dy_off = sy0 - y;
                            for (int32_t row = 0; row < ch; ++row) {
                                const uint32_t* srow = reinterpret_cast<const uint32_t*>(g_lnx.cap_ximg->data + static_cast<size_t>(row) * static_cast<size_t>(g_lnx.cap_ximg->bytes_per_line));
                                uint32_t* drow = dst + static_cast<size_t>(dy_off + row) * static_cast<size_t>(w) + dx_off;
                                fast_copy_u32(drow, srow, static_cast<size_t>(cw));
                            }
                            return true;
                        }
                    }
                }
            }
        }
    }

    // Raw TTY /dev/fb0 capture fallback
    int fd = ::open("/dev/fb0", O_RDONLY);
    if (fd >= 0) {
        struct fb_var_screeninfo vinfo = {};
        struct fb_fix_screeninfo finfo = {};
        if (ioctl(fd, FBIOGET_VSCREENINFO, &vinfo) >= 0 &&
            ioctl(fd, FBIOGET_FSCREENINFO, &finfo) >= 0 &&
            vinfo.bits_per_pixel == 32 && finfo.smem_len > 0) {
            void* map = mmap(nullptr, finfo.smem_len, PROT_READ, MAP_SHARED, fd, 0);
            if (map != MAP_FAILED) {
                int32_t fw = static_cast<int32_t>(vinfo.xres);
                int32_t fh = static_cast<int32_t>(vinfo.yres);
                int32_t sx0 = (x < 0) ? 0 : x;
                int32_t sy0 = (y < 0) ? 0 : y;
                int32_t sx1 = (x + w > fw) ? fw : (x + w);
                int32_t sy1 = (y + h > fh) ? fh : (y + h);
                int32_t cw = sx1 - sx0;
                int32_t ch = sy1 - sy0;
                if (sx0 > x || sy0 > y || cw < w || ch < h) {
                    fast_fill_u32(dst, static_cast<size_t>(w) * static_cast<size_t>(h), 0);
                }
                if (cw > 0 && ch > 0) {
                    const uint8_t* fbase = static_cast<const uint8_t*>(map);
                    const int32_t dx_off = sx0 - x;
                    const int32_t dy_off = sy0 - y;
                    for (int32_t row = 0; row < ch; ++row) {
                        const uint32_t* srow = reinterpret_cast<const uint32_t*>(fbase + static_cast<size_t>(sy0 + row) * finfo.line_length) + sx0;
                        uint32_t* drow = dst + static_cast<size_t>(dy_off + row) * static_cast<size_t>(w) + dx_off;
                        fast_copy_u32(drow, srow, static_cast<size_t>(cw));
                    }
                }
                munmap(map, finfo.smem_len);
                ::close(fd);
                return true;
            }
        }
        ::close(fd);
    }
    return false;
}

static bool platform_is_open() {
    if (g_lnx.dpy) pump_x11_events();
    return g_st.is_open;
}

static void platform_close() {
    release_linux_window();
    release_linux_capture();
    if (g_st.owns_backbuf && g_st.backbuf) {
        free(g_st.backbuf);
    }
    g_st.lfb          = nullptr;
    g_st.backbuf      = nullptr;
    g_st.width        = 0;
    g_st.height       = 0;
    g_st.pitch        = 0;
    g_st.attached     = false;
    g_st.owns_backbuf = false;
    g_st.is_open      = false;
    reset_dirty();
}

#endif

// =============================================================================
// 5. Public Cross-Platform Display Pipeline
// =============================================================================

bool init(int32_t w, int32_t h, const char* title) {
    if (w <= 0 || h <= 0) return false;
#if defined(GRASS_FREESTANDING)
    (void)w; (void)h; (void)title;
    return platform_init(w, h, title);
#else
    if (g_st.is_open || g_st.attached || g_st.backbuf) {
        close();
    }
    reset_dirty();
    if (!platform_init(w, h, title)) {
        return false;
    }
    mark_dirty(0, 0, g_st.width, g_st.height);
    return true;
#endif
}

bool attach(void* lfb_addr, void* backbuf_addr, int32_t w, int32_t h, int32_t pitch) {
    if (w <= 0 || h <= 0) return false;
#if defined(GRASS_FREESTANDING)
    if (!backbuf_addr) return false;
#else
    if (g_st.is_open || g_st.attached || g_st.backbuf) {
        close();
    }
    if (!backbuf_addr) {
        if (!lfb_addr) return false;
        int32_t p = (pitch >= w * 4) ? pitch : (w * 4);
        backbuf_addr = malloc(static_cast<size_t>(p) * static_cast<size_t>(h));
        if (!backbuf_addr) return false;
        g_st.owns_backbuf = true;
    } else {
        g_st.owns_backbuf = false;
    }
#endif
    int32_t final_pitch = (pitch >= w * 4) ? pitch : (w * 4);
    g_st.lfb      = static_cast<uint8_t*>(lfb_addr);
    g_st.backbuf  = static_cast<uint8_t*>(backbuf_addr);
    g_st.width    = w;
    g_st.height   = h;
    g_st.pitch    = final_pitch;
    g_st.attached = true;
    g_st.is_open  = true;
    reset_dirty();
    mark_dirty(0, 0, w, h);
    return true;
}

int32_t width() {
    return g_st.width;
}

int32_t height() {
    return g_st.height;
}

uint32_t rgb(int32_t r, int32_t g, int32_t b) {
    uint32_t ur = static_cast<uint32_t>(r) & 0xFFu;
    uint32_t ug = static_cast<uint32_t>(g) & 0xFFu;
    uint32_t ub = static_cast<uint32_t>(b) & 0xFFu;
    return 0xFF000000u | (ur << 16) | (ug << 8) | ub;
}

uint32_t rgba(int32_t r, int32_t g, int32_t b, int32_t a) {
    uint32_t ua = static_cast<uint32_t>(a) & 0xFFu;
    uint32_t ur = static_cast<uint32_t>(r) & 0xFFu;
    uint32_t ug = static_cast<uint32_t>(g) & 0xFFu;
    uint32_t ub = static_cast<uint32_t>(b) & 0xFFu;
    return (ua << 24) | (ur << 16) | (ug << 8) | ub;
}

void clear(uint32_t color) {
    if (!g_st.backbuf || g_st.width <= 0 || g_st.height <= 0) return;
    if (g_st.pitch == g_st.width * 4) {
        fast_fill_u32(
            reinterpret_cast<uint32_t*>(g_st.backbuf),
            static_cast<size_t>(g_st.width) * static_cast<size_t>(g_st.height),
            color);
    } else {
        for (int32_t y = 0; y < g_st.height; ++y) {
            uint32_t* row = reinterpret_cast<uint32_t*>(g_st.backbuf + static_cast<size_t>(y) * static_cast<size_t>(g_st.pitch));
            fast_fill_u32(row, static_cast<size_t>(g_st.width), color);
        }
    }
    mark_dirty(0, 0, g_st.width, g_st.height);
}

void pixel(int32_t x, int32_t y, uint32_t color) {
    if (!g_st.backbuf) return;
    if (static_cast<uint32_t>(x) >= static_cast<uint32_t>(g_st.width) ||
        static_cast<uint32_t>(y) >= static_cast<uint32_t>(g_st.height)) {
        return;
    }
    uint32_t* row = reinterpret_cast<uint32_t*>(g_st.backbuf + static_cast<size_t>(y) * static_cast<size_t>(g_st.pitch));
    row[x] = color;
    mark_dirty(x, y, x + 1, y + 1);
}

uint32_t get_pixel(int32_t x, int32_t y) {
    // Strictly reads from cached RAM backbuf (never MMIO LFB)
    if (!g_st.backbuf) return 0;
    if (static_cast<uint32_t>(x) >= static_cast<uint32_t>(g_st.width) ||
        static_cast<uint32_t>(y) >= static_cast<uint32_t>(g_st.height)) {
        return 0;
    }
    const uint32_t* row = reinterpret_cast<const uint32_t*>(g_st.backbuf + static_cast<size_t>(y) * static_cast<size_t>(g_st.pitch));
    return row[x];
}

void rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
    if (!g_st.backbuf || w <= 0 || h <= 0) return;
    int32_t x0 = (x < 0) ? 0 : x;
    int32_t y0 = (y < 0) ? 0 : y;
    int32_t x1 = (x + w > g_st.width) ? g_st.width : (x + w);
    int32_t y1 = (y + h > g_st.height) ? g_st.height : (y + h);
    if (x0 >= x1 || y0 >= y1) return;

    int32_t cw = x1 - x0;
    int32_t ch = y1 - y0;
    if (x0 == 0 && cw == g_st.width && g_st.pitch == g_st.width * 4) {
        uint32_t* dst = reinterpret_cast<uint32_t*>(g_st.backbuf + static_cast<size_t>(y0) * static_cast<size_t>(g_st.pitch));
        fast_fill_u32(dst, static_cast<size_t>(cw) * static_cast<size_t>(ch), color);
    } else {
        for (int32_t ry = y0; ry < y1; ++ry) {
            uint32_t* row = reinterpret_cast<uint32_t*>(g_st.backbuf + static_cast<size_t>(ry) * static_cast<size_t>(g_st.pitch)) + x0;
            fast_fill_u32(row, static_cast<size_t>(cw), color);
        }
    }
    mark_dirty(x0, y0, x1, y1);
}

void box(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
    if (!g_st.backbuf || w <= 0 || h <= 0) return;
    if (w == 1 && h == 1) {
        pixel(x, y, color);
        return;
    }

    int32_t x_left   = x;
    int32_t x_right  = x + w - 1;
    int32_t y_top    = y;
    int32_t y_bottom = y + h - 1;

    int32_t hx0 = (x_left < 0) ? 0 : x_left;
    int32_t hx1 = (x_right >= g_st.width) ? (g_st.width - 1) : x_right;
    if (hx0 <= hx1) {
        size_t span = static_cast<size_t>(hx1 - hx0 + 1);
        if (y_top >= 0 && y_top < g_st.height) {
            uint32_t* rtop = reinterpret_cast<uint32_t*>(g_st.backbuf + static_cast<size_t>(y_top) * static_cast<size_t>(g_st.pitch)) + hx0;
            fast_fill_u32(rtop, span, color);
        }
        if (y_bottom != y_top && y_bottom >= 0 && y_bottom < g_st.height) {
            uint32_t* rbot = reinterpret_cast<uint32_t*>(g_st.backbuf + static_cast<size_t>(y_bottom) * static_cast<size_t>(g_st.pitch)) + hx0;
            fast_fill_u32(rbot, span, color);
        }
    }

    int32_t vy0 = (y_top + 1 < 0) ? 0 : (y_top + 1);
    int32_t vy1 = (y_bottom - 1 >= g_st.height) ? (g_st.height - 1) : (y_bottom - 1);
    if (vy0 <= vy1) {
        bool draw_l = (x_left >= 0 && x_left < g_st.width);
        bool draw_r = (x_right != x_left && x_right >= 0 && x_right < g_st.width);
        if (draw_l || draw_r) {
            for (int32_t ry = vy0; ry <= vy1; ++ry) {
                uint32_t* row = reinterpret_cast<uint32_t*>(g_st.backbuf + static_cast<size_t>(ry) * static_cast<size_t>(g_st.pitch));
                if (draw_l) row[x_left] = color;
                if (draw_r) row[x_right] = color;
            }
        }
    }

    mark_dirty(x, y, x + w, y + h);
}

void line(int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t color) {
    if (!g_st.backbuf || g_st.width <= 0 || g_st.height <= 0) return;

    // Fast horizontal line
    if (y1 == y2) {
        if (y1 < 0 || y1 >= g_st.height) return;
        int32_t lx0 = (x1 < x2) ? x1 : x2;
        int32_t lx1 = (x1 < x2) ? x2 : x1;
        if (lx0 < 0) lx0 = 0;
        if (lx1 >= g_st.width) lx1 = g_st.width - 1;
        if (lx0 > lx1) return;
        uint32_t* row = reinterpret_cast<uint32_t*>(g_st.backbuf + static_cast<size_t>(y1) * static_cast<size_t>(g_st.pitch)) + lx0;
        fast_fill_u32(row, static_cast<size_t>(lx1 - lx0 + 1), color);
        mark_dirty(lx0, y1, lx1 + 1, y1 + 1);
        return;
    }

    // Fast vertical line
    if (x1 == x2) {
        if (x1 < 0 || x1 >= g_st.width) return;
        int32_t ly0 = (y1 < y2) ? y1 : y2;
        int32_t ly1 = (y1 < y2) ? y2 : y1;
        if (ly0 < 0) ly0 = 0;
        if (ly1 >= g_st.height) ly1 = g_st.height - 1;
        if (ly0 > ly1) return;
        for (int32_t ry = ly0; ry <= ly1; ++ry) {
            uint32_t* row = reinterpret_cast<uint32_t*>(g_st.backbuf + static_cast<size_t>(ry) * static_cast<size_t>(g_st.pitch));
            row[x1] = color;
        }
        mark_dirty(x1, ly0, x1 + 1, ly1 + 1);
        return;
    }

    // Bresenham's line algorithm
    int32_t min_x = (x1 < x2) ? x1 : x2;
    int32_t max_x = (x1 > x2) ? x1 : x2;
    int32_t min_y = (y1 < y2) ? y1 : y2;
    int32_t max_y = (y1 > y2) ? y1 : y2;
    if (max_x < 0 || min_x >= g_st.width || max_y < 0 || min_y >= g_st.height) return;

    int32_t dx = max_x - min_x;
    int32_t dy = -(max_y - min_y);
    int32_t sx = (x1 < x2) ? 1 : -1;
    int32_t sy = (y1 < y2) ? 1 : -1;
    int32_t err = dx + dy;

    int32_t cx = x1;
    int32_t cy = y1;
    while (true) {
        if (static_cast<uint32_t>(cx) < static_cast<uint32_t>(g_st.width) &&
            static_cast<uint32_t>(cy) < static_cast<uint32_t>(g_st.height)) {
            uint32_t* row = reinterpret_cast<uint32_t*>(g_st.backbuf + static_cast<size_t>(cy) * static_cast<size_t>(g_st.pitch));
            row[cx] = color;
        }
        if (cx == x2 && cy == y2) break;
        int32_t e2 = 2 * err;
        if (e2 >= dy) { err += dy; cx += sx; }
        if (e2 <= dx) { err += dx; cy += sy; }
    }
    mark_dirty(min_x, min_y, max_x + 1, max_y + 1);
}

void text(int32_t x, int32_t y, const char* str, uint32_t color) {
    if (!g_st.backbuf || !str || g_st.width <= 0 || g_st.height <= 0) return;

    int32_t cur_x = x;
    int32_t cur_y = y;
    int32_t min_x = g_st.width, min_y = g_st.height;
    int32_t max_x = 0, max_y = 0;

    const char* p = str;
    while (*p != '\0') {
        uint32_t cp = next_utf8_codepoint(p);
        if (cp == 0) break;
        if (cp == '\n') {
            cur_x = x;
            cur_y += 8;
            continue;
        }
        if (cp == '\r') {
            cur_x = x;
            continue;
        }
        if (cp == '\t') {
            cur_x += 32;
            continue;
        }

        const uint8_t* glyph = lookup_glyph_8x8(cp);
        if (cur_x + 8 > 0 && cur_x < g_st.width && cur_y + 8 > 0 && cur_y < g_st.height) {
            int32_t gy0 = (cur_y < 0) ? -cur_y : 0;
            int32_t gy1 = (cur_y + 8 > g_st.height) ? (g_st.height - cur_y) : 8;
            int32_t gx0 = (cur_x < 0) ? -cur_x : 0;
            int32_t gx1 = (cur_x + 8 > g_st.width) ? (g_st.width - cur_x) : 8;

            for (int32_t gy = gy0; gy < gy1; ++gy) {
                uint8_t bits = glyph[gy];
                if (bits == 0) continue;
                uint32_t* row = reinterpret_cast<uint32_t*>(
                    g_st.backbuf + static_cast<size_t>(cur_y + gy) * static_cast<size_t>(g_st.pitch)) + cur_x;
                for (int32_t gx = gx0; gx < gx1; ++gx) {
                    if (bits & (0x80u >> gx)) {
                        row[gx] = color;
                    }
                }
            }
            if (cur_x + gx0 < min_x) min_x = cur_x + gx0;
            if (cur_y + gy0 < min_y) min_y = cur_y + gy0;
            if (cur_x + gx1 > max_x) max_x = cur_x + gx1;
            if (cur_y + gy1 > max_y) max_y = cur_y + gy1;
        }
        cur_x += 8;
    }

    if (min_x < max_x && min_y < max_y) {
        mark_dirty(min_x, min_y, max_x, max_y);
    }
}

bool blit(const void* src_ptr, int32_t x, int32_t y, int32_t w, int32_t h) {
    if (!g_st.backbuf || !src_ptr || w <= 0 || h <= 0) return false;

    int32_t x0 = (x < 0) ? 0 : x;
    int32_t y0 = (y < 0) ? 0 : y;
    int32_t x1 = (x + w > g_st.width) ? g_st.width : (x + w);
    int32_t y1 = (y + h > g_st.height) ? g_st.height : (y + h);
    if (x0 >= x1 || y0 >= y1) return true;

    int32_t cw = x1 - x0;
    int32_t sx_off = x0 - x;
    int32_t sy_off = y0 - y;
    const uint32_t* src_u32 = static_cast<const uint32_t*>(src_ptr);

    if (x0 == 0 && cw == g_st.width && w == g_st.width && g_st.pitch == g_st.width * 4) {
        uint32_t* dst = reinterpret_cast<uint32_t*>(g_st.backbuf + static_cast<size_t>(y0) * static_cast<size_t>(g_st.pitch));
        const uint32_t* src = src_u32 + static_cast<size_t>(sy_off) * static_cast<size_t>(w);
        fast_copy_u32(dst, src, static_cast<size_t>(cw) * static_cast<size_t>(y1 - y0));
    } else {
        for (int32_t ry = y0; ry < y1; ++ry) {
            uint32_t* drow = reinterpret_cast<uint32_t*>(g_st.backbuf + static_cast<size_t>(ry) * static_cast<size_t>(g_st.pitch)) + x0;
            const uint32_t* srow = src_u32 + static_cast<size_t>(sy_off + (ry - y0)) * static_cast<size_t>(w) + sx_off;
            fast_copy_u32(drow, srow, static_cast<size_t>(cw));
        }
    }
    mark_dirty(x0, y0, x1, y1);
    return true;
}

bool grab(void* dst_ptr, int32_t x, int32_t y, int32_t w, int32_t h) {
    if (!dst_ptr || w <= 0 || h <= 0) return false;

    if (g_st.backbuf != nullptr && g_st.width > 0 && g_st.height > 0) {
        uint32_t* dst_u32 = static_cast<uint32_t*>(dst_ptr);
        int32_t sx0 = (x < 0) ? 0 : x;
        int32_t sy0 = (y < 0) ? 0 : y;
        int32_t sx1 = (x + w > g_st.width) ? g_st.width : (x + w);
        int32_t sy1 = (y + h > g_st.height) ? g_st.height : (y + h);
        int32_t cw = sx1 - sx0;
        int32_t ch = sy1 - sy0;

        if (sx0 > x || sy0 > y || cw < w || ch < h) {
            fast_fill_u32(dst_u32, static_cast<size_t>(w) * static_cast<size_t>(h), 0);
        }
        if (cw > 0 && ch > 0) {
            int32_t dx_off = sx0 - x;
            int32_t dy_off = sy0 - y;
            if (sx0 == 0 && dx_off == 0 && cw == w && w == g_st.width && g_st.pitch == g_st.width * 4) {
                const uint32_t* src = reinterpret_cast<const uint32_t*>(g_st.backbuf + static_cast<size_t>(sy0) * static_cast<size_t>(g_st.pitch));
                fast_copy_u32(dst_u32, src, static_cast<size_t>(cw) * static_cast<size_t>(ch));
            } else {
                for (int32_t row = 0; row < ch; ++row) {
                    const uint32_t* srow = reinterpret_cast<const uint32_t*>(
                        g_st.backbuf + static_cast<size_t>(sy0 + row) * static_cast<size_t>(g_st.pitch)) + sx0;
                    uint32_t* drow = dst_u32 + static_cast<size_t>(dy_off + row) * static_cast<size_t>(w) + dx_off;
                    fast_copy_u32(drow, srow, static_cast<size_t>(cw));
                }
            }
        }
        return true;
    }

    // Window not initialized -> capture desktop screen
    return platform_grab_desktop(dst_ptr, x, y, w, h);
}

void copy(int32_t src_x, int32_t src_y, int32_t dst_x, int32_t dst_y, int32_t w, int32_t h) {
    if (!g_st.backbuf || w <= 0 || h <= 0) return;

    if (src_x < 0) { int32_t d = -src_x; src_x += d; dst_x += d; w -= d; }
    if (dst_x < 0) { int32_t d = -dst_x; src_x += d; dst_x += d; w -= d; }
    if (src_y < 0) { int32_t d = -src_y; src_y += d; dst_y += d; h -= d; }
    if (dst_y < 0) { int32_t d = -dst_y; src_y += d; dst_y += d; h -= d; }

    int32_t max_src_w = g_st.width - src_x;
    int32_t max_dst_w = g_st.width - dst_x;
    int32_t max_src_h = g_st.height - src_y;
    int32_t max_dst_h = g_st.height - dst_y;
    if (w > max_src_w) w = max_src_w;
    if (w > max_dst_w) w = max_dst_w;
    if (h > max_src_h) h = max_src_h;
    if (h > max_dst_h) h = max_dst_h;
    if (w <= 0 || h <= 0) return;
    if (src_x == dst_x && src_y == dst_y) return;

    const size_t pitch = static_cast<size_t>(g_st.pitch);
    if (dst_y > src_y) {
        for (int32_t row = h - 1; row >= 0; --row) {
            const uint32_t* srow = reinterpret_cast<const uint32_t*>(g_st.backbuf + static_cast<size_t>(src_y + row) * pitch) + src_x;
            uint32_t* drow       = reinterpret_cast<uint32_t*>(g_st.backbuf + static_cast<size_t>(dst_y + row) * pitch) + dst_x;
            fast_move_u32(drow, srow, static_cast<size_t>(w));
        }
    } else {
        for (int32_t row = 0; row < h; ++row) {
            const uint32_t* srow = reinterpret_cast<const uint32_t*>(g_st.backbuf + static_cast<size_t>(src_y + row) * pitch) + src_x;
            uint32_t* drow       = reinterpret_cast<uint32_t*>(g_st.backbuf + static_cast<size_t>(dst_y + row) * pitch) + dst_x;
            fast_move_u32(drow, srow, static_cast<size_t>(w));
        }
    }
    mark_dirty(dst_x, dst_y, dst_x + w, dst_y + h);
}

void show() {
    if (!g_st.backbuf) return;
    if (!g_st.dirty_any) {
#if defined(_WIN32) && !defined(GRASS_FREESTANDING)
        pump_win_messages();
#elif defined(__linux__) && !defined(GRASS_FREESTANDING)
        if (g_lnx.dpy) pump_x11_events();
#endif
        return;
    }
    int32_t rx = g_st.dirty_x0;
    int32_t ry = g_st.dirty_y0;
    int32_t rw = g_st.dirty_x1 - g_st.dirty_x0;
    int32_t rh = g_st.dirty_y1 - g_st.dirty_y0;
    if (rw > 0 && rh > 0) {
        platform_present_rect(rx, ry, rw, rh, true);
    }
    reset_dirty();
}

void show_rect(int32_t x, int32_t y, int32_t w, int32_t h) {
    if (!g_st.backbuf || w <= 0 || h <= 0) return;
    int32_t x0 = (x < 0) ? 0 : x;
    int32_t y0 = (y < 0) ? 0 : y;
    int32_t x1 = (x + w > g_st.width) ? g_st.width : (x + w);
    int32_t y1 = (y + h > g_st.height) ? g_st.height : (y + h);
    int32_t rw = x1 - x0;
    int32_t rh = y1 - y0;
    if (rw <= 0 || rh <= 0) return;

    platform_present_rect(x0, y0, rw, rh, false);
    if (g_st.dirty_any &&
        x0 <= g_st.dirty_x0 && y0 <= g_st.dirty_y0 &&
        x1 >= g_st.dirty_x1 && y1 >= g_st.dirty_y1) {
        reset_dirty();
    }
}

bool is_open() {
    return platform_is_open();
}

void close() {
    platform_close();
}

} // namespace GrassDisplay

// =============================================================================
// 6. C-ABI Entry Points (Freestanding & Direct C Linking)
// =============================================================================

#if defined(GRASS_FREESTANDING) || defined(GRASS_DISPLAY_C_EXPORTS)
extern "C" {

int64_t grass_display_init(int64_t w, int64_t h, const char* title) {
    return GrassDisplay::init(static_cast<int32_t>(w), static_cast<int32_t>(h), title) ? 1 : 0;
}
int64_t grass_display_attach(void* lfb_addr, void* backbuf_addr, int64_t w, int64_t h, int64_t pitch) {
    return GrassDisplay::attach(lfb_addr, backbuf_addr, static_cast<int32_t>(w), static_cast<int32_t>(h), static_cast<int32_t>(pitch)) ? 1 : 0;
}
int64_t grass_display_width(void) {
    return static_cast<int64_t>(GrassDisplay::width());
}
int64_t grass_display_height(void) {
    return static_cast<int64_t>(GrassDisplay::height());
}
uint64_t grass_display_rgb(int64_t r, int64_t g, int64_t b) {
    return static_cast<uint64_t>(GrassDisplay::rgb(static_cast<int32_t>(r), static_cast<int32_t>(g), static_cast<int32_t>(b)));
}
uint64_t grass_display_rgba(int64_t r, int64_t g, int64_t b, int64_t a) {
    return static_cast<uint64_t>(GrassDisplay::rgba(static_cast<int32_t>(r), static_cast<int32_t>(g), static_cast<int32_t>(b), static_cast<int32_t>(a)));
}
void grass_display_clear(uint64_t color) {
    GrassDisplay::clear(static_cast<uint32_t>(color));
}
void grass_display_pixel(int64_t x, int64_t y, uint64_t color) {
    GrassDisplay::pixel(static_cast<int32_t>(x), static_cast<int32_t>(y), static_cast<uint32_t>(color));
}
uint64_t grass_display_get_pixel(int64_t x, int64_t y) {
    return static_cast<uint64_t>(GrassDisplay::get_pixel(static_cast<int32_t>(x), static_cast<int32_t>(y)));
}
void grass_display_rect(int64_t x, int64_t y, int64_t w, int64_t h, uint64_t color) {
    GrassDisplay::rect(static_cast<int32_t>(x), static_cast<int32_t>(y), static_cast<int32_t>(w), static_cast<int32_t>(h), static_cast<uint32_t>(color));
}
void grass_display_box(int64_t x, int64_t y, int64_t w, int64_t h, uint64_t color) {
    GrassDisplay::box(static_cast<int32_t>(x), static_cast<int32_t>(y), static_cast<int32_t>(w), static_cast<int32_t>(h), static_cast<uint32_t>(color));
}
void grass_display_line(int64_t x1, int64_t y1, int64_t x2, int64_t y2, uint64_t color) {
    GrassDisplay::line(static_cast<int32_t>(x1), static_cast<int32_t>(y1), static_cast<int32_t>(x2), static_cast<int32_t>(y2), static_cast<uint32_t>(color));
}
void grass_display_text(int64_t x, int64_t y, const char* str, uint64_t color) {
    GrassDisplay::text(static_cast<int32_t>(x), static_cast<int32_t>(y), str, static_cast<uint32_t>(color));
}
int64_t grass_display_blit(const void* src_ptr, int64_t x, int64_t y, int64_t w, int64_t h) {
    return GrassDisplay::blit(src_ptr, static_cast<int32_t>(x), static_cast<int32_t>(y), static_cast<int32_t>(w), static_cast<int32_t>(h)) ? 1 : 0;
}
int64_t grass_display_grab(void* dst_ptr, int64_t x, int64_t y, int64_t w, int64_t h) {
    return GrassDisplay::grab(dst_ptr, static_cast<int32_t>(x), static_cast<int32_t>(y), static_cast<int32_t>(w), static_cast<int32_t>(h)) ? 1 : 0;
}
void grass_display_copy(int64_t src_x, int64_t src_y, int64_t dst_x, int64_t dst_y, int64_t w, int64_t h) {
    GrassDisplay::copy(static_cast<int32_t>(src_x), static_cast<int32_t>(src_y), static_cast<int32_t>(dst_x), static_cast<int32_t>(dst_y), static_cast<int32_t>(w), static_cast<int32_t>(h));
}
void grass_display_show(void) {
    GrassDisplay::show();
}
void grass_display_show_rect(int64_t x, int64_t y, int64_t w, int64_t h) {
    GrassDisplay::show_rect(static_cast<int32_t>(x), static_cast<int32_t>(y), static_cast<int32_t>(w), static_cast<int32_t>(h));
}
int64_t grass_display_open(void) {
    return GrassDisplay::is_open() ? 1 : 0;
}
void grass_display_close(void) {
    GrassDisplay::close();
}

} // extern "C"
#endif
