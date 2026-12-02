#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

extern uint64_t fs_display_test(
    uint64_t lfb_addr,
    uint64_t backbuf_addr,
    int64_t w,
    int64_t h,
    int64_t pitch,
    uint64_t grab_buf_addr,
    uint64_t blit_buf_addr);

static void* alloc_aligned64(size_t bytes) {
#if defined(_WIN32)
    return _aligned_malloc(bytes, 64);
#else
    void* p = NULL;
    if (posix_memalign(&p, 64, bytes) != 0) return NULL;
    return p;
#endif
}

static void free_aligned64(void* p) {
#if defined(_WIN32)
    _aligned_free(p);
#else
    free(p);
#endif
}

int main(void) {
    const int64_t W = 256;
    const int64_t H = 128;
    const int64_t PITCH = W * 4;
    const size_t fb_bytes = (size_t)PITCH * (size_t)H;

    uint32_t* lfb      = (uint32_t*)alloc_aligned64(fb_bytes);
    uint32_t* backbuf  = (uint32_t*)alloc_aligned64(fb_bytes);
    uint32_t* grab_buf = (uint32_t*)alloc_aligned64(40 * 20 * 4);
    uint32_t* blit_buf = (uint32_t*)alloc_aligned64(16 * 16 * 4);

    if (!lfb || !backbuf || !grab_buf || !blit_buf) {
        fprintf(stderr, "Allocation failed\n");
        return 100;
    }

    // Fill LFB with sentinel so any forbidden MMIO read is caught
    for (int64_t i = 0; i < W * H; ++i) {
        lfb[i] = 0xDEADBEEFU;
        backbuf[i] = 0;
    }
    const uint32_t grn = 0xFF00FF80U; // rgb(0, 255, 128)
    for (int i = 0; i < 16 * 16; ++i) {
        blit_buf[i] = grn;
    }

    uint64_t rc = fs_display_test(
        (uint64_t)(uintptr_t)lfb,
        (uint64_t)(uintptr_t)backbuf,
        W, H, PITCH,
        (uint64_t)(uintptr_t)grab_buf,
        (uint64_t)(uintptr_t)blit_buf);

    if (rc != 0) {
        fprintf(stderr, "fs_display_test failed with code %llu\n", (unsigned long long)rc);
        return (int)rc;
    }

    // Verify LFB received pixels via SSE2 streaming stores
    const uint32_t bg  = 0xFF0A141EU; // rgb(10, 20, 30)
    const uint32_t fg  = 0xFFFF6432U; // rgb(255, 100, 50)
    const uint32_t wht = 0xFFFFFFFFU;

    if (lfb[0] != wht) { // line(0,0,30,30,wht) overwrote (0,0)
        fprintf(stderr, "LFB(0,0) mismatch: 0x%08X != 0x%08X\n", lfb[0], wht);
        return 20;
    }
    if (lfb[1 * W + 10] != bg) {
        fprintf(stderr, "LFB(10,1) mismatch: 0x%08X != 0x%08X\n", lfb[1 * W + 10], bg);
        return 21;
    }
    if (lfb[12 * W + 12] != wht) {
        fprintf(stderr, "LFB(12,12) line mismatch: 0x%08X != 0x%08X\n", lfb[12 * W + 12], wht);
        return 22;
    }
    if (lfb[12 * W + 15] != fg) {
        fprintf(stderr, "LFB(15,12) rect mismatch: 0x%08X != 0x%08X\n", lfb[12 * W + 15], fg);
        return 27;
    }
    if (lfb[14 * W + 100] != fg || lfb[22 * W + 100] != grn) {
        fprintf(stderr, "LFB copy mismatch: 0x%08X / 0x%08X\n", lfb[14 * W + 100], lfb[22 * W + 100]);
        return 23;
    }
    if (lfb[10 * W + 150] != grn || lfb[25 * W + 165] != grn) {
        fprintf(stderr, "LFB blit mismatch\n");
        return 24;
    }
    // Check grab_buf captured rect(10,10,40,20) where (10,10) had line/rect pixels
    if (grab_buf[1 * 40 + 5] != fg) {
        fprintf(stderr, "grab_buf(5,1) mismatch: 0x%08X != 0x%08X\n", grab_buf[1 * 40 + 5], fg);
        return 25;
    }

    // Verify Cyrillic text drew at least some white pixels at y=45..52
    int text_pixels = 0;
    for (int y = 45; y < 53; ++y) {
        for (int x = 8; x < 120; ++x) {
            if (lfb[y * W + x] == wht) text_pixels++;
        }
    }
    if (text_pixels < 30) {
        fprintf(stderr, "Text pixels too few: %d\n", text_pixels);
        return 26;
    }

    free_aligned64(lfb);
    free_aligned64(backbuf);
    free_aligned64(grab_buf);
    free_aligned64(blit_buf);

    printf("PASS: test_display_fs (LFB+backbuf SSE2 streaming, text_pixels=%d)\n", text_pixels);
    return 0;
}
