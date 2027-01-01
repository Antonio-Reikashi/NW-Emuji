// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

typedef struct LoopState {
    int64_t a, b, last;
    uint32_t x0, x1, y0, y1;
    uint32_t r[8], n[8];
    uint32_t cost, ran;
    bool carry, over, limit;
} LoopState;

enum { LOOP_A = 1, LOOP_B = 2, LOOP_X0 = 4, LOOP_X1 = 8, LOOP_Y0 = 16, LOOP_Y1 = 32, LOOP_FLAGS = 64, LOOP_N34 = 128, LOOP_LIMIT = 256 };
#define LOOP_R(i) (1u << (16 + (i)))

static __attribute__((noinline, cold)) uint32_t loop_far_read(dsp_core_t* d, int space, uint32_t at)
{
    return dsp56k_read_memory(d, space, at);
}

static __attribute__((noinline, cold)) void loop_far_write(dsp_core_t* d, int space, uint32_t at, uint32_t v)
{
    dsp56k_write_memory(d, space, at, v);
}

DSP_INLINE uint32_t lx(dsp_core_t* d, uint32_t at)
{
    return likely(at < 0xc00) ? d->xram[at] : loop_far_read(d, DSP_SPACE_X, at);
}

DSP_INLINE uint32_t ly(dsp_core_t* d, uint32_t at)
{
    return likely(at < DSP_YRAM_SIZE) ? d->yram[at] : loop_far_read(d, DSP_SPACE_Y, at);
}

DSP_INLINE void sx(dsp_core_t* d, uint32_t at, uint32_t v)
{
    if (likely(at < 0xc00)) d->xram[at] = v;
    else loop_far_write(d, DSP_SPACE_X, at, v);
}

DSP_INLINE uint32_t step(uint32_t* r, uint32_t by)
{
    const uint32_t at = *r;
    *r = (at + by) & 0xffff;
    return at;
}

DSP_INLINE uint32_t aside(uint32_t r, uint32_t n)
{
    return (r + n) & 0xffff;
}

DSP_INLINE int64_t wide(uint32_t v)
{
    return (int64_t)((uint64_t)(int64_t)(int32_t)(v << 8) << 24);
}

DSP_INLINE int64_t product(uint32_t x, uint32_t y)
{
    return ((int64_t)(int32_t)(x << 8) * (int32_t)(y << 8)) >> 7;
}

DSP_INLINE void set(LoopState* s, int64_t* to, int64_t v)
{
    *to = s->last = v;
    s->over = false;
}

DSP_INLINE void sum(LoopState* s, int64_t* to, int64_t v)
{
    int64_t r;
    s->over = __builtin_add_overflow(*to, v, &r);
    s->limit |= s->over;
    *to = s->last = r;
}

DSP_INLINE void add(LoopState* s, int64_t* to, int64_t v)
{
    sum(s, to, v);
    s->carry = (uint64_t)*to < (uint64_t)v;
}

DSP_INLINE void rounded(LoopState* s, int64_t* to, int64_t v)
{
    sum(s, to, v);
    uint64_t r = (uint64_t)*to + (1ull << 31);
    if (!(uint32_t)r) r &= ~(1ull << 32);
    *to = s->last = (int64_t)(r & ~0xffffffffull);
}

DSP_INLINE void compare(LoopState* s, int64_t from, int64_t v)
{
    s->over = __builtin_sub_overflow(from, v, &s->last);
    s->limit |= s->over;
    s->carry = (uint64_t)from < (uint64_t)v;
}

DSP_INLINE bool less(const LoopState* s)
{
    return (s->last < 0) != s->over;
}

DSP_INLINE int64_t magnitude(int64_t v)
{
    return v < 0 ? (int64_t)(0 - (uint64_t)v) : v;
}

DSP_INLINE void left(LoopState* s, int64_t* to, int n)
{
    const uint64_t v = (uint64_t)*to, out = v >> (64 - n);
    s->carry = out & 1;
    s->limit |= out != 0;
    s->over = (int64_t)(v ^ v << n) < 0;
    *to = s->last = (int64_t)(v << n);
}

DSP_INLINE uint32_t out(LoopState* s, int64_t v)
{
    const int64_t top = v >> 55;
    if (likely(top == 0 || top == -1)) return (uint32_t)(v >> 32) & 0xffffff;
    s->limit = true;
    return v < 0 ? 0x800000 : 0x7fffff;
}

DSP_INLINE void loop_load(const dsp_core_t* d, LoopState* s)
{
    const uint32_t* r = d->registers;
    s->a = (int64_t)((uint64_t)r[DSP_REG_A2] << 56 | (uint64_t)r[DSP_REG_A1] << 32 | (uint64_t)r[DSP_REG_A0] << 8);
    s->b = (int64_t)((uint64_t)r[DSP_REG_B2] << 56 | (uint64_t)r[DSP_REG_B1] << 32 | (uint64_t)r[DSP_REG_B0] << 8);
    s->x0 = r[DSP_REG_X0];
    s->x1 = r[DSP_REG_X1];
    s->y0 = r[DSP_REG_Y0];
    s->y1 = r[DSP_REG_Y1];
    for (int i = 0; i < 8; i++) {
        s->r[i] = r[DSP_REG_R0 + i];
        s->n[i] = r[DSP_REG_N0 + i];
    }
    s->carry = r[DSP_REG_SR] & 1;
    s->over = r[DSP_REG_SR] >> DSP_SR_V & 1;
    s->limit = false;
    s->last = 0;
    s->cost = s->ran = 0;
}

DSP_INLINE void loop_store(dsp_core_t* d, const LoopState* s, uint32_t what)
{
    uint32_t* r = d->registers;
    if (what & LOOP_A) {
        r[DSP_REG_A2] = (uint32_t)((uint64_t)s->a >> 56);
        r[DSP_REG_A1] = (uint32_t)(s->a >> 32) & 0xffffff;
        r[DSP_REG_A0] = (uint32_t)s->a >> 8;
    }
    if (what & LOOP_B) {
        r[DSP_REG_B2] = (uint32_t)((uint64_t)s->b >> 56);
        r[DSP_REG_B1] = (uint32_t)(s->b >> 32) & 0xffffff;
        r[DSP_REG_B0] = (uint32_t)s->b >> 8;
    }
    if (what & LOOP_X0) r[DSP_REG_X0] = s->x0;
    if (what & LOOP_X1) r[DSP_REG_X1] = s->x1;
    if (what & LOOP_Y0) r[DSP_REG_Y0] = s->y0;
    if (what & LOOP_Y1) r[DSP_REG_Y1] = s->y1;
    for (int i = 0; i < 8; i++) {
        if (what & LOOP_R(i)) r[DSP_REG_R0 + i] = s->r[i];
    }
    if (what & LOOP_N34) {
        r[DSP_REG_N3] = s->n[3];
        r[DSP_REG_N4] = s->n[4];
    }
    if (what & LOOP_FLAGS) {
        const int64_t top = s->last >> 55;
        r[DSP_REG_SR] = (r[DSP_REG_SR] & 0xffc0) | (uint32_t)s->carry << DSP_SR_C | (uint32_t)s->over << DSP_SR_V |
            (uint32_t)(s->last == 0) << DSP_SR_Z | (uint32_t)(s->last < 0) << DSP_SR_N |
            (uint32_t)(~(s->last >> 55 ^ s->last >> 54) & 1) << DSP_SR_U |
            (uint32_t)(top != 0 && top != -1) << DSP_SR_E;
    }
    if (what & (LOOP_FLAGS | LOOP_LIMIT)) r[DSP_REG_SR] |= (uint32_t)s->limit << DSP_SR_L;
}

typedef void (*LoopRun)(dsp_core_t* d, int32_t* room, uint32_t* count);

#define LOOP(name, len, most, keep, ...)                                                    \
    static void loop_##name(dsp_core_t* d, int32_t* room, uint32_t* count)                  \
    {                                                                                       \
        LoopState state, *const s = &state;                                                 \
        uint32_t turns = d->registers[DSP_REG_LC], ran = 0;                                 \
        int32_t rest = *room;                                                               \
        loop_load(d, s);                                                                    \
        do {                                                                                \
            s->cost = (most);                                                               \
            s->ran = (len);                                                                 \
            { __VA_ARGS__ }                                                                 \
            rest -= (int32_t)s->cost;                                                       \
            ran += s->ran;                                                                  \
        } while (--turns && rest >= (most));                                                \
        loop_store(d, s, (keep));                                                           \
        d->registers[DSP_REG_LC] = turns;                                                   \
        *room = rest;                                                                       \
        *count = ran;                                                                       \
    }

LOOP(downmix, 15, 32, LOOP_A | LOOP_B | LOOP_X0 | LOOP_Y0 | LOOP_FLAGS | LOOP_R(0) | LOOP_R(2) | LOOP_R(4) | LOOP_R(5) | LOOP_R(6),
    s->x0 = lx(d, step(&s->r[0], s->n[0])); s->y0 = ly(d, step(&s->r[4], 1));
    set(s, &s->a, product(s->y0, s->x0)); s->y0 = ly(d, step(&s->r[4], 1));
    for (int i = 0; i < 4; i++) {
        const uint32_t x = lx(d, step(&s->r[0], s->n[0])), y = ly(d, step(&s->r[4], 1));
        if (i) sum(s, &s->b, product(s->y0, s->x0)); else set(s, &s->b, product(s->y0, s->x0));
        s->x0 = x; s->y0 = y;
        const uint32_t z = ly(d, step(&s->r[4], 1));
        if (i < 3) sum(s, &s->a, product(s->y0, s->x0)); else rounded(s, &s->a, product(s->y0, s->x0));
        s->y0 = z;
    }
    const uint32_t y = ly(d, step(&s->r[5], 1));
    rounded(s, &s->b, product(s->y0, s->x0));
    s->y0 = y;
    s->r[0] = s->r[5]; s->r[4] = 0;
    sx(d, step(&s->r[2], 1), out(s, s->a)); sx(d, step(&s->r[6], 1), out(s, s->b));
)

LOOP(meter, 4, 8, LOOP_A | LOOP_B | LOOP_X0 | LOOP_FLAGS | LOOP_R(2),
    s->x0 = lx(d, step(&s->r[2], 1));
    sum(s, &s->b, product(s->x0, s->x0));
    compare(s, magnitude(s->a), magnitude(wide(s->x0)));
    if (less(s)) s->a = wide(s->x0);
)

LOOP(mix, 4, 8, LOOP_A | LOOP_X0 | LOOP_FLAGS | LOOP_R(0) | LOOP_R(1),
    s->x0 = lx(d, step(&s->r[0], 1)); s->a = wide(lx(d, s->r[1])); add(s, &s->a, wide(s->x0)); sx(d, step(&s->r[1], 1), out(s, s->a));
)

LOOP(mix_to, 4, 8, LOOP_A | LOOP_X0 | LOOP_FLAGS | LOOP_R(0) | LOOP_R(1) | LOOP_R(2),
    s->x0 = lx(d, step(&s->r[0], 1)); s->a = wide(lx(d, step(&s->r[1], 1))); add(s, &s->a, wide(s->x0)); sx(d, step(&s->r[2], 1), out(s, s->a));
)

LOOP(mix_gain, 4, 8, LOOP_A | LOOP_X1 | LOOP_FLAGS | LOOP_R(0) | LOOP_R(1),
    s->x1 = lx(d, step(&s->r[0], 1)); s->a = wide(lx(d, s->r[1])); rounded(s, &s->a, product(s->x1, s->x0)); sx(d, step(&s->r[1], 1), out(s, s->a));
)

LOOP(blend, 6, 12, LOOP_A | LOOP_X0 | LOOP_X1 | LOOP_FLAGS | LOOP_R(0),
    s->x0 = lx(d, s->r[1]); set(s, &s->a, product(s->y0, s->x0)); s->x1 = lx(d, s->r[0]); sum(s, &s->a, product(s->y1, s->x1));
    sx(d, s->r[1], out(s, s->a)); sx(d, step(&s->r[0], 1), out(s, s->a));
)

LOOP(fir, 3, 6, LOOP_A | LOOP_X0 | LOOP_X1 | LOOP_FLAGS | LOOP_R(0) | LOOP_R(2),
    s->x0 = lx(d, step(&s->r[0], s->n[0])); s->x1 = lx(d, step(&s->r[2], 1)); rounded(s, &s->a, product(s->x1, s->x0));
)

LOOP(scale, 3, 6, LOOP_A | LOOP_X1 | LOOP_FLAGS | LOOP_R(0),
    s->x1 = lx(d, s->r[0]); set(s, &s->a, product(s->x1, s->x0)); sx(d, step(&s->r[0], 1), out(s, s->a));
)

LOOP(root, 8, 16, LOOP_A | LOOP_B | LOOP_X0 | LOOP_X1 | LOOP_FLAGS,
    s->x1 = out(s, s->a); add(s, &s->a, s->b); s->x0 = out(s, s->a); set(s, &s->a, -product(s->x0, s->x0));
    add(s, &s->a, (int64_t)((uint64_t)wide(s->y1) | (uint64_t)s->y0 << 8));
    const int64_t was = wide(s->x1);
    s->a = was;
    s->a = wide(out(s, s->a));
    add(s, &s->a, s->b);
    s->carry = s->b >> 8 & 1; s->over = false; s->b = s->last = (int64_t)((uint64_t)s->b >> 9 << 8);
)

LOOP(copy, 2, 4, LOOP_X0 | LOOP_R(0) | LOOP_R(1),
    s->x0 = lx(d, step(&s->r[0], 1)); sx(d, step(&s->r[1], 1), s->x0);
)

LOOP(copy_twice, 3, 6, LOOP_X0 | LOOP_R(0) | LOOP_R(1),
    s->x0 = lx(d, step(&s->r[0], 1)); sx(d, step(&s->r[1], 1), s->x0); sx(d, step(&s->r[1], 1), s->x0);
)

LOOP(gather, 2, 4, LOOP_X0 | LOOP_R(0) | LOOP_R(1),
    s->x0 = lx(d, step(&s->r[0], s->n[0])); sx(d, step(&s->r[1], 1), s->x0);
)

LOOP(send, 7, 18, LOOP_A | LOOP_X0 | LOOP_X1 | LOOP_FLAGS | LOOP_R(0) | LOOP_R(4),
    s->x0 = lx(d, step(&s->r[0], 1)); set(s, &s->a, product(s->y0, s->x0)); s->x1 = lx(d, s->r[5] + 4);
    if (s->x1 & 2) { s->x0 = lx(d, s->r[4]); add(s, &s->a, wide(s->x0)); } else { s->cost -= 4; s->ran -= 2; }
    sx(d, step(&s->r[4], 1), out(s, s->a));
)

LOOP(matrix, 17, 40, LOOP_A | LOOP_B | LOOP_X0 | LOOP_X1 | LOOP_FLAGS | LOOP_R(0) | LOOP_R(1) | LOOP_R(2) | LOOP_R(3) | LOOP_R(4),
    s->x1 = lx(d, aside(s->r[1], s->n[1])); s->x0 = lx(d, step(&s->r[0], -1u)); set(s, &s->b, product(s->x1, s->x0));
    s->x1 = lx(d, step(&s->r[1], 1)); s->x0 = lx(d, step(&s->r[0], 1)); set(s, &s->a, product(s->x1, s->x0));
    s->x1 = lx(d, aside(s->r[2], s->n[2])); rounded(s, &s->b, product(s->x1, s->y0));
    s->x1 = lx(d, step(&s->r[2], 1)); rounded(s, &s->a, product(s->x1, s->y0));
    s->x1 = lx(d, step(&s->r[3], 1)); rounded(s, &s->b, product(s->y1, s->x1)); rounded(s, &s->a, product(s->y1, s->x1));
    left(s, &s->b, 7); left(s, &s->a, 7);
    sx(d, aside(s->r[4], s->n[4]), out(s, s->b)); sx(d, step(&s->r[4], 1), out(s, s->a));
)

DSP_INLINE void delay(dsp_core_t* d, LoopState* s, bool gain)
{
    if (gain) s->y0 = lx(d, s->r[5] + 63);
    s->x0 = lx(d, s->r[0]); set(s, &s->b, product(s->y0, s->x0));
    s->x1 = lx(d, aside(s->r[3], s->n[3])); sum(s, &s->b, product(s->y1, s->x1)); sx(d, s->r[0], out(s, s->b));
    s->x0 = lx(d, s->r[0] + 12); set(s, &s->a, product(s->y0, s->x0));
    s->x1 = lx(d, aside(s->r[4], s->n[4])); sum(s, &s->a, product(s->y1, s->x1)); sx(d, s->r[0] + 12, out(s, s->a));
    s->x0 = lx(d, step(&s->r[1], 1)); s->x1 = lx(d, step(&s->r[2], 1));
    add(s, &s->a, wide(s->x0)); add(s, &s->b, wide(s->x1));
    sx(d, aside(s->r[3], s->n[3]), out(s, s->a)); sx(d, aside(s->r[4], s->n[4]), out(s, s->b));
    s->y0 = lx(d, s->r[5] + 4);
    if (s->y0 & 2) { s->cost -= 8; s->ran -= 4; }
    else { s->a = wide(s->x0); s->b = wide(s->x1); }
    s->x0 = lx(d, s->r[6]); s->x1 = lx(d, s->r[7]); add(s, &s->a, wide(s->x0)); add(s, &s->b, wide(s->x1));
    sx(d, step(&s->r[6], 1), out(s, s->a)); sx(d, step(&s->r[7], 1), out(s, s->b));
    s->a = wide(s->n[3]); add(s, &s->a, wide(1)); compare(s, s->a, wide(0x0b));
    if (less(s)) { s->cost -= 2; s->ran--; }
    else set(s, &s->a, 0);
    s->n[3] = out(s, s->a) & 0xffff; s->n[4] = s->n[3];
}
#define DELAY_KEEP (LOOP_A | LOOP_B | LOOP_X0 | LOOP_X1 | LOOP_Y0 | LOOP_FLAGS | LOOP_N34 | LOOP_R(1) | LOOP_R(2) | LOOP_R(6) | LOOP_R(7))
LOOP(delay_all, 36, 84, DELAY_KEEP, delay(d, s, true);)
LOOP(delay_kept, 35, 82, DELAY_KEEP, delay(d, s, false);)

typedef struct LoopShape {
    LoopRun run;
    uint8_t len, most, linear;
    uint32_t word[38];
} LoopShape;

#define DELAY_WORDS \
    0x44e000, 0x2000d8, 0x45eb00, 0x2000fa, 0x576000, 0x023094, 0x2000d0, 0x45ec00, 0x2000f2, 0x02308e, 0x44d900, 0x45da00, \
    0x200040, 0x200068, 0x566b00, 0x576c00, 0x021596, 0x0cc6a1, 0x000006, 0x200013, 0x20001b, 0x208e00, 0x20af00, 0x44e600, \
    0x45e700, 0x200040, 0x200068, 0x565e00, 0x575f00, 0x236e00, 0x014180, 0x014b85, 0x0d1049, 0x000003, 0x200013, 0x21db00, 0x21dc00

static const LoopShape loop_shapes[] = {
    { loop_downmix, 16, 32, 0x75, { 0xf08800, 0x4edcd0, 0xf088d8, 0x4edcd2, 0xf088da, 0x4edcd2, 0xf088da, 0x4edcd2, 0xf088da, 0x4edcd3, 0x4edddb, 0x22b000, 0x64f400, 0, 0x565a00, 0x575e00 } },
    { loop_meter, 4, 8, 0x04, { 0x44da00, 0x20008a, 0x200047, 0x029040 } },
    { loop_mix, 4, 8, 0x03, { 0x44d800, 0x56e100, 0x200040, 0x565900 } },
    { loop_mix_to, 4, 8, 0x07, { 0x44d800, 0x56d900, 0x200040, 0x565a00 } },
    { loop_mix_gain, 4, 8, 0x03, { 0x45d800, 0x56e100, 0x2000a3, 0x565900 } },
    { loop_blend, 6, 12, 0x03, { 0x020194, 0x2000d0, 0x45e000, 0x2000f2, 0x02018e, 0x565800 } },
    { loop_fir, 3, 6, 0x05, { 0x44c800, 0x45da00, 0x2000a3 } },
    { loop_scale, 3, 6, 0x01, { 0x45e000, 0x2000a0, 0x565800 } },
    { loop_root, 8, 16, 0x00, { 0x21c510, 0x000000, 0x21c400, 0x200084, 0x200030, 0x20ae00, 0x202110, 0x20002a } },
    { loop_copy_twice, 3, 6, 0x03, { 0x44d800, 0x445900, 0x445900 } },
    { loop_copy, 2, 4, 0x03, { 0x44d800, 0x445900 } },
    { loop_gather, 2, 4, 0x03, { 0x44c800, 0x445900 } },
    { loop_send, 8, 18, 0x11, { 0x44d800, 0x2000d0, 0x021595, 0x0cc581, 0x000004, 0x44e400, 0x200040, 0x565c00 } },
    { loop_matrix, 17, 40, 0x1f, { 0x45e900, 0x44d000, 0x2000a8, 0x45d900, 0x44d800, 0x2000a0, 0x45ea00, 0x2000eb, 0x45da00, 0x2000e3, 0x45db00, 0x2000fb, 0x2000f3, 0x0c1d8f, 0x0c1d0e, 0x576c00, 0x565c00 } },
    { loop_delay_all, 38, 84, 0xde, { 0x02fdd6, DELAY_WORDS } },
    { loop_delay_kept, 37, 82, 0xde, { DELAY_WORDS } },
};

static bool loop_fits(const dsp_core_t* d, const LoopShape* shape, uint32_t pc)
{
    return pc + shape->len <= DSP_PRAM_SIZE && !memcmp(&d->pram[pc], shape->word, shape->len * sizeof(uint32_t));
}

static uint8_t loop_kind(const dsp_core_t* d, uint32_t pc)
{
    for (unsigned i = 0; i < ARRAY_SIZE(loop_shapes); i++) {
        if (d->pram[pc] == loop_shapes[i].word[0] && loop_fits(d, &loop_shapes[i], pc)) return (uint8_t)((i + 1) << 1);
    }
    return 0;
}

static bool loop_enter(dsp_core_t* d, uint32_t pc, int32_t* room, uint32_t* count)
{
    const LoopShape* const shape = &loop_shapes[(d->pram_straight[pc] >> 1) - 1];
    const uint32_t* const r = d->registers;
    if (*room < shape->most || (r[DSP_REG_SR] & (1 << DSP_SR_LF | 1 << DSP_SR_T | 1 << DSP_SR_S0 | 1 << DSP_SR_S1)) != 1 << DSP_SR_LF ||
        r[DSP_REG_LA] != pc + shape->len - 1 || r[DSP_REG_SSH] != pc || !r[DSP_REG_LC] || r[DSP_REG_LC] > 0xffff || d->loop_rep ||
        d->interrupt_counter || d->interrupt_state != DSP_INTERRUPT_NONE) return false;
    for (unsigned i = 0; i < 8; i++) {
        if (shape->linear >> i & 1 && (r[DSP_REG_M0 + i] & 0xffff) != 0xffff) return false;
    }
    if (!loop_fits(d, shape, pc)) return false;
    shape->run(d, room, count);
    d->cur_inst = shape->word[shape->len - 1];
    d->cur_inst_len = 1;
    d->instr_cycle = 2;
    if (!d->registers[DSP_REG_LC]) {
        d->registers[DSP_REG_LC] = 1;
        d->pc = pc + shape->len - 1;
        dsp_postexecute_update_pc(d);
    }
    return true;
}
