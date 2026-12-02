#ifndef GRASS_DISPLAY_H
#define GRASS_DISPLAY_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus

namespace GrassDisplay {

    // Initialization & attachment
    bool init(int32_t w, int32_t h, const char* title);
    bool attach(void* lfb_addr, void* backbuf_addr, int32_t w, int32_t h, int32_t pitch);

    // Dimensions & color packing
    int32_t width();
    int32_t height();
    uint32_t rgb(int32_t r, int32_t g, int32_t b);
    uint32_t rgba(int32_t r, int32_t g, int32_t b, int32_t a);

    // Fast drawing & reading (all reads operate strictly on RAM backbuf)
    void clear(uint32_t color);
    void pixel(int32_t x, int32_t y, uint32_t color);
    uint32_t get_pixel(int32_t x, int32_t y);
    void rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color);
    void box(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color);
    void line(int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t color);
    void text(int32_t x, int32_t y, const char* str, uint32_t color);

    // Fast block transfers
    bool blit(const void* src_ptr, int32_t x, int32_t y, int32_t w, int32_t h);
    bool grab(void* dst_ptr, int32_t x, int32_t y, int32_t w, int32_t h);
    void copy(int32_t src_x, int32_t src_y, int32_t dst_x, int32_t dst_y, int32_t w, int32_t h);

    // Frame presentation & lifecycle
    void show();
    void show_rect(int32_t x, int32_t y, int32_t w, int32_t h);
    bool is_open();
    void close();

} // namespace GrassDisplay

extern "C" {
#endif // __cplusplus

#if defined(GRASS_FREESTANDING) || defined(GRASS_DISPLAY_C_EXPORTS)
int64_t  grass_display_init(int64_t w, int64_t h, const char* title);
int64_t  grass_display_attach(void* lfb_addr, void* backbuf_addr, int64_t w, int64_t h, int64_t pitch);
int64_t  grass_display_width(void);
int64_t  grass_display_height(void);
uint64_t grass_display_rgb(int64_t r, int64_t g, int64_t b);
uint64_t grass_display_rgba(int64_t r, int64_t g, int64_t b, int64_t a);
void     grass_display_clear(uint64_t color);
void     grass_display_pixel(int64_t x, int64_t y, uint64_t color);
uint64_t grass_display_get_pixel(int64_t x, int64_t y);
void     grass_display_rect(int64_t x, int64_t y, int64_t w, int64_t h, uint64_t color);
void     grass_display_box(int64_t x, int64_t y, int64_t w, int64_t h, uint64_t color);
void     grass_display_line(int64_t x1, int64_t y1, int64_t x2, int64_t y2, uint64_t color);
void     grass_display_text(int64_t x, int64_t y, const char* str, uint64_t color);
int64_t  grass_display_blit(const void* src_ptr, int64_t x, int64_t y, int64_t w, int64_t h);
int64_t  grass_display_grab(void* dst_ptr, int64_t x, int64_t y, int64_t w, int64_t h);
void     grass_display_copy(int64_t src_x, int64_t src_y, int64_t dst_x, int64_t dst_y, int64_t w, int64_t h);
void     grass_display_show(void);
void     grass_display_show_rect(int64_t x, int64_t y, int64_t w, int64_t h);
int64_t  grass_display_open(void);
void     grass_display_close(void);
#endif

#ifdef __cplusplus
}
#endif

#endif // GRASS_DISPLAY_H
