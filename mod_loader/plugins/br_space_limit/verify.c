/*
 * br_space_limit 的offline verify器。
 *
 * 把 stellaris.exe 按 PE 节表映射成内存映像（只读文件，不碰游戏），
 * 然后跑与插件相同的扫描/改写逻辑，断言：
 *   1. 两段特征码各唯一命中
 *   2. 命中块内各 8 个立即数
 *   3. 改写后 sbyte 全部变成 ±100000000，且没有别的字节被动过
 *
 * 这是纯本地验证，不需要启动游戏。
 */

#include <windows.h>
#include <stdio.h>
#include <string.h>

#define COORD_SCALE  100000
#define TARGET_LIMIT 1000
#define OLD_LIMIT    50000000
#define EXPECTED_IMMS 8

static const unsigned char SIG_CLAMP[] = {
    0x48,0x81,0xF9,0x80,0x0F,0x05,0xFD,0x7D,0x0A,0x48,0xC7,0x43,0x08,0x80,0x0F,0x05,
    0xFD,0xEB,0x11,0x48,0x81,0xF9,0x80,0xF0,0xFA,0x02,0x7E,0x08,0x48,0xC7,0x43,0x08,
    0x80,0xF0,0xFA,0x02,0x49,0x81,0xFF,0x80,0x0F,0x05,0xFD,0x7D,0x0A,0x48,0xC7,0x43,
    0x10,0x80,0x0F,0x05,0xFD,0xEB,0x11,0x49,0x81,0xFF,0x80,0xF0,0xFA,0x02,0x7E,0x08,
    0x48,0xC7,0x43,0x10,0x80,0xF0,0xFA,0x02
};
#define SIG_CLAMP_LEN (sizeof(SIG_CLAMP))

static const unsigned char SIG_SETCOORD[] = {
    0x48,0x3D,0x80,0x0F,0x05,0xFD,0x7D,0x26,0x48,0xC7,0x41,0x08,0x80,0x0F,0x05,0xFD,
    0xEB,0x2C,0x8B,0xBD,0xA0,0x02,0x00,0x00,0x83,0xFF,0x01,0x0F,0x8C,0x6E,0x01,0x00,
    0x00,0xFF,0xCF,0x89,0xBD,0xA0,0x02,0x00,0x00,0xE9,0x3C,0x01,0x00,0x00,0x48,0x3D,
    0x80,0xF0,0xFA,0x02,0x7E,0x08,0x48,0xC7,0x41,0x08,0x80,0xF0,0xFA,0x02,0x48,0x8B,
    0xC3,0x48,0x81,0xFB,0x80,0x0F,0x05,0xFD,0x7D,0x0A,0x48,0xC7,0x41,0x10,0x80,0x0F,
    0x05,0xFD,0xEB,0x10,0x48,0x3D,0x80,0xF0,0xFA,0x02,0x7E,0x08,0x48,0xC7,0x41,0x10,
    0x80,0xF0,0xFA,0x02
};
#define SIG_SETCOORD_LEN (sizeof(SIG_SETCOORD))

static const unsigned char IMM_NEG[] = { 0x80,0x0F,0x05,0xFD };
static const unsigned char IMM_POS[] = { 0x80,0xF0,0xFA,0x02 };

static int g_pass = 0, g_fail = 0;

static void check(int cond, const char* what) {
    if (cond) { printf("  PASS  %s\n", what); g_pass++; }
    else      { printf("  FAIL  %s\n", what); g_fail++; }
}

static int find_unique(const unsigned char* base, size_t size,
                       const unsigned char* sig, size_t siglen,
                       unsigned char** out) {
    size_t i, j; int hits = 0;
    if (size < siglen) return 0;
    for (i = 0; i <= size - siglen; i++) {
        if (base[i] != sig[0]) continue;
        for (j = 1; j < siglen; j++) if (base[i + j] != sig[j]) break;
        if (j == siglen) { hits++; *out = (unsigned char*)(base + i); if (hits > 1) return hits; }
    }
    return hits;
}

static int count_imms(const unsigned char* p, size_t n) {
    int c = 0; size_t i;
    for (i = 0; i + 4 <= n; i++) {
        if (memcmp(p + i, IMM_NEG, 4) == 0 || memcmp(p + i, IMM_POS, 4) == 0) c++;
    }
    return c;
}

/*
 * 按 PE 节表把文件映射成内存映像。只分配内存，不写文件。
 *
 * 注意：节表本身在文件缓冲里，缓冲用完就释放，所以这里只能把 .text 的
 * 位置和大小拷出来，不能返回指向节表的指针（返回就是 use-after-free）。
 */
static unsigned char* map_image(const char* path, size_t* out_img_size,
                                DWORD* out_text_rva, size_t* out_text_size) {
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD fsize, got = 0;
    unsigned char* buf;
    unsigned char* img;
    IMAGE_DOS_HEADER* dos;
    IMAGE_NT_HEADERS* nt;
    IMAGE_SECTION_HEADER* sec;
    WORD i, n;

    if (f == INVALID_HANDLE_VALUE) { printf("  open failed GetLastError=%lu\n", GetLastError()); return NULL; }
    fsize = GetFileSize(f, NULL);
    buf = (unsigned char*)malloc(fsize);
    if (!buf) { CloseHandle(f); return NULL; }
    if (!ReadFile(f, buf, fsize, &got, NULL) || got != fsize) {
        printf("  read failed\n"); free(buf); CloseHandle(f); return NULL;
    }
    CloseHandle(f);

    dos = (IMAGE_DOS_HEADER*)buf;
    nt  = (IMAGE_NT_HEADERS*)(buf + dos->e_lfanew);
    img = (unsigned char*)calloc(1, nt->OptionalHeader.SizeOfImage);
    if (!img) { free(buf); return NULL; }
    memcpy(img, buf, nt->OptionalHeader.SizeOfHeaders);

    sec = IMAGE_FIRST_SECTION(nt);
    n = nt->FileHeader.NumberOfSections;
    *out_text_rva = 0;
    *out_text_size = 0;
    for (i = 0; i < n; i++, sec++) {
        DWORD va    = sec->VirtualAddress;
        DWORD rawsz = sec->SizeOfRawData;
        DWORD rawoff = sec->PointerToRawData;
        DWORD vsz   = sec->Misc.VirtualSize;
        DWORD copy;

        /* 只复制落在文件内、且落在映像内的部分，两头都钳一次 */
        if (rawsz && rawoff < fsize && va < nt->OptionalHeader.SizeOfImage) {
            copy = rawsz;
            if (copy > vsz) copy = vsz;
            if (rawoff + copy > fsize) copy = fsize - rawoff;
            if (va + copy > nt->OptionalHeader.SizeOfImage) {
                copy = nt->OptionalHeader.SizeOfImage - va;
            }
            if (copy) {
                memcpy(img + va, buf + rawoff, copy);
            }
        }
        if (strncmp((const char*)sec->Name, ".text", IMAGE_SIZEOF_SHORT_NAME) == 0) {
            *out_text_rva  = va;
            *out_text_size = vsz;
        }
    }
    /* 先把还需要用的字段拷出来，再释放文件缓冲。
     * nt 指向 buf 内部，free(buf) 之后读 nt 就是 use-after-free。 */
    *out_img_size = nt->OptionalHeader.SizeOfImage;
    free(buf);
    return img;
}

int main(int argc, char** argv) {
    const char* exe_path = (argc > 1) ? argv[1]
        : "G:\\SteamLibrary\\steamapps\\common\\Stellaris\\stellaris.exe";
    size_t img_size = 0;
    DWORD text_rva = 0;
    unsigned char* img;
    unsigned char* text_base;
    size_t text_size = 0;
    unsigned char* hit;
    unsigned char* orig_text;
    int hits;
    int target = TARGET_LIMIT * COORD_SCALE;

    setvbuf(stdout, NULL, _IONBF, 0);
    printf("=== br_space_limit offline verify ===\n");
    printf("exe: %s\n\n", exe_path);

    img = map_image(exe_path, &img_size, &text_rva, &text_size);
    if (!img || !text_rva) { printf("map failed\n"); return 1; }

    text_base = img + text_rva;
    printf(".text: rva 0x%lX, size %zu bytes\n\n", (unsigned long)text_rva, text_size);

    /* 留一份改写前的 .text，最后用它算「到底动了几个字节」 */
    orig_text = (unsigned char*)malloc(text_size);
    if (!orig_text) { printf("out of memory\n"); return 1; }
    memcpy(orig_text, text_base, text_size);

    /* ---- 第一段：ClampToLimits ---- */
    printf("[1] ClampToLimits\n");
    hit = NULL;
    hits = find_unique(text_base, text_size, SIG_CLAMP, SIG_CLAMP_LEN, &hit);
    check(hits == 1, "signature unique hit");
    if (hits == 1) {
        int n = count_imms(hit, SIG_CLAMP_LEN);
        char msg[128];
        sprintf_s(msg, sizeof(msg), "imms in block = %d (expect %d)", n, EXPECTED_IMMS);
        check(n == EXPECTED_IMMS, msg);
        if (n == EXPECTED_IMMS) {
            /* 改写 */
            {
                size_t k;
                for (k = 0; k + 4 <= SIG_CLAMP_LEN; k++) {
                    int neg = (memcmp(hit + k, IMM_NEG, 4) == 0);
                    int pos = neg ? 0 : (memcmp(hit + k, IMM_POS, 4) == 0);
                    int v;
                    if (!neg && !pos) continue;
                    v = neg ? -target : target;
                    memcpy(hit + k, &v, 4);
                }
            }
            /* 校验：只剩目标值，且长度内非立即数字节逐字节不变 */
            {
                int negLeft = 0, posLeft = 0, tgtNeg = 0, tgtPos = 0;
                size_t k;
                for (k = 0; k + 4 <= SIG_CLAMP_LEN; k++) {
                    int v;
                    memcpy(&v, hit + k, 4);
                    if (v == -OLD_LIMIT) negLeft++;
                    if (v ==  OLD_LIMIT) posLeft++;
                    if (v == -target)    tgtNeg++;
                    if (v ==  target)    tgtPos++;
                }
                check(negLeft == 0 && posLeft == 0, "old values gone");
                check(tgtNeg == 4 && tgtPos == 4, "new values 4 each");
            }
        }
    }

    /* ---- 第二段：SetSystemSpaceCoordinate ---- */
    printf("\n[2] SetSystemSpaceCoordinate\n");
    hit = NULL;
    hits = find_unique(text_base, text_size, SIG_SETCOORD, SIG_SETCOORD_LEN, &hit);
    check(hits == 1, "signature unique hit");
    if (hits == 1) {
        int n = count_imms(hit, SIG_SETCOORD_LEN);
        char msg[128];
        sprintf_s(msg, sizeof(msg), "imms in block = %d (expect %d)", n, EXPECTED_IMMS);
        check(n == EXPECTED_IMMS, msg);
        if (n == EXPECTED_IMMS) {
            size_t k;
            for (k = 0; k + 4 <= SIG_SETCOORD_LEN; k++) {
                int neg = (memcmp(hit + k, IMM_NEG, 4) == 0);
                int pos = neg ? 0 : (memcmp(hit + k, IMM_POS, 4) == 0);
                int v;
                if (!neg && !pos) continue;
                v = neg ? -target : target;
                memcpy(hit + k, &v, 4);
            }
            {
                int negLeft = 0, posLeft = 0, tgtNeg = 0, tgtPos = 0;
                for (k = 0; k + 4 <= SIG_SETCOORD_LEN; k++) {
                    int v;
                    memcpy(&v, hit + k, 4);
                    if (v == -OLD_LIMIT) negLeft++;
                    if (v ==  OLD_LIMIT) posLeft++;
                    if (v == -target)    tgtNeg++;
                    if (v ==  target)    tgtPos++;
                }
                check(negLeft == 0 && posLeft == 0, "old values gone");
                check(tgtNeg == 4 && tgtPos == 4, "new values 4 each");
            }
        }
    }

    /*
     * 全局确认：改写前后整段 .text 的差异必须恰好是那 16 个立即数，
     * 一个字节都不能多。直接数新值出现次数不成立——100000000 这个
     * 数值在 exe 里本来就有其他用途，数量与本次改写无关。
     */
    printf("\n[3] global check\n");
    {
        int diff_bytes = 0;
        size_t k;
        for (k = 0; k < text_size; k++) {
            if (orig_text[k] != text_base[k]) diff_bytes++;
        }
        {
            char msg[176];
            /* 16 个立即数各 4 字节，且新旧值每个字节都不同（0x02FAF080
             * 对 0x05F5E100），所以变化的字节数应当正好 64。 */
            sprintf_s(msg, sizeof(msg),
                      "changed bytes in .text = %d (expect 64 = 16 imms x 4)",
                      diff_bytes);
            check(diff_bytes == EXPECTED_IMMS * 2 * 4, msg);
        }
    }

    free(img);

    printf("\n=== result: %d PASS / %d FAIL ===\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
