/* Extra run-time helper the Thumb build of game.c needs (constant modulo).
 * __aeabi_uidivmod returns the quotient in r0 and the remainder in r1, which
 * is how AAPCS returns a 64-bit value: low word quotient, high word remainder. */
typedef unsigned int u32;
typedef unsigned long long u64;
u32 __aeabi_uidiv(u32 n, u32 d);
u64 __aeabi_uidivmod(u32 n, u32 d)
{
    const u32 q = __aeabi_uidiv(n, d);
    return ((u64)(n - q * d) << 32) | q;
}
