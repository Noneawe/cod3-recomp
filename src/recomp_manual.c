/**
 * Manual function overrides and ICALL diagnostics
 *
 * This file provides:
 *   - recomp_lookup_manual()  : intercept specific Xbox VAs with hand-written code
 *   - recomp_icall_fail_log() : log when an indirect call target can't be resolved
 *   - ICALL trace ring buffer  : globals used by the RECOMP_ICALL macro
 *
 * The recomp pipeline generates an auto-dispatch table (recomp_lookup) that
 * resolves most function addresses. recomp_lookup_manual() is called FIRST,
 * giving you a chance to override any function with a custom implementation.
 *
 * Common reasons to add manual overrides:
 *   - Trace a function to understand call flow (wrap the generated version)
 *   - Fix a function the lifter translated incorrectly
 *   - Stub out a function that crashes (return early, set eax to a safe value)
 *   - Redirect a function to a native implementation (e.g., skip CRT init)
 *   - Intercept D3D/audio calls for custom rendering or sound
 */

#include <stdio.h>
#include <execinfo.h>
#include "recomp_env.h"
#include "recomp_types.h"
#include <stdint.h>
#include <stddef.h>   /* ptrdiff_t */

/* ── ICALL trace ring buffer ───────────────────────────────── */

/*
 * These globals are written by the RECOMP_ICALL macro (defined in
 * recomp_types.h) every time an indirect call is dispatched. When a
 * crash occurs, the VEH handler or recomp_icall_fail_log() can dump
 * the last 16 call targets to help you trace what happened.
 *
 * The runtime owns them: xbox_kernel defines all three in
 * src/kernel/xbox_memory_layout.c, and recomp_types.h declares them extern.
 * Declare, do not define -- a definition here as well is a duplicate symbol,
 * and a project copied from this template failed to link on all three:
 *
 *   xbox_memory_layout.obj : error LNK2005: g_icall_count already defined
 *                            in recomp_manual.obj
 */
extern volatile uint32_t g_icall_trace[16];
extern volatile uint32_t g_icall_trace_idx;
extern volatile uint64_t g_icall_count;

typedef void (*recomp_func_t)(void);

/* ── Register state (defined in xbox_memory_layout.c) ──────── */

extern ptrdiff_t g_xbox_mem_offset;

/* Functions translated after the full run (config/extra_functions.py); absent after a clean regeneration. */
extern void (*recomp_lookup_extra(uint32_t va))(void) __attribute__((weak));

/* ── Manual function overrides ─────────────────────────────── */

/* Two functions the disassembler does not find: reached only by a jump. */
extern void sub_00115420(void);
void sub_00019870(void)             /* mov cl, [esp+8]; [call(this = [esp+4]) + 0xFC] = cl */
{
    uint32_t sp = g_esp;
    g_ecx = MEM32(sp + 4);
    PUSH32(g_esp, 0x00019879u);
    sub_00115420();
    g_ecx = (g_ecx & ~0xFFu) | MEM8(sp + 8);
    MEM8(g_eax + 0xFC) = (uint8_t)g_ecx;
    g_esp = sp + 4;
}

void sub_004139F2(void)             /* CRT maths: the result is 0.0 */
{
    g_fp_stack[g_fp_top & 7u] = 0.0;
    g_esp += 4;
}

/* ── Mission script threads ────────────────────────────────── */

/* The mission scripts are compiled C++ run as cooperative threads. A wait()
 * pushes the registers, copies its piece of the guest stack aside and jumps
 * back into the scheduler; the scheduler later copies the piece back and
 * "returns" into the middle of the script. The guest side works as it is, but
 * the C call frames of the translated script have to survive the wait as well,
 * so each script thread gets a host stack of its own.
 *
 * shortcut: a thread killed while it waits keeps its host stack until its
 * object's address is used again; free it in sub_000E8350 (the destructor) if
 * the count of stacks (RECOMP_DEBUG=script_threads) ever grows.
 */
#include <setjmp.h>
#include <stdlib.h>
#include <sys/mman.h>

/* A host stack to switch to: co_make() one that starts in entry(), which never
 * returns, and co_swap() to leave this one for another. */
#if defined(__aarch64__)            /* bionic has no ucontext functions */
typedef struct { void *sp; } co_ctx;
void co_switch(void **from, void *to);
/* What a call keeps: x19-x30 and d8-d15. */
__asm__(".text\n.balign 16\n.hidden co_switch\n.globl co_switch\n.type co_switch, %function\nco_switch:\n"
        "  sub sp, sp, #160\n"
        "  stp x19, x20, [sp, #0]\n  stp x21, x22, [sp, #16]\n  stp x23, x24, [sp, #32]\n"
        "  stp x25, x26, [sp, #48]\n  stp x27, x28, [sp, #64]\n  stp x29, x30, [sp, #80]\n"
        "  stp d8, d9, [sp, #96]\n  stp d10, d11, [sp, #112]\n  stp d12, d13, [sp, #128]\n  stp d14, d15, [sp, #144]\n"
        "  mov x9, sp\n  str x9, [x0]\n  mov sp, x1\n"
        "  ldp x19, x20, [sp, #0]\n  ldp x21, x22, [sp, #16]\n  ldp x23, x24, [sp, #32]\n"
        "  ldp x25, x26, [sp, #48]\n  ldp x27, x28, [sp, #64]\n  ldp x29, x30, [sp, #80]\n"
        "  ldp d8, d9, [sp, #96]\n  ldp d10, d11, [sp, #112]\n  ldp d12, d13, [sp, #128]\n  ldp d14, d15, [sp, #144]\n"
        "  add sp, sp, #160\n  ret\n.size co_switch, .-co_switch\n");
static void co_make(co_ctx *c, void *stack, size_t size, void (*entry)(void))
{
    void **f = (void **)((char *)stack + size) - 20;    /* the frame co_switch restores */
    for (int i = 0; i < 20; i++)
        f[i] = NULL;
    f[11] = (void *)entry;                              /* x30 */
    c->sp = f;
}
static void co_swap(co_ctx *from, co_ctx *to) { co_switch(&from->sp, to->sp); }
#else
#include <ucontext.h>
typedef ucontext_t co_ctx;
static void co_make(co_ctx *c, void *stack, size_t size, void (*entry)(void))
{
    getcontext(c);
    c->uc_stack.ss_sp = stack;
    c->uc_stack.ss_size = size;
    c->uc_link = NULL;
    makecontext(c, entry, 0);
}
static void co_swap(co_ctx *from, co_ctx *to) { swapcontext(from, to); }
#endif

#define SCRIPT_STACK   (1u << 20)       /* address space; pages are touched on use */
#define SCRIPT_JMPBUF  0x00A51D20u      /* the scheduler's saved context */
#define SCRIPT_CURRENT 0x009A00C4u


typedef struct script_thread {
    struct script_thread *next;
    uint32_t object;                    /* guest address of the thread object */
    co_ctx ctx;
    co_ctx *scheduler;
    jmp_buf waiting;                    /* in the wait function that left */
    void *stack;
    int done;
} script_thread;

#define SCRIPT_BUCKETS 1024
static script_thread *s_script[SCRIPT_BUCKETS], *s_script_cur;

static script_thread *script_find(uint32_t object, int create)
{
    script_thread **b = &s_script[(object >> 4) % SCRIPT_BUCKETS], *t;
    static unsigned count;
    for (t = *b; t; t = t->next)
        if (t->object == object)
            return t;
    if (!create)
        return NULL;
    t = calloc(1, sizeof *t);
    if (t) {
        t->stack = mmap(NULL, SCRIPT_STACK, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (t->stack == MAP_FAILED)
            t = NULL;
    }
    if (!t) {
        fprintf(stderr, "[SCRIPT] no memory for script thread %u\n", count);
        abort();
    }
    mprotect(t->stack, 4096, PROT_NONE);
    t->object = object;
    t->next = *b;
    *b = t;
    if (++count % 256 == 0)
        fprintf(stderr, "[SCRIPT] %u host stacks\n", count);
    return t;
}

/* The thread's own body, as sub_000D9CA0 does it at 0x000D9D0D. */
extern void sub_001BD880(void);
static void script_entry(void)
{
    script_thread *t = s_script_cur;
    g_esp -= 0x2000;
    PUSH32(g_esp, MEM32(t->object + 0xC));
    PUSH32(g_esp, 0x000D9D1Cu);
    sub_001BD880();
    t->done = 1;
    co_swap(&t->ctx, t->scheduler);     /* never back */
}

/* Run a script thread until it waits or ends; nonzero when it ended. The
 * scheduler's registers come back as sub_000CF9E0 would have saved them. */
static int script_switch(script_thread *t)
{
    co_ctx here;
    script_thread *outer = s_script_cur;
    uint32_t sp = g_esp, bx = g_ebx, si = g_esi, di = g_edi, bp = g_ebp, sbp = g_seh_ebp;
    uint32_t seh = MEM32(XBOX_FS_BASE);
    int fp = g_fp_top;

    t->scheduler = &here;
    s_script_cur = t;
    co_swap(&here, &t->ctx);
    s_script_cur = outer;
    g_esp = sp; g_ebx = bx; g_esi = si; g_edi = di; g_ebp = bp; g_seh_ebp = sbp;
    g_fp_top = fp;
    if (t->done)
        MEM32(XBOX_FS_BASE) = seh;
    return t->done;
}

/* longjmp to the scheduler: the end of every wait. */
void sub_000CFA30(void)
{
    script_thread *t = s_script_cur;
    if (!t || MEM32(g_esp + 4) != SCRIPT_JMPBUF) {
        fprintf(stderr, "[SCRIPT] jump to context 0x%08X outside a script thread\n", MEM32(g_esp + 4));
        abort();
    }
    co_swap(&t->ctx, t->scheduler);
    longjmp(t->waiting, 1);
}

/* Scheduler: start, continue or skip one thread (this = ecx, one argument). */
extern void sub_000D9BA0(void), sub_000CFB90(void);
void sub_000D9CA0(void)
{
    uint32_t obj = g_ecx, bp0 = g_ebp, sbp0 = g_seh_ebp, bx = g_ebx, si = g_esi, di = g_edi, frame, f;

    PUSH32(g_esp, g_ebp);
    frame = g_esp;
    PUSH32(g_esp, g_ecx);
    PUSH32(g_esp, g_ebx);
    PUSH32(g_esp, g_esi);
    PUSH32(g_esp, g_edi);
    g_ebp = g_seh_ebp = frame;
    g_esi = obj;
    MEM32(SCRIPT_CURRENT) = obj;
    PUSH32(g_esp, 0x000D9CB4u);
    sub_000D9BA0();
    MEM8(MEM32(0x00A51FB8) + 0x34) = (MEM32(obj + 0x10) >> 6) & 1;

    for (;;) {                          /* a wait comes back to the flags test */
        int ended = 0;
        f = MEM32(obj + 0x10);
        if ((f & 1) && !(f & 0x10)) {
            MEM32(obj + 0x10) = f &= ~5u;
            ended = 1;
            if (!(f & 0x40)) {
                script_thread *t = script_find(obj, 1);
                MEM32(obj + 0x2C) = g_esp - 0x2000;
                t->done = 0;
                co_make(&t->ctx, t->stack, SCRIPT_STACK, script_entry);
                ended = script_switch(t);
            }
        } else if ((f & 2) && (f & 4)) {
            script_thread *t = script_find(obj, 0);
            uint32_t sp = g_esp, to = sp - 0x2000 - MEM32(obj + 0x34);
            if (!t || t->done) {
                fprintf(stderr, "[SCRIPT] thread 0x%08X continues but never waited\n", obj);
                abort();
            }
            MEM32(obj + 0x10) = f & ~6u;
            MEM32(obj + 0x2C) = sp - 0x2000;
            PUSH32(g_esp, to);
            PUSH32(g_esp, 0x000D9D85u);
            g_ecx = obj + 0x30;
            sub_000CFB90();             /* the saved piece of stack, back in place */
            g_esp = sp;
            MEM32(frame - 4) = to;
            ended = script_switch(t);
        } else
            break;
        if (ended) {
            MEM32(obj + 0x10) |= 8;
            break;
        }
    }
    MEM32(SCRIPT_CURRENT) = 0;
    g_ebx = bx; g_esi = si; g_edi = di; g_ebp = bp0; g_seh_ebp = sbp0;
    g_esp = frame + 4 + 8;              /* ebp, return address, one argument */
}

/* The three waits: save the registers and the stack, then hand the request to
 * the engine, which ends in sub_000CFA30. Continues here with the piece of
 * stack restored by the scheduler, possibly at another address. */
#define eax g_eax                       /* RECOMP_ICALL_SAFE's name for it */
static __attribute__((noinline)) void script_wait(uint32_t slot, uint32_t engine_fn,
                                                  const uint32_t *arg, int args)
{
    script_thread *t = s_script_cur;
    uint32_t sp = g_esp, bp = g_ebp, sbp = g_seh_ebp;
    volatile int fp = g_fp_top;

    if (!t) {
        fprintf(stderr, "[SCRIPT] wait outside a script thread\n");
        abort();
    }
    g_esp -= 2; MEM16(g_esp) = 0x202;   /* pushf (16-bit), pushal, fs:[0] */
    PUSH32(g_esp, g_eax); PUSH32(g_esp, g_ecx); PUSH32(g_esp, g_edx); PUSH32(g_esp, g_ebx);
    PUSH32(g_esp, sp - 2); PUSH32(g_esp, sbp); PUSH32(g_esp, g_esi); PUSH32(g_esp, g_edi);
    PUSH32(g_esp, MEM32(XBOX_FS_BASE));
    MEM32(slot) = g_esp;
    if (!setjmp(t->waiting)) {
        uint32_t save = g_esp, target;
        g_esp -= 0x80;
        g_ebp = g_seh_ebp = g_esp;
        PUSH32(g_esp, save);
        target = MEM32(0x00AAB784);
        PUSH32(g_esp, 0x002C2AA4u);
        RECOMP_ICALL_SAFE(target, g_esp + 8);
        g_esp = save;
        while (args--)
            PUSH32(g_esp, MEM32(arg[args]));
        target = MEM32(engine_fn);
        PUSH32(g_esp, 0x002C2ABAu);
        RECOMP_ICALL_SAFE(target, g_esp + 4);
        fprintf(stderr, "[SCRIPT] engine wait 0x%08X came back\n", target);
        abort();
    }
    t = s_script_cur;
    g_esp = MEM32(MEM32(SCRIPT_CURRENT) + 0x2C) - MEM32(MEM32(SCRIPT_CURRENT) + 0x34);
    POP32(g_esp, MEM32(XBOX_FS_BASE));
    POP32(g_esp, g_edi); POP32(g_esp, g_esi); g_esp += 8; POP32(g_esp, g_ebx);
    POP32(g_esp, g_edx); POP32(g_esp, g_ecx); POP32(g_esp, g_eax);
    g_esp += 2;                         /* popf */
    g_ebp = bp; g_seh_ebp = sbp;
    g_fp_top = fp;
    if (g_esp != sp) {                  /* host frames hold guest addresses */
        fprintf(stderr, "[SCRIPT] stack moved: 0x%08X -> 0x%08X\n", sp, g_esp);
        abort();
    }
    g_esp += 4;                         /* ret */
}
#undef eax

void sub_002C2A80(void)
{
    static const uint32_t a[] = { 0x00AAB6C4 };
    script_wait(0x00AAC7C8, 0x00AAB78C, a, 1);
}

void sub_002C2AC0(void)
{
    static const uint32_t a[] = { 0x00AAB6C8 };
    script_wait(0x00AAC7CC, 0x00AAB790, a, 1);
}

/* The flag at 0xAAB6E0 is a byte in a dword of its own. No comment on the next line: regen.sh would not see the function. */
void sub_002C2B00(void)
{
    static const uint32_t a[] = { 0x00AAB6D4, 0x00AAB6F0, 0x00AAB6D0, 0x00AAB6C0,
                                  0x00AAB6CC, 0x00AAB6E4, 0x00AAB6E0, 0x00AAB6D8 };
    MEM32(0x00AAB6E0) &= 0xFFu;
    script_wait(0x00AAC7D0, 0x00AAB794, a, 8);
}

/*
 * Return a function pointer to override the given Xbox VA, or NULL
 * to fall through to the auto-generated dispatch table.
 *
 * This is called on every indirect call (RECOMP_ICALL) and every
 * direct call through the dispatch table, so keep it fast. A chain
 * of if-statements on uint32_t compiles to a simple comparison
 * sequence; for large override tables, consider a sorted array
 * with binary search.
 *
 * Examples of common override patterns:
 *
 *   // Trace wrapper: log entry/exit around the generated function
 *   extern void sub_00012345(void);
 *   static void traced_sub_00012345(void) {
 *       fprintf(stderr, "[TRACE] sub_00012345 entered, eax=0x%08X\n", g_eax);
 *       sub_00012345();
 *       fprintf(stderr, "[TRACE] sub_00012345 returned, eax=0x%08X\n", g_eax);
 *   }
 *
 *   // Stub: skip a function entirely (return 0 in eax)
 *   static void stub_00067890(void) {
 *       g_eax = 0;
 *   }
 *
 *   // Fix: replace a broken lifted function with correct C
 *   static void fixed_sub_000ABCDE(void) {
 *       // Read arguments from stack/registers per calling convention
 *       uint32_t arg1 = g_ecx;
 *       uint32_t arg2 = MEM32(g_esp + 4);
 *       // ... correct implementation ...
 *       g_eax = result;
 *   }
 */
/* One case of the soldiers' state switch in sub_001B7650 that the analysis left
 * out (its table at 0x001B77E0 has 8 entries, the generated switch 6): without
 * it the stack stays 8 bytes off and the mission crashes. Checked for all 332
 * tables of the game: the only one. */
extern void sub_001A3410(void), sub_001A0280(void), sub_001B4800(void);
void sub_001B7774(void)
{
    MEM32(g_esi + 0xAC4) = 0x0087E210;
    MEM32(g_esi + 0x160) = 1;
    g_edx = 0x00A227E8;
    g_ecx = g_esi;
    PUSH32(g_esp, 0x001B775Du); sub_001A3410();
    g_edx &= 0xFFFFFF00u;
    g_ecx = g_esi;
    PUSH32(g_esp, 0x001B7766u); sub_001A0280();
    g_edx = g_ebx;
    g_ecx = g_esi;
    PUSH32(g_esp, 0x001B776Fu); sub_001B4800();
    POP32(g_esp, g_esi);
    g_eax = 0;
    POP32(g_esp, g_ebx);
    g_esp += 4;
}

recomp_func_t recomp_lookup_manual(uint32_t xbox_va)
{
    if (xbox_va == 0x001B7774u)
        return sub_001B7774;
    if (recomp_lookup_extra)
        return (recomp_func_t)recomp_lookup_extra(xbox_va);
    return (recomp_func_t)0;
}

/* ── ICALL failure logging ─────────────────────────────────── */

/*
 * Called when RECOMP_ICALL cannot resolve a target address.
 * This usually means one of:
 *   - A vtable dispatch to an address not in the dispatch table
 *   - A function pointer loaded from uninitialized or corrupt memory
 *   - A kernel thunk address that the bridge doesn't handle
 *
 * During early bring-up you will see many of these. Most are harmless
 * (the ICALL macro pops the dummy return address and continues).
 * Focus on the ones that cause crashes or incorrect behavior.
 */
void recomp_icall_fail_log(uint32_t va)
{
    fprintf(stderr, "[ICALL] Failed to resolve VA 0x%08X (total calls: %llu)\n",
            va, (unsigned long long)g_icall_count);

    /* Dump last 16 call targets from the ring buffer */
    fprintf(stderr, "  Recent ICALL targets:\n");
    for (int i = 0; i < 16; i++) {
        int idx = (g_icall_trace_idx - 16 + i) & 15;
        if (g_icall_trace[idx])
            fprintf(stderr, "    [%2d] 0x%08X\n", i, g_icall_trace[idx]);
    }
    fflush(stderr);
    {
        static int traces;
        void *pc[16];
        if (traces++ < 4) {             /* who: the functions' own names, from -rdynamic */
            fprintf(stderr, "  guest esp %08X: %08X %08X %08X %08X\n", g_esp, MEM32(g_esp), MEM32(g_esp + 4),
                    MEM32(g_esp + 8), MEM32(g_esp + 12));
            fflush(stderr);
            backtrace_symbols_fd(pc, backtrace(pc, 16), 2);
        }
    }
}

/* An indirect call whose target is not code: a null or wild function pointer.
 *
 * Skipping these is right -- calling a data address is worse -- but skipping
 * them *silently* is not. They almost always arrive inside a loop, so the
 * symptom is a hang with no output rather than a diagnosable null vtable call.
 *
 * Rate-limited per address: a spin can produce millions of these, and the
 * useful information is which addresses occur, not how often.
 */
void recomp_icall_not_code_log(uint32_t va)
{
    enum { SLOTS = 16 };
    static uint32_t seen[SLOTS];
    static uint64_t hits[SLOTS];
    static int count;
    int i;

    for (i = 0; i < count; i++)
        if (seen[i] == va)
            break;
    if (i == count) {
        if (count == SLOTS)
            return;
        seen[count] = va;
        hits[count] = 0;
        count++;
    }
    hits[i]++;
    /* Report at 1, 10, 100, 1000 ... rather than once. A single line says a
     * wild pointer was skipped; the progression says it is being skipped in a
     * loop, which is the difference between a curiosity and the reason the
     * title is hung. */
    {
        uint64_t n = hits[i];
        while (n >= 10 && n % 10 == 0)
            n /= 10;
        if (n != 1)
            return;
    }
    fprintf(stderr, "[ICALL] target 0x%08X is not code -- skipped %llu time(s) "
                    "(null or wild function pointer, at call #%llu)\n",
            va, (unsigned long long)hits[i],
            (unsigned long long)g_icall_count);
    fflush(stderr);
}

/* ── Untranslated instructions ───────────────────────────────────────────
 *
 * The lifter emits RECOMP_UNIMPL(text, va) at every instruction it has no
 * translation for, in place of the bare comment it used to leave. The
 * instruction is still a no-op; this only stops the omission being silent.
 * RECOMP_UNIMPL_TRAP=1 aborts at the first hit, at the guest address of the
 * cause rather than wherever the damage surfaces. */
#include <stdlib.h>

void recomp_unimpl(const char *text, uint32_t va)
{
    static int printed;
    const char *trap = recomp_env(RENV_UNIMPL_TRAP);
    int stop = trap && *trap && *trap != '0';

    if (printed < 50 || stop) {
        printed++;
        fprintf(stderr,
                "[UNIMPL] untranslated instruction REACHED: `%s` at 0x%08X"
                " (a no-op; set RECOMP_DEBUG=unimpl_trap to stop here)\n",
                text, va);
        fflush(stderr);
    }
    if (stop) abort();
}

/* ── The title's wait for its next frame ─────────────────────────────────
 *
 * Com_Frame (sub_0005C0A0's loop at 0x0005C0F4) polls its event loop until
 * `least` ms have passed since the last frame, with no sleep: a third of the
 * game thread's time, and on a 10 W laptop power the renderer needs. And its
 * 34 ms are 29.4 frames a second, one missed vblank in every 50; 33 lets the
 * flip, which waits for every second vblank, set the pace. regen.sh puts the
 * call on the loop's back edge. */
#include <time.h>
int com_frame_wait(uint32_t ms, uint32_t least)
{
    struct timespec t = { 0, 0 };
    if (least == 34)
        least = 33;
    if ((int32_t)ms >= (int32_t)least)
        return 0;
    t.tv_nsec = least - ms > 1 ? 1000000 : 250000;
    nanosleep(&t, NULL);
    return 1;
}
