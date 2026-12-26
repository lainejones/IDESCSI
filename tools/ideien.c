/*
 * ideien - switch the drives' interrupt output back on (device control = 0)
 * on the A4000's port, after reading status so that none is pending.
 * A test aid: does another driver hang because nIEN was left set?
 * Part of IDESCSI. GPL-3.0-only, see LICENSE.
 */
#include <exec/types.h>
#include <proto/exec.h>
#include <stdio.h>

int main(void)
{
    volatile UBYTE *base = (volatile UBYTE *)0xDD2020UL;
    UBYTE s0, s1;
    Disable();
    base[6 * 4 + 2] = 0xb0; s1 = base[7 * 4 + 2];
    base[6 * 4 + 2] = 0xa0; s0 = base[7 * 4 + 2];
    base[0x101a] = 0x00;
    Enable();
    printf("status master %02x slave %02x; device control written 00 (interrupts on)\n", s0, s1);
    return 0;
}
