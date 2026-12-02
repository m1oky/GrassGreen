#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static int g_custom_alloc_calls = 0;
static int g_custom_free_calls = 0;
static uint8_t g_kernel_heap[4096];
static size_t g_heap_off = 0;

// Strong definitions overriding the weak default bump allocator in freestanding .obj!
uint8_t* grass_alloc(size_t size) {
    g_custom_alloc_calls++;
    size_t aligned = (size + 15) & ~(size_t)15;
    if (g_heap_off + aligned > sizeof(g_kernel_heap)) return NULL;
    uint8_t* p = &g_kernel_heap[g_heap_off];
    g_heap_off += aligned;
    return p;
}

void grass_free(uint8_t* p) {
    (void)p;
    g_custom_free_calls++;
}

extern uint64_t kernel_main(uint64_t fake_mmio_addr, uint64_t do_ports);

int main(void) {
    uint32_t mmio_buf[4] = {0, 0, 0, 0};
    uint64_t res = kernel_main((uint64_t)(uintptr_t)mmio_buf, 0);
    if (res != 20) {
        fprintf(stderr, "kernel_main returned %llu, expected 20\n", (unsigned long long)res);
        return 1;
    }
    if (mmio_buf[0] != 0xDEADBEEFU || mmio_buf[1] != 0xCAFEBABEU) {
        fprintf(stderr, "volatile MMIO writes mismatch: 0x%x 0x%x\n", mmio_buf[0], mmio_buf[1]);
        return 2;
    }
    if (g_custom_alloc_calls < 1 || g_custom_free_calls < 1) {
        fprintf(stderr, "weak grass_alloc/grass_free NOT overridden! alloc=%d free=%d\n",
                g_custom_alloc_calls, g_custom_free_calls);
        return 3;
    }
    printf("Freestanding + weak grass_alloc override PASS: res=%llu alloc_calls=%d free_calls=%d\n",
           (unsigned long long)res, g_custom_alloc_calls, g_custom_free_calls);
    return 0;
}
