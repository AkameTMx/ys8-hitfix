/*
 * ys8_hitfix: proxy dinput8.dll that fixes the Ys VIII: Lacrimosa of DANA (PC) high-frame-rate
 * multi-hit damage bug.
 *
 * Bug: at 60 FPS every attack hitbox object lands one hit on a monster and then goes away. Above 60 FPS
 * some hitbox objects stay alive after their hit and connect again on every frame for 0.1-0.3 s
 * (dozens to hundreds of extra hits), which is the "damage burst".
 *
 * Fix: at the point where a confirmed hit is handed to the damage handler (ys8.exe+2E0EAC on the
 * supported build), allow one hit per (hitbox object, monster). The monster is the body of a multi-part
 * enemy. Also allowed: a new hitbox reusing an old address (no attempt for IdleMs). A held-back hit is
 * reported to the game as "didn't hit". At 60 FPS a hitbox practically never hits a monster twice, so
 * this holds back (almost) nothing there. Above 60 FPS a hitbox's first frame can also hit several
 * parts of a monster at once; those extra hits are held back too (SameFrameUs=0, the default).
 *
 * Second fix (TurnLeanFix): when running, the character leans into turns. The game moves the lean
 * toward its target with lerp(lean, target, t) once per frame (call at ys8.exe+223FFE), with t tuned
 * for 60 FPS. Above 60 FPS the lean follows the frame-to-frame pulses of the turn input much faster,
 * which looks like the character twitching on small stick corrections. The fix replaces t with
 * 1 - (1 - t)^f, f = frame time in 1/60 s units, so the lean is smoothed the same per second as at
 * 60 FPS. At 60 FPS f = 1 and nothing changes.
 *
 * Install: put dinput8.dll + ys8_hitfix.ini next to ys8.exe. Uninstall: delete both (and the .log).
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>

#define FIX_VERSION "1.2.0"

/* Supported build: Steam ys8.exe 1.0.0.1 (January 2020 PH3 update, 64-bit) */
static const uint8_t KNOWN_SHA256[32] = {
    0xC1, 0x64, 0x6B, 0xB4, 0xF5, 0x52, 0xE8, 0x28, 0x61, 0x6A, 0xB0, 0x9E, 0x38, 0x3A, 0x3D, 0xE5,
    0xB8, 0x6F, 0x8B, 0x75, 0x64, 0xC9, 0x38, 0xA0, 0xA7, 0x6C, 0x52, 0x56, 0x5C, 0xC1, 0xD6, 0x87};

/* Hook site: ... mov rcx,rsi / mov [rsp+20],rax / call <damage handler> / cmp dword [r14+78],1 / mov r12d,eax */
static const uint8_t PAT_SITE[] = {0x48, 0x8B, 0xCE, 0x48, 0x89, 0x44, 0x24, 0x20, 0xE8, 0, 0, 0, 0,
                                   0x41, 0x83, 0x7E, 0x78, 0x01, 0x44, 0x8B, 0xE0};
static const uint8_t MASK_SITE[] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1};
#define SITE_CALL_OFFSET 8
/* Damage handler prologue: mov rax,rsp / mov [rax+20],r9 / mov [rax+8],rcx / push rbp/rsi/rdi / push r12 */
static const uint8_t PAT_TARGET[] = {0x48, 0x8B, 0xC4, 0x4C, 0x89, 0x48, 0x20, 0x48, 0x89, 0x48, 0x08,
                                     0x55, 0x56, 0x57, 0x41, 0x54};
/* Object layout used (supported build): hit record +0x18 = hitbox object; hurtbox +0x8B0 = parent body */
#define REC_HITBOX 0x18
#define TARGET_PARENT 0x8B0

/* Turn-lean smoothing: movss xmm0,[rbx+3760] / movaps xmm2,xmm11 / movaps xmm1,xmm6 / call <lerp> / movaps xmm6,[rsp+60] */
static const uint8_t PAT_LEAN[] = {0xF3, 0x0F, 0x10, 0x83, 0x60, 0x37, 0x00, 0x00, 0x41, 0x0F, 0x28, 0xD3, 0x0F, 0x28, 0xCE,
                                   0xE8, 0, 0, 0, 0, 0x0F, 0x28, 0x74, 0x24, 0x60};
static const uint8_t MASK_LEAN[] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1};
#define LEAN_CALL_OFFSET 15
/* lerp(a, b, t) = a + (b - a) * t: subss xmm1,xmm0 / mulss xmm1,xmm2 / addss xmm1,xmm0 / movaps xmm0,xmm1 / ret */
static const uint8_t PAT_LERP[] = {0xF3, 0x0F, 0x5C, 0xC8, 0xF3, 0x0F, 0x59, 0xCA, 0xF3, 0x0F, 0x58, 0xC8, 0x0F, 0x28, 0xC1, 0xC3};
/* Character +0xE0 = frame time in 1/30 s units (0.5 at 60 FPS); read by tl_stub */
#define CHAR_FRAMETIME 0xE0

/* ---------- config / log ---------- */
static int g_enabled = 1, g_log = 1, g_check_hash = 1, g_hitfix = 1, g_leanfix = 1;
static int64_t g_idle_ticks, g_same_ticks;
static HANDLE g_logf = INVALID_HANDLE_VALUE;
static wchar_t g_dir[MAX_PATH];

static void logf_(const char *fmt, ...) {
    if (g_logf == INVALID_HANDLE_VALUE) return;
    char buf[512];
    SYSTEMTIME st;
    GetLocalTime(&st);
    int n = snprintf(buf, sizeof buf, "%02d:%02d:%02d.%03d ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    n += vsnprintf(buf + n, sizeof buf - n - 2, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof buf - 2) n = sizeof buf - 2;
    buf[n++] = '\r';
    buf[n++] = '\n';
    DWORD w;
    WriteFile(g_logf, buf, n, &w, NULL);
}

/* ---------- decision logic (called from the asm stub) ---------- */
typedef struct {
    void *hitbox, *root;
    int64_t t_last;   /* last attempt by this hitbox on this monster */
    int64_t t_allow;  /* last allowed hit */
    int held_logged;
} Entry;
#define TABLE_SIZE 4096 /* 1024 sets x 4 ways; the least recently tried entry is replaced */
#define WAYS 4
static Entry g_table[TABLE_SIZE];
static volatile LONG64 g_n_new, g_n_reuse, g_n_same, g_n_held, g_n_stuck;

/* ---------- diagnostics (Diagnostics=1): every decision to ys8_hitfix_diag.csv ---------- */
typedef struct {
    volatile LONG64 seq;  /* index + 1 once the record is complete */
    int64_t t;            /* QPC ticks */
    void *hitbox, *root, *target, *attack;
    uint32_t tid;
    char kind;            /* N new, R reused address, S same frame, H held, M marker */
    volatile int result;  /* damage handler return value, -1 = not called */
} DiagRec;
#define DIAG_SIZE (1 << 16)
static int g_diag, g_marker_key;
static DiagRec *g_ring;
static volatile LONG64 g_widx, g_ridx, g_last_idx = -1;
static HANDLE g_diagf = INVALID_HANDLE_VALUE;
static int64_t g_qpf, g_t0;

static LONG64 diag_push(char kind, int64_t t, void *hitbox, void *root, void *target, void *attack) {
    LONG64 i = InterlockedIncrement64(&g_widx) - 1;
    DiagRec *r = &g_ring[i & (DIAG_SIZE - 1)];
    r->t = t; r->hitbox = hitbox; r->root = root; r->target = target; r->attack = attack;
    r->tid = GetCurrentThreadId(); r->kind = kind; r->result = -1;
    InterlockedExchange64(&r->seq, i + 1);
    return i;
}

/* Writes completed records; a record whose damage result isn't known yet waits up to ~100 ms. */
static void diag_drain(int final) {
    static char buf[1 << 16];
    int n = 0;
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    while (g_ridx < g_widx) {
        DiagRec *r = &g_ring[g_ridx & (DIAG_SIZE - 1)];
        if (r->seq != g_ridx + 1) break;
        if (!final && r->kind != 'H' && r->kind != 'M' && r->result < 0 && q.QuadPart - r->t < g_qpf / 10) break;
        n += snprintf(buf + n, sizeof buf - n, "%.1f,%u,%c,%p,%p,%p,%p,%d\r\n",
                      (double)(r->t - g_t0) * 1e6 / (double)g_qpf, r->tid, r->kind,
                      r->hitbox, r->root, r->target, r->attack, r->result);
        g_ridx++;
        if (n > (int)sizeof buf - 200) {
            DWORD w; WriteFile(g_diagf, buf, n, &w, NULL); n = 0;
        }
    }
    if (n) { DWORD w; WriteFile(g_diagf, buf, n, &w, NULL); }
}

static DWORD WINAPI diag_thread(LPVOID unused) {
    int was_down = 0;
    for (;;) {
        Sleep(15);
        int down = g_marker_key && (GetAsyncKeyState(g_marker_key) & 0x8000);
        if (down && !was_down) {
            LARGE_INTEGER q;
            QueryPerformanceCounter(&q);
            diag_push('M', q.QuadPart, 0, 0, 0, 0);
        }
        was_down = down;
        diag_drain(0);
    }
    return 0;
}

/* Called by the stub after the damage handler returns (diagnostics only). */
__attribute__((used, noinline)) void rh_after(int result) {
    LONG64 i = g_last_idx;
    if (i >= 0) g_ring[i & (DIAG_SIZE - 1)].result = result;
}

static int decide_core(uint8_t *rec, uint8_t *target, int64_t now, char *kind);

__attribute__((used, noinline)) int rh_decide(uint8_t *rec, uint8_t *target) {
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    char kind;
    int allow = decide_core(rec, target, q.QuadPart, &kind);
    if (g_diag) {
        void *root = *(void **)(target + TARGET_PARENT);
        LONG64 i = diag_push(kind, q.QuadPart, *(void **)(rec + REC_HITBOX), root ? root : target, target, *(void **)rec);
        g_last_idx = allow ? i : -1;
    }
    return allow;
}

static int decide_core(uint8_t *rec, uint8_t *target, int64_t now, char *kind) {
    void *hitbox = *(void **)(rec + REC_HITBOX);
    void *root = *(void **)(target + TARGET_PARENT);
    if (!root) root = target;

    uint64_t h = ((uint64_t)(uintptr_t)hitbox * 0x9E3779B97F4A7C15ull) ^ ((uint64_t)(uintptr_t)root * 0xC2B2AE3D27D4EB4Full);
    Entry *set = &g_table[((h >> 40) & (TABLE_SIZE / WAYS - 1)) * WAYS];
    Entry *e = NULL, *victim = &set[0];
    for (int w = 0; w < WAYS; w++) {
        if (set[w].hitbox == hitbox && set[w].root == root) { e = &set[w]; break; }
        if (set[w].t_last < victim->t_last) victim = &set[w];
    }

    if (!e) {  /* first hit of this hitbox on this monster */
        e = victim;
        e->hitbox = hitbox;
        e->root = root;
        e->t_last = e->t_allow = now;
        e->held_logged = 0;
        g_n_new++;
        *kind = 'N';
        return 1;
    }
    int64_t idle = now - e->t_last;
    e->t_last = now;
    if (idle > g_idle_ticks) {  /* address reused by a new hitbox */
        e->t_allow = now;
        e->held_logged = 0;
        g_n_reuse++;
        *kind = 'R';
        return 1;
    }
    if (now - e->t_allow < g_same_ticks) {  /* same frame (e.g. body + part) */
        g_n_same++;
        *kind = 'S';
        return 1;
    }
    g_n_held++;
    *kind = 'H';
    if (!e->held_logged) {
        e->held_logged = 1;
        g_n_stuck++;
        if (g_log) logf_("held repeat hits from stuck hitbox %p on monster %p", hitbox, root);
    }
    return 0;
}

/* Stub reached by jmp from the hook site (via a near trampoline). On entry the call's arguments are
 * set up; rbx = hit record, r14 = target hurtbox (both non-volatile). */
void *g_orig_fn;   /* damage handler */
void *g_ret_addr;  /* instruction after the original call */
extern void rh_stub(void);
__asm__(
    ".text\n"
    ".globl rh_stub\n"
    ".intel_syntax noprefix\n"
    "rh_stub:\n"
    "  push rax\n  push rcx\n  push rdx\n  push r8\n  push r9\n  push r10\n  push r11\n"
    "  sub rsp, 0x68\n" /* 7 pushes + 0x68: rsp stays 16-byte aligned */
    "  movdqu [rsp+0x20], xmm0\n  movdqu [rsp+0x30], xmm1\n"
    "  movdqu [rsp+0x40], xmm2\n  movdqu [rsp+0x50], xmm3\n"
    "  mov rcx, rbx\n"
    "  mov rdx, r14\n"
    "  call rh_decide\n"
    "  mov [rsp+0x60], eax\n"
    "  movdqu xmm0, [rsp+0x20]\n  movdqu xmm1, [rsp+0x30]\n"
    "  movdqu xmm2, [rsp+0x40]\n  movdqu xmm3, [rsp+0x50]\n"
    "  cmp dword ptr [rsp+0x60], 0\n"
    "  je 1f\n"
    "  add rsp, 0x68\n"
    "  pop r11\n  pop r10\n  pop r9\n  pop r8\n  pop rdx\n  pop rcx\n  pop rax\n"
    "  call qword ptr [rip+g_orig_fn]\n"
    "  cmp dword ptr [rip+g_diag], 0\n"
    "  je 2f\n"
    "  push rax\n"
    "  sub rsp, 0x28\n" /* rsp was 16-aligned after the call; push + 0x28 keeps it aligned */
    "  mov ecx, eax\n"
    "  call rh_after\n"
    "  add rsp, 0x28\n"
    "  pop rax\n"
    "2:\n"
    "  jmp qword ptr [rip+g_ret_addr]\n"
    "1:\n"
    "  add rsp, 0x68\n"
    "  pop r11\n  pop r10\n  pop r9\n  pop r8\n  pop rdx\n  pop rcx\n  pop rax\n"
    "  xor eax, eax\n" /* "no hit" */
    "  jmp qword ptr [rip+g_ret_addr]\n"
    ".att_syntax prefix\n");

/* ---------- turn-lean smoothing (TurnLeanFix) ---------- */
/* Rate t per frame at 60 FPS -> the rate that gives the same smoothing per second at this frame time. */
__attribute__((used, noinline)) float tl_rate(float t, float frametime30) {
    float f = 2.0f * frametime30; /* frame time in 1/60 s units */
    if (!(f > 0.001f) || !(t > 0.0f) || !(t < 1.0f)) return t;
    if (f > 4.0f) f = 4.0f;
    return 1.0f - powf(1.0f - t, f);
}

/* Reached by call (via trampoline) instead of the game's lerp; rbx = character (non-volatile).
 * xmm0 = current lean, xmm1 = target, xmm2 = rate t. Only xmm0 is used after the call. */
void *g_lerp_fn;
extern void tl_stub(void);
__asm__(
    ".text\n"
    ".globl tl_stub\n"
    ".intel_syntax noprefix\n"
    "tl_stub:\n"
    "  sub rsp, 0x48\n" /* entry rsp = 8 mod 16; 0x48 makes it 16-aligned */
    "  movdqu [rsp+0x20], xmm0\n"
    "  movdqu [rsp+0x30], xmm1\n"
    "  movaps xmm0, xmm2\n"
    "  movss xmm1, dword ptr [rbx+0xE0]\n"
    "  call tl_rate\n"
    "  movaps xmm2, xmm0\n"
    "  movdqu xmm0, [rsp+0x20]\n"
    "  movdqu xmm1, [rsp+0x30]\n"
    "  add rsp, 0x48\n"
    "  jmp qword ptr [rip+g_lerp_fn]\n"
    ".att_syntax prefix\n");

/* ---------- install ---------- */
static int sha256_file(const wchar_t *path, uint8_t out[32]) {
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_HASH_HANDLE hh = NULL;
    int ok = 0;
    static uint8_t buf[1 << 16];
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) == 0 &&
        BCryptCreateHash(alg, &hh, NULL, 0, NULL, 0, 0) == 0) {
        DWORD r;
        ok = 1;
        while (ReadFile(f, buf, sizeof buf, &r, NULL) && r) {
            if (BCryptHashData(hh, buf, r, 0) != 0) { ok = 0; break; }
        }
        if (ok) ok = BCryptFinishHash(hh, out, 32, 0) == 0;
    }
    if (hh) BCryptDestroyHash(hh);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(f);
    return ok;
}

static uint8_t *find_pattern(uint8_t *start, size_t len, const uint8_t *pat, const uint8_t *mask, size_t n, int *count) {
    uint8_t *hit = NULL;
    *count = 0;
    for (size_t i = 0; i + n <= len; i++) {
        size_t j = 0;
        while (j < n && (!mask[j] || start[i + j] == pat[j])) j++;
        if (j == n) {
            if (!hit) hit = start + i;
            (*count)++;
        }
    }
    return hit;
}

static void *alloc_near(uint8_t *addr, size_t size) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity;
    uintptr_t base = (uintptr_t)addr & ~(gran - 1);
    for (uintptr_t d = gran; d < 0x70000000; d += gran) {
        for (int s = -1; s <= 1; s += 2) {
            uintptr_t a = s < 0 ? base - d : base + d;
            void *p = VirtualAlloc((void *)a, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
            if (p) return p;
        }
    }
    return NULL;
}

static uint8_t *make_trampoline(uint8_t *site_addr, void *dest) {
    uint8_t *tramp = alloc_near(site_addr, 64);
    if (!tramp) return NULL;
    tramp[0] = 0xFF; tramp[1] = 0x25; *(int32_t *)(tramp + 2) = 0;  /* jmp [rip+0] */
    *(void **)(tramp + 6) = dest;
    DWORD oldp;
    VirtualProtect(tramp, 64, PAGE_EXECUTE_READ, &oldp);
    FlushInstructionCache(GetCurrentProcess(), tramp, 64);
    return tramp;
}

static void install_leanfix(uint8_t *mod, uint8_t *text, size_t text_len) {
    int count;
    uint8_t *m = find_pattern(text, text_len, PAT_LEAN, MASK_LEAN, sizeof PAT_LEAN, &count);
    if (count != 1) { logf_("ERROR: turn-lean pattern found %d times (expected 1); turn-lean fix NOT applied", count); return; }
    uint8_t *site = m + LEAN_CALL_OFFSET;
    uint8_t *target = site + 5 + *(int32_t *)(site + 1);
    if (memcmp(target, PAT_LERP, sizeof PAT_LERP) != 0) { logf_("ERROR: turn-lean call target is not the expected lerp; turn-lean fix NOT applied"); return; }
    uint8_t *tramp = make_trampoline(site, (void *)tl_stub);
    if (!tramp) { logf_("ERROR: could not allocate trampoline; turn-lean fix NOT applied"); return; }
    int64_t rel = tramp - (site + 5);
    if (rel < INT32_MIN || rel > INT32_MAX) { logf_("ERROR: trampoline out of range; turn-lean fix NOT applied"); return; }
    g_lerp_fn = target;
    DWORD oldp;
    if (!VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &oldp)) { logf_("ERROR: VirtualProtect failed; turn-lean fix NOT applied"); return; }
    *(int32_t *)(site + 1) = (int32_t)rel; /* keep the call (E8), point it at the trampoline */
    VirtualProtect(site, 5, oldp, &oldp);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    logf_("turn-lean fix applied: hook at ys8.exe+%llX, lerp ys8.exe+%llX",
          (unsigned long long)(site - mod), (unsigned long long)(target - mod));
}

static void install_hitfix(uint8_t *mod, uint8_t *text, size_t text_len);

static void install(void) {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (g_check_hash) {
        uint8_t h[32];
        if (!sha256_file(exe, h)) { logf_("ERROR: could not hash %ls; fix NOT applied", exe); return; }
        if (memcmp(h, KNOWN_SHA256, 32) != 0) {
            char hex[65];
            for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02X", h[i]);
            logf_("unknown ys8.exe build (SHA-256 %s); fix NOT applied", hex);
            return;
        }
        logf_("ys8.exe build recognised (Steam 1.0.0.1)");
    } else {
        logf_("WARNING: exe hash check disabled in ini; relying on byte patterns only");
    }

    uint8_t *mod = (uint8_t *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(mod + ((IMAGE_DOS_HEADER *)mod)->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    uint8_t *text = NULL;
    size_t text_len = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++)
        if (memcmp(sec[i].Name, ".text", 6) == 0) { text = mod + sec[i].VirtualAddress; text_len = sec[i].Misc.VirtualSize; }
    if (!text) { logf_("ERROR: no .text section; fix NOT applied"); return; }

    if (g_hitfix) install_hitfix(mod, text, text_len);
    else logf_("damage fix disabled in ini (HitFix=0)");
    if (g_leanfix) install_leanfix(mod, text, text_len);
    else logf_("turn-lean fix disabled in ini (TurnLeanFix=0)");
}

static void install_hitfix(uint8_t *mod, uint8_t *text, size_t text_len) {
    int count;
    uint8_t *m = find_pattern(text, text_len, PAT_SITE, MASK_SITE, sizeof PAT_SITE, &count);
    if (count != 1) { logf_("ERROR: hook pattern found %d times (expected 1); fix NOT applied", count); return; }
    uint8_t *site = m + SITE_CALL_OFFSET;
    uint8_t *target = site + 5 + *(int32_t *)(site + 1);
    if (memcmp(target, PAT_TARGET, sizeof PAT_TARGET) != 0) { logf_("ERROR: call target does not look like the damage handler; fix NOT applied"); return; }

    uint8_t *tramp = alloc_near(site, 64);
    if (!tramp) { logf_("ERROR: could not allocate trampoline near the game code; fix NOT applied"); return; }
    tramp[0] = 0xFF; tramp[1] = 0x25; *(int32_t *)(tramp + 2) = 0;  /* jmp [rip+0] */
    *(void **)(tramp + 6) = (void *)rh_stub;
    DWORD oldp;
    VirtualProtect(tramp, 64, PAGE_EXECUTE_READ, &oldp);
    FlushInstructionCache(GetCurrentProcess(), tramp, 64);

    g_orig_fn = target;
    g_ret_addr = site + 5;
    int64_t rel = tramp - (site + 5);
    if (rel < INT32_MIN || rel > INT32_MAX) { logf_("ERROR: trampoline out of range; fix NOT applied"); return; }
    if (!VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &oldp)) { logf_("ERROR: VirtualProtect failed; fix NOT applied"); return; }
    site[0] = 0xE9;
    *(int32_t *)(site + 1) = (int32_t)rel;
    VirtualProtect(site, 5, oldp, &oldp);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    logf_("fix applied: hook at ys8.exe+%llX, damage handler ys8.exe+%llX",
          (unsigned long long)(site - mod), (unsigned long long)(target - mod));
}

/* ---------- dinput8 proxy ---------- */
static HMODULE g_real;
static HMODULE real_dinput8(void) {
    if (!g_real) {
        wchar_t p[MAX_PATH];
        UINT n = GetSystemDirectoryW(p, MAX_PATH);
        wcscpy_s(p + n, MAX_PATH - n, L"\\dinput8.dll");
        HMODULE h = LoadLibraryW(p);
        if (InterlockedCompareExchangePointer((PVOID *)&g_real, h, NULL) != NULL && h) FreeLibrary(h);
    }
    return g_real;
}
static FARPROC real_fn(const char *name) {
    HMODULE h = real_dinput8();
    return h ? GetProcAddress(h, name) : NULL;
}

__declspec(dllexport) HRESULT WINAPI DirectInput8Create(HINSTANCE hinst, DWORD ver, REFIID riid, LPVOID *out, void *outer) {
    typedef HRESULT(WINAPI * fn_t)(HINSTANCE, DWORD, REFIID, LPVOID *, void *);
    fn_t f = (fn_t)real_fn("DirectInput8Create");
    return f ? f(hinst, ver, riid, out, outer) : E_FAIL;
}
__declspec(dllexport) HRESULT WINAPI DllCanUnloadNow(void) { return S_FALSE; }
__declspec(dllexport) HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID riid, LPVOID *out) {
    typedef HRESULT(WINAPI * fn_t)(REFCLSID, REFIID, LPVOID *);
    fn_t f = (fn_t)real_fn("DllGetClassObject");
    return f ? f(clsid, riid, out) : E_FAIL;
}
__declspec(dllexport) HRESULT WINAPI DllRegisterServer(void) {
    typedef HRESULT(WINAPI * fn_t)(void);
    fn_t f = (fn_t)real_fn("DllRegisterServer");
    return f ? f() : E_FAIL;
}
__declspec(dllexport) HRESULT WINAPI DllUnregisterServer(void) {
    typedef HRESULT(WINAPI * fn_t)(void);
    fn_t f = (fn_t)real_fn("DllUnregisterServer");
    return f ? f() : E_FAIL;
}

/* ---------- entry ---------- */
BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
        GetModuleFileNameW(hinst, g_dir, MAX_PATH);
        wchar_t *slash = wcsrchr(g_dir, L'\\');
        if (slash) slash[1] = 0;
        wchar_t ini[MAX_PATH], logp[MAX_PATH];
        swprintf(ini, MAX_PATH, L"%lsys8_hitfix.ini", g_dir);
        swprintf(logp, MAX_PATH, L"%lsys8_hitfix.log", g_dir);
        g_enabled = GetPrivateProfileIntW(L"Fix", L"Enabled", 1, ini);
        g_log = GetPrivateProfileIntW(L"Fix", L"LogToFile", 1, ini);
        g_check_hash = GetPrivateProfileIntW(L"Fix", L"CheckExeHash", 1, ini);
        g_hitfix = GetPrivateProfileIntW(L"Fix", L"HitFix", 1, ini);
        g_leanfix = GetPrivateProfileIntW(L"Fix", L"TurnLeanFix", 1, ini);
        int idle_ms = GetPrivateProfileIntW(L"Fix", L"IdleMs", 60, ini);
        int same_us = GetPrivateProfileIntW(L"Fix", L"SameFrameUs", 0, ini);
        g_diag = GetPrivateProfileIntW(L"Fix", L"Diagnostics", 0, ini);
        g_marker_key = GetPrivateProfileIntW(L"Fix", L"MarkerKey", VK_F8, ini);
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        g_qpf = f.QuadPart;
        { LARGE_INTEGER q; QueryPerformanceCounter(&q); g_t0 = q.QuadPart; }
        g_idle_ticks = f.QuadPart * idle_ms / 1000;
        g_same_ticks = f.QuadPart * same_us / 1000000;
        if (g_log)
            g_logf = CreateFileW(logp, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        logf_("ys8_hitfix %s loaded (Enabled=%d HitFix=%d TurnLeanFix=%d IdleMs=%d SameFrameUs=%d)", FIX_VERSION,
              g_enabled, g_hitfix, g_leanfix, idle_ms, same_us);
        if (g_enabled && g_diag) {
            wchar_t dp[MAX_PATH];
            swprintf(dp, MAX_PATH, L"%lsys8_hitfix_diag.csv", g_dir);
            g_ring = (DiagRec *)VirtualAlloc(NULL, sizeof(DiagRec) * DIAG_SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            g_diagf = CreateFileW(dp, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (!g_ring || g_diagf == INVALID_HANDLE_VALUE) {
                g_diag = 0;
                logf_("WARNING: could not set up diagnostics");
            } else {
                static const char hdr[] = "t_us,thread,kind,hitbox,root,target,attack,result\r\n";
                DWORD w; WriteFile(g_diagf, hdr, sizeof hdr - 1, &w, NULL);
                HANDLE th = CreateThread(NULL, 0, diag_thread, NULL, 0, NULL);
                if (th) CloseHandle(th);
                logf_("diagnostics on: ys8_hitfix_diag.csv, marker key 0x%X", g_marker_key);
            }
        }
        if (g_enabled) install();
        else logf_("disabled in ini; game runs unmodified");
    } else if (reason == DLL_PROCESS_DETACH) {
        logf_("exit: hits allowed new=%lld reused-address=%lld same-frame=%lld; held back %lld from %lld stuck hitboxes",
              (long long)g_n_new, (long long)g_n_reuse, (long long)g_n_same, (long long)g_n_held, (long long)g_n_stuck);
        if (g_logf != INVALID_HANDLE_VALUE) CloseHandle(g_logf);
        if (g_diag) { diag_drain(1); CloseHandle(g_diagf); }
    }
    return TRUE;
}
