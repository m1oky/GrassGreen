#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct GrassMultibootInfo {
    uint64_t fb_addr;
    uint32_t fb_width;
    uint32_t fb_height;
    uint32_t fb_pitch;
    uint8_t  fb_bpp;
    uint8_t  pad[3];
    uint64_t mem_kb;
} GrassMultibootInfo;

extern GrassMultibootInfo grass_multiboot_info;
extern uint64_t rwqos_selftest(uint64_t lfb_addr, uint64_t backbuf_addr, int64_t w, int64_t h, int64_t pitch, uint64_t cpuid_out_ptr);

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
    const int64_t W = 256, H = 128, PITCH = W * 4;
    uint32_t* lfb = (uint32_t*)alloc_aligned64((size_t)PITCH * H);
    uint32_t* backbuf = (uint32_t*)alloc_aligned64((size_t)PITCH * H);
    uint32_t cpuid_regs[4] = {0, 0, 0, 0};

    for (int64_t i = 0; i < W * H; ++i) {
        lfb[i] = 0xDEADBEEFU;
        backbuf[i] = 0;
    }

    // Override Multiboot info dynamically as C bootloader stub would
    grass_multiboot_info.fb_addr   = (uint64_t)(uintptr_t)lfb;
    grass_multiboot_info.fb_width  = (uint32_t)W;
    grass_multiboot_info.fb_height = (uint32_t)H;
    grass_multiboot_info.fb_pitch  = (uint32_t)PITCH;
    grass_multiboot_info.fb_bpp    = 32;
    grass_multiboot_info.mem_kb    = 524288ULL; // 512 MB

    uint64_t rc = rwqos_selftest((uint64_t)(uintptr_t)lfb, (uint64_t)(uintptr_t)backbuf, W, H, PITCH, (uint64_t)(uintptr_t)cpuid_regs);
    if (rc != 0) {
        fprintf(stderr, "rwqos_selftest failed: %llu\n", (unsigned long long)rc);
        return (int)rc;
    }
    if (cpuid_regs[0] == 0) {
        fprintf(stderr, "cpuid leaf 0 returned max_leaf=0\n");
        return 21;
    }
    if (lfb[10 * W + 10] != 0xFF00DC6EU || lfb[0] != 0xFF102030U) {
        fprintf(stderr, "LFB verification failed: (0,0)=0x%08X (10,10)=0x%08X\n",
                lfb[0], lfb[10 * W + 10]);
        return 22;
    }
    char vendor[13];
    memcpy(vendor + 0, &cpuid_regs[1], 4);
    memcpy(vendor + 4, &cpuid_regs[3], 4);
    memcpy(vendor + 8, &cpuid_regs[2], 4);
    vendor[12] = '\0';
    printf("PASS: test_v5_os_sys (vendor=%s, mb=%ux%ux%u mem=%lluKB, LFB+page_alloc OK)\n",
           vendor,
           grass_multiboot_info.fb_width,
           grass_multiboot_info.fb_height,
           grass_multiboot_info.fb_bpp,
           (unsigned long long)grass_multiboot_info.mem_kb);

    free_aligned64(lfb);
    free_aligned64(backbuf);
    return 0;
}
