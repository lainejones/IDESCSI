/* portcmp - are long-word reads of an IDE port's data register right? Reads only.
 * GPL-3.0-only, see LICENSE.
 *
 *   portcmp BASE [MB] [BLOCK]     BASE: DA2000 (Gayle), DA4000 (TF1230/TF1232), DD2020 (A4000), in hex
 *
 * Talks to the drive itself (the first one), beside whichever driver the system uses: at a priority under
 * that driver's, and only while the drive is idle, with interrupts off for one command of 16 sectors.
 * It can stop ehide.device until a restart (seen on a TF1232).
 * Every piece is read by the word, by the long word and by the word again; all three have to be the same.
 */
#include <exec/memory.h>
#include <proto/exec.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ULONG unsigned long
#define REG(n) (base[(n) * 4 + 2])
#define ALT (base[0x101a])
#define SECS 16
static volatile UBYTE *base;
static void small(void) { int i; for (i = 0; i < 4; i++) (void)*(volatile UBYTE *)0xbfe001; }
static int waitfor(UBYTE mask, UBYTE want) { ULONG n; for (n = 0; n < 700000; n++) { (void)*(volatile UBYTE *)0xbfe001; if ((ALT & mask) == want) return 1; } return 0; }
/* 0 right, 1 the drive is busy, 2 no answer or an error */
static int rd(ULONG lba, UBYTE *b, int lng)
{
	int s, k, r = 0; UBYTE dev;
	Disable();
	if (ALT & 0x88) { Enable(); return 1; }
	dev = REG(6); REG(6) = 0xe0 | (lba >> 24 & 15); small();
	if (!waitfor(0x80, 0)) { Enable(); return 2; }
	REG(2) = SECS; REG(3) = lba; REG(4) = lba >> 8; REG(5) = lba >> 16; REG(7) = 0x20; small();
	for (s = 0; s < SECS && !r; s++) {
		if (!waitfor(0x88, 8) || (REG(7) & 0x21)) { r = 2; break; }
		if (lng) { volatile ULONG *p = (volatile ULONG *)base; ULONG *q = (ULONG *)b; for (k = 0; k < 128; k++) q[k] = *p; }
		else { volatile UWORD *p = (volatile UWORD *)base; UWORD *q = (UWORD *)b; for (k = 0; k < 256; k++) q[k] = *p; }
		b += 512; small();
	}
	if (!waitfor(0x88, 0)) r = 2;
	(void)REG(7); REG(6) = dev; small();
	Enable();
	return r;
}
int main(int argc, char **argv)
{
	ULONG mb = argc > 2 ? strtoul(argv[2], 0, 0) : 8, block = argc > 3 ? strtoul(argv[3], 0, 0) : 0, n, i, bad = 0, moved = 0, sum = 0, most = 0;
	UBYTE *b[3]; int k, r;
	if (argc < 2) { puts("portcmp BASE [MB] [BLOCK]"); return 10; }
	base = (volatile UBYTE *)strtoul(argv[1], 0, 16);
	if (base != (UBYTE *)0xda2000 && base != (UBYTE *)0xda4000 && base != (UBYTE *)0xdd2020) { puts("not a port this program knows"); return 10; }
	for (k = 0; k < 3; k++) if (!(b[k] = AllocMem(SECS * 512, MEMF_PUBLIC))) return 20;
	if (ALT == 0xff || !(ALT & 0x40)) { printf("no drive answers there (status $%02x)\n", ALT); return 5; }
	SetTaskPri(FindTask(0), -5);
	for (n = 0; n < mb * 2048 / SECS; n++) {
		for (k = 0; k < 3; k++) {
			for (i = 0; (r = rd(block + n * SECS, b[k], k == 1)) == 1 && i < 5000000; i++) ;
			if (i > most) most = i;
			if (r) { printf("block %lu: %s\n", block + n * SECS, r == 1 ? "the drive stays busy" : "no answer, or an error"); return 20; }
		}
		if (memcmp(b[0], b[2], SECS * 512)) moved++;		/* written to meanwhile: says nothing */
		else if (memcmp(b[0], b[1], SECS * 512)) { if (!bad) for (i = 0; i < 128; i++) if (((ULONG *)b[0])[i] != ((ULONG *)b[1])[i]) { printf("block %lu, long %lu: word %08lx, long %08lx\n", block + n * SECS, i, ((ULONG *)b[0])[i], ((ULONG *)b[1])[i]); break; } bad++; }
		for (i = 0; i < SECS * 128; i++) sum = (sum << 1 | sum >> 31) + ((ULONG *)b[0])[i];
	}
	printf("port $%lx: %lu MB from block %lu, sum %08lx: %lu pieces WRONG by the long word, %lu changed meanwhile, found busy up to %lu times running%s\n", (ULONG)base, mb, block, sum, bad, moved, most, bad ? "" : ": all the same");
	return bad ? 10 : 0;
}
