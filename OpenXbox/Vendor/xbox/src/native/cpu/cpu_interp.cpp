// SPDX-License-Identifier: GPL-3.0-or-later
#include "native/cpu/cpu.h"

#include "native/core/irq.h"
#include "native/core/mmio.h"
#include "native/core/vm.h"
#include "x86i.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

using namespace x86i;

const char nc_cpu_backend[] = "interp";
extern "C" void (*nc_cpu_failed)(const char*) = nullptr;

struct NcCpu {
  Cpu* c;
  uint64_t regs[8];
  uint64_t rip;
  uint32_t flags;
  uint32_t loaded;
  NcCpuConfig cfg;
  u8** table;
  uint64_t paused;
  uint64_t freq;
  uint32_t nudges;
};
struct NcFrame : NcCpu {};

namespace {

constexpr uint64_t kTsc = 733333333;
constexpr u32 kPages = 1u << 20;
NcCpu* g_cpu;

struct Saved {
  u32 r[8];
  u32 eip, eflags;
  u32 top, fcw, fsw, ftag, mxcsr, pad;
  double st[8];
  s64 ix[8];
  u64 mm[8];
  Vec xmm[8];
};
static_assert(sizeof(Saved) <= sizeof(NcCpuContext));

inline NcFrame* frame(NcCpu* n) { return static_cast<NcFrame*>(n); }

void enter(NcCpu* n) {
  Cpu* c = n->c;
  for (int i = 0; i < 8; i++) n->regs[i] = c->r[i];
  n->rip = c->eip;
  n->flags = eflags(c);
}
void leave(NcCpu* n) {
  Cpu* c = n->c;
  for (int i = 0; i < 8; i++) c->r[i] = (u32)n->regs[i];
  c->eip = (u32)n->rip;
  set_eflags(c, n->flags);
}

void prot(uint32_t va, uint32_t len, int prot) {
  NcCpu* n = g_cpu;
  if (!n) return;
  const NcVm* vm = n->cfg.vm;
  for (uint64_t a = va; a < (uint64_t)va + len; a += NC_PAGE) {
    const u32 p = (u32)(a >> 12), e = vm->pte[p];
    u8* host = e & NC_PTE_VALID ? vm->phys + (e & ~(NC_PAGE - 1)) : nullptr;
    u8* old = __atomic_load_n(&n->table[2 * kPages + p], __ATOMIC_RELAXED);
    if (host && old != host) {
      if (old) invalidate(n->c, (u32)a, NC_PAGE);
      __atomic_store_n(&n->table[2 * kPages + p], host, __ATOMIC_RELAXED);
    }
    __atomic_store_n(&n->table[p], prot & PROT_READ ? host : nullptr, __ATOMIC_RELEASE);
    __atomic_store_n(&n->table[kPages + p], prot & PROT_WRITE ? host : nullptr, __ATOMIC_RELEASE);
  }
}

void report(NcCpu* n) {
  const Cpu* c = n->c;
  const NcVm* vm = n->cfg.vm;
  char b[1200];
  int k = snprintf(b, sizeof(b), "regs");
  for (int i = 0; i < 8; i++) k += snprintf(b + k, sizeof(b) - k, " %08x", c->r[i]);
  k += snprintf(b + k, sizeof(b) - k, " irq %u if %u | calls", c->irq.load(), c->iflag);
  for (u32 at = c->r[4], i = 0; i < 4096 && k < 1100; i++, at += 4) {
    if (nc_vm_phys(vm, at) == UINT32_MAX) continue;
    const u32 v = nc_vm_rd32(vm, at);
    if (v > 0x11000 && v < 0x180000 && nc_vm_phys(vm, v - 5) != UINT32_MAX && *(u8*)nc_vm_host(vm, v - 5) == 0xE8)
      k += snprintf(b + k, sizeof(b) - k, " %x", v);
  }
  nc_log("hakuX-lr-native-interp", "%s", b);
}

[[noreturn]] void failed(Cpu* c, const char* why) {
  if (nc_cpu_failed) nc_cpu_failed(why);
  c->stop = 1;
  abandon(c);
}

bool miss(void* o, Cpu* c, u32 va, u32 bytes, bool store, u64* v) {
  NcCpu* n = (NcCpu*)o;
  const NcVm* vm = n->cfg.vm;
  if (!(vm->pte[va >> 12] & NC_PTE_VALID) && n->cfg.mmio_window && n->cfg.mmio_window(va)) {
    if (!n->cfg.mmio(va, bytes, store, v) && !store) *v = ~0ull;
    return true;
  }
  enter(n);
  const char* why = nullptr;
  switch (n->cfg.fault(n->cfg.opaque, frame(n), va, store, &why)) {
    case 1:
      return false;
    case 2:
      leave(n);
      abandon(c);
    default:
      nc_log("hakuX-lr-native-interp", "guest fault at %08x (%s), eip %08x: %s", va, store ? "write" : "read", c->eip,
             why ? why : "not the guest's");
      report(n);
      failed(c, "the game used memory it does not have");
  }
}

void idle(void* o, u32 n) {
  NcCpu* c = (NcCpu*)o;
  if (n) nc_irq_nap(c->nudges, 50000ull << (n < 6 ? n - 1 : 4));
  c->nudges = nc_irq_nudges();
}

NcSysOp kind(NcCpu* n, Sys s, u32 imm) {
  switch (s) {
    case Sys::In: return NC_SYSOP_IN;
    case Sys::Out: return NC_SYSOP_OUT;
    case Sys::Ins: return NC_SYSOP_INS;
    case Sys::Outs: return NC_SYSOP_OUTS;
    case Sys::Cli: return NC_SYSOP_CLI;
    case Sys::Sti: return NC_SYSOP_STI;
    case Sys::Int: return NC_SYSOP_INT;
    case Sys::Int3: return NC_SYSOP_INT3;
    case Sys::Rdmsr: return NC_SYSOP_RDMSR;
    case Sys::Wrmsr: return NC_SYSOP_WRMSR;
    case Sys::Wbinvd: return NC_SYSOP_WBINVD;
    case Sys::Cpuid: return NC_SYSOP_CPUID;
    case Sys::Interrupt: return NC_SYSOP_INTERRUPT;
    case Sys::Hook: return NC_SYSOP_HOOK;
    case Sys::Ud: return imm ? NC_SYSOP_OTHER : NC_SYSOP_UD2;
    default: return NC_SYSOP_OTHER;
  }
}

bool sysop(void* o, Cpu* c, Sys s, u32 imm) {
  NcCpu* n = (NcCpu*)o;
  if (s == Sys::Hlt) return false;
  if (s == Sys::Rdtsc) {
    const uint64_t t = (uint64_t)((unsigned __int128)nc_cpu_guest_cycles(n) * kTsc / n->freq);
    c->r[0] = (u32)t;
    c->r[2] = (u32)(t >> 32);
    c->eip += c->syslen;
    return true;
  }
  if (s == Sys::Int && *(const u8*)nc_vm_host(n->cfg.vm, c->eip) != 0xCD) {
    nc_log("hakuX-lr-native-interp", "divide error at %08x", c->eip);
    failed(c, "the game divided by zero");
  }
  enter(n);
  const bool ok = n->cfg.sysop(n->cfg.opaque, frame(n), kind(n, s, imm), c->syslen);
  leave(n);
  return ok;
}

}

extern "C" {

NcCpu* nc_cpu_create(const NcCpuConfig* cfg, uint32_t fs_base) {
  if (!cfg->vm || !cfg->fault || !cfg->mmio) return nullptr;
  NcCpu* n = (NcCpu*)calloc(1, sizeof(NcCpu));
  n->cfg = *cfg;
  n->table = (u8**)nc_big_alloc(3 * (size_t)kPages * sizeof(u8*));
  if (!n->table) {
    free(n);
    return nullptr;
  }
  uint64_t f;
  __asm__("mrs %0, cntfrq_el0" : "=r"(f));
  n->freq = f;
  Cpu* c = create((u8*)n->table, fs_base);
  n->c = c;
  c->opaque = n;
  c->sysop = sysop;
  c->miss = miss;
  c->idle = idle;
  c->opaque = n;
  g_cpu = n;
  if (cfg->hook_query)
    c->hook = [](void* o, u32 eip) { return ((NcCpu*)o)->cfg.hook_query(((NcCpu*)o)->cfg.opaque, eip); };
  const NcVm* vm = cfg->vm;
  for (u32 p = 0; p < kPages; p++)
    if (vm->pte[p] & NC_PTE_VALID) prot(p << 12, NC_PAGE, vm->vprot[p]);
  if (cfg->mmio_direct) {
    NcMmioDirect d[NC_MMIO_DIRECT_MAX];
    const unsigned k = cfg->mmio_direct(d, NC_MMIO_DIRECT_MAX);
    for (unsigned i = 0; i < k; i++)
      if (!(vm->pte[d[i].addr >> 12] & NC_PTE_VALID)) n->table[d[i].addr >> 12] = d[i].host;
  }
  nc_vm_prot_hook = prot;
  return n;
}

void nc_cpu_destroy(NcCpu* n) {
  if (!n) return;
  if (g_cpu == n) {
    nc_vm_prot_hook = nullptr;
    g_cpu = nullptr;
  }
  destroy(n->c);
  nc_big_free(n->table, 3 * (size_t)kPages * sizeof(u8*));
  free(n);
}
void nc_cpu_thread_done(void) {}

void nc_context_init(NcCpu*, NcCpuContext* x, uint32_t eip, uint32_t esp) {
  memset(x, 0, sizeof(*x));
  Saved* s = (Saved*)x->blob;
  s->eip = eip;
  s->r[4] = esp;
  s->eflags = 0x202;
  s->fcw = 0x027F;
  s->mxcsr = 0x1F80;
}
void nc_context_set_gpr(NcCpuContext* x, int r, uint32_t v) { ((Saved*)x->blob)->r[r] = v; }
uint32_t nc_context_gpr(const NcCpuContext* x, int r) { return ((const Saved*)x->blob)->r[r]; }
uint32_t nc_context_eip(const NcCpuContext* x) { return ((const Saved*)x->blob)->eip; }
void nc_context_set_eip(NcCpuContext* x, uint32_t eip) { ((Saved*)x->blob)->eip = eip; }

void nc_context_export(const NcCpuContext* x, NcCpuState* s) {
  const Saved* k = (const Saved*)x->blob;
  memset(s, 0, sizeof(*s));
  s->rip = k->eip;
  for (int i = 0; i < 8; i++) {
    s->gregs[i] = k->r[i];
    memcpy(&s->mm[i][0], &k->st[i], 8);
    s->mm[i][1] = k->mm[i];
    memcpy(s->xmm[i], &k->xmm[i], 16);
    s->xmm[8 + i][0] = (uint64_t)k->ix[i];
  }
  for (int i = 0; i < 32; i++) s->flags[i] = (k->eflags >> i) & 1;
  s->flags[40] = (uint8_t)k->fsw;
  s->flags[41] = (uint8_t)(k->fsw >> 8);
  s->flags[42] = (uint8_t)k->top;
  s->pf_raw = k->ftag;
  s->mxcsr = k->mxcsr;
  s->fcw = (uint16_t)k->fcw;
}
void nc_context_import(NcCpuContext* x, const NcCpuState* s) {
  memset(x, 0, sizeof(*x));
  Saved* k = (Saved*)x->blob;
  k->eip = (u32)s->rip;
  for (int i = 0; i < 8; i++) {
    k->r[i] = (u32)s->gregs[i];
    memcpy(&k->st[i], &s->mm[i][0], 8);
    k->mm[i] = s->mm[i][1];
    memcpy(&k->xmm[i], s->xmm[i], 16);
    k->ix[i] = (s64)s->xmm[8 + i][0];
  }
  for (int i = 0; i < 32; i++) k->eflags |= (u32)(s->flags[i] & 1) << i;
  k->fsw = s->flags[40] | s->flags[41] << 8;
  k->top = s->flags[42];
  k->ftag = s->pf_raw;
  k->mxcsr = s->mxcsr;
  k->fcw = s->fcw;
}

void nc_frame_save(const NcFrame* f, NcCpuContext* x) {
  Saved* s = (Saved*)x->blob;
  const Cpu* c = f->c;
  for (int i = 0; i < 8; i++) s->r[i] = (u32)f->regs[i];
  s->eip = (u32)f->rip;
  s->eflags = f->flags;
  s->top = c->top;
  s->fcw = c->fcw;
  s->fsw = c->fsw;
  s->ftag = c->ftag;
  s->mxcsr = c->mxcsr;
  memcpy(s->st, c->st, sizeof(s->st));
  memcpy(s->ix, c->ix, sizeof(s->ix));
  memcpy(s->mm, c->mm, sizeof(s->mm));
  memcpy(s->xmm, c->xmm, sizeof(s->xmm));
}
void nc_frame_load(NcFrame* f, const NcCpuContext* x) {
  const Saved* s = (const Saved*)x->blob;
  Cpu* c = f->c;
  for (int i = 0; i < 8; i++) f->regs[i] = s->r[i];
  f->rip = s->eip;
  f->flags = s->eflags;
  c->top = s->top;
  set_fcw(c, s->fcw);
  c->fsw = s->fsw;
  c->ftag = s->ftag;
  c->mxcsr = s->mxcsr;
  memcpy(c->st, s->st, sizeof(s->st));
  memcpy(c->ix, s->ix, sizeof(s->ix));
  memcpy(c->mm, s->mm, sizeof(s->mm));
  memcpy(c->xmm, s->xmm, sizeof(s->xmm));
}

uint32_t nc_frame_gpr(const NcFrame* f, int r) { return (uint32_t)f->regs[r]; }
void nc_frame_set_gpr(NcFrame* f, int r, uint32_t v) { f->regs[r] = v; }
uint32_t nc_frame_eip(const NcFrame* f) { return (uint32_t)f->rip; }
void nc_frame_set_eip(NcFrame* f, uint32_t v) { f->rip = v; }
bool nc_frame_if(const NcFrame* f) { return f->flags & 0x200; }
void nc_frame_set_if(NcFrame* f, bool on) { f->flags = on ? f->flags | 0x200 : f->flags & ~0x200u; }
uint16_t nc_frame_cs(const NcFrame*) { return 0x1B; }
uint32_t nc_frame_eflags(NcFrame* f) { return f->flags; }
void nc_frame_set_eflags(NcFrame* f, uint32_t v) { f->flags = v | 2; }
uint64_t* nc_frame_regs(NcFrame* f) { return f->regs; }
uint64_t* nc_frame_rip(NcFrame* f) { return &f->rip; }
void nc_frame_clear_interrupt(NcFrame* f) { f->c->irq.fetch_and(~kIrqLine, std::memory_order_acq_rel); }
void nc_frame_bypass_hook(NcFrame* f) {
  f->c->bypass = (u32)f->rip;
  f->c->bypassing = 1;
}

void nc_cpu_run(NcCpu* n, const NcCpuContext* x) {
  enter(n);
  nc_frame_load(frame(n), x);
  leave(n);
  run(n->c);
}
void nc_cpu_invalidate(NcCpu* n, uint32_t va, uint32_t len) {
  if (n) invalidate(n->c, va, len);
}
void nc_cpu_state_capture(NcCpu*, bool) {}
bool nc_cpu_x87_single_check(NcCpu*) { return false; }
bool nc_cpu_x87_single(NcCpu*) { return false; }
void nc_cpu_x87_single_restore(NcCpu*) {}
void nc_cpu_request_interrupt(NcCpu* n) { n->c->irq.fetch_or(kIrqLine, std::memory_order_acq_rel); }

uint64_t nc_cpu_host_cycles(void) {
  uint64_t v;
  __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v));
  return v;
}
void nc_cpu_cycle_offset_add(NcCpu* n, uint64_t t) { n->paused += t; }
uint64_t nc_cpu_guest_cycles(NcCpu* n) { return nc_cpu_host_cycles() - n->paused; }
void nc_cpu_guest_cycles_set(NcCpu* n, uint64_t t) { n->paused = nc_cpu_host_cycles() - t; }

uint32_t nc_cpu_guest_eip_at(NcCpu*, uintptr_t) { return 0; }
bool nc_cpu_sample_pc(NcCpu* n, uintptr_t, uint32_t* eip) {
  *eip = n && n->c ? n->c->eip : 0;
  return false;
}
NcFrame* nc_cpu_fault_frame(NcCpu*, void*) { return nullptr; }
void nc_cpu_fault_resume(NcCpu*, void*) {}
bool nc_cpu_fault_is_write(const void*) { return false; }
bool nc_cpu_unaligned_fault(NcCpu*, int, void*) { return false; }
bool nc_cpu_callret_fault(NcCpu*, uintptr_t, void*) { return false; }
uint64_t nc_cpu_guest_ops(NcCpu* n) { return n->c->icount; }

}
