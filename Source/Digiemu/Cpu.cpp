/*
    Cpu.cpp - decoding and executing ColdFire instructions.

    SPDX-License-Identifier: GPL-3.0-or-later

    Written from the ColdFire Family Programmer's Reference Manual and the
    MCF5441x Reference Manual. The EMAC's corner cases follow what digiemu's
    authors measured (see Licences in README.md).

    Every instruction is a function that ends by calling the next one. That
    is only flat if the compiler turns those calls into jumps: GCC and Clang
    do with optimisation on. Elsewhere, and in debug builds, each function
    returns the next operation to a loop instead.
*/

#include "Cpu.h"

#include <algorithm>

#if defined (_MSC_VER)
 #include <intrin.h>
#endif

#if defined (__clang__) && defined (__has_cpp_attribute)
 #if __has_cpp_attribute (clang::musttail)
  #define DE_TAIL [[clang::musttail]] return
  #define DE_CHAIN 1
 #endif
#elif defined (__GNUC__) && defined (__OPTIMIZE__)
 #define DE_TAIL return
 #define DE_CHAIN 1
#endif

#ifndef DE_CHAIN
 #define DE_CHAIN 0
#endif

#if DE_CHAIN
 #define GO(o)  { const Op* const go_ = (o); DE_TAIL go_->fn (c, go_); }
#else
 #define GO(o)  return (o);
#endif
#define NEXT    GO (op + 1)
#define LEAVE   return nullptr;

#if defined (__GNUC__)
 #define LIKELY(x) __builtin_expect (!! (x), 1)
 #define ALWAYS inline __attribute__ ((always_inline))
#else
 #define LIKELY(x) (x)
 #define ALWAYS __forceinline
#endif

#ifdef __clang__
 #pragma clang diagnostic ignored "-Wgnu-zero-variadic-macro-arguments"     // every compiler used here has it
#endif

namespace digiemu
{
namespace
{

using Ref = const Op* (*) (Cpu&, const Op*);

enum Ea { Reg, Ind, Post, Pre, Disp, Idx, Abs, PcIdx, Imm, numEa };

//==============================================================================
template <int E, int Size>
ALWAYS uint32_t address (Cpu& c, int reg, uint32_t ext, const Op* op)
{
    if constexpr (E == Ind)   return c.r[reg];
    if constexpr (E == Post)  { const auto a = c.r[reg]; c.r[reg] = a + Size; return a; }
    if constexpr (E == Pre)   return c.r[reg] -= Size;
    if constexpr (E == Disp)  return c.r[reg] + ext;
    if constexpr (E == Idx)   return c.r[reg] + ext + (c.r[op->xi] << op->sc);
    if constexpr (E == Abs)   return ext;
    if constexpr (E == PcIdx) return ext + (c.r[op->xi] << op->sc);
    return 0;
}

template <int Size> ALWAYS uint32_t load (Cpu& c, uint32_t a)
{
    if constexpr (Size == 4) return c.load32 (a);
    else if constexpr (Size == 2) return c.load16 (a);
    else return c.load8 (a);
}

template <int Size> ALWAYS void store (Cpu& c, uint32_t a, uint32_t v)
{
    if constexpr (Size == 4) c.store32 (a, v);
    else if constexpr (Size == 2) c.store16 (a, v);
    else c.store8 (a, v);
}

template <int E, int Size>
ALWAYS uint32_t get (Cpu& c, int reg, uint32_t ext, const Op* op)
{
    if constexpr (E == Reg) return Size == 4 ? c.r[reg] : Size == 2 ? (c.r[reg] & 0xffff) : (c.r[reg] & 0xff);
    else if constexpr (E == Imm) return ext;
    else return load<Size> (c, address<E, Size> (c, reg, ext, op));
}

template <int E, int Size>
ALWAYS void put (Cpu& c, int reg, uint32_t ext, const Op* op, uint32_t v)
{
    if constexpr (E == Reg)
    {
        if constexpr (Size == 4) c.r[reg] = v;
        else if constexpr (Size == 2) c.r[reg] = (c.r[reg] & 0xffff0000u) | (v & 0xffff);
        else c.r[reg] = (c.r[reg] & 0xffffff00u) | (v & 0xff);
    }
    else store<Size> (c, address<E, Size> (c, reg, ext, op), v);
}

ALWAYS void logic (Cpu& c, uint32_t v) { c.nf = c.zf = v; c.vf = c.cf = 0; }
template <int Size> ALWAYS void logicSized (Cpu& c, uint32_t v) { logic (c, v << (32 - 8 * Size)); }

//== conditions ================================================================
template <int C> ALWAYS bool test (const Cpu& c)
{
    const bool n = (int32_t) c.nf < 0, z = c.zf == 0, v = (int32_t) c.vf < 0, k = c.cf != 0;
    (void) n; (void) z; (void) v; (void) k;
    switch (C)
    {
        case 0:  return true;       case 1:  return false;
        case 2:  return ! k && ! z; case 3:  return k || z;
        case 4:  return ! k;        case 5:  return k;
        case 6:  return ! z;        case 7:  return z;
        case 8:  return ! v;        case 9:  return v;
        case 10: return ! n;        case 11: return n;
        case 12: return n == v;     case 13: return n != v;
        case 14: return ! z && n == v;
        default: return z || n != v;
    }
}

//== jumping ===================================================================
/** Goes to a known address: straight on when it is decoded already. */
#define JUMP_LINKED(target, back)                                              \
    {                                                                          \
        c.budget += (back);                                                    \
        Block* const to_ = op->link;                                           \
        if (LIKELY (to_ != nullptr && c.budget > 0))                           \
        {                                                                      \
            c.budget -= to_->count;                                            \
            GO (to_->ops)                                                      \
        }                                                                      \
        c.pc = (target);                                                       \
        c.linkHere = &op->link;                                                \
        LEAVE                                                                  \
    }

#define JUMP_ANYWHERE(target)                                                  \
    {                                                                          \
        const uint32_t pc_ = (target);                                         \
        Block* const to_ = c.cache[Cpu::slot (pc_)];                           \
        if (LIKELY (to_ != nullptr && to_->pc == pc_ && c.budget > 0))         \
        {                                                                      \
            c.budget -= to_->count;                                            \
            GO (to_->ops)                                                      \
        }                                                                      \
        c.pc = pc_;                                                            \
        LEAVE                                                                  \
    }

const Op* opGoto (Cpu& c, const Op* op)    JUMP_LINKED (op->a, 0)
const Op* opIdle (Cpu& c, const Op* op)    { c.pc = op->pc; c.idle = true; LEAVE }

template <int C> const Op* opBcc (Cpu& c, const Op* op)
{
    if (test<C> (c)) JUMP_LINKED (op->a, (int32_t) op->b)
    NEXT
}

const Op* opBsr (Cpu& c, const Op* op)
{
    c.r[15] -= 4;
    c.store32 (c.r[15], op->b);
    JUMP_LINKED (op->a, 0)
}

template <int E> const Op* opJmp (Cpu& c, const Op* op) JUMP_ANYWHERE ((address<E, 4> (c, op->rx, op->a, op)))

template <int E> const Op* opJsr (Cpu& c, const Op* op)
{
    const auto to = address<E, 4> (c, op->rx, op->a, op);
    c.r[15] -= 4;
    c.store32 (c.r[15], op->b);
    JUMP_ANYWHERE (to)
}

const Op* opRts (Cpu& c, const Op*)
{
    const auto to = c.load32 (c.r[15]);
    c.r[15] += 4;
    JUMP_ANYWHERE (to)
}

/** tst.l Dn or cmp.l and the branch behind it, as one. a: target, b: what to
    give back of the budget. */
template <int C, int Kind> const Op* opCmpBcc (Cpu& c, const Op* op)
{
    const auto d = c.r[op->ry];
    const auto s = Kind == 0 ? 0u : Kind == 1 ? c.r[op->rx] : op[1].a;
    const auto v = d - s;
    c.nf = c.zf = v; c.vf = (d ^ s) & (d ^ v); c.cf = d < s;
    bool take;
    switch (C)
    {
        case 2:  take = d > s; break;                       case 3:  take = d <= s; break;
        case 4:  take = d >= s; break;                      case 5:  take = d < s; break;
        case 6:  take = d != s; break;                      case 7:  take = d == s; break;
        case 12: take = (int32_t) d >= (int32_t) s; break;  case 13: take = (int32_t) d < (int32_t) s; break;
        case 14: take = (int32_t) d > (int32_t) s; break;   case 15: take = (int32_t) d <= (int32_t) s; break;
        case 10: take = (int32_t) v >= 0; break;            case 11: take = (int32_t) v < 0; break;
        default: take = test<C> (c);
    }
    if (take) JUMP_LINKED (op->a, (int32_t) op->b)
    GO (op + 2)
}

//== moving ====================================================================
template <int S, int D, int Size, bool F> const Op* opMove (Cpu& c, const Op* op)
{
    const auto v = get<S, Size> (c, op->rx, op->a, op);
    put<D, Size> (c, op->ry, op->b, op, v);
    if constexpr (F) logicSized<Size> (c, v);
    NEXT
}

template <int S> const Op* opMoveaW (Cpu& c, const Op* op)
{
    c.r[op->ry] = (uint32_t) (int32_t) (int16_t) get<S, 2> (c, op->rx, op->a, op);
    NEXT
}

template <int S, int Size, bool Signed, bool F> const Op* opMvx (Cpu& c, const Op* op)
{
    auto v = get<S, Size> (c, op->rx, op->a, op);
    if constexpr (Signed) v = Size == 1 ? (uint32_t) (int32_t) (int8_t) v : (uint32_t) (int32_t) (int16_t) v;
    c.r[op->ry] = v;
    if constexpr (F) logic (c, v);
    NEXT
}

template <int D, int Size, bool F> const Op* opClr (Cpu& c, const Op* op)
{
    put<D, Size> (c, op->ry, op->b, op, 0);
    if constexpr (F) logic (c, 0);
    NEXT
}

template <int S, int Size> const Op* opTst (Cpu& c, const Op* op)
{
    logicSized<Size> (c, get<S, Size> (c, op->rx, op->a, op));
    NEXT
}

template <int E> const Op* opLea (Cpu& c, const Op* op) { c.r[op->ry] = address<E, 4> (c, op->rx, op->a, op); NEXT }

template <int E> const Op* opPea (Cpu& c, const Op* op)
{
    const auto v = address<E, 4> (c, op->rx, op->a, op);
    c.r[15] -= 4;
    c.store32 (c.r[15], v);
    NEXT
}

template <bool Load> const Op* opMovem (Cpu& c, const Op* op)
{
    auto a = c.r[op->rx] + op->a;
    const auto pages = Load ? c.readPage : c.writePage;
    const auto p = pages[a >> 16];
    if (LIKELY (p != 0 && ((a + 63) >> 16) == (a >> 16)))
    {
        auto* m = (uint8_t*) (p + a);
        for (uint32_t list = op->b; list != 0; list &= list - 1, m += 4)
        {
           #if defined (__GNUC__)
            const auto n = __builtin_ctz (list);
           #else
            unsigned long n; _BitScanForward (&n, list);
           #endif
            uint32_t v;
            if constexpr (Load) { std::memcpy (&v, m, 4); c.r[n] = Cpu::swap32 (v); }
            else                { v = Cpu::swap32 (c.r[n]); std::memcpy (m, &v, 4); }
        }
        NEXT
    }
    for (int n = 0; n < 16; ++n)
        if (op->b >> n & 1)
        {
            if constexpr (Load) c.r[n] = c.load32 (a); else c.store32 (a, c.r[n]);
            a += 4;
        }
    NEXT
}

const Op* opLink (Cpu& c, const Op* op)
{
    c.r[15] -= 4;
    c.store32 (c.r[15], c.r[op->rx]);
    c.r[op->rx] = c.r[15];
    c.r[15] += op->a;
    NEXT
}

const Op* opUnlk (Cpu& c, const Op* op)
{
    const auto a = c.r[op->rx];
    c.r[15] = a + 4;
    c.r[op->rx] = c.load32 (a);
    NEXT
}

//== arithmetic ================================================================
enum Alu { Add, Sub, And, Or, Eor, Cmp };

template <int A, bool F> ALWAYS uint32_t alu (Cpu& c, uint32_t d, uint32_t s)
{
    uint32_t v;
    if constexpr (A == Add)
    {
        v = d + s;
        if constexpr (F) { c.nf = c.zf = v; c.vf = (d ^ v) & (s ^ v); c.cf = c.xf = v < s; }
    }
    else if constexpr (A == Sub || A == Cmp)
    {
        v = d - s;
        if constexpr (F) { c.nf = c.zf = v; c.vf = (d ^ s) & (d ^ v); c.cf = d < s; if (A == Sub) c.xf = c.cf; }
    }
    else
    {
        v = A == And ? d & s : A == Or ? d | s : d ^ s;
        if constexpr (F) logic (c, v);
    }
    return v;
}

/** To a register. */
template <int A, int S, bool F> const Op* opAlu (Cpu& c, const Op* op)
{
    const auto s = get<S, 4> (c, op->rx, op->a, op);
    const auto v = alu<A, F> (c, c.r[op->ry], s);
    if constexpr (A != Cmp) c.r[op->ry] = v;
    NEXT
}

/** To memory, from a register or (Quick) a small number. */
template <int A, int D, bool Quick, bool F> const Op* opAluMem (Cpu& c, const Op* op)
{
    const auto a = address<D, 4> (c, op->ry, op->b, op);
    const auto d = c.load32 (a);
    c.store32 (a, alu<A, F> (c, d, Quick ? op->a : c.r[op->rx]));
    NEXT
}

template <int S, int Size, int Shift> const Op* opCmpSmall (Cpu& c, const Op* op)
{
    alu<Cmp, true> (c, c.r[op->ry] << Shift, get<S, Size> (c, op->rx, op->a, op) << Shift);
    NEXT
}

template <int S> const Op* opCmpaW (Cpu& c, const Op* op)
{
    alu<Cmp, true> (c, c.r[op->ry], (uint32_t) (int32_t) (int16_t) get<S, 2> (c, op->rx, op->a, op));
    NEXT
}

template <bool Subtract> const Op* opAddx (Cpu& c, const Op* op)
{
    const auto s = c.r[op->rx], d = c.r[op->ry];
    const auto wide = Subtract ? (uint64_t) d - s - c.xf : (uint64_t) d + s + c.xf;
    const auto v = (uint32_t) wide;
    c.vf = Subtract ? (d ^ s) & (d ^ v) : (d ^ v) & (s ^ v);
    c.cf = c.xf = (uint32_t) (wide >> 32) & 1;
    c.nf = v;
    c.zf |= v;
    c.r[op->ry] = v;
    NEXT
}

const Op* opNegx (Cpu& c, const Op* op)
{
    const auto s = c.r[op->ry];
    const auto wide = (uint64_t) 0 - s - c.xf;
    const auto v = (uint32_t) wide;
    c.vf = s & v;
    c.cf = c.xf = (uint32_t) (wide >> 32) & 1;
    c.nf = v;
    c.zf |= v;
    c.r[op->ry] = v;
    NEXT
}

template <bool F> const Op* opNeg (Cpu& c, const Op* op) { c.r[op->ry] = alu<Sub, F> (c, 0, c.r[op->ry]); NEXT }
template <bool F> const Op* opNot (Cpu& c, const Op* op) { const auto v = ~c.r[op->ry]; c.r[op->ry] = v; if (F) logic (c, v); NEXT }
template <bool F> const Op* opSwap (Cpu& c, const Op* op) { auto v = c.r[op->ry]; v = v << 16 | v >> 16; c.r[op->ry] = v; if (F) logic (c, v); NEXT }
template <bool F> const Op* opExtL (Cpu& c, const Op* op) { const auto v = (uint32_t) (int32_t) (int16_t) c.r[op->ry]; c.r[op->ry] = v; if (F) logic (c, v); NEXT }
template <bool F> const Op* opExtbL (Cpu& c, const Op* op) { const auto v = (uint32_t) (int32_t) (int8_t) c.r[op->ry]; c.r[op->ry] = v; if (F) logic (c, v); NEXT }
const Op* opExtW (Cpu& c, const Op* op)
{
    const auto v = (uint32_t) (int32_t) (int8_t) c.r[op->ry];
    c.r[op->ry] = (c.r[op->ry] & 0xffff0000u) | (v & 0xffff);
    logic (c, v);
    NEXT
}

const Op* opFf1 (Cpu& c, const Op* op)
{
    const auto v = c.r[op->ry];
    logic (c, v);
   #if defined (__GNUC__)
    c.r[op->ry] = v == 0 ? 32u : (uint32_t) __builtin_clz (v);
   #else
    unsigned long n; c.r[op->ry] = _BitScanReverse (&n, v) ? 31u - n : 32u;
   #endif
    NEXT
}

const Op* opBitrev (Cpu& c, const Op* op)
{
    auto v = c.r[op->ry];
    v = (v >> 1 & 0x55555555u) | (v & 0x55555555u) << 1;
    v = (v >> 2 & 0x33333333u) | (v & 0x33333333u) << 2;
    v = (v >> 4 & 0x0f0f0f0fu) | (v & 0x0f0f0f0fu) << 4;
    c.r[op->ry] = Cpu::swap32 (v);
    NEXT
}

const Op* opByterev (Cpu& c, const Op* op) { c.r[op->ry] = Cpu::swap32 (c.r[op->ry]); NEXT }

const Op* opSats (Cpu& c, const Op* op)
{
    auto v = c.r[op->ry];
    if ((int32_t) c.vf < 0) v = (v >> 31) ? 0x7fffffffu : 0x80000000u;
    c.r[op->ry] = v;
    logic (c, v);
    NEXT
}

template <int C> const Op* opScc (Cpu& c, const Op* op)
{
    c.r[op->ry] = (c.r[op->ry] & 0xffffff00u) | (test<C> (c) ? 0xff : 0);
    NEXT
}

//== shifts: 0 lsl, 1 lsr, 2 asr. (asl is lsl here: ColdFire clears V.) =========
template <int K, bool ByReg, bool F> const Op* opShift (Cpu& c, const Op* op)
{
    const auto n = ByReg ? c.r[op->rx] & 63 : op->a;
    const auto d = c.r[op->ry];
    uint32_t v;
    if constexpr (K == 0)      v = n > 31 ? 0 : d << n;
    else if constexpr (K == 1) v = n > 31 ? 0 : d >> n;
    else                       v = (uint32_t) ((int32_t) d >> (n > 31 ? 31 : n));
    c.r[op->ry] = v;
    if constexpr (F)
    {
        c.nf = c.zf = v;
        c.vf = 0;
        if (ByReg && n == 0) c.cf = 0;
        else
        {
            if constexpr (K == 0)      c.cf = n > 32 ? 0 : d >> (32 - n) & 1;
            else if constexpr (K == 1) c.cf = n > 32 ? 0 : d >> (n - 1) & 1;
            else                       c.cf = (uint32_t) ((int32_t) d >> (n > 32 ? 31 : n - 1)) & 1;
            c.xf = c.cf;
        }
    }
    NEXT
}

//== single bits: 0 btst, 1 bchg, 2 bclr, 3 bset ================================
template <int K> ALWAYS uint32_t bitOp (uint32_t v, uint32_t m)
{
    return K == 1 ? v ^ m : K == 2 ? v & ~m : v | m;
}

template <int K, bool ByReg> const Op* opBitReg (Cpu& c, const Op* op)
{
    const auto m = 1u << ((ByReg ? c.r[op->rx] : op->a) & 31);
    const auto v = c.r[op->ry];
    c.zf = v & m;
    if constexpr (K != 0) c.r[op->ry] = bitOp<K> (v, m);
    NEXT
}

template <int K, bool ByReg, int D> const Op* opBitMem (Cpu& c, const Op* op)
{
    const auto m = 1u << ((ByReg ? c.r[op->rx] : op->a) & 7);
    if constexpr (D == Imm) c.zf = op->b & m;
    else
    {
        const auto a = address<D, 1> (c, op->ry, op->b, op);
        const auto v = c.load8 (a);
        c.zf = v & m;
        if constexpr (K != 0) c.store8 (a, bitOp<K> (v, m));
    }
    NEXT
}

template <int D> const Op* opTas (Cpu& c, const Op* op)
{
    const auto a = address<D, 1> (c, op->ry, op->b, op);
    const auto v = c.load8 (a);
    logicSized<1> (c, v);
    c.store8 (a, v | 0x80);
    NEXT
}

//== multiplying and dividing ==================================================
template <int S, bool Signed, bool F> const Op* opMulW (Cpu& c, const Op* op)
{
    const auto s = get<S, 2> (c, op->rx, op->a, op);
    const auto d = c.r[op->ry] & 0xffff;
    const auto v = Signed ? (uint32_t) ((int32_t) (int16_t) s * (int32_t) (int16_t) d) : s * d;
    c.r[op->ry] = v;
    if constexpr (F) logic (c, v);
    NEXT
}

template <int S, bool F> const Op* opMulL (Cpu& c, const Op* op)
{
    const auto v = get<S, 4> (c, op->rx, op->a, op) * c.r[op->ry];
    c.r[op->ry] = v;
    if constexpr (F) logic (c, v);
    NEXT
}

#define FAIL(vector, at) { c.exception ((vector), (at)); LEAVE }

template <int S, bool Signed> const Op* opDivW (Cpu& c, const Op* op)
{
    const auto s = get<S, 2> (c, op->rx, op->a, op);
    const auto d = c.r[op->ry];
    if (s == 0) FAIL (5, op->pc)
    int64_t q, m;
    if constexpr (Signed) { const int64_t a = (int32_t) d, b = (int16_t) s; q = a / b; m = a % b; }
    else                  { q = d / s; m = d % s; }
    c.cf = 0;
    if (Signed ? q != (int16_t) q : q > 0xffff) { c.vf = 0x80000000u; c.nf = 0; c.zf = 1; NEXT }
    c.r[op->ry] = (uint32_t) m << 16 | ((uint32_t) q & 0xffff);
    logicSized<2> (c, (uint32_t) q);
    NEXT
}

/** b: the register for the remainder, when it is another one. */
template <int S, bool Signed> const Op* opDivL (Cpu& c, const Op* op)
{
    const auto s = get<S, 4> (c, op->rx, op->a, op);
    const auto d = c.r[op->ry];
    if (s == 0) FAIL (5, op->pc)
    uint32_t q, m;
    if constexpr (Signed)
    {
        if (d == 0x80000000u && s == 0xffffffffu) { c.vf = 0x80000000u; c.nf = c.cf = 0; c.zf = 1; NEXT }
        q = (uint32_t) ((int32_t) d / (int32_t) s); m = (uint32_t) ((int32_t) d % (int32_t) s);
    }
    else { q = d / s; m = d % s; }
    logic (c, q);
    if (op->b == op->ry) c.r[op->ry] = q; else c.r[op->b] = m;
    NEXT
}

//== the system ================================================================
const Op* opNop (Cpu& c, const Op* op)       { NEXT }
const Op* opFromSr (Cpu& c, const Op* op)    { put<Reg, 2> (c, op->ry, 0, op, c.sr()); NEXT }
const Op* opFromCcr (Cpu& c, const Op* op)   { put<Reg, 2> (c, op->ry, 0, op, c.sr() & 0x1f); NEXT }
template <int S> const Op* opToCcr (Cpu& c, const Op* op) { c.setCcr (get<S, 2> (c, op->rx, op->a, op)); NEXT }

template <int S> const Op* opToSr (Cpu& c, const Op* op)
{
    const auto v = get<S, 2> (c, op->rx, op->a, op);
    c.setSr (v);
    if (c.irqLevel > c.ipl()) { c.pc = op->b; c.kick(); LEAVE }
    NEXT
}

const Op* opStrldsr (Cpu& c, const Op* op)
{
    c.r[15] -= 4;
    c.store32 (c.r[15], c.sr());
    c.setSr (op->a);
    if (c.irqLevel > c.ipl()) { c.pc = op->b; c.kick(); LEAVE }
    NEXT
}

const Op* opStop (Cpu& c, const Op* op) { c.setSr (op->a); c.pc = op->b; c.stopped = true; c.kick(); LEAVE }

const Op* opRte (Cpu& c, const Op*)
{
    const auto sp = c.r[15];
    const auto first = c.load32 (sp), to = c.load32 (sp + 4);
    c.r[15] = sp + 8 + (first >> 28 & 3);
    c.setSr (first & 0xffff);
    if (c.irqLevel > c.ipl()) c.kick();
    JUMP_ANYWHERE (to)
}

const Op* opTrap (Cpu& c, const Op* op)      { c.exception ((int) op->a, op->b); LEAVE }
const Op* opIllegal (Cpu& c, const Op* op)   { c.exception ((int) op->a, op->pc); LEAVE }
const Op* opToUsp (Cpu& c, const Op* op)     { c.otherA7 = c.r[op->rx]; NEXT }
const Op* opFromUsp (Cpu& c, const Op* op)   { c.r[op->rx] = c.otherA7; NEXT }

const Op* opMovec (Cpu& c, const Op* op)
{
    const auto v = c.r[op->rx];
    c.control[op->a] = v;
    if (op->a == 0x801) c.vbr = v & 0xfff00000u;
    NEXT
}

//== the multiply-accumulate unit ==============================================
constexpr uint32_t OMC = 0x80, SU = 0x40, FI = 0x20, RT = 0x10;

// How a MAC is made, in Op::b.
enum MacBits : uint32_t { macAcc = 3, macLong = 4, macUpperX = 8, macUpperY = 16, macLeft = 32, macRight = 64,
                          macSubtract = 128, macMasked = 256, macDual = 512, macSubtract2 = 1024, macAcc2Shift = 11 };

ALWAYS int64_t wrap48 (int64_t v) { return (int64_t) ((uint64_t) v << 16) >> 16; }

ALWAYS void accumulate (Cpu& c, int n, int64_t product, bool overflowed, bool subtract)
{
    const auto sum = subtract ? c.acc[n] - product : c.acc[n] + product;
    auto result = sum;
    const auto mode = c.macsr;
    if (! (mode & FI) && (mode & SU))
    {
        if (overflowed || (uint64_t) sum >> 48)
        {
            c.macsr |= 0x100u << n;
            if (mode & OMC) result = sum > ((int64_t) 1 << 53) || sum < 0 ? 0 : 0xffffffffll;
            else result = sum & 0xffffffffffffll;
        }
    }
    else
    {
        result = wrap48 (sum);
        if (! LIKELY (result == sum && ! overflowed))
        {
            c.macsr |= 0x100u << n;
            if (mode & OMC)
                result = mode & FI ? (sum < 0 ? (int64_t) 0xffffff8000000000ull : 0x007fffffff00ll)
                                   : (sum < 0 ? -0x80000000ll : 0x7fffffffll);
        }
    }
    c.acc[n] = result;
    c.macLast = result;
    c.macStale = c.macsr >> (8 + n) & 1 ? 2 : 1;
}

void mac (Cpu& c, uint32_t x, uint32_t y, uint32_t how)
{
    const int n = (int) (how & macAcc);
    const auto mode = c.macsr;
    if ((mode & OMC) && (mode >> (8 + n) & 1) && ! (how & macDual)) return;

    if (! (how & macLong))
    {
        // A half stands in the upper half of a fraction; an integer is
        // extended by its sign, if it has one.
        const auto half = [mode] (uint32_t v, bool upper) -> uint32_t
        {
            if (mode & FI) return upper ? v & 0xffff0000u : v << 16;
            if (mode & SU) return upper ? v >> 16 : v & 0xffff;
            return upper ? (uint32_t) ((int32_t) v >> 16) : (uint32_t) (int32_t) (int16_t) v;
        };
        x = half (x, (how & macUpperX) != 0);
        y = half (y, (how & macUpperY) != 0);
    }

    int64_t product;
    bool overflowed = false;
    if (LIKELY ((mode & FI) != 0))
    {
        const auto p = (int64_t) (int32_t) x * (int32_t) y;
        product = p >> 23;
        if (mode & RT)
        {
            const auto rest = (uint32_t) p & 0x7fffff;
            if (rest > 0x400000 || (rest == 0x400000 && (product & 1))) ++product;
        }
    }
    else if (mode & SU)
    {
        const auto p = (uint64_t) x * y;
        if (p >> 40)
        {
            overflowed = true;
            product = mode & OMC ? (int64_t) 1 << 50 : (int64_t) (p & 0xffffffffffull);
        }
        else product = (int64_t) p;
        if (how & macLeft) product <<= 1; else if (how & macRight) product = (int64_t) ((uint64_t) product >> 1);
    }
    else
    {
        const auto p = (int64_t) (int32_t) x * (int32_t) y;
        product = (int64_t) ((uint64_t) p << 24) >> 24;
        if (product != p)
        {
            overflowed = true;
            if (mode & OMC) product = p < 0 ? -((int64_t) 1 << 50) : (int64_t) 1 << 50;
        }
        if (how & macLeft) product = (int64_t) ((uint64_t) product << 1); else if (how & macRight) product >>= 1;
    }

    accumulate (c, n, product, overflowed, (how & macSubtract) != 0);
    if (how & macDual)
        accumulate (c, (int) (how >> macAcc2Shift & 3), product, overflowed, (how & macSubtract2) != 0);
}

/** The ordinary case: 32-bit factors, signed, nothing to round and nothing
    overflowing. Everything else goes the long way. */
template <bool Subtract>
ALWAYS void macLongFast (Cpu& c, uint32_t x, uint32_t y, uint32_t how)
{
    const int n = (int) (how & macAcc);
    if (LIKELY ((c.macsr & (SU | RT | 0x100u << n)) == 0))
    {
        auto p = (int64_t) (int32_t) x * (int32_t) y;
        bool fits = true;
        if (c.macsr & FI) p >>= 23;
        else fits = (int64_t) ((uint64_t) p << 24) >> 24 == p;
        const auto sum = Subtract ? c.acc[n] - p : c.acc[n] + p;
        if (LIKELY (fits && wrap48 (sum) == sum))
        {
            c.acc[n] = c.macLast = sum;
            c.macStale = 1;
            return;
        }
    }
    mac (c, x, y, how);
}

template <bool Subtract> const Op* opMacLong (Cpu& c, const Op* op) { macLongFast<Subtract> (c, c.r[op->rx], c.r[op->ry], op->b); NEXT }

template <int E, bool Subtract> const Op* opMacLongLoad (Cpu& c, const Op* op)
{
    const auto a = E == Pre ? c.r[op->sc] - 4 : c.r[op->sc] + op->a;
    const auto v = c.load32 (a);
    macLongFast<Subtract> (c, c.r[op->rx], c.r[op->ry], op->b);
    c.r[op->xi] = v;
    if constexpr (E == Post) c.r[op->sc] = a + 4;
    if constexpr (E == Pre)  c.r[op->sc] = a;
    NEXT
}

const Op* opMac (Cpu& c, const Op* op) { mac (c, c.r[op->rx], c.r[op->ry], op->b); NEXT }

/** With a load beside it. rx, ry: factors; xi: loaded; sc: address. */
template <int E> const Op* opMacLoad (Cpu& c, const Op* op)
{
    auto a = E == Pre ? c.r[op->sc] - 4 : c.r[op->sc] + op->a;
    if (op->b & macMasked) a &= c.mask;
    const auto v = c.load32 (a);
    mac (c, c.r[op->rx], c.r[op->ry], op->b);
    c.r[op->xi] = v;
    if constexpr (E == Post) c.r[op->sc] = a + 4;
    if constexpr (E == Pre)  c.r[op->sc] = a;
    NEXT
}

uint32_t accOut (Cpu& c, int n)
{
    const auto v = c.acc[n];
    const auto mode = c.macsr;
    if (mode & FI)
    {
        if (mode & SU)
        {
            const auto rest = (uint32_t) v & 0xffffff;
            auto q = v >> 24;
            if (rest > 0x800000 || (rest == 0x800000 && (q & 1))) ++q;
            if ((mode & OMC) && q != (int16_t) q) q = v < 0 ? -0x8000 : 0x7fff;
            return (uint32_t) q & 0xffff;
        }
        const auto rest = (uint32_t) v & 0xff;
        auto q = v >> 8;
        if ((mode & RT) && (rest > 0x80 || (rest == 0x80 && (q & 1)))) ++q;
        if ((mode & OMC) && q != (int32_t) q) q = v < 0 ? (int64_t) INT32_MIN : (int64_t) INT32_MAX;
        return (uint32_t) q;
    }
    if (! (mode & OMC)) return (uint32_t) v;
    if (mode & SU) return (uint64_t) v >> 32 ? 0xffffffffu : (uint32_t) v;
    return v == (int32_t) v ? (uint32_t) v : v < 0 ? 0x80000000u : 0x7fffffffu;
}

void accIn (Cpu& c, int n, uint32_t v)
{
    c.acc[n] = c.macsr & FI ? (int64_t) (int32_t) v * 256 : c.macsr & SU ? (int64_t) v : (int64_t) (int32_t) v;
    c.macsr &= ~(0x100u << n);
    c.macLast = c.acc[n]; c.macStale = 1;
}

template <bool Clear> const Op* opFromAcc (Cpu& c, const Op* op)
{
    c.r[op->ry] = accOut (c, op->rx);
    if constexpr (Clear) { c.acc[op->rx] = 0; c.macsr &= ~(0x100u << op->rx); }
    NEXT
}
template <int S> const Op* opToAcc (Cpu& c, const Op* op) { accIn (c, op->ry, get<S, 4> (c, op->rx, op->a, op)); NEXT }

const Op* opAccToAcc (Cpu& c, const Op* op)
{
    c.acc[op->ry] = c.acc[op->rx];
    const bool pav = (c.macsr >> (8 + op->rx) & 1) != 0;
    c.macsr = (c.macsr & ~(0x100u << op->ry)) | (pav ? 0x100u << op->ry : 0);
    c.macLast = c.acc[op->ry]; c.macStale = pav ? 2 : 1;
    NEXT
}

const Op* opFromExt (Cpu& c, const Op* op)
{
    const auto lo = (uint64_t) c.acc[op->rx], hi = (uint64_t) c.acc[op->rx + 1];
    if (c.macsr & FI)
        c.r[op->ry] = (uint32_t) ((lo & 0xff) | (lo >> 32 & 0xff00) | (hi & 0xff) << 16 | (hi >> 16 & 0xff000000u));
    else
        c.r[op->ry] = (uint32_t) ((lo >> 32 & 0xffff) | (hi >> 16 & 0xffff0000u));
    NEXT
}

template <int S> const Op* opToExt (Cpu& c, const Op* op)
{
    const auto v = get<S, 4> (c, op->rx, op->a, op);
    for (int i = 0; i < 2; ++i)
    {
        const auto part = (uint16_t) (v >> (16 * i));
        auto& a = c.acc[op->ry + i];
        if (c.macsr & FI)      a = (int64_t) ((uint64_t) (int64_t) (int16_t) (part & 0xff00) << 32 | ((uint64_t) a & 0xffffffff00ull) | (part & 0xff));
        else if (c.macsr & SU) a = (int64_t) ((uint64_t) part << 32 | (uint32_t) a);
        else                   a = (int64_t) ((uint64_t) (int64_t) (int16_t) part << 32 | (uint32_t) a);
    }
    NEXT
}

const Op* opFromMacsr (Cpu& c, const Op* op) { c.r[op->ry] = c.readMacsr(); NEXT }
const Op* opFromMask (Cpu& c, const Op* op)  { c.r[op->ry] = c.mask; NEXT }
const Op* opMacsrToCcr (Cpu& c, const Op* op) { c.setCcr ((c.readMacsr() & 15) | c.xf << 4); NEXT }
template <int S> const Op* opToMacsr (Cpu& c, const Op* op) { c.writeMacsr (get<S, 4> (c, op->rx, op->a, op)); NEXT }
template <int S> const Op* opToMask (Cpu& c, const Op* op)  { c.mask = get<S, 4> (c, op->rx, op->a, op) | 0xffff0000u; NEXT }

//== choosing functions ========================================================
// A table over addressing modes, for templates whose first argument is one.
#define BY_EA(name, ...)                                                       \
    [] (int e) -> Ref {                                                        \
        static const Ref table_[numEa] = { name<Reg, ##__VA_ARGS__>, name<Ind, ##__VA_ARGS__>, name<Post, ##__VA_ARGS__>, \
            name<Pre, ##__VA_ARGS__>, name<Disp, ##__VA_ARGS__>, name<Idx, ##__VA_ARGS__>, name<Abs, ##__VA_ARGS__>, \
            name<PcIdx, ##__VA_ARGS__>, name<Imm, ##__VA_ARGS__> };            \
        return table_[e]; }

template <int S, int Size, bool F> Ref moveTo (int d)
{
    static const Ref t[] = { opMove<S, Reg, Size, F>, opMove<S, Ind, Size, F>, opMove<S, Post, Size, F>, opMove<S, Pre, Size, F>,
                             opMove<S, Disp, Size, F>, opMove<S, Idx, Size, F>, opMove<S, Abs, Size, F> };
    return t[d];
}
template <int Size, bool F> Ref moveFor (int s, int d)
{
    switch (s)
    {
        case Reg:  return moveTo<Reg, Size, F> (d);   case Ind:   return moveTo<Ind, Size, F> (d);
        case Post: return moveTo<Post, Size, F> (d);  case Pre:   return moveTo<Pre, Size, F> (d);
        case Disp: return moveTo<Disp, Size, F> (d);  case Idx:   return moveTo<Idx, Size, F> (d);
        case Abs:  return moveTo<Abs, Size, F> (d);   case PcIdx: return moveTo<PcIdx, Size, F> (d);
        default:   return moveTo<Imm, Size, F> (d);
    }
}
Ref moveFor (int s, int d, int size, bool f)
{
    if (size == 4) return f ? moveFor<4, true> (s, d) : moveFor<4, false> (s, d);
    if (size == 2) return f ? moveFor<2, true> (s, d) : moveFor<2, false> (s, d);
    return f ? moveFor<1, true> (s, d) : moveFor<1, false> (s, d);
}

template <int A, bool F> Ref aluFor (int s)
{
    static const Ref t[] = { opAlu<A, Reg, F>, opAlu<A, Ind, F>, opAlu<A, Post, F>, opAlu<A, Pre, F>, opAlu<A, Disp, F>,
                             opAlu<A, Idx, F>, opAlu<A, Abs, F>, opAlu<A, PcIdx, F>, opAlu<A, Imm, F> };
    return t[s];
}
Ref aluFor (int a, int s, bool f)
{
    switch (a)
    {
        case Add: return f ? aluFor<Add, true> (s) : aluFor<Add, false> (s);
        case Sub: return f ? aluFor<Sub, true> (s) : aluFor<Sub, false> (s);
        case And: return f ? aluFor<And, true> (s) : aluFor<And, false> (s);
        case Or:  return f ? aluFor<Or, true> (s)  : aluFor<Or, false> (s);
        case Eor: return f ? aluFor<Eor, true> (s) : aluFor<Eor, false> (s);
        default:  return aluFor<Cmp, true> (s);
    }
}
template <int A, bool Q, bool F> Ref aluMemFor (int d)
{
    static const Ref t[] = { nullptr, opAluMem<A, Ind, Q, F>, opAluMem<A, Post, Q, F>, opAluMem<A, Pre, Q, F>,
                             opAluMem<A, Disp, Q, F>, opAluMem<A, Idx, Q, F>, opAluMem<A, Abs, Q, F> };
    return t[d];
}
Ref aluMemFor (int a, int d, bool quick, bool f)
{
    if (quick) return a == Add ? (f ? aluMemFor<Add, true, true> (d) : aluMemFor<Add, true, false> (d))
                               : (f ? aluMemFor<Sub, true, true> (d) : aluMemFor<Sub, true, false> (d));
    switch (a)
    {
        case Add: return f ? aluMemFor<Add, false, true> (d) : aluMemFor<Add, false, false> (d);
        case Sub: return f ? aluMemFor<Sub, false, true> (d) : aluMemFor<Sub, false, false> (d);
        case And: return f ? aluMemFor<And, false, true> (d) : aluMemFor<And, false, false> (d);
        case Or:  return f ? aluMemFor<Or, false, true> (d)  : aluMemFor<Or, false, false> (d);
        default:  return f ? aluMemFor<Eor, false, true> (d) : aluMemFor<Eor, false, false> (d);
    }
}

template <int K, bool R> Ref bitMemFor (int d)
{
    static const Ref t[numEa] = { nullptr, opBitMem<K, R, Ind>, opBitMem<K, R, Post>, opBitMem<K, R, Pre>, opBitMem<K, R, Disp>,
                                  opBitMem<K, R, Idx>, opBitMem<K, R, Abs>, opBitMem<0, R, PcIdx>, opBitMem<0, R, Imm> };
    return t[d];
}
Ref bitFor (int k, bool byReg, int d)
{
    static const Ref regs[2][4] = { { opBitReg<0, false>, opBitReg<1, false>, opBitReg<2, false>, opBitReg<3, false> },
                                    { opBitReg<0, true>, opBitReg<1, true>, opBitReg<2, true>, opBitReg<3, true> } };
    if (d == Reg) return regs[byReg][k];
    switch (k)
    {
        case 0:  return byReg ? bitMemFor<0, true> (d) : bitMemFor<0, false> (d);
        case 1:  return byReg ? bitMemFor<1, true> (d) : bitMemFor<1, false> (d);
        case 2:  return byReg ? bitMemFor<2, true> (d) : bitMemFor<2, false> (d);
        default: return byReg ? bitMemFor<3, true> (d) : bitMemFor<3, false> (d);
    }
}

#define BY_CC(name, ...)                                                       \
    { name<0, ##__VA_ARGS__>, name<1, ##__VA_ARGS__>, name<2, ##__VA_ARGS__>, name<3, ##__VA_ARGS__>,     \
      name<4, ##__VA_ARGS__>, name<5, ##__VA_ARGS__>, name<6, ##__VA_ARGS__>, name<7, ##__VA_ARGS__>,     \
      name<8, ##__VA_ARGS__>, name<9, ##__VA_ARGS__>, name<10, ##__VA_ARGS__>, name<11, ##__VA_ARGS__>,   \
      name<12, ##__VA_ARGS__>, name<13, ##__VA_ARGS__>, name<14, ##__VA_ARGS__>, name<15, ##__VA_ARGS__> }

const Ref bccTable[16] = BY_CC (opBcc);
const Ref sccTable[16] = BY_CC (opScc);
const Ref cmpBccTable[3][16] = { BY_CC (opCmpBcc, 0), BY_CC (opCmpBcc, 1), BY_CC (opCmpBcc, 2) };

const Ref shiftTable[3][2][2] = {
    { { opShift<0, false, false>, opShift<0, false, true> }, { opShift<0, true, false>, opShift<0, true, true> } },
    { { opShift<1, false, false>, opShift<1, false, true> }, { opShift<1, true, false>, opShift<1, true, true> } },
    { { opShift<2, false, false>, opShift<2, false, true> }, { opShift<2, true, false>, opShift<2, true, true> } } };

//== decoding ==================================================================
/** One instruction and what is known about it. */
struct Decoded
{
    Op op {};
    Ref plain = nullptr;        // the same without setting flags, if there is one
    uint32_t next = 0;          // the address behind it
    bool ends = false;          // nothing follows in this block
    bool branches = false;      // a conditional branch
    bool reads = false;         // it looks at the flags
    bool kills = false;         // it sets N, Z, V and C,
    bool killsX = false;        // and X
    bool followable = false;    // it always goes to op.a
};

struct Decoder
{
    Cpu& c;
    uint32_t at;

    uint32_t word()  { const auto v = c.fetch16 (at); at += 2; return v; }
    uint32_t longw() { const auto h = word(); return h << 16 | word(); }

    struct Mode { int e = -1; int reg = 0; uint32_t ext = 0; };

    /** Reads an addressing mode. e < 0: there is no such one. */
    Mode mode (Op& op, uint32_t bits, int size)
    {
        Mode m;
        const int n = (int) bits & 7;
        m.reg = 8 + n;
        switch (bits >> 3 & 7)
        {
            case 0: m.e = Reg; m.reg = n; break;
            case 1: m.e = Reg; break;
            case 2: m.e = Ind; break;
            case 3: m.e = Post; break;
            case 4: m.e = Pre; break;
            case 5: m.e = Disp; m.ext = (uint32_t) (int32_t) (int16_t) word(); break;
            case 6: m.e = index (op, m.ext) ? Idx : -1; break;
            default:
            {
                const auto base = at;
                switch (n)
                {
                    case 0: m.e = Abs; m.ext = (uint32_t) (int32_t) (int16_t) word(); break;
                    case 1: m.e = Abs; m.ext = longw(); break;
                    case 2: m.e = Abs; m.ext = base + (uint32_t) (int32_t) (int16_t) word(); break;
                    case 3: m.e = index (op, m.ext) ? PcIdx : -1; m.ext += base; break;
                    case 4: m.e = Imm; m.ext = size == 4 ? longw() : size == 2 ? word() : word() & 0xff; break;
                    default: break;
                }
                m.reg = 0;
            }
        }
        return m;
    }

    bool index (Op& op, uint32_t& disp)
    {
        const auto w = word();
        op.xi = (uint8_t) (w >> 12 & 15);
        op.sc = (uint8_t) (w >> 9 & 3);
        disp = (uint32_t) (int32_t) (int8_t) w;
        return (w & 0x0900) == 0x0800;
    }

    Decoded one()
    {
        Decoded d;
        const auto start = at;
        d.op.pc = start;
        if (! decode (d, word()))
        {
            d = {};
            d.op.pc = start;
            const auto line = c.fetch16 (start) >> 12;
            d.op.fn = opIllegal;
            d.op.a = line == 10 ? 10 : line == 15 ? 11 : 4;
            d.ends = d.reads = true;
            at = start + 2;
        }
        d.next = at;
        return d;
    }

    static bool data (const Mode& m)     { return m.e >= 0 && ! (m.e == Reg && m.reg > 7); }
    static bool memory (const Mode& m)   { return m.e >= Ind && m.e <= Abs; }

    bool source (Op& op, const Mode& m) { op.rx = (uint8_t) m.reg; op.a = m.ext; return m.e >= 0; }
    bool target (Op& op, const Mode& m) { op.ry = (uint8_t) m.reg; op.b = m.ext; return m.e >= 0; }

    void sets (Decoded& d, Ref with, Ref without, bool x = false)
    {
        d.op.fn = with; d.plain = without; d.kills = true; d.killsX = x;
    }

    bool decode (Decoded& d, uint32_t w)
    {
        auto& op = d.op;
        const int rx = (int) w & 7, ry = (int) (w >> 9) & 7;
        switch (w >> 12)
        {
            case 0:  return line0 (d, w);
            case 1: case 2: case 3:
            {
                const int size = w >> 12 == 1 ? 1 : w >> 12 == 2 ? 4 : 2;
                const auto s = mode (op, w & 63, size);
                if (! source (op, s)) return false;
                const int dm = (int) (w >> 6) & 7;
                if (dm == 1)
                {
                    if (size == 1) return false;
                    op.ry = (uint8_t) (8 + ry);
                    op.fn = size == 4 ? moveFor (s.e, Reg, 4, false) : BY_EA (opMoveaW) (s.e);
                    return true;
                }
                if (dm == 7 && ry > 1) return false;
                if (dm == 6 && (s.e == Idx || s.e == PcIdx)) return false;
                const auto t = mode (op, (uint32_t) (dm << 3 | ry), size);
                if (! target (op, t)) return false;
                sets (d, moveFor (s.e, t.e, size, true), moveFor (s.e, t.e, size, false));
                return true;
            }
            case 4:  return line4 (d, w);
            case 5:
            {
                if ((w & 0xc0) == 0xc0)
                {
                    if ((w & 0xfff8) == 0x51f8 && rx >= 2)          // tpf
                    {
                        if (rx == 2) at += 2; else if (rx == 3) at += 4; else if (rx != 4) return false;
                        op.fn = opNop;
                        return true;
                    }
                    if (w & 0x38) return false;
                    op.ry = (uint8_t) rx;
                    op.fn = sccTable[w >> 8 & 15];
                    d.reads = true;
                    return true;
                }
                if ((w & 0xc0) != 0x80) return false;
                const auto t = mode (op, w & 63, 4);
                if (! target (op, t) || t.e > Abs) return false;
                op.a = ry == 0 ? 8u : (uint32_t) ry;
                const int a = w & 0x100 ? Sub : Add;
                if (t.e == Reg)
                {
                    if (t.reg > 7) op.fn = aluFor (a, Imm, false);
                    else sets (d, aluFor (a, Imm, true), aluFor (a, Imm, false), true);
                }
                else sets (d, aluMemFor (a, t.e, true, true), aluMemFor (a, t.e, true, false), true);
                return true;
            }
            case 6:
            {
                const auto base = at;
                int32_t disp = (int8_t) w;
                if (disp == 0) disp = (int16_t) word(); else if (disp == -1) disp = (int32_t) longw();
                op.a = base + (uint32_t) disp;
                const int cc = (int) (w >> 8) & 15;
                if (cc == 0)
                {
                    d.ends = d.followable = true;
                    op.fn = op.a == op.pc ? opIdle : opGoto;
                }
                else if (cc == 1) { op.fn = opBsr; op.b = at; d.ends = d.followable = true; }
                else { op.fn = bccTable[cc]; d.reads = d.branches = true; }
                return true;
            }
            case 7:
            {
                op.ry = (uint8_t) ry;
                if (! (w & 0x100))
                {
                    op.a = (uint32_t) (int32_t) (int8_t) w;
                    sets (d, moveFor (Imm, Reg, 4, true), moveFor (Imm, Reg, 4, false));
                    return true;
                }
                const int size = w & 0x40 ? 2 : 1;
                const auto s = mode (op, w & 63, size);
                if (! source (op, s)) return false;
                if (w & 0x80) size == 1 ? sets (d, BY_EA (opMvx, 1, false, true) (s.e), BY_EA (opMvx, 1, false, false) (s.e))
                                        : sets (d, BY_EA (opMvx, 2, false, true) (s.e), BY_EA (opMvx, 2, false, false) (s.e));
                else          size == 1 ? sets (d, BY_EA (opMvx, 1, true, true) (s.e), BY_EA (opMvx, 1, true, false) (s.e))
                                        : sets (d, BY_EA (opMvx, 2, true, true) (s.e), BY_EA (opMvx, 2, true, false) (s.e));
                return true;
            }
            case 8: case 9: case 11: case 12: case 13: return arithmetic (d, w);
            case 10: return lineA (d, w);
            case 14:
            {
                if ((w & 0xc0) != 0x80 || (w & 0x18) > 8) return false;
                const int k = w & 0x100 ? 0 : w & 8 ? 1 : 2;
                const bool byReg = (w & 0x20) != 0;
                op.ry = (uint8_t) rx;
                op.rx = (uint8_t) ry;
                op.a = ry == 0 ? 8u : (uint32_t) ry;
                // By a register, X stays when the count is zero.
                sets (d, shiftTable[k][byReg][1], shiftTable[k][byReg][0], ! byReg);
                return true;
            }
            default:
                if ((w & 0xff20) == 0xf420 || (w & 0xffc0) == 0xf400) { op.fn = opNop; return true; }     // cpushl, intouch
                if ((w & 0xff00) == 0xfb00)                     // wddata, wdebug
                {
                    if ((w & 0xc0) == 0xc0) at += 2;
                    op.fn = opNop;
                    return mode (op, w & 63, 4).e >= 0;
                }
                return false;
        }
    }

    bool line0 (Decoded& d, uint32_t w)
    {
        auto& op = d.op;
        const int rx = (int) w & 7;
        if (w & 0x100)                                          // a bit, by register
        {
            if ((w & 0x38) == 8) return false;
            const auto t = mode (op, w & 63, 1);
            const int k = (int) (w >> 6) & 3;
            if (! target (op, t) || (k != 0 && t.e > Abs)) return false;
            op.rx = (uint8_t) (w >> 9 & 7);
            op.fn = bitFor (k, true, t.e);
            return true;
        }
        if ((w & 0xff00) == 0x0800)                             // a bit, by number
        {
            op.a = word();
            const auto t = mode (op, w & 63, 1);
            const int k = (int) (w >> 6) & 3;
            if (! target (op, t) || (k != 0 && t.e > Abs)) return false;
            op.fn = bitFor (k, false, t.e);
            return true;
        }
        op.ry = (uint8_t) rx;
        switch (w & 0xfff8)
        {
            case 0x00c0: op.fn = opBitrev; return true;
            case 0x02c0: op.fn = opByterev; return true;
            case 0x04c0: op.fn = opFf1; d.kills = true; return true;
            case 0x0c00: op.a = word() & 0xff; op.fn = opCmpSmall<Imm, 1, 24>; d.kills = true; return true;
            case 0x0c40: op.a = word(); op.fn = opCmpSmall<Imm, 2, 16>; d.kills = true; return true;
            case 0x0c80: op.a = longw(); op.fn = aluFor (Cmp, Imm, true); d.kills = true; return true;
            default: break;
        }
        int a;
        switch (w & 0xfff8)
        {
            case 0x0080: a = Or; break;   case 0x0280: a = And; break;  case 0x0480: a = Sub; break;
            case 0x0680: a = Add; break;  case 0x0a80: a = Eor; break;  default: return false;
        }
        op.a = longw();
        sets (d, aluFor (a, Imm, true), aluFor (a, Imm, false), a == Add || a == Sub);
        return true;
    }

    bool line4 (Decoded& d, uint32_t w)
    {
        auto& op = d.op;
        const int rx = (int) w & 7;
        op.rx = op.ry = (uint8_t) rx;

        if ((w & 0x1c0) == 0x1c0 && (w & 0xfff8) != 0x49c0)                             // lea
        {
            const auto s = mode (op, w & 63, 4);
            if (! source (op, s) || s.e < Ind || s.e == Post || s.e == Pre || s.e == Imm) return false;
            op.ry = (uint8_t) (8 + (w >> 9 & 7));
            op.fn = BY_EA (opLea) (s.e);
            return true;
        }
        switch (w & 0xfff8)
        {
            case 0x4080: op.fn = opNegx; d.reads = true; return true;
            case 0x40c0: op.fn = opFromSr; d.reads = true; return true;
            case 0x42c0: op.fn = opFromCcr; d.reads = true; return true;
            case 0x4480: sets (d, opNeg<true>, opNeg<false>, true); return true;
            case 0x44c0: op.fn = opToCcr<Reg>; d.kills = d.killsX = true; return true;
            case 0x4680: sets (d, opNot<true>, opNot<false>); return true;
            case 0x46c0: op.fn = opToSr<Reg>; op.b = at; d.reads = true; return true;
            case 0x4840: sets (d, opSwap<true>, opSwap<false>); return true;
            case 0x4880: op.fn = opExtW; d.kills = true; return true;
            case 0x48c0: sets (d, opExtL<true>, opExtL<false>); return true;
            case 0x49c0: sets (d, opExtbL<true>, opExtbL<false>); return true;
            case 0x4c80: op.fn = opSats; d.reads = true; return true;
            case 0x4e40: case 0x4e48: op.fn = opTrap; op.a = 32 + (w & 15); op.b = at; d.ends = d.reads = true; return true;
            case 0x4e50: op.fn = opLink; op.rx = (uint8_t) (8 + rx); op.a = (uint32_t) (int32_t) (int16_t) word(); return true;
            case 0x4e58: op.fn = opUnlk; op.rx = (uint8_t) (8 + rx); return true;
            case 0x4e60: op.fn = opToUsp; op.rx = (uint8_t) (8 + rx); return true;
            case 0x4e68: op.fn = opFromUsp; op.rx = (uint8_t) (8 + rx); return true;
            default: break;
        }
        switch (w)
        {
            case 0x40e7:
                if (word() != 0x46fc) return false;
                op.a = word(); op.b = at; op.fn = opStrldsr; d.reads = true; return true;
            case 0x44fc: op.a = word(); op.fn = opToCcr<Imm>; d.kills = d.killsX = true; return true;
            case 0x46fc: op.a = word(); op.b = at; op.fn = opToSr<Imm>; d.reads = true; return true;
            case 0x4ac8: case 0x4afc: return false;
            case 0x4acc: case 0x4e71: op.fn = opNop; return true;
            case 0x4e72: op.a = word(); op.b = at; op.fn = opStop; d.ends = d.reads = true; return true;
            case 0x4e73: op.fn = opRte; d.ends = true; d.kills = d.killsX = true; return true;
            case 0x4e75: op.fn = opRts; d.ends = d.reads = true; return true;
            case 0x4e7b: { const auto x = word(); op.rx = (uint8_t) (x >> 12); op.a = x & 0xfff; op.fn = opMovec; return true; }
            default: break;
        }
        switch (w & 0xffc0)
        {
            case 0x4200: case 0x4240: case 0x4280:
            {
                const int size = 1 << (w >> 6 & 3);
                const auto t = mode (op, w & 63, size);
                if (! target (op, t) || ! data (t) || t.e > Abs) return false;
                if (size == 1)      sets (d, BY_EA (opClr, 1, true) (t.e), BY_EA (opClr, 1, false) (t.e));
                else if (size == 2) sets (d, BY_EA (opClr, 2, true) (t.e), BY_EA (opClr, 2, false) (t.e));
                else                sets (d, BY_EA (opClr, 4, true) (t.e), BY_EA (opClr, 4, false) (t.e));
                return true;
            }
            case 0x4a00: case 0x4a40: case 0x4a80:
            {
                const int size = 1 << (w >> 6 & 3);
                const auto s = mode (op, w & 63, size);
                if (! source (op, s)) return false;
                op.fn = size == 1 ? BY_EA (opTst, 1) (s.e) : size == 2 ? BY_EA (opTst, 2) (s.e) : BY_EA (opTst, 4) (s.e);
                d.kills = true;
                return true;
            }
            case 0x4ac0:
            {
                const auto t = mode (op, w & 63, 1);
                if (! target (op, t) || ! memory (t)) return false;
                op.fn = BY_EA (opTas) (t.e);
                d.kills = true;
                return true;
            }
            case 0x4840:
            {
                const auto s = mode (op, w & 63, 4);
                if (! source (op, s) || s.e < Ind || s.e == Post || s.e == Pre || s.e == Imm) return false;
                op.fn = BY_EA (opPea) (s.e);
                return true;
            }
            case 0x48c0: case 0x4cc0:
            {
                const auto list = word();
                const auto s = mode (op, w & 63, 4);
                if (s.e != Ind && s.e != Disp) return false;
                source (op, s);
                op.b = list;
                op.fn = w & 0x400 ? opMovem<true> : opMovem<false>;
                return true;
            }
            case 0x4c00: case 0x4c40:
            {
                const auto x = word();
                const auto s = mode (op, w & 63, 4);
                if (! source (op, s) || ! data (s)) return false;
                op.ry = (uint8_t) (x >> 12 & 7);
                d.kills = true;
                if (w & 0x40)
                {
                    op.b = x & 7;
                    op.fn = x & 0x800 ? BY_EA (opDivL, true) (s.e) : BY_EA (opDivL, false) (s.e);
                }
                else sets (d, BY_EA (opMulL, true) (s.e), BY_EA (opMulL, false) (s.e));
                return true;
            }
            case 0x4e80: case 0x4ec0:
            {
                const auto s = mode (op, w & 63, 4);
                if (! source (op, s) || s.e < Ind || s.e == Post || s.e == Pre || s.e == Imm) return false;
                const bool call = (w & 0x40) == 0;
                op.b = at;
                d.ends = true;
                if (s.e == Abs) { op.fn = call ? opBsr : opGoto; d.followable = true; }
                else { op.fn = call ? BY_EA (opJsr) (s.e) : BY_EA (opJmp) (s.e); d.reads = true; }
                return true;
            }
            default: return false;
        }
    }

    bool arithmetic (Decoded& d, uint32_t w)
    {
        auto& op = d.op;
        const int line = (int) (w >> 12), ry = (int) (w >> 9) & 7, rx = (int) w & 7, size = (int) (w >> 6) & 7;
        const int a = line == 8 ? Or : line == 9 ? Sub : line == 11 ? Cmp : line == 12 ? And : Add;

        if ((size & 3) == 3)
        {
            if (line == 8 || line == 12)                        // 16-bit divide, multiply
            {
                const auto s = mode (op, w & 63, 2);
                if (! source (op, s) || ! data (s)) return false;
                op.ry = (uint8_t) ry;
                const bool sign = size == 7;
                if (line == 8) { op.fn = sign ? BY_EA (opDivW, true) (s.e) : BY_EA (opDivW, false) (s.e); d.kills = true; return true; }
                if (sign) sets (d, BY_EA (opMulW, true, true) (s.e), BY_EA (opMulW, true, false) (s.e));
                else      sets (d, BY_EA (opMulW, false, true) (s.e), BY_EA (opMulW, false, false) (s.e));
                return true;
            }
            const int bytes = size == 7 ? 4 : 2;                // adda, suba, cmpa
            if (bytes == 2 && line != 11) return false;
            const auto s = mode (op, w & 63, bytes);
            if (! source (op, s)) return false;
            op.ry = (uint8_t) (8 + ry);
            op.fn = bytes == 2 ? BY_EA (opCmpaW) (s.e) : aluFor (a, s.e, line == 11);
            d.kills = line == 11;
            return true;
        }
        if (size < 3)                                           // to a data register
        {
            if (size != 2 && line != 11) return false;
            const auto s = mode (op, w & 63, 1 << size);
            if (! source (op, s)) return false;
            op.ry = (uint8_t) ry;
            if (size == 0)      { op.fn = BY_EA (opCmpSmall, 1, 24) (s.e); d.kills = true; }
            else if (size == 1) { op.fn = BY_EA (opCmpSmall, 2, 16) (s.e); d.kills = true; }
            else sets (d, aluFor (a, s.e, true), line == 11 ? nullptr : aluFor (a, s.e, false), a == Add || a == Sub);
            return true;
        }
        if (size != 6) return false;
        const int m = (int) (w >> 3) & 7;
        if (m == 0 && (line == 9 || line == 13))                // addx, subx
        {
            op.rx = (uint8_t) rx;
            op.ry = (uint8_t) ry;
            op.fn = line == 9 ? opAddx<true> : opAddx<false>;
            d.reads = true;
            return true;
        }
        const int to = line == 11 ? Eor : a;                    // from a data register
        if (m == 1 || (m == 0 && to != Eor)) return false;
        const auto t = mode (op, w & 63, 4);
        if (! target (op, t) || t.e > Abs) return false;
        op.rx = (uint8_t) ry;
        if (t.e == Reg) sets (d, aluFor (Eor, Reg, true), aluFor (Eor, Reg, false));
        else sets (d, aluMemFor (to, t.e, false, true), aluMemFor (to, t.e, false, false), to == Add || to == Sub);
        return true;
    }

    bool lineA (Decoded& d, uint32_t w)
    {
        auto& op = d.op;
        const int rx = (int) w & 7, ry = (int) (w >> 9) & 7;
        if ((w & 0x1c0) == 0x140)                               // mov3q
        {
            const auto t = mode (op, w & 63, 4);
            if (! target (op, t) || t.e > Abs) return false;
            op.a = ry == 0 ? 0xffffffffu : (uint32_t) ry;
            if (t.e == Reg && t.reg > 7) op.fn = moveFor (Imm, Reg, 4, false);
            else sets (d, moveFor (Imm, t.e, 4, true), moveFor (Imm, t.e, 4, false));
            return true;
        }
        if (! (w & 0x100)) return multiplyAccumulate (d, w);

        op.ry = (uint8_t) (w & 15);
        if ((w & 0xf9b0) == 0xa180) { op.rx = (uint8_t) (w >> 9 & 3); op.fn = w & 0x40 ? opFromAcc<true> : opFromAcc<false>; return true; }
        if ((w & 0xf9fc) == 0xa110) { op.rx = (uint8_t) (w & 3); op.ry = (uint8_t) (w >> 9 & 3); op.fn = opAccToAcc; return true; }
        if ((w & 0xfff0) == 0xa980) { op.fn = opFromMacsr; return true; }
        if ((w & 0xfff0) == 0xad80) { op.fn = opFromMask; return true; }
        if ((w & 0xfbf0) == 0xab80) { op.rx = w & 0x400 ? 2 : 0; op.fn = opFromExt; return true; }
        if (w == 0xa9c0)            { op.fn = opMacsrToCcr; d.reads = true; return true; }

        const int m = (int) w & 63;
        if (m > 15 && m != 0x3c) return false;
        const auto s = mode (op, (uint32_t) m, 4);
        source (op, s);
        const bool imm = s.e == Imm;
        if ((w & 0xf9c0) == 0xa100) { op.ry = (uint8_t) (w >> 9 & 3); op.fn = imm ? opToAcc<Imm> : opToAcc<Reg>; return true; }
        if ((w & 0xffc0) == 0xa900) { op.fn = imm ? opToMacsr<Imm> : opToMacsr<Reg>; return true; }
        if ((w & 0xffc0) == 0xad00) { op.fn = imm ? opToMask<Imm> : opToMask<Reg>; return true; }
        if ((w & 0xfbc0) == 0xab00) { op.ry = w & 0x400 ? 2 : 0; op.fn = imm ? opToExt<Imm> : opToExt<Reg>; return true; }
        (void) rx;
        return false;
    }

    bool multiplyAccumulate (Decoded& d, uint32_t w)
    {
        auto& op = d.op;
        const auto x = word();
        uint32_t how = (w >> 7 & 1) | (x >> 3 & 2);
        const bool loads = (w & 0x30) != 0;
        if (loads) how ^= 1;
        if (x & 0x800) how |= macLong;
        if (x & 0x80)  how |= macUpperX;
        if (x & 0x40)  how |= macUpperY;
        if ((x >> 9 & 3) == 1) how |= macLeft;
        if ((x >> 9 & 3) == 3) how |= macRight;
        if (x & 0x100) how |= macSubtract;
        if (! loads)
        {
            op.rx = (uint8_t) ((w >> 9 & 7) | (w & 0x40 ? 8 : 0));
            op.ry = (uint8_t) (w & 15);
            if (x & 3)
            {
                how |= macDual | (x >> 2 & 3) << macAcc2Shift;
                if (x & 2) how |= macSubtract2;
            }
            op.b = how;
            const auto kind = how & ~(uint32_t) (macAcc | macUpperX | macUpperY);
            op.fn = kind == macLong ? opMacLong<false> : kind == (macLong | macSubtract) ? opMacLong<true> : opMac;
            return true;
        }
        if (x & 0x20) how |= macMasked;
        op.rx = (uint8_t) (x >> 12);
        op.ry = (uint8_t) (x & 15);
        const int m = (int) (w >> 3) & 7;
        if (m == 5) op.a = (uint32_t) (int32_t) (int16_t) word();
        op.sc = (uint8_t) (8 + (w & 7));
        op.xi = (uint8_t) ((w >> 9 & 7) | (w & 0x40 ? 8 : 0));
        op.b = how;
        const auto kind = how & ~(uint32_t) (macAcc | macUpperX | macUpperY | macSubtract);
        const bool quick = kind == macLong, minus = (how & macSubtract) != 0;
        switch (m)
        {
            case 2: case 5: op.fn = ! quick ? opMacLoad<Ind> : minus ? opMacLongLoad<Ind, true> : opMacLongLoad<Ind, false>; return true;
            case 3: op.fn = ! quick ? opMacLoad<Post> : minus ? opMacLongLoad<Post, true> : opMacLongLoad<Post, false>; return true;
            case 4: op.fn = ! quick ? opMacLoad<Pre> : minus ? opMacLongLoad<Pre, true> : opMacLongLoad<Pre, false>; return true;
            default: return false;
        }
    }
};

/** Whether what is at `pc` may look at the flags as they are now. */
bool flagsWanted (Cpu& c, uint32_t pc)
{
    Decoder dec { c, pc };
    bool x = true, cc = true;
    for (int i = 0; i < 10; ++i)
    {
        if (c.readPage[dec.at >> 16] == 0) return true;
        const auto d = dec.one();
        if (d.reads) return true;
        if (d.kills) cc = false;
        if (d.killsX) x = false;
        if (! cc && ! x) return false;
        if (d.ends)
        {
            if (! d.followable) return true;
            dec.at = d.op.a;
        }
    }
    return true;
}

} // namespace

//==============================================================================
Block* Cpu::decode (uint32_t start)
{
    constexpr int most = 48;
    Decoded list[most];
    Decoder dec { *this, start };
    int n = 0;
    while (n < most)
    {
        list[n] = dec.one();
        if (list[n++].ends) break;
    }

    if (opsLeft < (size_t) n + 1)
    {
        opsLeft = 16384;
        opChunks.push_back (std::make_unique<Op[]> (opsLeft));
        nextOp = opChunks.back().get();
    }
    if (blocksLeft == 0)
    {
        blocksLeft = 2048;
        blockChunks.push_back (std::make_unique<Block[]> (blocksLeft));
        nextBlock = blockChunks.back().get();
    }

    // Backwards: who needs the flags.
    const bool falls = ! list[n - 1].ends;
    bool wanted = list[n - 1].ends && list[n - 1].followable ? flagsWanted (*this, list[n - 1].op.a)
                : falls ? flagsWanted (*this, list[n - 1].next) : true;
    bool wantedX = wanted;
    for (int i = n; --i >= 0;)
    {
        auto& d = list[i];
        if (d.ends) { if (d.reads) wanted = wantedX = true; else if (d.kills) wanted = wantedX = false; continue; }
        if (d.plain != nullptr && ! wanted && ! (d.killsX && wantedX)) d.op.fn = d.plain;
        if (d.kills)  wanted = false;
        if (d.killsX) wantedX = false;
        if (d.reads)  wanted = wantedX = true;
    }

    auto* ops = nextOp;
    for (int i = 0; i < n; ++i)
    {
        ops[i] = list[i].op;
        if (list[i].branches) ops[i].b = (uint32_t) (n - 1 - i);
    }
    if (falls)
    {
        ops[n] = {};
        ops[n].fn = opGoto;
        ops[n].a = ops[n].pc = list[n - 1].next;
    }

    // A comparison and the branch behind it become one.
    for (int i = 0; i + 1 < n; ++i)
    {
        if (! list[i + 1].branches) continue;
        int kind = -1;
        if (ops[i].fn == (Ref) opTst<Reg, 4>) kind = 0;
        else if (ops[i].fn == (Ref) opAlu<Cmp, Reg, true>) kind = 1;
        else if (ops[i].fn == (Ref) opAlu<Cmp, Imm, true>) kind = 2;
        if (kind < 0) continue;
        const int cc = (int) (fetch16 (ops[i + 1].pc) >> 8) & 15;
        if (kind == 0) ops[i].ry = ops[i].rx;
        const auto number = ops[i].a;
        ops[i].a = ops[i + 1].a;
        ops[i].b = ops[i + 1].b;
        ops[i + 1].a = number;          // the branch itself is never run now
        ops[i].fn = cmpBccTable[kind][cc];
    }

    nextOp += n + 1;
    opsLeft -= (size_t) n + 1;
    auto* b = nextBlock++;
    --blocksLeft;
    ++blocksMade;
    *b = { start, n, ops };
    return b;
}

Block* Cpu::find (uint32_t at)
{
    auto*& entry = cache[slot (at)];
    if (entry == nullptr || entry->pc != at) entry = decode (at);
    return entry;
}

void Cpu::clearCode()
{
    std::fill (cache.begin(), cache.end(), nullptr);
    opChunks.clear();
    blockChunks.clear();
    opsLeft = blocksLeft = blocksMade = 0;
    linkHere = nullptr;
    stale = false;
}

void Cpu::run (int64_t instructions)
{
    budget = instructions;
    slack = 0;
    idle = false;
    while (! halted)
    {
        budget += slack;
        slack = 0;
        if (stale || opChunks.size() > 512) clearCode();
        if (irqLevel > ipl())
        {
            const int level = irqLevel;
            exception (bus->acknowledge (level), pc, level);
            idle = stopped = false;
        }
        if (idle || stopped) { budget = 0; break; }
        if (budget <= 0) break;

        auto** const from = linkHere;
        linkHere = nullptr;
        if ((pc & 1) != 0 || readPage[pc >> 16] == 0) { exception (pc & 1 ? 3 : 2, pc); continue; }
        auto* const b = find (pc);
        if (from != nullptr) *from = b;
        budget -= b->count;
       #if DE_CHAIN
        b->ops->fn (*this, b->ops);
       #else
        for (auto* op = b->ops; op != nullptr;) op = op->fn (*this, op);
       #endif
    }
}

//==============================================================================
uint32_t Cpu::sr() const noexcept
{
    return (system & 0xff00) | xf << 4 | (nf >> 31) << 3 | (zf == 0 ? 4u : 0u) | (vf >> 31) << 1 | cf;
}

void Cpu::setCcr (uint32_t v) noexcept
{
    xf = v >> 4 & 1;
    nf = (v & 8) << 28;
    zf = v & 4 ? 0 : 1;
    vf = (v & 2) << 30;
    cf = v & 1;
}

void Cpu::setSr (uint32_t v) noexcept
{
    if ((system ^ v) & 0x2000) std::swap (r[15], otherA7);
    system = v & 0xb700;
    setCcr (v);
}

void Cpu::exception (int vector, uint32_t returnTo, int level)
{
    const auto status = sr();
    if (! (system & 0x2000)) std::swap (r[15], otherA7);
    system = (system | 0x2000) & ~0x8000u;
    if (level >= 0) system = (system & ~0x1700u) | (uint32_t) level << 8;

    const auto sp = r[15];
    r[15] = (sp & ~3u) - 8;
    store32 (r[15], (4u + (sp & 3)) << 28 | (uint32_t) vector << 18 | status);
    store32 (r[15] + 4, returnTo);
    const auto handler = load32 (vbr + (uint32_t) vector * 4);
    if (handler == 0 || (handler & 1) || readPage[handler >> 16] == 0)
    {
        halted = true;
        haltVector = vector;
        haltPc = returnTo;
        return;
    }
    pc = handler;
    linkHere = nullptr;
}

uint32_t Cpu::readMacsr() noexcept
{
    if (macStale)
    {
        const bool pav = macStale == 2;
        macStale = 0;
        macsr &= ~15u;
        const auto v = macLast;
        if (v < 0 && ((macsr & FI) || ! (macsr & SU))) macsr |= 8;
        else if ((macsr & SU) && ! (macsr & FI) && (v >> 47 & 1)) macsr |= 8;
        if (v == 0) macsr |= 4;
        if (pav) macsr |= 2;
        const auto top = macsr & FI ? v >> 39 : macsr & SU ? (int64_t) ((uint64_t) v >> 32) : v >> 31;
        if (top != 0 && (top != -1 || (! (macsr & FI) && (macsr & SU)))) macsr |= 1;
    }
    return macsr;
}

void Cpu::writeMacsr (uint32_t v) noexcept
{
    const auto old = macsr;
    macStale = 0;
    macsr = v & 0xfff;
    if (((old ^ v) & (FI | SU)) == 0) return;

    // The registers stay; what changes is how they make up one number.
    for (auto& a : acc)
    {
        const auto high = (int64_t) (int8_t) (a >> 40);
        const auto low  = old & FI ? (uint8_t) a : (uint8_t) (a >> 32);
        const auto mid  = old & FI ? (uint32_t) (a >> 8) : (uint32_t) a;
        if (v & FI)         a = (int64_t) ((uint64_t) high << 40 | (uint64_t) mid << 8 | low);
        else if (! (v & SU)) a = (int64_t) ((uint64_t) high << 40 | (uint64_t) low << 32 | mid);
        else                a = (int64_t) ((uint64_t) (uint8_t) high << 40 | (uint64_t) low << 32 | mid);
    }
}

} // namespace digiemu
