// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "machine.h"

enum { CF = 1, NF = 2, PF = 4, XF = 8, HF = 16, YF = 32, ZF = 64, SF = 128 };

static inline uint8_t busRead(Machine *m, uint16_t a);
static inline void busWrite(Machine *m, uint16_t a, uint8_t v);
static uint8_t busIn(Machine *m, uint16_t port);
static void busOut(Machine *m, uint16_t port, uint8_t v);
static inline void busAck(Machine *m);
static inline bool busIrq(const Machine *m);
static inline void busWait(Machine *m);

static inline uint8_t zPeek(Machine *m, uint16_t a) { uint8_t v = busRead(m, a); busWait(m); return v; }
static inline void zPoke(Machine *m, uint16_t a, uint8_t v) { busWrite(m, a, v); busWait(m); }
static inline void zIdle(Machine *m) { busWait(m); }
static inline uint8_t zIn(Machine *m, uint16_t p) { busWait(m); uint8_t v = busIn(m, p); busWait(m); return v; }
static inline void zOut(Machine *m, uint16_t p, uint8_t v) { busWait(m); busOut(m, p, v); busWait(m); }
static inline uint8_t zByte(Machine *m) { return zPeek(m, m->cpu.pc++); }
static inline uint16_t zWord(Machine *m) { uint8_t l = zByte(m); return (uint16_t)(l | zByte(m) << 8); }
static inline uint8_t zOpcode(Machine *m) {
    CPU *c = &m->cpu;
    c->r = (c->r & 0x80) | ((c->r + 1) & 0x7f);
    return zByte(m);
}
static inline void zPush(Machine *m, uint16_t v) {
    zPoke(m, --m->cpu.sp, v >> 8);
    zPoke(m, --m->cpu.sp, (uint8_t)v);
}
static inline uint16_t zPop(Machine *m) {
    uint8_t l = zPeek(m, m->cpu.sp++);
    return (uint16_t)(l | zPeek(m, m->cpu.sp++) << 8);
}

static inline uint8_t zSZ(uint8_t v) { return v ? v & SF : ZF; }
static inline uint8_t zSZXY(uint8_t v) { return zSZ(v) | (v & (XF | YF)); }
static inline uint8_t zParity(uint8_t v) { v ^= v >> 4; v ^= v >> 2; v ^= v >> 1; return v & 1 ? 0 : PF; }
static inline uint8_t zSZP(uint8_t v) { return zSZXY(v) | zParity(v); }

static inline void zAdd(CPU *c, uint8_t v, unsigned carry) {
    unsigned r = c->a + v + carry;
    c->f = zSZXY((uint8_t)r) | (r >> 8 & CF) | ((c->a ^ v ^ r) & HF) | (((v ^ c->a ^ 0x80) & (v ^ r)) >> 5 & PF);
    c->a = (uint8_t)r;
}
static inline uint8_t zSubFlags(uint8_t a, uint8_t v, unsigned r) {
    return NF | zSZ((uint8_t)r) | (r >> 8 & CF) | ((a ^ v ^ r) & HF) | (((v ^ a) & (r ^ a)) >> 5 & PF);
}
static inline void zSub(CPU *c, uint8_t v, unsigned carry) {
    unsigned r = (unsigned)c->a - v - carry;
    c->f = zSubFlags(c->a, v, r) | (r & (XF | YF));
    c->a = (uint8_t)r;
}
static inline void zCompare(CPU *c, uint8_t v) {
    c->f = zSubFlags(c->a, v, (unsigned)c->a - v) | (v & (XF | YF));
}
static void zAlu(CPU *c, int op, uint8_t v) {
    switch (op) {
    case 0: zAdd(c, v, 0); break;
    case 1: zAdd(c, v, c->f & CF); break;
    case 2: zSub(c, v, 0); break;
    case 3: zSub(c, v, c->f & CF); break;
    case 4: c->a &= v; c->f = zSZP(c->a) | HF; break;
    case 5: c->a ^= v; c->f = zSZP(c->a); break;
    case 6: c->a |= v; c->f = zSZP(c->a); break;
    default: zCompare(c, v);
    }
}
static inline uint8_t zInc(CPU *c, uint8_t v) {
    uint8_t r = v + 1;
    c->f = (c->f & CF) | zSZXY(r) | ((r ^ v) & HF) | (r == 0x80 ? PF : 0);
    return r;
}
static inline uint8_t zDec(CPU *c, uint8_t v) {
    uint8_t r = v - 1;
    c->f = (c->f & CF) | NF | zSZXY(r) | ((r ^ v) & HF) | (r == 0x7f ? PF : 0);
    return r;
}
static uint8_t zRotate(CPU *c, int op, uint8_t v) {
    uint8_t r, carry = op & 1 ? v & 1 : v >> 7;
    switch (op) {
    case 0: r = (uint8_t)(v << 1 | v >> 7); break;
    case 1: r = (uint8_t)(v >> 1 | v << 7); break;
    case 2: r = (uint8_t)(v << 1 | (c->f & CF)); break;
    case 3: r = (uint8_t)(v >> 1 | (c->f & CF) << 7); break;
    case 4: r = (uint8_t)(v << 1); break;
    case 5: r = (v >> 1) | (v & 0x80); break;
    case 6: r = (uint8_t)(v << 1 | 1); break;
    default: r = v >> 1;
    }
    c->f = zSZP(r) | carry;
    return r;
}
static void zDaa(CPU *c) {
    uint8_t a = c->a, fix = 0, carry = c->f & CF;
    if ((a & 15) > 9 || (c->f & HF)) fix = 6;
    if (a > 0x99 || carry) { fix |= 0x60; carry = CF; }
    uint8_t r = c->f & NF ? a - fix : a + fix;
    c->f = (c->f & NF) | carry | ((a ^ r) & HF) | zSZP(r);
    c->a = r;
}
static uint16_t zAdd16(CPU *c, uint16_t a, uint16_t v) {
    uint32_t r = (uint32_t)a + v;
    c->wz = a + 1;
    c->f = (c->f & (SF | ZF | PF)) | ((a ^ r ^ v) >> 8 & HF) | (r >> 16 & CF) | (r >> 8 & (XF | YF));
    return (uint16_t)r;
}
static void zAdc16(CPU *c, uint16_t v) {
    uint16_t a = c->hl;
    uint32_t r = (uint32_t)a + v + (c->f & CF);
    c->wz = a + 1;
    c->f = ((v ^ a ^ 0x8000) & (v ^ r) & 0x8000) >> 13 | ((a ^ r ^ v) >> 8 & HF) | (r >> 16 & CF) |
           (r >> 8 & (SF | XF | YF)) | ((r & 0xffff) ? 0 : ZF);
    c->hl = (uint16_t)r;
}
static void zSbc16(CPU *c, uint16_t v) {
    uint16_t a = c->hl;
    uint32_t r = (uint32_t)a - v - (c->f & CF);
    c->wz = a + 1;
    c->f = NF | ((v ^ a) & (a ^ r) & 0x8000) >> 13 | ((a ^ r ^ v) >> 8 & HF) | (r >> 16 & CF) |
           (r >> 8 & (SF | XF | YF)) | ((r & 0xffff) ? 0 : ZF);
    c->hl = (uint16_t)r;
}

static inline bool zCond(const CPU *c, int y) {
    static const uint8_t mask[4] = { ZF, CF, PF, SF };
    return ((c->f & mask[y >> 1]) != 0) == (y & 1);
}

static inline uint8_t *zReg(CPU *c, int i, uint16_t *hl) {
    switch (i) {
    case 0: return &c->b;
    case 1: return &c->c;
    case 2: return &c->d;
    case 3: return &c->e;
    case 4: return (uint8_t *)hl + 1;
    case 5: return (uint8_t *)hl;
    default: return &c->a;
    }
}

static inline uint16_t *zPair(CPU *c, int p, uint16_t *hl) {
    switch (p) {
    case 0: return &c->bc;
    case 1: return &c->de;
    case 2: return hl;
    default: return &c->sp;
    }
}

static inline uint16_t zAddress(Machine *m, const uint16_t *hl, bool indexed, int idle) {
    CPU *c = &m->cpu;
    if (!indexed) return c->hl;
    int8_t d = (int8_t)zByte(m);
    c->wz = *hl + d;
    while (idle--) zIdle(m);
    return c->wz;
}

static void zBits(Machine *m, uint16_t *hl, bool indexed) {
    CPU *c = &m->cpu;
    uint8_t op, v;
    uint16_t a = c->hl;
    if (indexed) {
        int8_t d = (int8_t)zByte(m);
        a = c->wz = *hl + d;
        op = zByte(m);
        zIdle(m);
    } else {
        op = zOpcode(m);
    }
    int x = op >> 6, y = op >> 3 & 7, z = op & 7;
    bool memory = indexed || z == 6;
    v = memory ? zPeek(m, a) : *zReg(c, z, &c->hl);
    if (x == 1) {
        uint8_t r = v & (1 << y);
        c->f = (c->f & CF) | HF | (r ? r & SF : ZF | PF) | ((memory ? c->wzh : v) & (XF | YF));
        return;
    }
    if (x == 0) v = zRotate(c, y, v);
    else if (x == 2) v &= ~(1 << y);
    else v |= 1 << y;
    if (memory) zPoke(m, a, v);
    if (z != 6) *zReg(c, z, &c->hl) = v;
}

static void zBlock(Machine *m, int y, int z) {
    CPU *c = &m->cpu;
    int step = y & 1 ? -1 : 1;
    bool again = false;
    switch (z) {
    case 0: {
        uint8_t v = zPeek(m, c->hl);
        zPoke(m, c->de, v);
        zIdle(m);
        c->hl += step;
        c->de += step;
        c->bc--;
        uint8_t n = c->a + v;
        c->f = (c->f & (SF | ZF | CF)) | (n & 2 ? YF : 0) | (n & XF) | (c->bc ? PF : 0);
        again = c->bc != 0;
        break;
    }
    case 1: {
        uint8_t v = zPeek(m, c->hl), r = c->a - v;
        zIdle(m);
        c->hl += step;
        c->wz += step;
        c->bc--;
        uint8_t f = (c->f & CF) | NF | zSZ(r) | ((c->a ^ v ^ r) & HF);
        uint8_t n = r - (f & HF ? 1 : 0);
        c->f = f | (n & 2 ? YF : 0) | (n & XF) | (c->bc ? PF : 0);
        again = c->bc != 0 && r;
        break;
    }
    case 2: {
        c->wz = c->bc + step;
        uint8_t v = zIn(m, c->bc);
        c->b--;
        zPoke(m, c->hl, v);
        c->hl += step;
        unsigned t = v + (uint8_t)(c->c + step);
        c->f = zSZXY(c->b) | (v >> 6 & NF) | (t > 255 ? HF | CF : 0) | zParity((t & 7) ^ c->b);
        again = c->b != 0;
        break;
    }
    default: {
        uint8_t v = zPeek(m, c->hl);
        c->b--;
        c->wz = c->bc + step;
        zOut(m, c->bc, v);
        c->hl += step;
        unsigned t = v + c->l;
        c->f = zSZXY(c->b) | (v >> 6 & NF) | (t > 255 ? HF | CF : 0) | zParity((t & 7) ^ c->b);
        again = c->b != 0;
    }
    }
    if (y >= 6 && again) {
        c->pc -= 2;
        c->wz = c->pc + 1;
        zIdle(m);
        if (z == 1) zIdle(m);
    }
}

static void zExtended(Machine *m) {
    CPU *c = &m->cpu;
    uint8_t op = zOpcode(m);
    int y = op >> 3 & 7, z = op & 7;
    if (op >= 0xa0 && op < 0xc0 && y >= 4 && z < 4) {
        zBlock(m, y, z);
        return;
    }
    if (op >> 6 != 1) return;
    switch (z) {
    case 0: {
        uint8_t v = zIn(m, c->bc);
        c->wz = c->bc + 1;
        c->f = (c->f & CF) | zSZP(v);
        if (y != 6) *zReg(c, y, &c->hl) = v;
        break;
    }
    case 1:
        busOut(m, c->bc, y == 6 ? 0 : *zReg(c, y, &c->hl));
        zIdle(m);
        zIdle(m);
        c->wz = c->bc + 1;
        break;
    case 2:
        zIdle(m);
        zIdle(m);
        if (y & 1) zAdc16(c, *zPair(c, y >> 1, &c->hl));
        else zSbc16(c, *zPair(c, y >> 1, &c->hl));
        break;
    case 3: {
        uint16_t a = zWord(m), *r = zPair(c, y >> 1, &c->hl);
        c->wz = a + 1;
        if (y & 1) {
            uint8_t l = zPeek(m, a);
            *r = (uint16_t)(l | zPeek(m, a + 1) << 8);
        } else {
            zPoke(m, a, (uint8_t)*r);
            zPoke(m, a + 1, *r >> 8);
        }
        break;
    }
    case 4: {
        uint8_t v = c->a;
        c->a = 0;
        zSub(c, v, 0);
        break;
    }
    case 5:
        c->pc = c->wz = zPop(m);
        c->iff1 = c->iff2;
        break;
    case 6: {
        static const uint8_t mode[4] = { 0, 0, 1, 2 };
        c->im = mode[y & 3];
        break;
    }
    default:
        switch (y) {
        case 0: zIdle(m); c->i = c->a; break;
        case 1: zIdle(m); c->r = c->a; break;
        case 2:
        case 3:
            zIdle(m);
            c->a = y == 2 ? c->i : c->r;
            c->f = (c->f & CF) | zSZXY(c->a) | (c->iff2 ? PF : 0);
            break;
        case 4:
        case 5: {
            uint8_t v = zPeek(m, c->hl), a = c->a;
            zIdle(m);
            c->wz = c->hl + 1;
            c->a = (a & 0xf0) | (y == 4 ? v & 15 : v >> 4);
            zPoke(m, c->hl, y == 4 ? (uint8_t)(v >> 4 | a << 4) : (uint8_t)(v << 4 | (a & 15)));
            c->f = (c->f & CF) | zSZP(c->a);
            break;
        }
        default: break;
        }
    }
}

static void zExecute(Machine *m, uint8_t op) {
    CPU *c = &m->cpu;
    uint16_t *hl = &c->hl;
    bool indexed = false;
    while (op == 0xdd || op == 0xfd) {
        hl = op == 0xdd ? &c->ix : &c->iy;
        indexed = true;
        uint8_t next = busRead(m, c->pc);
        if (next == 0xdd || next == 0xfd) {
            c->eiDelay = true;
            return;
        }
        op = zOpcode(m);
    }
    int x = op >> 6, y = op >> 3 & 7, z = op & 7;

    if (x == 1) {
        if (op == 0x76) {
            c->halted = true;
            return;
        }
        if (z == 6) {
            uint8_t v = zPeek(m, zAddress(m, hl, indexed, 1));
            *zReg(c, y, &c->hl) = v;
        } else if (y == 6) {
            zPoke(m, zAddress(m, hl, indexed, 1), *zReg(c, z, &c->hl));
        } else {
            *zReg(c, y, hl) = *zReg(c, z, hl);
        }
        return;
    }
    if (x == 2) {
        zAlu(c, y, z == 6 ? zPeek(m, zAddress(m, hl, indexed, 1)) : *zReg(c, z, hl));
        return;
    }
    if (x == 0) {
        uint16_t *pair = zPair(c, y >> 1, hl);
        switch (z) {
        case 0:
            if (y == 0) return;
            if (y == 1) {
                uint16_t t = c->af;
                c->af = c->af2;
                c->af2 = t;
                return;
            }
            {
                bool take = y == 3 || (y > 3 && zCond(c, y - 4));
                if (y == 2) {
                    zIdle(m);
                    take = --c->b != 0;
                }
                int8_t d = (int8_t)zByte(m);
                if (take) {
                    zIdle(m);
                    c->pc += d;
                    c->wz = c->pc;
                }
            }
            return;
        case 1:
            if (y & 1) {
                zIdle(m);
                zIdle(m);
                *hl = zAdd16(c, *hl, *pair);
            } else {
                *pair = zWord(m);
            }
            return;
        case 2:
            switch (y) {
            case 0:
            case 2: {
                uint16_t a = y ? c->de : c->bc;
                zPoke(m, a, c->a);
                c->wzl = (uint8_t)(a + 1);
                c->wzh = c->a;
                return;
            }
            case 1:
            case 3: {
                uint16_t a = y == 3 ? c->de : c->bc;
                c->a = zPeek(m, a);
                c->wz = a + 1;
                return;
            }
            case 4: {
                uint16_t a = zWord(m);
                zPoke(m, a, (uint8_t)*hl);
                zPoke(m, a + 1, *hl >> 8);
                c->wz = a + 1;
                return;
            }
            case 5: {
                uint16_t a = zWord(m);
                uint8_t l = zPeek(m, a);
                *hl = (uint16_t)(l | zPeek(m, a + 1) << 8);
                c->wz = a + 1;
                return;
            }
            case 6: {
                uint16_t a = zWord(m);
                zPoke(m, a, c->a);
                c->wzl = (uint8_t)(a + 1);
                c->wzh = c->a;
                return;
            }
            default: {
                uint16_t a = zWord(m);
                c->a = zPeek(m, a);
                c->wz = a + 1;
                return;
            }
            }
        case 3:
            zIdle(m);
            if (y & 1) --*pair;
            else ++*pair;
            return;
        case 4:
        case 5:
            if (y == 6) {
                uint16_t a = zAddress(m, hl, indexed, 1);
                uint8_t v = zPeek(m, a);
                v = z == 4 ? zInc(c, v) : zDec(c, v);
                zPoke(m, a, v);
            } else {
                uint8_t *r = zReg(c, y, hl);
                *r = z == 4 ? zInc(c, *r) : zDec(c, *r);
            }
            return;
        case 6:
            if (y == 6) {
                uint16_t a = zAddress(m, hl, indexed, 0);
                uint8_t v = zByte(m);
                if (indexed) zIdle(m);
                zPoke(m, a, v);
            } else {
                *zReg(c, y, hl) = zByte(m);
            }
            return;
        default:
            switch (y) {
            case 0:
            case 1:
            case 2:
            case 3: {
                uint8_t f = c->f & (SF | ZF | PF);
                c->a = zRotate(c, y, c->a);
                c->f = f | (c->f & CF) | (c->a & (XF | YF));
                return;
            }
            case 4: zDaa(c); return;
            case 5: c->a = ~c->a; c->f = (c->f & (SF | ZF | PF | CF)) | HF | NF | (c->a & (XF | YF)); return;
            case 6: c->f = (c->f & (SF | ZF | PF)) | CF | (c->a & (XF | YF)); return;
            default: c->f = (c->f & (SF | ZF | PF)) | (c->f & CF ? HF : CF) | (c->a & (XF | YF)); return;
            }
        }
    }
    switch (z) {
    case 0:
        zIdle(m);
        if (zCond(c, y)) c->pc = c->wz = zPop(m);
        return;
    case 1:
        if (!(y & 1)) {
            uint16_t v = zPop(m);
            if (y == 6) c->af = v;
            else *zPair(c, y >> 1, hl) = v;
            return;
        }
        if (y == 1) {
            c->pc = c->wz = zPop(m);
        } else if (y == 3) {
            uint16_t t;
            t = c->bc; c->bc = c->bc2; c->bc2 = t;
            t = c->de; c->de = c->de2; c->de2 = t;
            t = c->hl; c->hl = c->hl2; c->hl2 = t;
        } else if (y == 5) {
            c->pc = *hl;
        } else {
            zIdle(m);
            c->sp = *hl;
        }
        return;
    case 2: {
        uint16_t a = c->wz = zWord(m);
        if (zCond(c, y)) c->pc = a;
        return;
    }
    case 3:
        switch (y) {
        case 0: c->pc = c->wz = zWord(m); return;
        case 1: zBits(m, hl, indexed); return;
        case 2: {
            uint8_t n = zByte(m);
            busOut(m, (uint16_t)(c->a << 8 | n), c->a);
            zIdle(m);
            c->wzl = n + 1;
            c->wzh = c->a;
            return;
        }
        case 3: {
            uint16_t p = (uint16_t)(c->a << 8 | zByte(m));
            c->a = busIn(m, p);
            zIdle(m);
            c->wz = p + 1;
            return;
        }
        case 4: {
            uint8_t l = zPeek(m, c->sp), h = zPeek(m, c->sp + 1);
            zPoke(m, c->sp + 1, *hl >> 8);
            zPoke(m, c->sp, (uint8_t)*hl);
            zIdle(m);
            *hl = c->wz = (uint16_t)(l | h << 8);
            return;
        }
        case 5: {
            uint16_t t = c->de;
            c->de = c->hl;
            c->hl = t;
            return;
        }
        case 6: c->iff1 = c->iff2 = false; return;
        default: c->iff1 = c->iff2 = true; c->eiDelay = true; return;
        }
    case 4: {
        uint16_t a = c->wz = zWord(m);
        if (zCond(c, y)) {
            zPush(m, c->pc);
            c->pc = a;
        }
        return;
    }
    case 5:
        if (!(y & 1)) {
            zIdle(m);
            zPush(m, y == 6 ? c->af : *zPair(c, y >> 1, hl));
        } else if (y == 1) {
            uint16_t a = c->wz = zWord(m);
            zPush(m, c->pc);
            c->pc = a;
        } else {
            zExtended(m);
        }
        return;
    case 6: zAlu(c, y, zByte(m)); return;
    default:
        zIdle(m);
        zPush(m, c->pc);
        c->pc = c->wz = (uint16_t)(y * 8);
    }
}

static void zInterrupt(Machine *m) {
    CPU *c = &m->cpu;
    c->halted = false;
    c->iff1 = c->iff2 = false;
    c->r = (c->r & 0x80) | ((c->r + 1) & 0x7f);
    busAck(m);
    zIdle(m);
    zIdle(m);
    zIdle(m);
    zPush(m, c->pc);
    if (c->im == 2) {
        uint16_t v = (uint16_t)(c->i << 8 | 0xff);
        uint8_t l = zPeek(m, v);
        c->pc = (uint16_t)(l | zPeek(m, v + 1) << 8);
    } else {
        c->pc = 0x38;
    }
    c->wz = c->pc;
}

static inline void zStep(Machine *m) {
    CPU *c = &m->cpu;
    if (c->iff1 && !c->eiDelay && busIrq(m)) {
        zInterrupt(m);
        return;
    }
    c->eiDelay = false;
    if (c->halted) {
        c->r = (c->r & 0x80) | ((c->r + 1) & 0x7f);
        zIdle(m);
        return;
    }
    zExecute(m, zOpcode(m));
}

static void zReset(CPU *c) {
    memset(c, 0, sizeof *c);
    c->af = c->bc = c->de = c->hl = c->ix = c->iy = c->sp = c->wz = 0xffff;
    c->af2 = c->bc2 = c->de2 = c->hl2 = 0xffff;
}
