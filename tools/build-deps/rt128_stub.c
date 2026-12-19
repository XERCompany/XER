/* compiler-rt 128-bit division builtins for the MSVC ABI — clang-cl lowers
 * unsigned __int128 division to these but nothing provides them in the
 * MSVC runtime world. Restoring long division, correct for all inputs. */
typedef unsigned __int128 u128;
typedef signed __int128 s128;

static u128 xer_udivmod128(u128 u, u128 v, u128 *rem)
{
    u128 q = 0;
    int sh = 0;
    if (v == 0) {
        if (rem) *rem = 0;
        return 0;
    }
    if (v > u) {
        if (rem) *rem = u;
        return 0;
    }
    while (!(v & ((u128)1 << 127)) && (v << 1) <= u) {
        v <<= 1;
        sh++;
    }
    for (;;) {
        if (u >= v) {
            u -= v;
            q |= ((u128)1) << sh;
        }
        if (sh == 0)
            break;
        v >>= 1;
        sh--;
    }
    if (rem) *rem = u;
    return q;
}

u128 __udivti3(u128 u, u128 v) { return xer_udivmod128(u, v, 0); }
u128 __umodti3(u128 u, u128 v) { u128 r; xer_udivmod128(u, v, &r); return r; }

s128 __divti3(s128 u, s128 v)
{
    int neg = 0;
    u128 uu, vv, q;
    if (u < 0) { uu = (u128)(-u); neg ^= 1; } else { uu = (u128)u; }
    if (v < 0) { vv = (u128)(-v); neg ^= 1; } else { vv = (u128)v; }
    q = xer_udivmod128(uu, vv, 0);
    return neg ? -(s128)q : (s128)q;
}

s128 __modti3(s128 u, s128 v)
{
    u128 uu, vv, r;
    if (u < 0) { uu = (u128)(-u); } else { uu = (u128)u; }
    if (v < 0) { vv = (u128)(-v); } else { vv = (u128)v; }
    xer_udivmod128(uu, vv, &r);
    return u < 0 ? -(s128)r : (s128)r;
}
