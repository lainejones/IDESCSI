/*
 * cddump - the ConfigDev behind each boot node of a driver, and its DiagArea.
 * A test aid for the ROM build (what does strap want to see?).
 * Part of IDESCSI. GPL-3.0-only, see LICENSE.
 */
#include <exec/types.h>
#include <dos/dosextens.h>
#include <dos/filehandler.h>
#include <libraries/configvars.h>
#include <libraries/expansionbase.h>
#include <proto/exec.h>
#include <stdio.h>

static void hex(const char *what, const UBYTE *p, int n)
{
    int i;
    printf("  %s at $%08x:", what, (unsigned)p);
    for (i = 0; i < n; i++) printf("%s%02x", (i & 3) ? "" : " ", p[i]);
    printf("\n");
}

int main(void)
{
    struct ExpansionBase *eb = (struct ExpansionBase *)OpenLibrary((STRPTR)"expansion.library", 36);
    struct BootNode *bn;
    if (!eb) return 20;
    for (bn = (struct BootNode *)eb->MountList.lh_Head; bn->bn_Node.ln_Succ;
         bn = (struct BootNode *)bn->bn_Node.ln_Succ) {
        struct ConfigDev *cd = (struct ConfigDev *)bn->bn_Node.ln_Name;
        struct DeviceNode *dn = (struct DeviceNode *)bn->bn_DeviceNode;
        UBYTE *nm = dn ? (UBYTE *)BADDR(dn->dn_Name) : NULL;
        printf("%.*s: pri %d type %d flags $%04x\n", nm ? nm[0] : 1, nm ? (char *)nm + 1 : "?",
               bn->bn_Node.ln_Pri, bn->bn_Node.ln_Type, bn->bn_Flags);
        if (!cd) { printf("  no ConfigDev\n"); continue; }
        hex("ConfigDev", (UBYTE *)cd, sizeof(*cd));
        printf("  er_Type $%02x flags $%02x, cd_Flags $%02x, board $%08x size $%x, driver $%08x\n",
               cd->cd_Rom.er_Type, cd->cd_Rom.er_Flags, cd->cd_Flags, (unsigned)cd->cd_BoardAddr,
               (unsigned)cd->cd_BoardSize, (unsigned)cd->cd_Driver);
        {
            UBYTE *da = *(UBYTE **)&cd->cd_Rom.er_Reserved0c;
            if (da && (ULONG)da > 0x100) hex("DiagArea copy", da, 32);
        }
    }
    CloseLibrary((struct Library *)eb);
    return 0;
}
