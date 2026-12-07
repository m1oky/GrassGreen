/* GrassGreen Standalone Native Runtime (Zero Dependencies) */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>
#include <math.h>

#if defined(_WIN32)
#include <windows.h>
static LARGE_INTEGER g_perf_freq;
static LARGE_INTEGER g_perf_start;
static LARGE_INTEGER g_perf_stop;
static double g_elapsed_ms = 0.0;
static char g_conclus_buf[64];
static char g_date_buf[32];
static char g_time_buf[32];

void start_time(void) {
    QueryPerformanceFrequency(&g_perf_freq);
    QueryPerformanceCounter(&g_perf_start);
}

double stop_time(void) {
    QueryPerformanceCounter(&g_perf_stop);
    if (g_perf_freq.QuadPart != 0) {
        g_elapsed_ms = (double)(g_perf_stop.QuadPart - g_perf_start.QuadPart) * 1000.0 / (double)g_perf_freq.QuadPart;
    } else {
        g_elapsed_ms = 0.0;
    }
    return g_elapsed_ms;
}

const char* conclus_time(void) {
    snprintf(g_conclus_buf, sizeof(g_conclus_buf), "%.2f ms", g_elapsed_ms);
    return g_conclus_buf;
}

const char* get_date(void) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    snprintf(g_date_buf, sizeof(g_date_buf), "%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
    return g_date_buf;
}

const char* get_time_str(void) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    snprintf(g_time_buf, sizeof(g_time_buf), "%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
    return g_time_buf;
}
#else
#include <sys/time.h>
static struct timespec g_perf_start;
static struct timespec g_perf_stop;
static double g_elapsed_ms = 0.0;
static char g_conclus_buf[64];
static char g_date_buf[32];
static char g_time_buf[32];

void start_time(void) {
    clock_gettime(CLOCK_MONOTONIC, &g_perf_start);
}

double stop_time(void) {
    clock_gettime(CLOCK_MONOTONIC, &g_perf_stop);
    g_elapsed_ms = (g_perf_stop.tv_sec - g_perf_start.tv_sec) * 1000.0 +
                   (g_perf_stop.tv_nsec - g_perf_start.tv_nsec) / 1000000.0;
    return g_elapsed_ms;
}

const char* conclus_time(void) {
    snprintf(g_conclus_buf, sizeof(g_conclus_buf), "%.2f ms", g_elapsed_ms);
    return g_conclus_buf;
}

const char* get_date(void) {
    time_t t = time(NULL);
    struct tm* tm_info = localtime(&t);
    strftime(g_date_buf, sizeof(g_date_buf), "%Y-%m-%d", tm_info);
    return g_date_buf;
}

const char* get_time_str(void) {
    time_t t = time(NULL);
    struct tm* tm_info = localtime(&t);
    strftime(g_time_buf, sizeof(g_time_buf), "%H:%M:%S", tm_info);
    return g_time_buf;
}
#endif

void grass_print_int(int64_t v) {
    printf("%lld", (long long)v);
}

void grass_print_double(double v) {
    if (floor(v) == v && fabs(v) < 1e15) {
        printf("%lld", (long long)v);
    } else {
        printf("%g", v);
    }
}

void grass_print_str(const char* s) {
    if (s) fputs(s, stdout);
}

void grass_print_newline(void) {
    putchar('\n');
}

void grass_print_bool(int64_t b) {
    fputs(b ? "true" : "false", stdout);
}

void grass_print_ptr(uint64_t p) {
    printf("0x%llx", (unsigned long long)p);
}

const char* grass_str_concat(const char* a, const char* b) {
    size_t la = a ? strlen(a) : 0;
    size_t lb = b ? strlen(b) : 0;
    char* out = (char*)malloc(la + lb + 1);
    if (!out) return "";
    if (la > 0) memcpy(out, a, la);
    if (lb > 0) memcpy(out + la, b, lb);
    out[la + lb] = '\0';
    return out;
}

int64_t grass_str_eq(const char* a, const char* b) {
    if (a == b) return 1;
    if (!a || !b) return 0;
    return strcmp(a, b) == 0 ? 1 : 0;
}

/* FastMath implementations */
double discor(double x) {
    return (x >= 0.0) ? sqrt(x) : 0.0;
}

double lerp(double a, double b, double t) {
    return a + t * (b - a);
}

/* Dynamic Array Runtime */
typedef struct {
    int64_t* data;
    size_t size;
    size_t capacity;
} GrassDynArray;

void* grass_array_create(void) {
    GrassDynArray* arr = (GrassDynArray*)malloc(sizeof(GrassDynArray));
    if (!arr) return NULL;
    arr->size = 0;
    arr->capacity = 8;
    arr->data = (int64_t*)malloc(arr->capacity * sizeof(int64_t));
    return arr;
}

void grass_array_push(void* ptr, int64_t val) {
    GrassDynArray* arr = (GrassDynArray*)ptr;
    if (!arr) return;
    if (arr->size >= arr->capacity) {
        size_t new_cap = arr->capacity ? arr->capacity * 2 : 8;
        int64_t* new_data = (int64_t*)realloc(arr->data, new_cap * sizeof(int64_t));
        if (!new_data) return;
        arr->capacity = new_cap;
        arr->data = new_data;
    }
    arr->data[arr->size++] = val;
}

int64_t grass_array_get(void* ptr, int64_t idx) {
    GrassDynArray* arr = (GrassDynArray*)ptr;
    if (!arr || idx < 0 || (size_t)idx >= arr->size) return 0;
    return arr->data[idx];
}

void grass_array_set(void* ptr, int64_t idx, int64_t val) {
    GrassDynArray* arr = (GrassDynArray*)ptr;
    if (!arr || idx < 0 || (size_t)idx >= arr->size) return;
    arr->data[idx] = val;
}

int64_t grass_array_len(void* ptr) {
    GrassDynArray* arr = (GrassDynArray*)ptr;
    return arr ? (int64_t)arr->size : 0;
}

int64_t memory_alloc(int64_t size) {
    if (size <= 0 || (uint64_t)size > 0x7FFFFFFF0000ULL) return 0;
    void* p = calloc(1, (size_t)size);
    return (int64_t)(uintptr_t)p;
}

int64_t memory_free_block(int64_t block_addr) {
    if (block_addr == 0) return 0;
    free((void*)(uintptr_t)block_addr);
    return 1;
}

void gout_flush(void) { fflush(stdout); }

/* ========================================================================= */
/* Grass Native Crash Handler and Stack Trace Engine                         */
/* ========================================================================= */

#pragma pack(push, 1)
typedef struct {
    uint32_t code_start;
    uint32_t code_end;
    uint32_t file_offset;
    uint32_t func_offset;
    uint32_t line;
    uint32_t col;
} GrassDebugLineEntryC;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t entry_count;
    uint32_t strings_size;
    uint64_t text_base_rva;
    uint64_t text_size;
} GrassDebugHeaderC;
#pragma pack(pop)

/* Weak or exported reference to __grass_debug_table */
#if defined(_MSC_VER)
__declspec(selectany) const uint8_t __grass_debug_table[32] = { 0 };
#else
__attribute__((weak)) const uint8_t __grass_debug_table[32] = { 0 };
#endif

static const void* g_runtime_debug_table = (const void*)__grass_debug_table;

void grass_set_debug_table(const void* tbl) {
    g_runtime_debug_table = tbl;
}

static int grass_resolve_rip(const void* table_ptr, uint64_t rip, uintptr_t module_base,
                             const char** out_file, const char** out_func,
                             uint32_t* out_line, uint32_t* out_col) {
    if (!table_ptr) return 0;
    const GrassDebugHeaderC* hdr = (const GrassDebugHeaderC*)table_ptr;
    if (hdr->magic != 0x47524442 || hdr->version != 1) return 0;

    const GrassDebugLineEntryC* entries = (const GrassDebugLineEntryC*)((const uint8_t*)table_ptr + sizeof(GrassDebugHeaderC));
    const char* str_pool = (const char*)((const uint8_t*)entries + hdr->entry_count * sizeof(GrassDebugLineEntryC));

    uint64_t rip_rva = (rip >= (uint64_t)module_base) ? (rip - (uint64_t)module_base) : rip;
    if (rip_rva < hdr->text_base_rva || rip_rva >= hdr->text_base_rva + hdr->text_size) {
        return 0;
    }
    uint32_t offset = (uint32_t)(rip_rva - hdr->text_base_rva);

    for (uint32_t i = 0; i < hdr->entry_count; ++i) {
        if (offset >= entries[i].code_start && offset < entries[i].code_end) {
            *out_file = (entries[i].file_offset < hdr->strings_size) ? &str_pool[entries[i].file_offset] : "<unknown>";
            *out_func = (entries[i].func_offset < hdr->strings_size) ? &str_pool[entries[i].func_offset] : "<unknown>";
            *out_line = entries[i].line;
            *out_col = entries[i].col;
            return 1;
        }
    }
    return 0;
}

#if defined(_WIN32)
static int grass_c_is_valid_ptr(const void* ptr) {
    if (!ptr) return 0;
    uintptr_t addr = (uintptr_t)ptr;
    if (addr < 0x10000 || (addr & 7) != 0) return 0;
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery(ptr, &mbi, sizeof(mbi)) != sizeof(mbi)) return 0;
    if (mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
    return 1;
}

static LONG WINAPI grass_veh_handler(PEXCEPTION_POINTERS pExc) {
    DWORD code = pExc->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION &&
        code != EXCEPTION_INT_DIVIDE_BY_ZERO &&
        code != EXCEPTION_STACK_OVERFLOW &&
        code != EXCEPTION_ILLEGAL_INSTRUCTION &&
        code != EXCEPTION_ARRAY_BOUNDS_EXCEEDED) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    const char* reason = "Fatal Crash";
    if (code == EXCEPTION_ACCESS_VIOLATION) reason = "EXCEPTION_ACCESS_VIOLATION (Segmentation Fault)";
    else if (code == EXCEPTION_INT_DIVIDE_BY_ZERO) reason = "EXCEPTION_INT_DIVIDE_BY_ZERO (Divide By Zero)";
    else if (code == EXCEPTION_STACK_OVERFLOW) reason = "EXCEPTION_STACK_OVERFLOW (Stack Overflow)";
    else if (code == EXCEPTION_ILLEGAL_INSTRUCTION) reason = "EXCEPTION_ILLEGAL_INSTRUCTION (Illegal Instruction)";
    else if (code == EXCEPTION_ARRAY_BOUNDS_EXCEEDED) reason = "EXCEPTION_ARRAY_BOUNDS_EXCEEDED (Out of Bounds)";

    PCONTEXT ctx = pExc->ContextRecord;
    uint64_t rip = ctx->Rip;
    uint64_t rbp = ctx->Rbp;
    uintptr_t mod_base = (uintptr_t)GetModuleHandleA(NULL);

    fprintf(stderr, "\n================================================================================\n");
    fprintf(stderr, "GRASS NATIVE RUNTIME CRASH DETECTED\n");
    fprintf(stderr, "Reason: %s (Code: 0x%08X)\n", reason, (unsigned int)code);
    if (code == EXCEPTION_ACCESS_VIOLATION && pExc->ExceptionRecord->NumberParameters >= 2) {
        ULONG_PTR atype = pExc->ExceptionRecord->ExceptionInformation[0];
        ULONG_PTR taddr = pExc->ExceptionRecord->ExceptionInformation[1];
        fprintf(stderr, "Attempted to %s address: 0x%016llX\n",
                (atype == 0 ? "read from" : (atype == 1 ? "write to" : "execute")),
                (unsigned long long)taddr);
    }
    fprintf(stderr, "Faulting Instruction Pointer (RIP): 0x%016llX\n", (unsigned long long)rip);
    fprintf(stderr, "================================================================================\n");
    fprintf(stderr, "Grass Native Stack Trace:\n");

    for (int frame = 0; frame < 64; ++frame) {
        const char* f_name = NULL;
        const char* fn_name = NULL;
        uint32_t line = 0, col = 0;
        int ok = grass_resolve_rip(g_runtime_debug_table, rip, mod_base, &f_name, &fn_name, &line, &col);

        if (ok) {
            fprintf(stderr, "  #%-2d 0x%016llX in %s at %s:%u:%u\n",
                    frame, (unsigned long long)rip, fn_name, f_name, line, col);
        } else {
            fprintf(stderr, "  #%-2d 0x%016llX in <native code> (module+0x%llX)\n",
                    frame, (unsigned long long)rip, (unsigned long long)(rip - (uint64_t)mod_base));
        }

        if (!grass_c_is_valid_ptr((const void*)rbp)) break;

        const uint64_t* rbp_ptr = (const uint64_t*)rbp;
        uint64_t next_rbp = rbp_ptr[0];
        uint64_t ret_addr = rbp_ptr[1];
        if (ret_addr == 0 || next_rbp <= rbp) break;
        rip = ret_addr;
        rbp = next_rbp;
    }
    fprintf(stderr, "================================================================================\n\n");
    fflush(stderr);

    ExitProcess((UINT)code);
    return EXCEPTION_EXECUTE_HANDLER;
}

void grass_install_runtime_crash_handler(void) {
    AddVectoredExceptionHandler(1, grass_veh_handler);
}
#else
#include <signal.h>
#include <ucontext.h>
#include <unistd.h>

static void grass_posix_sigaction(int sig, siginfo_t* info, void* uctx) {
    const char* reason = "Fatal Signal";
    if (sig == SIGSEGV) reason = "SIGSEGV (Segmentation Fault)";
    else if (sig == SIGFPE) reason = "SIGFPE (Divide By Zero)";
    else if (sig == SIGILL) reason = "SIGILL (Illegal Instruction)";
    else if (sig == SIGBUS) reason = "SIGBUS (Bus Error)";

    ucontext_t* uc = (ucontext_t*)uctx;
    uint64_t rip = (uint64_t)uc->uc_mcontext.gregs[REG_RIP];
    uint64_t rbp = (uint64_t)uc->uc_mcontext.gregs[REG_RBP];

    fprintf(stderr, "\n================================================================================\n");
    fprintf(stderr, "GRASS NATIVE RUNTIME CRASH DETECTED\n");
    fprintf(stderr, "Signal: %s (%d)\n", reason, sig);
    if (info && (sig == SIGSEGV || sig == SIGBUS)) {
        fprintf(stderr, "Faulting Memory Address: %p\n", info->si_addr);
    }
    fprintf(stderr, "Faulting Instruction Pointer (RIP): 0x%016llX\n", (unsigned long long)rip);
    fprintf(stderr, "================================================================================\n");
    fprintf(stderr, "Grass Native Stack Trace:\n");

    for (int frame = 0; frame < 64; ++frame) {
        const char* f_name = NULL;
        const char* fn_name = NULL;
        uint32_t line = 0, col = 0;
        int ok = grass_resolve_rip(g_runtime_debug_table, rip, 0, &f_name, &fn_name, &line, &col);

        if (ok) {
            fprintf(stderr, "  #%-2d 0x%016llX in %s at %s:%u:%u\n",
                    frame, (unsigned long long)rip, fn_name, f_name, line, col);
        } else {
            fprintf(stderr, "  #%-2d 0x%016llX in <native code>\n",
                    frame, (unsigned long long)rip);
        }

        if (rbp == 0 || (rbp & 7) != 0 || rbp < 0x1000) break;

        const uint64_t* rbp_ptr = (const uint64_t*)rbp;
        uint64_t next_rbp = rbp_ptr[0];
        uint64_t ret_addr = rbp_ptr[1];
        if (ret_addr == 0 || next_rbp <= rbp) break;
        rip = ret_addr;
        rbp = next_rbp;
    }
    fprintf(stderr, "================================================================================\n\n");
    fflush(stderr);

    _exit(128 + sig);
}

void grass_install_runtime_crash_handler(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = grass_posix_sigaction;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigemptyset(&sa.sa_mask);

    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
}
#endif


#ifndef GRASS_SHARED_LIB
#if defined(_WIN32) && defined(_MSC_VER)
static void __cdecl grass_auto_init_veh(void) {
    grass_install_runtime_crash_handler();
}
#pragma section(".CRT$XCU", read)
__declspec(allocate(".CRT$XCU")) static void (__cdecl *p_grass_auto_init_veh)(void) = grass_auto_init_veh;
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((constructor)) static void grass_auto_init_sig(void) {
    grass_install_runtime_crash_handler();
}
#endif
#endif
