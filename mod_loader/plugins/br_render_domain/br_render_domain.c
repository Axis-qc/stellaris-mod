/*
 * br_render_domain - widen the galaxy render world box to match the camera
 *
 * Vanilla renders galaxy elements (borders SDF, star icons, name labels,
 * click picking) in a world box of cam_scale x [-500, +500], width
 * cam_scale x 1000. br_space_limit already opens the camera to +-1000;
 * elements outside the render box vanish: borders stop, labels disappear.
 * This plugin widens the box matching the camera: half-width 1000, full
 * width 2000. 24 disp32 sites (14 render-domain functions), 3 TI map width
 * immediates, 1 TI ownership-scale immediate, 8 TI coordinate-guard
 * immediates (36 sites total).
 *
 * Patch form: each site is an 8/9-byte SSE instruction with a rip-relative
 * disp32 pointing at .rdata constants (+500 / -500 / +1000). Only the
 * disp32 is rewritten to point at constants allocated near the exe
 * (alloc_near, same proven method as br_space_limit's camera patch).
 * No hooks, no callbacks, no threads. Every site is verified before write.
 *
 * Sites from Ghidra reference extraction (4.6.2 build 9281); each site is
 * re-verified at runtime: original disp32 must resolve to the expected
 * constant address.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define MODPLUGIN_INIT_NAME "ModPlugin_Init"
#define MODLOADER_ENV_LOGDIR L"MODLOADER_LOGDIR"

#define NEW_HALF 1000.0f
#define NEW_FULL 2000.0f

/* Terra incognita (fog of war) map world width, hard-coded as an immediate
 * at 3 CTerraIncognitaMap constructor call sites:  mov r8d, 1000  (41 B8 E8
 * 03 00 00).  Widen to 2000 so the fog texture covers +-1000 like the render
 * box and camera. The constructor derives its pixel scale from this argument
 * (TI_TEXTURE_SIZE / width), so no other constant needs changing. */
#define TI_WIDTH_OLD 1000
#define TI_WIDTH_NEW 2000

#define VA_P500  0x1427A3484u   /* +500.0f  */
#define VA_N500  0x1427A35A0u   /* -500.0f  */
#define VA_F1000 0x1427A34A4u   /* +1000.0f */

typedef struct {
    unsigned int site_rva;
    unsigned long long old_const_va;
    unsigned char len;
} Site;

/*
 * Byte-verified site table (render_sites_v2.txt, exact instruction starts
 * from rip-relative scan of the exe; every entry re-verified at runtime).
 * All instructions are 7 bytes: 0F 10/59/5E modrm(rip-rel) disp32.
 */
static const Site g_p500[] = {
    { 0x13C33A3, VA_P500, 7 },
    { 0x1502E89, VA_P500, 7 },
    { 0x151EBE4, VA_P500, 7 },
    { 0x15F8751, VA_P500, 7 },
    { 0x15FB04D, VA_P500, 7 },
    { 0x15FB8ED, VA_P500, 7 },
    { 0x15FE21A, VA_P500, 7 },
    { 0x177AFDB, VA_P500, 7 },
    { 0x177EC60, VA_P500, 7 },
};
#define NP500 ((int)(sizeof(g_p500)/sizeof(g_p500[0])))

static const Site g_n500[] = {
    { 0x13C3389, VA_N500, 7 },
    { 0x1502E71, VA_N500, 7 },
    { 0x1520F82, VA_N500, 7 },
    { 0x15FAE10, VA_N500, 7 },
    { 0x15FE212, VA_N500, 7 },
    { 0x16DC3CF, VA_N500, 7 },
    { 0x177AFD3, VA_N500, 7 },
    { 0x177EC68, VA_N500, 7 },
};
#define NN500 ((int)(sizeof(g_n500)/sizeof(g_n500[0])))

static const Site g_f1000[] = {
    { 0x151EBCC, VA_F1000, 7 },
    { 0x1520F8A, VA_F1000, 7 },
    { 0x15F875F, VA_F1000, 7 },
    { 0x15FAE1E, VA_F1000, 7 },
    { 0x15FB03B, VA_F1000, 7 },
    { 0x15FB8DD, VA_F1000, 7 },
    { 0x16DC3C1, VA_F1000, 7 },
};
#define NF1000 ((int)(sizeof(g_f1000)/sizeof(g_f1000[0])))

/* Immediate-rewrite sites: mov r8d, 1000 (41 B8 E8 03 00 00) just before
 * call CTerraIncognitaMap ctor at 0xAA8040. Instruction start = the 41. */
static const unsigned int g_tiwidth[] = {
    0x7AAC0F,   /* 41 B8 E8 03 00 00 mov r8d,1000; ... call 0x7AAC1E -> ctor */
    0x7B09CF,   /* same, call 0x7B09DE */
    0x1962B9C,  /* same, call 0x1962BAB */
};
#define NTIWIDTH ((int)(sizeof(g_tiwidth)/sizeof(g_tiwidth[0])))

/* Terra incognita pixel-ownership table (FUN_140aa96f0, 4.6.2) derives its
 * world->pixel scale independently as TI_TEXTURE_SIZE*100 (i.e.
 * TI_TEXTURE_SIZE/1000, the 1000 baked into a magic-multiply): after the
 * ctor-width patch 1000->2000 the map itself maps +-1000 but this table
 * still maps +-500 (symptom: only a strip clears). Halve its scale by
 * halving the 0x186a0 immediate in IMUL R8,R10,0x186a0 at 0xAA9747:
 *   4D 69 C2 A0 86 01 00   ->   IMUL R8,R10,0xC350 (50000)
 * the signed multiply below divides by 1e8, so 50000 halves 25600->12800. */
#define TI_OWN_SCALE_SITE 0xAA9747u

/* Terra incognita coordinate guards.  IsTerraIncognitaLifted (0xAA9120) and
 * the map-icon is-visible pass (0x177D730) reject any coordinate outside
 * +-500 before consulting the TI mask:
 *     add  rax, 49999999     48 05 7F F0 FA 02
 *     cmp  rax, 99999998     48 3D FE E0 F5 05   (2 x limit)
 *     ja   <not lifted>
 * Two such pairs per function (x and y).  Widen the range to +-1000:
 * add 99999999, cmp 199999998.  The 4-byte immediate is the last field of
 * the instruction, the 2-byte opcode prefix stays untouched. */
typedef struct {
    unsigned int site_rva;
    unsigned int old_val;
    unsigned int new_val;
    unsigned char is_cmp;   /* 0 = add rax,imm32 (48 05), 1 = cmp rax,imm32 (48 3D) */
} Imm32Site;

static const Imm32Site g_tiguard[] = {
    { 0xAA9140,  49999999u,  99999999u, 0 },
    { 0xAA9146,  99999998u, 199999998u, 1 },
    { 0xAA9152,  49999999u,  99999999u, 0 },
    { 0xAA9158,  99999998u, 199999998u, 1 },
    { 0x177D900, 49999999u,  99999999u, 0 },
    { 0x177D906, 99999998u, 199999998u, 1 },
    { 0x177D916, 49999999u,  99999999u, 0 },
    { 0x177D91C, 99999998u, 199999998u, 1 },
};
#define NTIGUARD ((int)(sizeof(g_tiguard)/sizeof(g_tiguard[0])))

/* ------------------------------------------------------------------ */
/* logging                                                             */
/* ------------------------------------------------------------------ */

static wchar_t g_log_path[MAX_PATH];
static CRITICAL_SECTION g_log_cs;
static int g_log_ready = 0;

static void log_init(void) {
    wchar_t dir[MAX_PATH];
    if (!GetEnvironmentVariableW(MODLOADER_ENV_LOGDIR, dir, MAX_PATH)) return;
    if (!dir[0]) return;
    if (swprintf_s(g_log_path, MAX_PATH, L"%s\\br_render_domain.log", dir) <= 0) {
        g_log_path[0] = 0;
        return;
    }
    InitializeCriticalSection(&g_log_cs);
    g_log_ready = 1;
}

static void log_write(const wchar_t* fmt, ...) {
    wchar_t buf[512];
    wchar_t line[640];
    va_list ap;
    HANDLE f;
    DWORD written = 0;
    int n, m;

    if (!g_log_ready || !g_log_path[0]) return;
    va_start(ap, fmt);
    n = vswprintf_s(buf, 512, fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    m = swprintf_s(line, 640, L"%s\r\n", buf);
    if (m <= 0) return;

    EnterCriticalSection(&g_log_cs);
    f = CreateFileW(g_log_path, FILE_APPEND_DATA,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        SetFilePointer(f, 0, NULL, FILE_END);
        WriteFile(f, line, (DWORD)(wcslen(line) * sizeof(wchar_t)), &written, NULL);
        CloseHandle(f);
    }
    LeaveCriticalSection(&g_log_cs);
}

/* ------------------------------------------------------------------ */
/* near allocation (same method as br_space_limit camera patch)        */
/* ------------------------------------------------------------------ */

#define DISP32_LIMIT 0x7FFF0000LL

static unsigned char* alloc_near_disp32(void* hint) {
    SYSTEM_INFO si;
    ULONG_PTR base, step, lo, hi, want;
    LONG_PTR d;

    GetSystemInfo(&si);
    step = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    base = (ULONG_PTR)hint & ~(step - 1);
    lo = (base > (ULONG_PTR)DISP32_LIMIT) ? base - (ULONG_PTR)DISP32_LIMIT
                                          : (ULONG_PTR)si.lpMinimumApplicationAddress;
    hi = base + (ULONG_PTR)DISP32_LIMIT;

    for (want = base; want >= lo; want -= step) {
        unsigned char* p = (unsigned char*)VirtualAlloc((void*)want, 0x1000,
                              MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!p) continue;
        d = (LONG_PTR)p - (LONG_PTR)hint;
        if (d <= DISP32_LIMIT && d >= -DISP32_LIMIT) return p;
        VirtualFree(p, 0, MEM_RELEASE);
    }
    for (want = base + step; want <= hi; want += step) {
        unsigned char* p = (unsigned char*)VirtualAlloc((void*)want, 0x1000,
                              MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!p) continue;
        d = (LONG_PTR)p - (LONG_PTR)hint;
        if (d <= DISP32_LIMIT && d >= -DISP32_LIMIT) return p;
        VirtualFree(p, 0, MEM_RELEASE);
    }
    return NULL;
}

/* three replacement constants, allocated once before patching */
static float* g_const_half = NULL;   /* +NEW_HALF  (replaces +500)   */
static float* g_const_neg  = NULL;   /* -NEW_HALF  (replaces -500)   */
static float* g_const_full = NULL;   /* +NEW_FULL  (replaces +1000)  */

/*
 * Rewrite disp32 at (site + len - 4) to point at the replacement constant
 * for the semantic group. Verify before write: ModRM must be rip-relative
 * and the original disp32 must resolve to the expected constant address.
 * Returns 1 patched, 0 skipped.
 */
static int patch_one(unsigned char* base, unsigned int text_rva,
                     const Site* s, int group)
{
    unsigned char* p;
    size_t off;
    int d;
    int cur_disp;
    LONG_PTR expect_end, cur_tgt, new_disp;
    unsigned char* disp_ptr = NULL;
    float* new_const;

    if (s->site_rva < text_rva) return 0;
    /* site_rva is a full image RVA (includes .text VirtualAddress 0x1000).
       Absolute address = module base + site_rva directly; subtracting
       text_rva here would misplace every site by one section. */
    p = base + s->site_rva;

    /* All 20 sites are 7-byte instructions: opcode(2) + modrm + disp32.
       disp32 is the last 4 bytes. Fall back to scan if the direct check
       fails (defensive, should not trigger with the verified table). */
    disp_ptr = p + s->len - 4;
    memcpy(&cur_disp, disp_ptr, 4);
    expect_end = (LONG_PTR)(disp_ptr + 4);
    cur_tgt = expect_end + (LONG_PTR)cur_disp;
    /* The exe has ASLR (DYNAMIC_BASE|HIGH_ENTROPY_VA): its load base is not
       the static 0x140000000. Compare against base + rva, never a raw VA. */
    {
        LONG_PTR want = (LONG_PTR)(base + (s->old_const_va - 0x140000000ULL));
        if (cur_tgt != want) {
            /* scan fallback */
            disp_ptr = NULL;
            for (d = s->len - 4; d >= 1; d--) {
                disp_ptr = p + d;
                memcpy(&cur_disp, disp_ptr, 4);
                expect_end = (LONG_PTR)(disp_ptr + 4);
                cur_tgt = expect_end + (LONG_PTR)cur_disp;
                if (cur_tgt == want) break;
                disp_ptr = NULL;
            }
            if (!disp_ptr) {
                log_write(L"SKIP     0x%08X: no disp32 resolves to 0x%llX (want %p)",
                          s->site_rva, (unsigned long long)s->old_const_va,
                          (void*)want);
                return 0;
            }
        }
    }

    switch (group) {
    case 0:  new_const = g_const_half; break;
    case 1:  new_const = g_const_neg;  break;
    default: new_const = g_const_full; break;
    }

    new_disp = (LONG_PTR)new_const - expect_end;
    if (new_disp > DISP32_LIMIT || new_disp < -DISP32_LIMIT) {
        log_write(L"SKIP     0x%08X: new disp32 out of range", s->site_rva);
        return 0;
    }

    memcpy(disp_ptr, &new_disp, 4);
    return 1;
}

/*
 * Rewrite the immediate in "41 B8 E8 03 00 00" (mov r8d, 1000) to 2000.
 * Verify the 6 bytes first. Returns 1 patched, 0 skipped.
 */
static int patch_tiwidth(unsigned char* base, unsigned int site_rva)
{
    static const unsigned char old_bytes[6] = { 0x41, 0xB8, 0xE8, 0x03, 0x00, 0x00 };
    unsigned char* p = base + site_rva;
    if (memcmp(p, old_bytes, 6) != 0) {
        log_write(L"SKIP     TI width 0x%08X: bytes %02X %02X %02X %02X %02X %02X",
                  site_rva, p[0], p[1], p[2], p[3], p[4], p[5]);
        return 0;
    }
    {
        int v = TI_WIDTH_NEW;
        memcpy(p + 2, &v, 4);
    }
    return 1;
}

/*
 * Halve the TI pixel-ownership scale: IMUL R8,R10,0x186a0 (4D 69 C2 A0 86
 * 01 00) -> imm 0xC350. Verified byte-for-byte before writing.
 */
static int patch_ti_own_scale(unsigned char* base, unsigned int site_rva)
{
    static const unsigned char old_bytes[7] = { 0x4D, 0x69, 0xC2, 0xA0, 0x86, 0x01, 0x00 };
    unsigned char* p = base + site_rva;
    if (memcmp(p, old_bytes, 7) != 0) {
        log_write(L"SKIP     TI own scale 0x%08X: bytes %02X %02X %02X %02X %02X %02X %02X",
                  site_rva, p[0], p[1], p[2], p[3], p[4], p[5], p[6]);
        return 0;
    }
    {
        int v = 50000;
        memcpy(p + 3, &v, 4);
    }
    return 1;
}

/*
 * Rewrite the 4-byte immediate of "48 05 imm32" (add) / "48 3D imm32" (cmp).
 * Verifies opcode prefix and current value before writing.
 */
static int patch_ti_guard(unsigned char* base, const Imm32Site* s)
{
    static const unsigned char op_add[2] = { 0x48, 0x05 };
    static const unsigned char op_cmp[2] = { 0x48, 0x3D };
    const unsigned char* pre = s->is_cmp ? op_cmp : op_add;
    unsigned char* p = base + s->site_rva;
    unsigned int cur = 0;

    if (memcmp(p - 2, pre, 2) != 0) {
        log_write(L"SKIP     TI guard 0x%08X: prefix %02X %02X (want %02X %02X)",
                  s->site_rva, p[-2], p[-1], pre[0], pre[1]);
        return 0;
    }
    memcpy(&cur, p, 4);
    if (cur != s->old_val) {
        log_write(L"SKIP     TI guard 0x%08X: value %u (want %u)",
                  s->site_rva, cur, s->old_val);
        return 0;
    }
    memcpy(p, &s->new_val, 4);
    return 1;
}

/* ------------------------------------------------------------------ */
/* entry                                                               */
/* ------------------------------------------------------------------ */

__declspec(dllexport) int __cdecl ModPlugin_Init(HMODULE self) {
    HMODULE exe;
    unsigned char* base;
    IMAGE_DOS_HEADER* dos;
    IMAGE_NT_HEADERS* nt;
    IMAGE_SECTION_HEADER* text = NULL;
    IMAGE_SECTION_HEADER* sec;
    unsigned char* text_start;
    DWORD text_rva;
    size_t text_size;
    DWORD old_prot = 0;
    int i, patched = 0, skipped = 0, total = 0;
    WORD k, n;

    UNREFERENCED_PARAMETER(self);
    log_init();
    log_write(L"START    br_render_domain: render box -> +-%.0f (width %.0f)",
              NEW_HALF, NEW_FULL);

    exe = GetModuleHandleW(NULL);
    if (!exe) { log_write(L"FAIL     GetModuleHandleW"); return 0; }
    base = (unsigned char*)exe;

    dos = (IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) { log_write(L"FAIL     DOS"); return 0; }
    nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) { log_write(L"FAIL     NT"); return 0; }

    sec = IMAGE_FIRST_SECTION(nt);
    n = nt->FileHeader.NumberOfSections;
    for (k = 0; k < n; k++, sec++) {
        if (strncmp((const char*)sec->Name, ".text", IMAGE_SIZEOF_SHORT_NAME) == 0) {
            text = sec; break;
        }
    }
    if (!text) { log_write(L"FAIL     no .text"); return 0; }

    text_start = base + text->VirtualAddress;
    text_rva = text->VirtualAddress;
    text_size = text->Misc.VirtualSize;

    g_const_half = (float*)alloc_near_disp32((void*)(text_start + 0x15f8750));
    g_const_neg  = (float*)alloc_near_disp32((void*)(text_start + 0x15fe210));
    g_const_full = (float*)alloc_near_disp32((void*)(text_start + 0x15f875e));
    if (!g_const_half || !g_const_neg || !g_const_full) {
        log_write(L"FAIL     alloc_near for constants");
        return 0;
    }
    *g_const_half = NEW_HALF;
    *g_const_neg  = -NEW_HALF;
    *g_const_full = NEW_FULL;
    log_write(L"CONST    half=%p neg=%p full=%p",
              (void*)g_const_half, (void*)g_const_neg, (void*)g_const_full);

    if (!VirtualProtect(text_start, text_size, PAGE_EXECUTE_READWRITE, &old_prot)) {
        log_write(L"FAIL     VirtualProtect GetLastError=%lu", GetLastError());
        return 0;
    }

    for (i = 0; i < NP500;  i++) { total++; if (patch_one(base, text_rva, &g_p500[i], 0)) patched++; else skipped++; }
    for (i = 0; i < NN500;  i++) { total++; if (patch_one(base, text_rva, &g_n500[i], 1)) patched++; else skipped++; }
    for (i = 0; i < NF1000; i++) { total++; if (patch_one(base, text_rva, &g_f1000[i], 2)) patched++; else skipped++; }
    for (i = 0; i < NTIWIDTH; i++) { total++; if (patch_tiwidth(base, g_tiwidth[i])) patched++; else skipped++; }
    total++; if (patch_ti_own_scale(base, TI_OWN_SCALE_SITE)) patched++; else skipped++;
    for (i = 0; i < NTIGUARD; i++) { total++; if (patch_ti_guard(base, &g_tiguard[i])) patched++; else skipped++; }

    FlushInstructionCache(GetCurrentProcess(), text_start, text_size);
    VirtualProtect(text_start, text_size, old_prot, &old_prot);

    log_write(L"RESULT   patched=%d skipped=%d total=%d", patched, skipped, total);
    log_write(L"DONE");
    return 1;
}
