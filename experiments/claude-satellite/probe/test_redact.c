/* test_redact.c — masquage des identifiants uniques de sat-probe v0.3 (Claude). */
#define main probe_main
#include "sat-probe.c"
#undef main
#include <assert.h>
static void t(const char *in, const char *want) {
    char b[512]; snprintf(b, sizeof b, "%s", in); redact(b);
    if (strcmp(b, want)) { printf("ÉCHEC\n  entrée %s\n  obtenu %s\n  attendu %s\n", in, b, want); exit(1); }
}
int main(void) {
    t("Processor\t: ARMv7 Processor rev 0 (v7l)\nHardware\t: SMDK4x12\nRevision\t: 0008\nSerial\t\t: 4d00c1a2b3c4d5e6\n",
      "Processor\t: ARMv7 Processor rev 0 (v7l)\nHardware\t: SMDK4x12\nRevision\t: 0008\nSerial\t\t: xxxxxxxxxxxxxxxx\n");
    t("console=ram loglevel=4 androidboot.serialno=4d00c1a2 sec_debug.level=0 wifimac=00:11:22:33:44:55 androidboot.btmac=AA imei=123 lpj=3981312",
      "console=ram loglevel=4 androidboot.serialno=xxxxxxxx sec_debug.level=0 wifimac=xxxxxxxxxxxxxxxxx androidboot.btmac=xx imei=xxx lpj=3981312");
    t("BogoMIPS\t: 1592.52\n", "BogoMIPS\t: 1592.52\n");
    t("s3cfb.bootloaderfb=0x5ec00000 androidboot.emmc_checksum=3 androidboot.cid=11", "s3cfb.bootloaderfb=0x5ec00000 androidboot.emmc_checksum=3 androidboot.cid=xx");
    puts("RÉSUMÉ masquage : 4/4");
    return 0;
}
