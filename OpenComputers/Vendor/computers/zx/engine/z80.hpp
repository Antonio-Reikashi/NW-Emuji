// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <utility>

namespace nwzx {

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using s8 = int8_t;

struct Z80Flags {
    std::array<u8, 256> szp{};
    std::array<u8, 256> sz{};
    std::array<u8, 256> parity{};
    constexpr Z80Flags() {
        for (int v = 0; v < 256; v++) {
            int bits = 0;
            for (int b = 0; b < 8; b++) bits += (v >> b) & 1;
            parity[v] = (bits & 1) ? 0 : 4;
            sz[v] = u8((v & 0xA8) | (v ? 0 : 0x40));
            szp[v] = u8(sz[v] | parity[v]);
        }
    }
};
inline constexpr Z80Flags kFlags{};

template <class Bus> struct Z80 {
    enum { B, C, D, E, H, L, F, A, XH, XL, YH, YL };
    enum : u8 { CF = 1, NF = 2, PF = 4, XF = 8, HF = 16, YF = 32, ZF = 64, SF = 128 };

    u8 g[12];
    u8 alt[8];
    u16 pc, sp, wz;
    u8 i, r, r7, im, q, lastQ, pending;
    bool iff1, iff2, halted, hold, loadedIR;
    Bus *bus;

    void reset() {
        for (auto &x : g) x = 0xFF;
        for (auto &x : alt) x = 0xFF;
        pc = 0;
        sp = 0xFFFF;
        wz = 0;
        i = r = r7 = im = q = lastQ = pending = 0;
        iff1 = iff2 = halted = hold = loadedIR = false;
    }

    u8 fullR() const { return u8((r & 0x7F) | (r7 & 0x80)); }
    void setR(u8 v) { r = v; r7 = v; }
    u16 ir() const { return u16(i << 8 | fullR()); }
    u16 pair(int hi) const { return u16(g[hi] << 8 | g[hi + 1]); }
    void setPair(int hi, u16 v) { g[hi] = u8(v >> 8); g[hi + 1] = u8(v); }
    u16 af() const { return u16(g[A] << 8 | g[F]); }
    void setAF(u16 v) { g[A] = u8(v >> 8); g[F] = u8(v); }

    bool interrupt() {
        if (!iff1 || hold) return false;
        if (loadedIR) g[F] &= u8(~PF);
        loadedIR = false;
        halted = false;
        iff1 = iff2 = false;
        r++;
        q = 0;
        bus->wait(7);
        push(pc);
        if (im == 2) {
            u16 v = u16(i << 8 | 0xFF);
            u8 lo = bus->read(v);
            pc = u16(bus->read(u16(v + 1)) << 8 | lo);
        } else {
            pc = 0x38;
        }
        wz = pc;
        return true;
    }

    void step() {
        hold = false;
        loadedIR = false;
        lastQ = q;
        q = 0;
        if (halted) {
            bus->fetch(pc);
            r++;
            return;
        }
        int x = pending ? pending : int(H);
        pending = 0;
        u8 op = opcode();
        if (op == 0xDD || op == 0xFD) {
            if (x == H) {
                x = op == 0xDD ? XH : YH;
                op = opcode();
            }
            if (op == 0xDD || op == 0xFD) {
                pending = op == 0xDD ? XH : YH;
                hold = true;
                return;
            }
        }
        if (op == 0xCB) x == H ? cb() : indexedBits(x);
        else if (op == 0xED) ed();
        else main(op, x);
    }

private:
    u8 opcode() {
        u8 v = bus->fetch(pc++);
        r++;
        return v;
    }
    u8 operand() { return bus->read(pc++); }
    u16 operand16() {
        u8 lo = operand();
        return u16(operand() << 8 | lo);
    }
    void flags(u8 v) { g[F] = v; q = v; }
    void idle(u16 address, int count) { bus->idle(address, count); }

    void push(u16 v) {
        bus->write(--sp, u8(v >> 8));
        bus->write(--sp, u8(v));
    }
    u16 pop() {
        u8 lo = bus->read(sp++);
        return u16(bus->read(sp++) << 8 | lo);
    }
    static int indexed(int reg, int x) {
        if (x != H && (reg == H || reg == L)) return x + (reg - H);
        return reg;
    }
    bool condition(int c) const {
        static constexpr u8 mask[4] = {ZF, CF, PF, SF};
        return bool(g[F] & mask[c >> 1]) == bool(c & 1);
    }
    u16 displaced(int x) {
        s8 d = s8(bus->read(pc));
        idle(pc, 5);
        pc++;
        wz = u16(pair(x) + d);
        return wz;
    }

    void alu(int kind, u8 v) {
        u8 a = g[A];
        switch (kind) {
        case 0:
        case 1: {
            int t = a + v + (kind == 1 ? (g[F] & CF) : 0);
            u8 n = u8(t);
            g[A] = n;
            flags(u8(kFlags.sz[n] | ((a ^ v ^ n) & HF) | ((~(a ^ v) & (a ^ n) & 0x80) >> 5) | (t >> 8)));
            break;
        }
        case 2:
        case 3:
        case 7: {
            int t = a - v - (kind == 3 ? (g[F] & CF) : 0);
            u8 n = u8(t);
            u8 f = u8((kFlags.sz[n] & ~0x28) | NF | ((a ^ v ^ n) & HF) | (((a ^ v) & (a ^ n) & 0x80) >> 5) | ((t >> 8) & 1));
            if (kind == 7) f |= v & 0x28;
            else {
                f |= n & 0x28;
                g[A] = n;
            }
            flags(f);
            break;
        }
        case 4: g[A] = a & v; flags(u8(kFlags.szp[g[A]] | HF)); break;
        case 5: g[A] = a ^ v; flags(kFlags.szp[g[A]]); break;
        case 6: g[A] = a | v; flags(kFlags.szp[g[A]]); break;
        }
    }
    u8 inc(u8 v) {
        v++;
        flags(u8(kFlags.sz[v] | (g[F] & CF) | ((v & 15) ? 0 : HF) | (v == 0x80 ? PF : 0)));
        return v;
    }
    u8 dec(u8 v) {
        v--;
        flags(u8(kFlags.sz[v] | NF | (g[F] & CF) | ((v & 15) == 15 ? HF : 0) | (v == 0x7F ? PF : 0)));
        return v;
    }
    u8 shift(int kind, u8 v) {
        u8 c, n;
        switch (kind) {
        case 0: c = v >> 7; n = u8(v << 1 | c); break;
        case 1: c = v & 1; n = u8(v >> 1 | c << 7); break;
        case 2: c = v >> 7; n = u8(v << 1 | (g[F] & CF)); break;
        case 3: c = v & 1; n = u8(v >> 1 | (g[F] & CF) << 7); break;
        case 4: c = v >> 7; n = u8(v << 1); break;
        case 5: c = v & 1; n = u8((v & 0x80) | v >> 1); break;
        case 6: c = v >> 7; n = u8(v << 1 | 1); break;
        default: c = v & 1; n = v >> 1; break;
        }
        flags(u8(kFlags.szp[n] | c));
        return n;
    }
    void bit(int n, u8 v, u8 undocumented) {
        u8 t = u8(v & (1 << n));
        flags(u8((g[F] & CF) | HF | (t ? 0 : ZF | PF) | (t & SF) | (undocumented & 0x28)));
    }
    void addPair(int x, u16 v) {
        u16 a = pair(x);
        idle(ir(), 7);
        u32 t = u32(a) + v;
        wz = u16(a + 1);
        setPair(x, u16(t));
        flags(u8((g[F] & (SF | ZF | PF)) | ((t >> 8) & 0x28) | (((a ^ v ^ t) >> 8) & HF) | (t >> 16)));
    }
    u16 stackPair(int p, int x) const { return p == 3 ? sp : p == 2 ? pair(x) : pair(p * 2); }
    void setStackPair(int p, int x, u16 v) {
        if (p == 3) sp = v;
        else setPair(p == 2 ? x : p * 2, v);
    }

    void main(u8 op, int x) {
        int y = (op >> 3) & 7, z = op & 7, p = y >> 1;
        switch (op >> 6) {
        case 0: low(op, y, z, p, x); return;
        case 1:
            if (op == 0x76) {
                halted = true;
                return;
            }
            if (z == 6) {
                u16 at = x == H ? pair(H) : displaced(x);
                g[y] = bus->read(at);
            } else if (y == 6) {
                u16 at = x == H ? pair(H) : displaced(x);
                bus->write(at, g[z]);
            } else {
                g[indexed(y, x)] = g[indexed(z, x)];
            }
            return;
        case 2:
            if (z == 6) alu(y, bus->read(x == H ? pair(H) : displaced(x)));
            else alu(y, g[indexed(z, x)]);
            return;
        default: high(op, y, z, p, x); return;
        }
    }

    void low(u8, int y, int z, int p, int x) {
        switch (z) {
        case 0:
            if (y == 0) return;
            if (y == 1) {
                u16 t = af();
                setAF(u16(alt[7] << 8 | alt[6]));
                alt[7] = u8(t >> 8);
                alt[6] = u8(t);
                return;
            }
            if (y == 2) idle(ir(), 1);
            {
                s8 d = s8(bus->read(pc));
                bool go = y == 2 ? --g[B] != 0 : y == 3 ? true : condition(y - 4);
                if (go) {
                    idle(pc, 5);
                    pc = u16(pc + 1 + d);
                    wz = pc;
                } else {
                    pc++;
                }
            }
            return;
        case 1:
            if (y & 1) addPair(x, stackPair(p, x));
            else setStackPair(p, x, operand16());
            return;
        case 2:
            switch (y) {
            case 0:
            case 2: {
                u16 at = pair(y);
                bus->write(at, g[A]);
                wz = u16(g[A] << 8 | u8(at + 1));
                return;
            }
            case 1:
            case 3: {
                u16 at = pair(y - 1);
                g[A] = bus->read(at);
                wz = u16(at + 1);
                return;
            }
            case 4: {
                u16 at = operand16();
                bus->write(at, g[x + 1]);
                wz = u16(at + 1);
                bus->write(wz, g[x]);
                return;
            }
            case 5: {
                u16 at = operand16();
                g[x + 1] = bus->read(at);
                wz = u16(at + 1);
                g[x] = bus->read(wz);
                return;
            }
            case 6: {
                u16 at = operand16();
                bus->write(at, g[A]);
                wz = u16(g[A] << 8 | u8(at + 1));
                return;
            }
            default: {
                u16 at = operand16();
                g[A] = bus->read(at);
                wz = u16(at + 1);
                return;
            }
            }
        case 3:
            idle(ir(), 2);
            setStackPair(p, x, u16(stackPair(p, x) + ((y & 1) ? -1 : 1)));
            return;
        case 4:
        case 5:
            if (y == 6) {
                u16 at = x == H ? pair(H) : displaced(x);
                u8 v = bus->read(at);
                idle(at, 1);
                bus->write(at, z == 4 ? inc(v) : dec(v));
            } else {
                u8 &v = g[indexed(y, x)];
                v = z == 4 ? inc(v) : dec(v);
            }
            return;
        case 6:
            if (y == 6) {
                if (x == H) {
                    u8 v = operand();
                    bus->write(pair(H), v);
                } else {
                    s8 d = s8(operand());
                    u8 v = bus->read(pc);
                    idle(pc, 2);
                    pc++;
                    wz = u16(pair(x) + d);
                    bus->write(wz, v);
                }
            } else {
                g[indexed(y, x)] = operand();
            }
            return;
        default: accumulator(y); return;
        }
    }

    void accumulator(int y) {
        u8 a = g[A], f = g[F];
        switch (y) {
        case 0:
            a = u8(a << 1 | a >> 7);
            g[A] = a;
            flags(u8((f & 0xC4) | (a & 0x29)));
            return;
        case 1: {
            u8 c = a & 1;
            a = u8(a >> 1 | c << 7);
            g[A] = a;
            flags(u8((f & 0xC4) | (a & 0x28) | c));
            return;
        }
        case 2: {
            u8 c = a >> 7;
            a = u8(a << 1 | (f & CF));
            g[A] = a;
            flags(u8((f & 0xC4) | (a & 0x28) | c));
            return;
        }
        case 3: {
            u8 c = a & 1;
            a = u8(a >> 1 | (f & CF) << 7);
            g[A] = a;
            flags(u8((f & 0xC4) | (a & 0x28) | c));
            return;
        }
        case 4: {
            u8 fix = 0, c = f & CF;
            if ((f & HF) || (a & 15) > 9) fix = 6;
            if (c || a > 0x99) {
                fix |= 0x60;
                c = CF;
            }
            u8 n = (f & NF) ? u8(a - fix) : u8(a + fix);
            g[A] = n;
            flags(u8(kFlags.szp[n] | (f & NF) | c | ((a ^ n) & HF)));
            return;
        }
        case 5:
            g[A] = u8(~a);
            flags(u8((f & 0xC5) | HF | NF | (g[A] & 0x28)));
            return;
        case 6: flags(u8((f & 0xC4) | (((lastQ ^ f) | a) & 0x28) | CF)); return;
        default: flags(u8((f & 0xC4) | (((lastQ ^ f) | a) & 0x28) | ((f & CF) ? HF : CF))); return;
        }
    }

    void high(u8 op, int y, int z, int p, int x) {
        switch (z) {
        case 0:
            idle(ir(), 1);
            if (condition(y)) pc = wz = pop();
            return;
        case 1:
            if (!(y & 1)) {
                u16 v = pop();
                if (p == 3) setAF(v);
                else setPair(p == 2 ? x : p * 2, v);
                return;
            }
            if (p == 0) pc = wz = pop();
            else if (p == 1) {
                for (int n = 0; n < 6; n++) std::swap(g[n], alt[n]);
            } else if (p == 2) pc = pair(x);
            else {
                idle(ir(), 2);
                sp = pair(x);
            }
            return;
        case 2:
        case 4: {
            u8 lo = operand();
            u8 hi = bus->read(pc);
            wz = u16(hi << 8 | lo);
            bool go = condition(y);
            if (z == 2) {
                pc = go ? wz : u16(pc + 1);
                return;
            }
            if (go) idle(pc, 1);
            pc++;
            if (go) {
                push(pc);
                pc = wz;
            }
            return;
        }
        case 3:
            switch (y) {
            case 0: pc = wz = operand16(); return;
            case 2: {
                u8 n = operand();
                wz = u16(g[A] << 8 | u8(n + 1));
                bus->out(u16(g[A] << 8 | n), g[A]);
                return;
            }
            case 3: {
                u16 port = u16(g[A] << 8 | operand());
                wz = u16(port + 1);
                g[A] = bus->in(port);
                return;
            }
            case 4: {
                u8 lo = bus->read(sp);
                u8 hi = bus->read(u16(sp + 1));
                idle(u16(sp + 1), 1);
                bus->write(u16(sp + 1), g[x]);
                bus->write(sp, g[x + 1]);
                idle(sp, 2);
                g[x] = hi;
                g[x + 1] = lo;
                wz = pair(x);
                return;
            }
            case 5:
                std::swap(g[D], g[H]);
                std::swap(g[E], g[L]);
                return;
            case 6: iff1 = iff2 = false; return;
            case 7:
                iff1 = iff2 = true;
                hold = true;
                return;
            }
            return;
        case 5:
            if (!(y & 1)) {
                u16 v = p == 3 ? af() : stackPair(p, x);
                idle(ir(), 1);
                push(v);
            } else {
                u8 lo = operand();
                u8 hi = bus->read(pc);
                idle(pc, 1);
                pc++;
                wz = u16(hi << 8 | lo);
                push(pc);
                pc = wz;
            }
            return;
        case 6: alu(y, operand()); return;
        default:
            idle(ir(), 1);
            push(pc);
            pc = wz = u16(op & 0x38);
            return;
        }
    }

    void cb() {
        u8 op = opcode();
        int y = (op >> 3) & 7, z = op & 7, kind = op >> 6;
        if (z != 6) {
            u8 &v = g[z];
            if (kind == 0) v = shift(y, v);
            else if (kind == 1) bit(y, v, v);
            else if (kind == 2) v &= u8(~(1 << y));
            else v |= u8(1 << y);
            return;
        }
        u16 at = pair(H);
        u8 v = bus->read(at);
        idle(at, 1);
        if (kind == 1) {
            bit(y, v, u8(wz >> 8));
            return;
        }
        bus->write(at, kind == 0 ? shift(y, v) : kind == 2 ? u8(v & ~(1 << y)) : u8(v | 1 << y));
    }

    void indexedBits(int x) {
        s8 d = s8(operand());
        u8 op = bus->read(pc);
        idle(pc, 2);
        pc++;
        u16 at = wz = u16(pair(x) + d);
        int y = (op >> 3) & 7, z = op & 7, kind = op >> 6;
        u8 v = bus->read(at);
        idle(at, 1);
        if (kind == 1) {
            bit(y, v, u8(at >> 8));
            return;
        }
        v = kind == 0 ? shift(y, v) : kind == 2 ? u8(v & ~(1 << y)) : u8(v | 1 << y);
        bus->write(at, v);
        if (z != 6) g[z] = v;
    }

    void ed() {
        u8 op = opcode();
        int y = (op >> 3) & 7, z = op & 7, p = y >> 1;
        if ((op >> 6) == 1) {
            switch (z) {
            case 0: {
                u16 port = pair(B);
                wz = u16(port + 1);
                u8 v = bus->in(port);
                if (y != 6) g[y] = v;
                flags(u8(kFlags.szp[v] | (g[F] & CF)));
                return;
            }
            case 1:
                wz = u16(pair(B) + 1);
                bus->out(pair(B), y == 6 ? 0 : g[y]);
                return;
            case 2: {
                idle(ir(), 7);
                u16 a = pair(H), v = stackPair(p, H);
                int carry = g[F] & CF;
                wz = u16(a + 1);
                u32 t = (y & 1) ? u32(a) + v + carry : u32(a) - v - carry;
                u16 n = u16(t);
                u8 f = u8(((n >> 8) & 0xA8) | (n ? 0 : ZF) | (((a ^ v ^ n) >> 8) & HF) | ((t >> 16) & CF));
                if (y & 1) f |= ((~(a ^ v) & (a ^ n)) >> 13) & PF;
                else f |= u8(NF | ((((a ^ v) & (a ^ n)) >> 13) & PF));
                setPair(H, n);
                flags(f);
                return;
            }
            case 3: {
                u16 at = operand16();
                wz = u16(at + 1);
                if (y & 1) {
                    u8 lo = bus->read(at);
                    setStackPair(p, H, u16(bus->read(wz) << 8 | lo));
                } else {
                    u16 v = stackPair(p, H);
                    bus->write(at, u8(v));
                    bus->write(wz, u8(v >> 8));
                }
                return;
            }
            case 4: {
                u8 a = g[A];
                g[A] = 0;
                alu(2, a);
                return;
            }
            case 5:
                iff1 = iff2;
                pc = wz = pop();
                return;
            case 6: {
                static constexpr u8 mode[4] = {0, 0, 1, 2};
                im = mode[y & 3];
                return;
            }
            default: special(y); return;
            }
        }
        if ((op >> 6) == 2 && z < 4 && y >= 4) block(y, z);
    }

    void special(int y) {
        switch (y) {
        case 0:
            idle(ir(), 1);
            i = g[A];
            return;
        case 1:
            idle(ir(), 1);
            setR(g[A]);
            return;
        case 2:
        case 3:
            idle(ir(), 1);
            g[A] = y == 2 ? i : fullR();
            flags(u8(kFlags.sz[g[A]] | (g[F] & CF) | (iff2 ? PF : 0)));
            loadedIR = true;
            return;
        case 4:
        case 5: {
            u16 at = pair(H);
            u8 v = bus->read(at);
            idle(at, 4);
            wz = u16(at + 1);
            u8 a = g[A];
            if (y == 4) {
                bus->write(at, u8(a << 4 | v >> 4));
                g[A] = u8((a & 0xF0) | (v & 15));
            } else {
                bus->write(at, u8(v << 4 | (a & 15)));
                g[A] = u8((a & 0xF0) | v >> 4);
            }
            flags(u8(kFlags.szp[g[A]] | (g[F] & CF)));
            return;
        }
        default: return;
        }
    }

    void repeatFlags(u8 f) { flags(u8((f & ~0x28) | ((pc >> 8) & 0x28))); }

    void repeatInOut(u8 v) {
        u8 f = g[F];
        u8 b = g[B];
        u8 parity = f & PF;
        f = u8((f & ~(HF | PF | 0x28)) | ((pc >> 8) & 0x28));
        if (f & CF) {
            if (v & 0x80) {
                parity ^= kFlags.parity[(b - 1) & 7] ^ PF;
                if ((b & 15) == 0) f |= HF;
            } else {
                parity ^= kFlags.parity[(b + 1) & 7] ^ PF;
                if ((b & 15) == 15) f |= HF;
            }
        } else {
            parity ^= kFlags.parity[b & 7] ^ PF;
        }
        flags(u8(f | parity));
    }

    void block(int y, int z) {
        int step = (y & 1) ? -1 : 1;
        bool repeat = y >= 6;
        u16 hl = pair(H);
        switch (z) {
        case 0: {
            u16 de = pair(D), bc = u16(pair(B) - 1);
            u8 v = bus->read(hl);
            bus->write(de, v);
            idle(de, 2);
            setPair(B, bc);
            setPair(H, u16(hl + step));
            setPair(D, u16(de + step));
            u8 n = u8(v + g[A]);
            flags(u8((g[F] & (SF | ZF | CF)) | (bc ? PF : 0) | (n & XF) | ((n & 2) << 4)));
            if (repeat && bc) {
                idle(de, 5);
                pc -= 2;
                wz = u16(pc + 1);
                repeatFlags(g[F]);
            }
            return;
        }
        case 1: {
            u16 bc = u16(pair(B) - 1);
            u8 v = bus->read(hl);
            idle(hl, 5);
            setPair(B, bc);
            setPair(H, u16(hl + step));
            wz = u16(wz + step);
            u8 n = u8(g[A] - v);
            u8 half = (g[A] ^ v ^ n) & HF;
            u8 u = u8(n - (half ? 1 : 0));
            flags(u8((g[F] & CF) | NF | half | (n & SF) | (n ? 0 : ZF) | (bc ? PF : 0) | (u & XF) | ((u & 2) << 4)));
            if (repeat && bc && n) {
                idle(hl, 5);
                pc -= 2;
                wz = u16(pc + 1);
                repeatFlags(g[F]);
            }
            return;
        }
        case 2: {
            idle(ir(), 1);
            u16 bc = pair(B);
            u8 v = bus->in(bc);
            bus->write(hl, v);
            wz = u16(bc + step);
            g[B]--;
            setPair(H, u16(hl + step));
            int k = v + u8(g[C] + step);
            flags(u8(kFlags.sz[g[B]] | ((v >> 6) & NF) | (k > 255 ? HF | CF : 0) | kFlags.parity[(k & 7) ^ g[B]]));
            if (repeat && g[B]) {
                idle(hl, 5);
                pc -= 2;
                wz = u16(pc + 1);
                repeatInOut(v);
            }
            return;
        }
        default: {
            idle(ir(), 1);
            u8 v = bus->read(hl);
            g[B]--;
            u16 bc = pair(B);
            wz = u16(bc + step);
            bus->out(bc, v);
            setPair(H, u16(hl + step));
            int k = v + g[L];
            flags(u8(kFlags.sz[g[B]] | ((v >> 6) & NF) | (k > 255 ? HF | CF : 0) | kFlags.parity[(k & 7) ^ g[B]]));
            if (repeat && g[B]) {
                idle(bc, 5);
                pc -= 2;
                wz = u16(pc + 1);
                repeatInOut(v);
            }
            return;
        }
        }
    }
};

}
