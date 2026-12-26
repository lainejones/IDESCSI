/*
 * ideprobe - what does the IDE port look like with no drive / with a drive?
 * Part of IDESCSI. GPL-3.0-only, see LICENSE.
 *
 *   ideprobe                 ask our scsi.device (IDESCSI) what its scan saw
 *   ideprobe RAW A4000|GAYLE look at the port directly, no driver involved
 *
 * RAW writes to the drive/head register, as every probe does. Use it only
 * when no driver is in the middle of a command on that port: on a port with
 * no drives, or before anything is mounted from it.
 */
#include <exec/types.h>
#include <exec/io.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include <stdio.h>
#include <string.h>
#include "../dev/idescsi.h"

static const char *verdict[] = { "moves with the test: nothing there", "one fixed value: nothing there",
                                 "busy drive", "a drive answers" };
static const char *result[] = { "no drive", "busy for the whole spin-up time", "registers answer, IDENTIFY does not",
                                "ATA disk", "ATAPI device" };

static void show_look(const char *what, const struct IDELook *l)
{
    static const char *reg[3] = { "status  ", "error   ", "cyl low " };
    int k;
    printf("  %s: %s\n", what, verdict[l->verdict & 3]);
    printf("             write 1      write 2\n");
    printf("             op a  op b   op a  op b\n");
    for (k = 0; k < 3; k++)
        printf("    %s  %02x    %02x     %02x    %02x\n", reg[k], l->v[k][0], l->v[k][1], l->v[k][2], l->v[k][3]);
    printf("    drive/head reads %02x\n", l->devhead);
}

static int raw(const char *board)
{
    volatile UBYTE *base;
    struct IDELook l;
    int d;
    if (!stricmp(board, "A4000")) base = (volatile UBYTE *)BASE_A4000;
    else if (!stricmp(board, "GAYLE") || !stricmp(board, "A1200") || !stricmp(board, "A600"))
        base = (volatile UBYTE *)BASE_GAYLE;
    else { printf("RAW needs A4000 or GAYLE\n"); return 20; }
    printf("port at $%08x, read directly\n", (unsigned)base);
    for (d = 0; d < 2; d++) {
        /* whoever drives the port finds drive/head as it was: read first,
         * put back after, with nothing else running in between */
        UBYTE was;
        Disable();
        was = base[6 * 4 + 2];
        ide_look(base, d, &l);
        base[6 * 4 + 2] = was;
        Enable();
        printf("%s (drive/head was %02x, put back)\n", d ? "slave" : "master", was);
        show_look("look", &l);
    }
    return 0;
}

int main(int argc, char **argv)
{
    struct MsgPort *mp;
    struct IOStdReq *io;
    static struct ISDiag dg;
    int d, rc = 20;

    if (argc >= 2 && !stricmp(argv[1], "RAW"))
        return raw(argc >= 3 ? argv[2] : "");
    if (!(mp = CreateMsgPort())) return 20;
    if ((io = (struct IOStdReq *)CreateIORequest(mp, sizeof(*io)))) {
        if (OpenDevice((STRPTR)"scsi.device", DIAG_UNIT, (struct IORequest *)io, 0) == 0) {
            printf("%s", (char *)io->io_Device->dd_Library.lib_IdString);
            io->io_Command = IS_DIAG;
            io->io_Data = &dg;
            io->io_Length = sizeof(dg);
            if (DoIO((struct IORequest *)io) == 0 && io->io_Actual == sizeof(dg)) {
                printf("port at $%08x\n", (unsigned)dg.base);
                for (d = 0; d < 2; d++) {
                    struct ISProbe *p = &dg.p[d];
                    printf("%s: %s (%d look%s, %d ms waited", d ? "slave" : "master",
                           result[p->result > 4 ? 0 : p->result], p->looks, p->looks == 1 ? "" : "s", p->waited_ms);
                    if (p->result >= RES_SILENT) printf(", status %02x error %02x", p->status, p->error);
                    printf(")\n");
                    show_look("first look", &p->first);
                    if (p->looks > 1) show_look("last look", &p->last);
                }
                {
                    static struct ISBoot b;
                    io->io_Command = IS_BOOT;
                    io->io_Data = &b;
                    io->io_Length = sizeof(b);
                    if (DoIO((struct IORequest *)io) == 0 && io->io_Actual == sizeof(b)) {
                        if (!b.step) printf("boot: loaded from disk, nothing mounted at boot\n");
                        else if (b.step == 9) printf("boot: left mouse button held, port left alone\n");
                        else printf("boot: from the ROM, step %d, master %d slave %d, %d partition(s), %d boot node(s), node type $%x\n",
                                    (int)b.step, (int)b.rdb[0], (int)b.rdb[1], (int)b.mounted, (int)b.nodes, (unsigned)b.node_type);
                    }
                }
                rc = 0;
            } else
                printf("IS_DIAG failed (%d): this scsi.device is not IDESCSI\n", io->io_Error);
            CloseDevice((struct IORequest *)io);
        } else
            printf("scsi.device's diagnostic unit does not open (%d): not IDESCSI\n", io->io_Error);
        DeleteIORequest((struct IORequest *)io);
    }
    DeleteMsgPort(mp);
    return rc;
}
