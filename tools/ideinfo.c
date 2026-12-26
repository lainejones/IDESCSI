/*
 * ideinfo - what is this unit? Read-only: INQUIRY, the geometry, and the
 * first bytes of a few blocks. Part of IDESCSI. GPL-3.0-only, see LICENSE.
 *
 *   ideinfo [UNIT] [DEVICE]      default unit 0 of scsi.device
 */
#include <exec/types.h>
#include <exec/io.h>
#include <exec/memory.h>
#include <devices/trackdisk.h>
#include <devices/scsidisk.h>
#include <proto/exec.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    ULONG unit = argc > 1 ? strtoul(argv[1], NULL, 10) : 0;
    const char *dev = argc > 2 ? argv[2] : "scsi.device";
    struct MsgPort *mp = CreateMsgPort();
    struct IOStdReq *io = mp ? (struct IOStdReq *)CreateIORequest(mp, sizeof(*io)) : NULL;
    UBYTE *buf = AllocMem(2048, MEMF_PUBLIC | MEMF_CLEAR);
    static struct SCSICmd sc;
    static UBYTE cdb[6] = { 0x12, 0, 0, 0, 36, 0 }, inq[40];
    struct DriveGeometry dg;
    ULONG b, bs = 512;
    int i, rc = 20;

    if (!io || !buf) return 20;
    if (OpenDevice((STRPTR)dev, unit, (struct IORequest *)io, 0) != 0) {
        printf("%s unit %lu does not open: error %d\n", dev, (unsigned long)unit, io->io_Error);
        goto out;
    }
    printf("%s", (char *)io->io_Device->dd_Library.lib_IdString);
    sc.scsi_Data = (UWORD *)inq; sc.scsi_Length = 36;
    sc.scsi_Command = cdb; sc.scsi_CmdLength = 6; sc.scsi_Flags = SCSIF_READ;
    io->io_Command = HD_SCSICMD; io->io_Data = &sc; io->io_Length = sizeof(sc);
    if (DoIO((struct IORequest *)io) == 0)
        printf("INQUIRY: type %d, \"%.8s\" \"%.16s\" \"%.4s\"\n", inq[0] & 31, inq + 8, inq + 16, inq + 32);
    else
        printf("INQUIRY: io_Error %d, status %d\n", io->io_Error, sc.scsi_Status);
    io->io_Command = TD_GETGEOMETRY; io->io_Data = &dg; io->io_Length = sizeof(dg);
    if (DoIO((struct IORequest *)io) == 0) {
        printf("geometry: %lu blocks of %lu bytes (%lu MB), %lu cyl x %lu heads x %lu sectors%s\n",
               (unsigned long)dg.dg_TotalSectors, (unsigned long)dg.dg_SectorSize,
               (unsigned long)(dg.dg_TotalSectors / (1048576 / (dg.dg_SectorSize ? dg.dg_SectorSize : 512))),
               (unsigned long)dg.dg_Cylinders, (unsigned long)dg.dg_Heads, (unsigned long)dg.dg_TrackSectors,
               (dg.dg_Flags & DGF_REMOVABLE) ? ", removable" : "");
        if (dg.dg_SectorSize >= 256 && dg.dg_SectorSize <= 2048) bs = dg.dg_SectorSize;
    } else
        printf("geometry: io_Error %d\n", io->io_Error);
    for (b = 0; b < 4; b++) {
        io->io_Command = CMD_READ; io->io_Data = buf; io->io_Length = bs; io->io_Offset = b * bs;
        if (DoIO((struct IORequest *)io) != 0) { printf("block %lu: io_Error %d\n", (unsigned long)b, io->io_Error); continue; }
        printf("block %lu:", (unsigned long)b);
        for (i = 0; i < 32; i++) printf("%s%02x", (i & 3) ? "" : " ", buf[i]);
        printf("  ...");
        for (i = 500; i < 512; i++) printf("%s%02x", (i & 3) ? "" : " ", buf[i]);
        printf("\n");
    }
    rc = 0;
    CloseDevice((struct IORequest *)io);
out:
    FreeMem(buf, 2048);
    DeleteIORequest((struct IORequest *)io);
    DeleteMsgPort(mp);
    return rc;
}
