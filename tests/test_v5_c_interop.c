#include <stdint.h>
#include <stdio.h>
#include <stddef.h>
#include <stdarg.h>
#include <string.h>

#pragma pack(push, 1)
typedef struct PackedHeader {
    uint8_t  magic;
    uint32_t flags;
    uint16_t count;
    uint64_t addr;
} PackedHeader;
#pragma pack(pop)

// Global linker symbol resolved via `extern "C" u64 c_linker_tag;`
uint64_t c_linker_tag = 0x1122334455667788ULL;

// C function called by GrassGreen via `extern "C"`
int32_t c_verify_and_update(PackedHeader* h, int32_t delta) {
    if (!h) return -1;
    if (h->magic != 0xAB) return -2;
    if (h->flags != 0x12345678U) return -3;
    if (h->count != 0x4242U) return -4;
    if (h->addr != 0xCAFEBABE12340000ULL) return -5;
    h->count += (uint16_t)delta;
    h->flags ^= 0x00FF00FFU;
    return (int32_t)sizeof(PackedHeader);
}

// Variadic C function called by GrassGreen via `extern "C" i32 c_sum_varargs(i32 n, ...);`
int32_t c_sum_varargs(int32_t count, ...) {
    va_list ap;
    va_start(ap, count);
    int32_t sum = 0;
    for (int32_t i = 0; i < count; ++i) {
        sum += va_arg(ap, int32_t);
    }
    va_end(ap);
    return sum;
}

// Functions exported by GrassGreen via `export "C"`
extern int64_t grass_process_header(PackedHeader* h, uint64_t* out_sizeof, uint64_t* out_tag);
extern int64_t grass_callback_varargs(int32_t a, int32_t b, int32_t c);

int main(void) {
    if (sizeof(PackedHeader) != 15) {
        fprintf(stderr, "C sizeof(PackedHeader) != 15: %zu\n", sizeof(PackedHeader));
        return 10;
    }
    PackedHeader hdr;
    hdr.magic = 0xAB;
    hdr.flags = 0x12345678U;
    hdr.count = 0x4242U;
    hdr.addr  = 0xCAFEBABE12340000ULL;

    uint64_t grass_sz = 0;
    uint64_t observed_tag = 0;
    int64_t rc = grass_process_header(&hdr, &grass_sz, &observed_tag);
    if (rc != 0) {
        fprintf(stderr, "grass_process_header failed: rc=%lld\n", (long long)rc);
        return 11;
    }
    if (grass_sz != 15) {
        fprintf(stderr, "grass sizeof(PackedHeader) mismatch: got %llu expected 15\n",
                (unsigned long long)grass_sz);
        return 12;
    }
    if (observed_tag != c_linker_tag) {
        fprintf(stderr, "extern \"C\" global mismatch: got 0x%llx\n",
                (unsigned long long)observed_tag);
        return 13;
    }
    if (hdr.count != (uint16_t)(0x4242U + 7) || hdr.flags != (0x12345678U ^ 0x00FF00FFU)) {
        fprintf(stderr, "C struct mutation check failed: count=0x%x flags=0x%x\n",
                hdr.count, hdr.flags);
        return 14;
    }

    int64_t vsum = grass_callback_varargs(10, 20, 30);
    if (vsum != 60) {
        fprintf(stderr, "variadic extern \"C\" failed: got %lld expected 60\n", (long long)vsum);
        return 15;
    }

    printf("C+GrassGreen interop PASS: sizeof=%llu tag=0x%llx count=0x%x vsum=%lld\n",
           (unsigned long long)grass_sz,
           (unsigned long long)observed_tag,
           hdr.count,
           (long long)vsum);
    return 0;
}
