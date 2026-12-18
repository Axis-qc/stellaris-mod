/*
 * br_space_limit - 放开群星坐标硬上限（两点：定点坐标 ±50000000，银河相机 ±500.0f）
 *
 * 定点坐标：夹取被内联在多个函数里，只改一处无效，故穷举 81 处 imm32 一起改。
 * 每处改写前校验当前值确是 ±50000000，对不上就跳过。
 *
 * 相机：只改两条 MULSS 的 disp32 指向本 DLL 自备常量。引擎那两个 ±500.0f
 * 另有 10 个函数引用，语义各不相同（容差、跨度、归一化基准），不能直接改值。
 * disp32 只能寻址 ±2GB，故常量用 alloc_near 就近分配，失败则跳过。
 */

#include <windows.h>
#include <stdio.h>
#include <string.h>


#define MODPLUGIN_INIT_NAME "ModPlugin_Init"
#define MODLOADER_ENV_LOGDIR L"MODLOADER_LOGDIR"

/* 一单位坐标 = 100000 定点值（引擎里到处是 ×1e-5）。 */
#define COORD_SCALE  100000

/* 目标上限，单位是坐标值。 */
/*
 * 10000 的安全性核算：ClampToSystemBoundary 判越界时算 x²+y²，用 int64 存。
 * 固定点下 x = 10000 × 100000 = 1e9，两轴平方和 = 2e18，占 2^63 的 21.7%，
 * 不会溢出。理论上限 L = sqrt(2^63 / 2) ÷ 1e5 ≈ 21474 坐标，超过会回绕。
 */
#define TARGET_LIMIT 10000

/* 引擎原本的夹取阈值，用来校验即将被改的字节确实是它。 */
#define OLD_LIMIT 50000000

/*
 * 全部夹取点的 RVA（相对 exe 基址），按地址排序。
 * 分属 14 个函数，来源见文件头说明。
 */
static const unsigned int g_sites[] = {
    /* CCelestialCoordinate::SmoothClampToLimits 及其紧邻函数 */
    0x003E19A2, 0x003E1A6A, 0x003E1AA6, 0x003E1AF3, 0x003E1B55,
    0x003E1B6B,
    /* 纯坐标钳制（cmp rax, imm32） */
    0x009D0269,
    /* galaxy_generator.cpp 银河生成 */
    0x00A89813, 0x00A8981D, 0x00A89841, 0x00A8984B,
    0x00A89855, 0x00A8985F, 0x00A89867, 0x00A89871,
    /* 银河生成辅助（为对象找位置） */
    0x00A8A150, 0x00A8A15A, 0x00A8A163, 0x00A8A16D,
    0x00A8A174, 0x00A8A17E, 0x00A8A185, 0x00A8A18E,
    0x00A8A198, 0x00A8A19D,
    /* 坐标夹取（+0x4D0/+0x4D8 字段） */
    0x00A9AA46, 0x00A9AA53, 0x00A9AA5B, 0x00A9AA68,
    0x00A9AA75, 0x00A9AA82, 0x00A9AA89, 0x00A9AA91,
    0x00A9AA9E, 0x00A9AAA3,
    /* 坐标夹取（+0x10/+0x18 字段） */
    0x00A9B0C1, 0x00A9B0CB, 0x00A9B0D3, 0x00A9B0DD,
    0x00A9B0E7, 0x00A9B0F1, 0x00A9B0F8, 0x00A9B100,
    0x00A9B10A, 0x00A9B10F,
    /* effect_impl.cpp: set_location */
    0x0186C094, 0x0186C09F, 0x0186C0AA, 0x0186C0C3, 0x0186C0CE,
    /* create_ambient_object 的坐标参数 */
    0x01897855, 0x0189786B, 0x01897876, 0x0189787B,
    0x01897891, 0x0189789C, 0x018978A1,
    /*
     * initializer 星系生成的天体坐标。两条分支各一组：
     *
     * FUN_140fa1ca0（RVA 0xFA1CA0）是常规分支，天体逐个创建时走这条，
     * 星系初始器生成恒星/行星绝大多数情况在此。它自己只有 2 处，
     * 上下限各一。
     */
    0x00FA1F98, 0x00FA1FAA,
    /*
     * FUN_141934d50（RVA 0x1934D50）是带累积的分支（param_5+0x1b8 非 0 时）。
     * 前两处是正上限，编码为 mov reg,imm32（B8/B9），紧接着被 cmp/cmovg
     * 拿去和坐标比较，是名副其实的上限，不是 malloc 参数。
     */
    0x01934F0C, 0x019354F8, 0x01934F13, 0x01934F1D,
    0x01934F31, 0x01934F3B, 0x01935503, 0x0193550D,
    0x01935524, 0x0193552E,
    /* 坐标拷贝 + 夹取（+0x10/+0x18 字段） */
    0x019633C1, 0x019633CB, 0x019633D4, 0x019633DE,
    0x019633E4, 0x019633EE, 0x019633F6, 0x01963400,
    /* 12 个调用者的浮点工具函数，疑为坐标换算 */
    0x01066266, 0x01066270, 0x0106638A, 0x01066394,
    };

#define NSITES ((int)(sizeof(g_sites) / sizeof(g_sites[0])))

/* ------------------------------------------------------------------ */
/* 日志                                                                */
/* ------------------------------------------------------------------ */

static wchar_t g_log_path[MAX_PATH];
static CRITICAL_SECTION g_log_cs;
static int g_log_ready = 0;

static void log_init(void) {
    wchar_t dir[MAX_PATH];

    if (!GetEnvironmentVariableW(MODLOADER_ENV_LOGDIR, dir, MAX_PATH)) return;
    if (!dir[0]) return;

    if (swprintf_s(g_log_path, MAX_PATH, L"%s\\br_space_limit.log", dir) <= 0) {
        g_log_path[0] = 0;
        return;
    }

    InitializeCriticalSection(&g_log_cs);
    g_log_ready = 1;
}

static void log_write(const wchar_t* fmt, ...) {
    wchar_t buf[1024];
    wchar_t line[1100];
    va_list ap;
    HANDLE f;
    DWORD written = 0;
    int n, m;

    if (!g_log_ready || !g_log_path[0]) return;

    va_start(ap, fmt);
    n = vswprintf_s(buf, 1024, fmt, ap);
    va_end(ap);
    if (n <= 0) return;

    m = swprintf_s(line, 1100, L"%s\r\n", buf);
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
/* 相机钳制：常量与目标指令                                            */
/* ------------------------------------------------------------------ */

/*
 * 相机的银河视图边界，单位是坐标值。
 * 引擎原值 500，这里翻倍到 1000。
 */
#define CAM_LIMIT 1000.0f

/*
 * 两条 MULSS 指令的 RVA。改写前逐字节校验，不匹配就跳过。
 * disp32 占最后 4 字节，实际要换的就是这 4 字节。
 */
static const unsigned int g_cam_sites[] = {
    0x0106A064,   /* MULSS XMM1, [±500 上界] */
    0x0106A06C,   /* MULSS XMM2, [±500 下界] */
};

#define NCAM_SITES ((int)(sizeof(g_cam_sites) / sizeof(g_cam_sites[0])))

/* 每条指令的固定前 4 字节（opcode + ModRM），用于校验版本。 */
static const unsigned char g_cam_sig[][4] = {
    { 0xF3, 0x0F, 0x59, 0x0D },
    { 0xF3, 0x0F, 0x59, 0x15 },
};

/* 原始 disp32，指向引擎自带的 ±500.0f。 */
static const int g_cam_old_disp[] = {
    0x01739418,   /* 0x1427A3484 - (0x106A06C) */
    0x0173952C,   /* 0x1427A35A0 - (0x106A074) */
};

/* disp32 能寻址的范围，留 64KB 余量。 */
#define DISP32_LIMIT 0x7FFF0000LL

/* 在 hint 附近 ±2GB 内找一个空闲页，先向下扫再向上扫。 */
static unsigned char* alloc_near_disp32(void* hint) {
    SYSTEM_INFO si;
    ULONG_PTR base, step;
    ULONG_PTR lo, hi, want;
    LONG_PTR d;

    GetSystemInfo(&si);
    step = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    base = (ULONG_PTR)hint & ~(step - 1);
    lo = (base > (ULONG_PTR)DISP32_LIMIT) ? base - (ULONG_PTR)DISP32_LIMIT
                                          : (ULONG_PTR)si.lpMinimumApplicationAddress;
    hi = base + (ULONG_PTR)DISP32_LIMIT;

    /* 向下 */
    for (want = base; want >= lo; want -= step) {
        unsigned char* p;

        p = (unsigned char*)VirtualAlloc((void*)want, 0x1000,
                MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!p) continue;

        d = (LONG_PTR)p - (LONG_PTR)hint;
        if (d <= DISP32_LIMIT && d >= -DISP32_LIMIT) return p;
        VirtualFree(p, 0, MEM_RELEASE);
    }

    /* 向上 */
    for (want = base + step; want <= hi; want += step) {
        unsigned char* p;

        p = (unsigned char*)VirtualAlloc((void*)want, 0x1000,
                MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!p) continue;

        d = (LONG_PTR)p - (LONG_PTR)hint;
        if (d <= DISP32_LIMIT && d >= -DISP32_LIMIT) return p;
        VirtualFree(p, 0, MEM_RELEASE);
    }

    return NULL;
}

/* 把相机的银河视图边界从 ±500 改成 ±CAM_LIMIT。 */
static float* g_cam_consts = NULL;

static void apply_camera_limit(unsigned char* text_start, DWORD text_rva,
                               size_t text_size) {
    size_t i;
    int patched = 0, skipped = 0;
    DWORD old_protect = 0;
    int prot_changed = 0;

    /* 1) 在 exe 附近申请常量内存 */
    g_cam_consts = (float*)alloc_near_disp32((void*)(text_start + 0x0106A064));
    if (!g_cam_consts) {
        log_write(L"CAM      FAIL 无法在 ±2GB 内分配常量内存，跳过相机补丁");
        return;
    }
    g_cam_consts[0] = CAM_LIMIT;
    g_cam_consts[1] = -CAM_LIMIT;
    log_write(L"CAM      常量内存 %p = {%.1f, %.1f}",
              (void*)g_cam_consts, g_cam_consts[0], g_cam_consts[1]);

    /* 2) 逐处改写 disp32 */
    for (i = 0; i < (size_t)NCAM_SITES; i++) {
        unsigned int rva = g_cam_sites[i];
        size_t off;
        unsigned char* p;
        int new_disp;
        LONG_PTR d;

        if (rva < text_rva || rva - text_rva + 8 > text_size) {
            log_write(L"CAM      SKIP 0x%08X: 超出 .text 范围", rva);
            skipped++;
            continue;
        }
        off = rva - text_rva;
        p = text_start + off;

        /* 校验 opcode + ModRM */
        if (memcmp(p, g_cam_sig[i], 4) != 0) {
            log_write(L"CAM      SKIP 0x%08X: 前 4 字节不符（版本不符？）", rva);
            skipped++;
            continue;
        }
        /* 校验原 disp32 */
        if (memcmp(p + 4, &g_cam_old_disp[i], 4) != 0) {
            int cur;
            memcpy(&cur, p + 4, 4);
            log_write(L"CAM      SKIP 0x%08X: disp32 为 0x%X，不是 0x%X",
                      rva, cur, g_cam_old_disp[i]);
            skipped++;
            continue;
        }

        /* 新 disp32 = 目标常量地址 - 指令下一条地址 */
        d = (LONG_PTR)&g_cam_consts[i] - (LONG_PTR)(p + 8);
        if (d > DISP32_LIMIT || d < -DISP32_LIMIT) {
            log_write(L"CAM      SKIP 0x%08X: disp32 超范围 %lld", rva, (long long)d);
            skipped++;
            continue;
        }
        new_disp = (int)d;

        if (!prot_changed) {
            if (!VirtualProtect(text_start, text_size,
                                PAGE_EXECUTE_READWRITE, &old_protect)) {
                log_write(L"CAM      FAIL VirtualProtect 失败 GetLastError=%lu",
                          GetLastError());
                return;
            }
            prot_changed = 1;
        }

        memcpy(p + 4, &new_disp, 4);
        patched++;
    }

    if (prot_changed) {
        FlushInstructionCache(GetCurrentProcess(), text_start, text_size);
        VirtualProtect(text_start, text_size, old_protect, &old_protect);
    }

    log_write(L"CAM      RESULT 改写 %d 处，跳过 %d 处，共 %d 处，±500 -> ±%.0f",
              patched, skipped, NCAM_SITES, CAM_LIMIT);
}

/* ------------------------------------------------------------------ */
/* 补丁                                                                */
/* ------------------------------------------------------------------ */

/* 取指定名字的节头，找不到返回 NULL。 */
static IMAGE_SECTION_HEADER* find_section(IMAGE_NT_HEADERS* nt, const char* name) {
    IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    WORD i, n = nt->FileHeader.NumberOfSections;

    for (i = 0; i < n; i++, sec++) {
        if (strncmp((const char*)sec->Name, name, IMAGE_SIZEOF_SHORT_NAME) == 0) {
            return sec;
        }
    }
    return NULL;
}

/*
 * 把表里每一处的 ±OLD_LIMIT 改成 ±new_value。
 *
 * g_sites 存的是 RVA（含 PE 映像基址，即 .text 的 VirtualAddress 0x1000
 * 已算在内），而 text_start 已经指向 .text 开头，所以要减去节起始 RVA，
 * 否则整体错位一个节偏移，读到的是无关字节。
 *
 * 逐处先读当前 imm32 校验，不是 ±OLD_LIMIT 就跳过（游戏版本变了）。
 */
static void apply_all(unsigned char* text_start, DWORD text_rva,
                      size_t text_size, int new_value) {
    DWORD old_protect = 0;
    unsigned char* protect_base = NULL;
    size_t protect_len = 0;
    int patched = 0, skipped = 0, i;

    for (i = 0; i < NSITES; i++) {
        unsigned int rva = g_sites[i];
        size_t off;
        int cur;
        int want;

        if (rva < text_rva) {
            log_write(L"SKIP     0x%08X: RVA 小于节起始 0x%X", rva, text_rva);
            skipped++;
            continue;
        }
        off = rva - text_rva;
        if (off + 4 > text_size) {
            log_write(L"SKIP     0x%08X: 超出 .text 范围", rva);
            skipped++;
            continue;
        }

        memcpy(&cur, text_start + off, 4);
        if (cur != OLD_LIMIT && cur != -OLD_LIMIT) {
            log_write(L"SKIP     0x%08X: 当前值 %d 不是 ±%d（版本不符？）",
                      rva, cur, OLD_LIMIT);
            skipped++;
            continue;
        }
        want = (cur < 0) ? -new_value : new_value;

        if (!protect_base) {
            /* 一次性把整段 .text 放开写权限，简单可靠 */
            if (!VirtualProtect(text_start, text_size,
                                PAGE_EXECUTE_READWRITE, &old_protect)) {
                log_write(L"FAIL     VirtualProtect 失败 GetLastError=%lu",
                          GetLastError());
                return;
            }
            protect_base = text_start;
            protect_len = text_size;
        }

        memcpy(text_start + off, &want, 4);
        patched++;
    }

    if (protect_base) {
        FlushInstructionCache(GetCurrentProcess(), protect_base, protect_len);
        VirtualProtect(protect_base, protect_len, old_protect, &old_protect);
    }

    log_write(L"RESULT   改写 %d 处，跳过 %d 处，共 %d 处，±%d -> ±%d",
              patched, skipped, NSITES, OLD_LIMIT, new_value);
}

/* ------------------------------------------------------------------ */
/* 插件入口                                                            */
/* ------------------------------------------------------------------ */

__declspec(dllexport) int __cdecl ModPlugin_Init(HMODULE self) {
    HMODULE exe;
    unsigned char* base;
    IMAGE_DOS_HEADER* dos;
    IMAGE_NT_HEADERS* nt;
    IMAGE_SECTION_HEADER* text;
    unsigned char* text_start;
    size_t text_size;
    int target = TARGET_LIMIT * COORD_SCALE;

    UNREFERENCED_PARAMETER(self);
    log_init();

    exe = GetModuleHandleW(NULL);
    if (!exe) {
        log_write(L"FAIL     取主模块句柄失败");
        return 0;
    }
    base = (unsigned char*)exe;

    dos = (IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        log_write(L"FAIL     DOS 头不对");
        return 0;
    }
    nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        log_write(L"FAIL     NT 头不对");
        return 0;
    }

    text = find_section(nt, ".text");
    if (!text) {
        log_write(L"FAIL     找不到 .text");
        return 0;
    }

    text_start = base + text->VirtualAddress;
    text_size = text->Misc.VirtualSize;

    log_write(L"START    目标上限=±%d（定点值 ±%d），待改 %d 处",
              TARGET_LIMIT, target, NSITES);

    apply_all(text_start, text->VirtualAddress, text_size, target);

    /* 银河视图相机范围是独立的 float 层，与上面的定点坐标互不相干。 */
    apply_camera_limit(text_start, text->VirtualAddress, text_size);

    log_write(L"DONE");
    return 1;
}
