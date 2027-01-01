#ifndef XENIA_CPU_BACKEND_INTERP_INTERP_PEEPHOLE_H_
#define XENIA_CPU_BACKEND_INTERP_INTERP_PEEPHOLE_H_

namespace peephole {

enum Rule : unsigned {
  kLoadExtend = 2,
  kComparePair,
  kMoveCompare,
  kFieldBranch,
  kCompareBranch,
  kLoad32Pair,
  kStore32Pair,
  kMoveComparePair,
  kConditionalPoll,
  kJumpPoll,
  kAddMask,
  kAddPair,
  kVectorLoadSwap,
  kVectorSwapMove,
  kVectorLoadMove,
  kAddXor,
  kLoadMoves,
  kMoveCall,
  kAddBranch,
  kFlagsBranch,
  kLoadSingle,
  kSubStore,
  kLoadAdd,
  kElementPair,
  kIntPair,
  kPermutePair,
};

constexpr int32_t kSo = int32_t(offsetof(ppc::PPCContext, xer_so));

template <bool Store, bool Mutate>
inline void Access(uint8_t* c, uint8_t* m, int32_t base, int32_t slot, uint32_t offset) {
  const uint32_t address = Ld<uint32_t>(c, base) + offset;
  if constexpr (Store) {
    const uint32_t value = ByteSwap(Ld<uint32_t>(c, slot) ^ uint32_t(Mutate));
    std::memcpy(Host(m, address), &value, sizeof(value));
  } else {
    uint32_t value;
    std::memcpy(&value, Host(m, address), sizeof(value));
    St<uint64_t>(c, slot, ByteSwap(value) ^ uint32_t(Mutate));
  }
}

template <bool Store, bool Mutate, Handler kNext = nullptr>
INTERP_CC void HMemoryPairAdj(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t address = Ld<uint32_t>(c, r->a) + uint32_t(r->imm);
  constexpr uint32_t step = Mutate ? 8 : 4;
  if constexpr (Store) {
    const uint32_t first = ByteSwap(Ld<uint32_t>(c, r->d));
    const uint32_t second = ByteSwap(Ld<uint32_t>(c, r->b));
    std::memcpy(Host(m, address), &first, 4);
    std::memcpy(Host(m, address + step), &second, 4);
  } else {
    uint32_t first, second;
    std::memcpy(&first, Host(m, address), 4);
    St<uint64_t>(c, r->d, ByteSwap(first));
    std::memcpy(&second, Host(m, address + step), 4);
    St<uint64_t>(c, r->b, ByteSwap(second));
  }
  NEXT();
}

template <bool Store, bool Mutate, Handler kNext = nullptr>
INTERP_CC void HMemoryPair(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  Access<Store, false>(c, m, r->a, r->d, uint32_t(r->imm));
  Access<Store, Mutate>(c, m, r->e, r->b, uint32_t(r->imm >> 32));
  NEXT();
}

template <bool Mutate, Handler kNext = nullptr>
INTERP_CC void HLoadExtend(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  uint32_t value;
  std::memcpy(&value, Host(m, Ld<uint32_t>(c, r->a) + uint32_t(r->imm)), sizeof(value));
  value = ByteSwap(value);
  St<uint32_t>(c, r->d, value);
  St<uint64_t>(c, r->b, value ^ uint32_t(Mutate));
  NEXT();
}

template <bool Mutate, Handler kNext = nullptr>
INTERP_CC void HMoveCompare(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  St<uint8_t>(c, r->d, uint8_t(r->b) ^ uint8_t(Mutate));
  St<uint8_t>(c, r->e, Ld<uint32_t>(c, r->a) != uint32_t(r->imm));
  NEXT();
}

template <bool Move, bool Mutate, Handler kNext = nullptr>
INTERP_CC void HComparePair(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const bool eq = Ld<uint32_t>(c, r->a) == uint32_t(r->imm);
  const uint8_t flags[] = {uint8_t(r->b), uint8_t(!eq ^ Mutate), uint8_t(eq),
                           Ld<uint8_t>(c, kSo)};
  std::memcpy(c + r->d, flags + !Move, Move ? 4 : 3);
  NEXT();
}

template <bool Mutate, bool Xor = false, Handler kNext = nullptr>
INTERP_CC void HAddMask(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint64_t sum = Ld<uint64_t>(c, r->a) + Ld<uint64_t>(c, r->b);
  St<uint64_t>(c, r->d, sum);
  const uint64_t result = Xor ? (sum ^ r->imm) : (sum & r->imm);
  St<uint64_t>(c, r->e, result ^ uint64_t(Mutate));
  NEXT();
}

template <bool Mutate, Handler kNext = nullptr>
INTERP_CC void HAddPair(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint64_t x = uint64_t(int64_t(int32_t(r->imm)));
  const uint64_t y = uint64_t(int64_t(int32_t(r->imm >> 32)));
  St<uint64_t>(c, r->d, Ld<uint64_t>(c, r->a) + x);
  St<uint64_t>(c, r->e, Ld<uint64_t>(c, r->b) + y + uint64_t(Mutate));
  NEXT();
}

template <bool Load, bool Mutate, bool SwappedLoad = false, Handler kNext = nullptr>
INTERP_CC void HVectorPair(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const auto v = Load ? vld1q_u8(Host(m, Ld<uint32_t>(c, r->a))) : LdV(c, r->a);
  const auto swapped = Rev32(v);
  StV(c, r->d, Load && !SwappedLoad ? v : swapped);
  StV(c, r->e, Mutate ? v : swapped);
  NEXT();
}

enum Edge : unsigned { None = 0, Taken = 1, Fall = 2, Both = 3 };

inline bool StartsWithPoll(const Rec* p) {
#ifdef INTERP_COUNT
  if (p->h == &HCountGuest) ++p;
#endif
  return p->h == &HPreempt<>;
}

[[gnu::noinline]] INTERP_CC inline void HYield(const Rec* r, uint8_t* c, uint8_t* m) {
  auto* ctx = reinterpret_cast<ppc::PPCContext*>(c);
  ctx->preempt_requested = 0;
  ctx->capture_pc = uint32_t(r->b);
  ctx->entry_ret = 0;
  if (auto yield = preempt_yield_handler) {
    yield(ctx);
    c[kSlotFpMode] = kFpUnknown;
  }
  NEXT();
}

[[gnu::always_inline]] INTERP_CC inline void HPoll(const Rec* r, uint8_t* c, uint8_t* m) {
#ifdef INTERP_COUNT
  if (r->h == &HCountGuest) {
    Counts().guest += r->imm;
    ++r;
  }
#endif
  if (reinterpret_cast<ppc::PPCContext*>(c)->preempt_requested) [[unlikely]] {
    [[clang::musttail]] return HYield(r, c, m);
  }
  NEXT();
}

#define FOLLOW_EDGE(test)                                              \
  do {                                                                  \
    if (test) {                                                         \
      if constexpr (Edges & Taken) {                                    \
        [[clang::musttail]] return HPoll(r->BranchTarget(), c, m);      \
      }                                                                 \
      JUMP(r->BranchTarget());                                          \
    }                                                                   \
    if constexpr (Edges & Fall) {                                       \
      [[clang::musttail]] return HPoll(r + 1, c, m);                    \
    }                                                                   \
    NEXT();                                                             \
  } while (0)

template <bool When, unsigned Edges, Handler kNext = nullptr>
INTERP_CC void HIfPoll(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  FOLLOW_EDGE((Ld<uint8_t>(c, r->a) != 0) == When);
}

template <bool Mutate>
INTERP_CC void HJumpPoll(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const Rec* target = r->BranchTarget();
  if constexpr (Mutate) {
    NEXT();
  }
  [[clang::musttail]] return HPoll(target, c, m);
}

template <bool When, unsigned Edges = None, Handler kNext = nullptr>
INTERP_CC void HCompareBranch(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const bool eq = Ld<uint32_t>(c, r->a) == uint32_t(r->imm);
  St<uint8_t>(c, r->b, eq);
  St<uint8_t>(c, r->b + 1, Ld<uint8_t>(c, kSo));
  FOLLOW_EDGE(eq == When);
}

template <typename T, bool Immediate, int Bit, bool When, unsigned Edges = None, Handler kNext = nullptr>
INTERP_CC void HFieldBranch(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const T lhs = Ld<T>(c, r->a);
  const T rhs = Immediate ? T(uint32_t(r->imm)) : Ld<T>(c, int32_t(r->imm));
  const uint8_t field[] = {uint8_t(lhs < rhs), uint8_t(lhs > rhs),
                           uint8_t(lhs == rhs), Ld<uint8_t>(c, kSo)};
  std::memcpy(c + r->b, field, sizeof(field));
  FOLLOW_EDGE(bool(field[Bit]) == When);
}

inline uint64_t Pack32(uint32_t lo, uint32_t hi) {
  return uint64_t(lo) | (uint64_t(hi) << 32);
}

inline bool Signed32(uint64_t value) {
  return value == uint64_t(int64_t(int32_t(value)));
}

template <bool Mutate, Handler kNext = nullptr>
INTERP_CC void HLoadMoves(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t addr = Ld<uint32_t>(c, r->a) + uint32_t(r->imm);
  uint32_t value;
  std::memcpy(&value, Host(m, addr), sizeof(value));
  St<uint64_t>(c, r->d, ByteSwap(value));
  St<uint64_t>(c, r->b, Ld<uint64_t>(c, r->e));
  const int32_t dst = int16_t(r->imm >> 32);
  const int32_t src = int16_t(r->imm >> 48);
  St<uint64_t>(c, dst, Ld<uint64_t>(c, src) ^ uint64_t(Mutate));
  NEXT();
}

template <bool Mutate>
INTERP_CC void HMoveCall(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const auto dst = int32_t(r->imm);
  const auto src = int32_t(r->imm >> 32);
  St<uint64_t>(c, dst, Ld<uint64_t>(c, src) ^ uint64_t(Mutate));
  St<uint64_t>(c, r->e, uint32_t(r->d));
  DirectCall<false>(r, c, m);
  NEXT();
}

template <bool Mutate, Handler kNext = nullptr>
INTERP_CC void HLoadSingle(const Rec* r, uint8_t* c, uint8_t* m) {
  const uint32_t addr = Ld<uint32_t>(c, r->e) + uint32_t(r->imm);
  uint32_t value;
  std::memcpy(&value, Host(m, addr), sizeof(value));
  St<uint32_t>(c, r->a, ByteSwap(value) ^ uint32_t(Mutate));
  [[clang::musttail]] return HUnpackSingle<kNext>(r, c, m);
}

template <bool Mutate, Handler kNext = nullptr>
INTERP_CC void HLoadAdd(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t addr = Ld<uint32_t>(c, r->a) + uint32_t(r->imm);
  uint32_t value;
  std::memcpy(&value, Host(m, addr), sizeof(value));
  const uint64_t extended = ByteSwap(value);
  St<uint64_t>(c, r->d, extended);
  St<uint64_t>(c, r->e, extended + Ld<uint64_t>(c, r->b) + uint64_t(Mutate));
  NEXT();
}

template <bool Mutate, Handler kNext = nullptr>
INTERP_CC void HSubStore(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint64_t address = Ld<uint64_t>(c, r->a) - r->imm;
  St<uint64_t>(c, r->d, address);
  const uint32_t word = ByteSwap(Ld<uint32_t>(c, r->e) ^ uint32_t(Mutate));
  std::memcpy(Host(m, uint32_t(address)), &word, sizeof(word));
  NEXT();
}

template <bool When, unsigned Edges = None, Handler kNext = nullptr>
INTERP_CC void HAddBranch(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const auto sum = Ld<uint64_t>(c, r->a) + uint64_t(int64_t(int32_t(r->imm)));
  St<uint64_t>(c, r->b, sum);
  const bool condition = Ld<uint8_t>(c, int32_t(r->imm >> 32)) != 0;
  FOLLOW_EDGE(condition == When);
}

template <bool When, unsigned Edges = None, Handler kNext = nullptr>
INTERP_CC void HFlagsBranch(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const bool eq = Ld<uint32_t>(c, r->a) == uint32_t(r->imm);
  const uint8_t flags[] = {uint8_t(r->imm >> 32), uint8_t(!eq), uint8_t(eq),
                           Ld<uint8_t>(c, kSo)};
  std::memcpy(c + r->b, flags, sizeof(flags));
  FOLLOW_EDGE(eq == When);
}

#undef FOLLOW_EDGE

template <bool When, typename T, bool Immediate, int Bit>
inline bool BindField(Rec& branch, unsigned edges) {
  if (branch.h != &HFieldBranch<T, Immediate, Bit, When>) return false;
  branch.h = edges == Taken ? &HFieldBranch<T, Immediate, Bit, When, Taken>
           : edges == Fall ? &HFieldBranch<T, Immediate, Bit, When, Fall>
                           : &HFieldBranch<T, Immediate, Bit, When, Both>;
  return true;
}

template <bool When, typename T, bool Immediate>
inline bool BindFieldBits(Rec& branch, unsigned edges) {
  return BindField<When, T, Immediate, 0>(branch, edges) ||
         BindField<When, T, Immediate, 1>(branch, edges) ||
         BindField<When, T, Immediate, 2>(branch, edges);
}

template <bool When>
inline bool BindConditional(Rec& branch, unsigned edges, bool mutate) {
  if (branch.h == &HBrIf<uint8_t, When>) {
    branch.h = mutate ? &HBrIf<uint8_t, !When>
             : edges == Taken ? &HIfPoll<When, Taken>
             : edges == Fall ? &HIfPoll<When, Fall> : &HIfPoll<When, Both>;
    return true;
  }
  if (branch.h == &HCompareBranch<When>) {
    branch.h = edges == Taken ? &HCompareBranch<When, Taken>
             : edges == Fall ? &HCompareBranch<When, Fall> : &HCompareBranch<When, Both>;
    return true;
  }
  if (branch.h == &HAddBranch<When>) {
    branch.h = edges == Taken ? &HAddBranch<When, Taken>
             : edges == Fall ? &HAddBranch<When, Fall> : &HAddBranch<When, Both>;
    return true;
  }
  if (branch.h == &HFlagsBranch<When>) {
    branch.h = edges == Taken ? &HFlagsBranch<When, Taken>
             : edges == Fall ? &HFlagsBranch<When, Fall> : &HFlagsBranch<When, Both>;
    return true;
  }
  return BindFieldBits<When, int32_t, true>(branch, edges) ||
         BindFieldBits<When, uint32_t, true>(branch, edges) ||
         BindFieldBits<When, int32_t, false>(branch, edges) ||
         BindFieldBits<When, uint32_t, false>(branch, edges);
}

template <typename T, bool Immediate, int Bit>
inline Handler FieldSense(bool when) {
  return when ? &HFieldBranch<T, Immediate, Bit, true>
              : &HFieldBranch<T, Immediate, Bit, false>;
}

template <typename T, bool Immediate>
inline Handler FieldHandler(int bit, bool when) {
  if (bit == 0) return FieldSense<T, Immediate, 0>(when);
  if (bit == 1) return FieldSense<T, Immediate, 1>(when);
  return FieldSense<T, Immediate, 2>(when);
}

template <bool Store>
inline void PackMemory(Rec& x, const Rec& y, bool mutate) {
  const uint64_t offsets = x.Immediate32() | (uint64_t(y.Immediate32()) << 32);
  if constexpr (Store) x.d = x.e;
  x.b = Store ? y.e : y.d;
  x.e = y.a;
  x.imm = offsets;
  x.h = mutate ? &HMemoryPair<Store, true> : &HMemoryPair<Store, false>;
  static const bool off = std::getenv("INTERP_NOFUSE") && (std::atoi(std::getenv("INTERP_NOFUSE")) & 524288);
  static const bool adj_mut = std::getenv("INTERP_MUTATE") && std::atoi(std::getenv("INTERP_MUTATE")) == 136;
  if (!mutate && !off && x.a == x.e && uint32_t(offsets >> 32) == uint32_t(offsets) + 4u &&
      (Store || int64_t(x.d) + 8 <= x.a || int64_t(x.a) + 4 <= x.d)) {
    x.h = adj_mut ? &HMemoryPairAdj<Store, true> : &HMemoryPairAdj<Store, false>;
  }
}

inline bool Disjoint(int32_t first, int width, int32_t other, int bytes) {
  return int64_t(first) + width <= other || int64_t(other) + bytes <= first;
}

inline bool ComparePair(const Rec& x, const Rec& y) {
  return x.h == &HCmp<uint32_t, kNe, kRI> && y.h == &HCmpSo<uint32_t, kEq, kRI> &&
         x.a == y.a && uint32_t(x.imm) == uint32_t(y.imm) &&
         int64_t(x.d) + 1 == y.d && int64_t(x.d) + 2 == y.e &&
         Disjoint(x.d, 1, x.a, 4) && Disjoint(x.d, 2, kSo, 1);
}

constexpr unsigned kVectorPairs = (1u << kElementPair) | (1u << kIntPair) |
                                  (1u << kPermutePair);

template <typename T, bool Swap, bool Fold, int Mode, bool Shared, Handler kNext = nullptr>
INTERP_CC void HElementPair(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  uint32_t first = Ld<uint32_t>(c, r->a);
  uint32_t other = Ld<uint32_t>(c, r->d);
  if constexpr (Mode == kEaRegReg) {
    const uint32_t index = Ld<uint32_t>(c, r->b);
    first += index;
    other += Shared ? index : Ld<uint32_t>(c, int32_t(r->imm));
  } else if constexpr (Mode == kEaRegImm) {
    first += uint32_t(r->imm);
    other += uint32_t(r->imm >> 32);
  }
  StoreElement<T, Swap, Fold>(c, m, r->e, first);
  StoreElement<T, Swap, Fold>(c, m, r->e, other);
  NEXT();
}

template <typename T, bool Swap, bool Fold>
inline bool ElementPair(Rec& x, const Rec& y) {
  if (x.h == &HStoreElem<T, Swap, Fold, kEaRegReg>) {
    x.h = x.b == y.b ? &HElementPair<T, Swap, Fold, kEaRegReg, true>
                     : &HElementPair<T, Swap, Fold, kEaRegReg, false>;
    x.imm = uint32_t(y.b);
  } else if (x.h == &HStoreElem<T, Swap, Fold, kEaReg>) {
    x.h = &HElementPair<T, Swap, Fold, kEaReg, false>;
  } else if (x.h == &HStoreElem<T, Swap, Fold, kEaRegImm>) {
    x.h = &HElementPair<T, Swap, Fold, kEaRegImm, false>;
    x.imm = Pack32(uint32_t(x.imm), uint32_t(y.imm));
  } else {
    return false;
  }
  x.d = y.a;
  return true;
}

template <typename T>
inline bool ElementPair(Rec& x, const Rec& y) {
  return ElementPair<T, true, true>(x, y) || ElementPair<T, true, false>(x, y) ||
         ElementPair<T, false, true>(x, y) || ElementPair<T, false, false>(x, y);
}

template <int W, int Op, unsigned Forward, Handler kNext = nullptr>
INTERP_CC void HIntPair(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const auto first = VInt<W, Op>(LdV(c, r->a), LdV(c, r->b));
  StV(c, r->d, first);
  int32_t offsets[2];
  std::memcpy(offsets, &r->imm, sizeof(offsets));
  const auto lhs = (Forward & 1) ? first : LdV(c, offsets[0]);
  const auto rhs = (Forward & 2) ? first : LdV(c, offsets[1]);
  StV(c, r->e, VInt<W, Op>(lhs, rhs));
  NEXT();
}

template <int W, int Op, bool Forward>
INTERP_CC void HIntLiteralPair(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const auto first = VInt<W, Op>(LdV(c, r->a), ImmV(r));
  StV(c, r->d, first);
  const auto lhs = Forward ? first : LdV(c, r[1].a);
  StV(c, r[1].d, VInt<W, Op>(lhs, ImmV(r + 1)));
  [[clang::musttail]] return r[2].h(r + 2, c, m);
}

struct IntPair {
  Handler handlers[4];
  bool literal;
};

template <int W, int... Ops>
inline void AddIntPairs(std::unordered_map<Handler, IntPair>& table,
                        std::integer_sequence<int, Ops...>) {
  ((table[&HVInt<W, Ops, kRR>] = IntPair{{
        &HIntPair<W, Ops, 0>, &HIntPair<W, Ops, 1>,
        &HIntPair<W, Ops, 2>, &HIntPair<W, Ops, 3>}, false}), ...);
  ((table[&HVInt<W, Ops, kRI>] = IntPair{{
        &HIntLiteralPair<W, Ops, false>, &HIntLiteralPair<W, Ops, true>}, true}), ...);
}

inline const IntPair* FindIntPair(Handler h) {
  static const auto pairs = [] {
    std::unordered_map<Handler, IntPair> table;
    using Ops = std::make_integer_sequence<int, kViRotl + 1>;
    AddIntPairs<8>(table, Ops{});
    AddIntPairs<16>(table, Ops{});
    AddIntPairs<32>(table, Ops{});
    return table;
  }();
  const auto it = pairs.find(h);
  return it == pairs.end() ? nullptr : &it->second;
}

INTERP_CC inline void HPermutePair(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  PermuteBytes(c, r->d, LdV(c, r->a), r->b, r->e);
  int16_t offsets[4];
  std::memcpy(offsets, &r->imm, sizeof(offsets));
  PermuteBytes(c, offsets[0], LdV(c, offsets[1]), offsets[2], offsets[3]);
  NEXT();
}

INTERP_CC inline void HPermuteWidePair(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  for (int i = 0; i < 2; ++i) {
    const Rec& p = r[i];
    PermuteBytes(c, p.d, p.a == INT32_MIN ? ImmV(&p) : LdV(c, p.a), p.b, p.e);
  }
  [[clang::musttail]] return r[2].h(r + 2, c, m);
}

struct Rules {
  unsigned mask;
  int mutation;

  bool Enabled(Rule rule) const { return (mask & (1u << rule)) != 0; }
  bool Mutate(Rule rule) const { return mutation == 101 + int(rule); }

  bool Branch(Rec& x, const Rec& y) const {
    const bool when = y.h == &HBrIf<uint8_t, true>;
    if (!when && y.h != &HBrIf<uint8_t, false>) return false;
    if (Enabled(kAddBranch) && x.h == &HBin<uint64_t, kAdd, kRI> &&
        Signed32(x.imm)) {
      x.h = when != Mutate(kAddBranch) ? &HAddBranch<true> : &HAddBranch<false>;
      x.b = x.d;
      x.imm = Pack32(uint32_t(x.imm), y.a);
      return true;
    }
    const int64_t bit = int64_t(y.a) - x.d;
    if (Enabled(kFlagsBranch) && x.h == &HComparePair<true, false> &&
        (bit == 1 || bit == 2)) {
      const bool sense = when ^ (bit == 1) ^ Mutate(kFlagsBranch);
      x.h = sense ? &HFlagsBranch<true> : &HFlagsBranch<false>;
      x.imm = Pack32(uint32_t(x.imm), uint8_t(x.b));
      x.b = x.d;
      return true;
    }
    if (Enabled(kCompareBranch) && x.h == &HCmpSo<uint32_t, kEq, kRI> &&
        bit == 0 && int64_t(x.d) + 1 == x.e) {
      x.h = when != Mutate(kCompareBranch) ? &HCompareBranch<true> : &HCompareBranch<false>;
      x.b = x.d;
      return true;
    }
    if (!Enabled(kFieldBranch) || bit < 0 || bit > 2 || x.e != kSo) return false;
    const bool sense = when != Mutate(kFieldBranch);
    if (x.h == &HCrField<uint32_t, kRI, false>) {
      x.h = FieldHandler<int32_t, true>(int(bit), sense);
    } else if (x.h == &HCrField<uint32_t, kRI, true>) {
      x.h = FieldHandler<uint32_t, true>(int(bit), sense);
    } else if (x.h == &HCrField<uint32_t, kRR, false>) {
      x.h = FieldHandler<int32_t, false>(int(bit), sense);
      x.imm = uint32_t(x.b);
    } else if (x.h == &HCrField<uint32_t, kRR, true>) {
      x.h = FieldHandler<uint32_t, false>(int(bit), sense);
      x.imm = uint32_t(x.b);
    } else {
      return false;
    }
    x.b = x.d;
    return true;
  }

  bool VectorPair(Rec& x, const Rec& y, bool& keep_second) const {
    if (Enabled(kElementPair) && x.e == y.e &&
        (ElementPair<uint32_t>(x, y) || ElementPair<uint16_t>(x, y) ||
         ElementPair<uint8_t>(x, y))) {
#if defined(INTERP_MUTATION_TESTS)
      if (mutation == 140) x.d = x.a;
#endif
      return true;
    }
    if (Enabled(kPermutePair) && x.h == &HPermuteBytes<>) {
#if defined(INTERP_MUTATION_TESTS)
      if (mutation == 142) std::swap(x.b, x.e);
#endif
      if (x.a == INT32_MIN || int16_t(y.d) != y.d || int16_t(y.a) != y.a ||
          int16_t(y.b) != y.b || int16_t(y.e) != y.e) {
        x.h = &HPermuteWidePair;
        keep_second = true;
      } else {
        const int16_t offsets[] = {int16_t(y.d), int16_t(y.a),
                                   int16_t(y.b), int16_t(y.e)};
        std::memcpy(&x.imm, offsets, sizeof(offsets));
        x.h = &HPermutePair;
      }
      return true;
    }
    if (Enabled(kIntPair)) {
      if (const auto* pair = FindIntPair(x.h)) {
#if defined(INTERP_MUTATION_TESTS)
        if (mutation == 141 && !pair->literal) x.b = x.a;
#endif
        const unsigned forward = unsigned(x.d == y.a) |
                                 (unsigned(!pair->literal && x.d == y.b) << 1);
        x.h = pair->handlers[forward];
        if (pair->literal) {
          keep_second = true;
        } else {
          x.e = y.d;
          x.imm = Pack32(uint32_t(y.a), uint32_t(y.b));
        }
        return true;
      }
    }
    return false;
  }

  size_t Fuse(Rec& x, const Rec& y, const Rec* z, bool& keep_second) const {
    if (x.h == y.h) {
      if ((mask & kVectorPairs) && VectorPair(x, y, keep_second)) return 2;
      if (Enabled(kAddPair) && x.h == &HBin<uint64_t, kAdd, kRI> &&
          Signed32(x.imm) && Signed32(y.imm)) {
        x.h = Mutate(kAddPair) ? &HAddPair<true> : &HAddPair<false>;
        x.imm = Pack32(uint32_t(x.imm), uint32_t(y.imm));
        x.b = y.a;
        x.e = y.d;
      } else if (Enabled(kLoad32Pair) &&
                 x.h == &HLoadX<uint32_t, true, kImmOff, uint64_t, false>) {
        PackMemory<false>(x, y, Mutate(kLoad32Pair));
      } else if (Enabled(kStore32Pair) && x.h == &HStore<uint32_t, true, kImmOff, false>) {
        PackMemory<true>(x, y, Mutate(kStore32Pair));
      } else {
        return 1;
      }
    } else if (Enabled(kLoadAdd) &&
               x.h == &HLoadX<uint32_t, true, kImmOff, uint64_t, false> &&
               y.h == &HBin<uint64_t, kAdd, kRR> && (x.d == y.a || x.d == y.b)) {
      x.imm = x.Immediate32();
      x.b = x.d == y.a ? y.b : y.a;
      x.e = y.d;
      x.h = Mutate(kLoadAdd) ? &HLoadAdd<true> : &HLoadAdd<false>;
    } else if (Enabled(kLoadMoves) &&
               x.h == &HLoadX<uint32_t, true, kImmOff, uint64_t, false> &&
               y.h == &HMov2<kRR, kRR> && int16_t(y.b) == y.b && int16_t(y.e) == y.e) {
      x.imm = uint64_t(x.Immediate32()) | (uint64_t(uint16_t(y.b)) << 32) |
              (uint64_t(uint16_t(y.e)) << 48);
      x.b = y.d;
      x.e = y.a;
      x.h = Mutate(kLoadMoves) ? &HLoadMoves<true> : &HLoadMoves<false>;
    } else if (Enabled(kMoveCall) && x.h == &HMov<uint64_t, kRR> &&
               y.h == &HCallRet<true> && !y.imm) {
      const auto move = Pack32(x.d, x.a);
      x = y;
      x.imm = move;
      x.h = Mutate(kMoveCall) ? &HMoveCall<true> : &HMoveCall<false>;
    } else if (Enabled(kLoadSingle) &&
               (x.h == &HLoad<uint32_t, true, kNoOff> ||
                x.h == &HLoad<uint32_t, true, kImmOff>) &&
               y.h == &HUnpackSingle<> && y.a == x.d) {
      x.imm = x.h == &HLoad<uint32_t, true, kImmOff> ? x.Immediate32() : 0;
      x.e = x.a;
      x.a = x.d;
      x.d = y.d;
      x.h = Mutate(kLoadSingle) ? &HLoadSingle<true> : &HLoadSingle<false>;
    } else if (Enabled(kSubStore) && x.h == &HBin<uint64_t, kSub, kRI> &&
               y.h == &HStore<uint32_t, true, kNoOff, false> && x.d == y.a) {
      x.e = y.e;
      x.h = Mutate(kSubStore) ? &HSubStore<true> : &HSubStore<false>;
    } else if (Enabled(kAddXor) && x.h == &HBin<uint64_t, kAdd, kRR> &&
               y.h == &HBin<uint64_t, kXor, kRI> && y.a == x.d) {
      x.h = Mutate(kAddXor) ? &HAddMask<true, true> : &HAddMask<false, true>;
      x.e = y.d;
      x.imm = y.imm;
    } else if (Enabled(kAddMask) && x.h == &HBin<uint64_t, kAdd, kRR> &&
               y.h == &HBin<uint64_t, kAnd, kRI> && y.a == x.d) {
      x.h = Mutate(kAddMask) ? &HAddMask<true> : &HAddMask<false>;
      x.e = y.d;
      x.imm = y.imm;
    } else if (Enabled(kVectorLoadSwap) && x.h == &HVLoad<false, kNoOff> &&
               y.h == &HVByteSwap<> && y.a == x.d) {
      x.h = Mutate(kVectorLoadSwap) ? &HVectorPair<true, true> : &HVectorPair<true, false>;
      x.e = y.d;
    } else if (Enabled(kVectorLoadMove) && x.h == &HVLoad<true, kNoOff> &&
               y.h == &HVMov<kRR> && y.a == x.d) {
      x.h = Mutate(kVectorLoadMove) ? &HVectorPair<true, true, true>
                                    : &HVectorPair<true, false, true>;
      x.e = y.d;
    } else if (Enabled(kVectorSwapMove) && x.h == &HVByteSwap<> &&
               y.h == &HVMov<kRR> && y.a == x.d) {
      x.h = Mutate(kVectorSwapMove) ? &HVectorPair<false, true> : &HVectorPair<false, false>;
      x.e = y.d;
    } else if (Enabled(kLoadExtend) && x.h == &HLoad<uint32_t, true, kImmOff> &&
               y.h == &HZext<uint32_t, uint64_t> && y.a == x.d) {
      x.imm = x.Immediate32();
      x.b = y.d;
      x.h = Mutate(kLoadExtend) ? &HLoadExtend<true> : &HLoadExtend<false>;
    } else if (x.h == &HMov<uint8_t, kIR> && y.h == &HCmp<uint32_t, kNe, kRI>) {
      const bool triple = Enabled(kMoveComparePair) && z && ComparePair(y, *z) &&
                          int64_t(x.d) + 1 == y.d && Disjoint(x.d, 1, y.a, 4) &&
                          Disjoint(x.d, 1, kSo, 1);
      if (triple) {
        x.h = Mutate(kMoveComparePair) ? &HComparePair<true, true> : &HComparePair<true, false>;
      } else if (Enabled(kMoveCompare)) {
        x.h = Mutate(kMoveCompare) ? &HMoveCompare<true> : &HMoveCompare<false>;
      } else {
        return 1;
      }
      x.b = uint8_t(x.imm);
      x.a = y.a;
      x.imm = y.imm;
      x.e = y.d;
      return triple ? 3 : 2;
    } else if (Enabled(kComparePair) && ComparePair(x, y)) {
      x.h = Mutate(kComparePair) ? &HComparePair<false, true> : &HComparePair<false, false>;
    } else if (!Branch(x, y)) {
      return 1;
    }
    return 2;
  }
};

inline const Rules& Config() {
  static const Rules rules = [] {
    const char* mask = std::getenv("INTERP_PEEPHOLE");
    const char* mutation = std::getenv("INTERP_MUTATE");
    return Rules{mask ? unsigned(std::strtoul(mask, nullptr, 0)) : ~0u,
                           mutation ? std::atoi(mutation) : 0};
  }();
  return rules;
}

}

inline void PeepholeBranch(Rec& branch) {
  using namespace peephole;
  const auto& rules = Config();
  const bool taken = StartsWithPoll(branch.BranchTarget());
  if (branch.h == &HBr) {
    if (taken && rules.Enabled(kJumpPoll))
      branch.h = rules.Mutate(kJumpPoll) ? &HJumpPoll<true> : &HJumpPoll<false>;
    return;
  }
  if (!rules.Enabled(kConditionalPoll)) return;
  const unsigned edges = (taken ? Taken : None) | (StartsWithPoll(&branch + 1) ? Fall : None);
  if (!edges) return;
  const bool mutate = rules.Mutate(kConditionalPoll);
  if (!BindConditional<true>(branch, edges, mutate))
    BindConditional<false>(branch, edges, mutate);
}

[[nodiscard]] inline std::vector<size_t> PeepholeRecords(
    std::vector<Rec>& records, const std::vector<size_t>& block_starts,
    std::vector<std::pair<size_t, Label*>>& fixups) {
  const size_t n = records.size();
  std::vector<size_t> remap(n + 1);
  for (size_t start : block_starts) {
    if (start <= n) remap[start] = 1;
  }
  const auto& rules = peephole::Config();
  size_t out = 0;
  for (size_t i = 0; i < n;) {
    size_t width = 1;
    bool keep_second = false;
    if (i + 1 < n && !remap[i + 1]) {
      const Rec* third = i + 2 < n && !remap[i + 2] ? &records[i + 2] : nullptr;
      width = rules.Fuse(records[i], records[i + 1], third, keep_second);
      if (width == 3 && i + width < n && !remap[i + width] &&
          rules.Branch(records[i], records[i + width])) {
        ++width;
      }
    }
    if (out != i) records[out] = records[i];
    if (keep_second) {
      remap[i++] = out++;
      if (out != i) records[out] = records[i];
      remap[i++] = out++;
      continue;
    }
    for (size_t k = 0; k < width; ++k) remap[i++] = out;
    ++out;
  }
  remap[n] = out;
  records.resize(out);
  for (auto& fixup : fixups) fixup.first = remap.at(fixup.first);
  return remap;
}

#endif
