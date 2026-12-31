/* test_touch.c — choix de l'écran tactile de sat-init (Claude, 24/12/2026).
 * Bitmaps synthétiques reproduisant les périphériques relevés par sat-probe 0.3
 * sur le GT-N5110 (PR #3, 8048436454). */
#define main sat_init_main
#include "sat_init.c"
#undef main
#include <assert.h>
#include <sys/sysmacros.h>
#define SET(b, a) ((a)[(b) / 8] |= (unsigned char)(1 << ((b) % 8)))
typedef struct { unsigned char ab[ABS_MAX / 8 + 1], kb[KEY_MAX / 8 + 1], pr[INPUT_PROP_MAX / 8 + 1]; } Dev;
int main(void) {
    Dev ts = {0}, pen = {0}, rcp = {0}, keys = {0}, mta = {0}, st = {0};
    /* sec_touchscreen : MT B, direct */
    SET(ABS_MT_SLOT, ts.ab); SET(ABS_MT_POSITION_X, ts.ab); SET(ABS_MT_POSITION_Y, ts.ab); SET(ABS_MT_TRACKING_ID, ts.ab);
    SET(ABS_MT_TOUCH_MAJOR, ts.ab); SET(INPUT_PROP_DIRECT, ts.pr);
    /* sec_e-pen : ABS_X/Y/PRESSURE + BTN_TOUCH + BTN_TOOL_PEN (+ direct) */
    SET(ABS_X, pen.ab); SET(ABS_Y, pen.ab); SET(ABS_PRESSURE, pen.ab); SET(BTN_TOUCH, pen.kb); SET(BTN_TOOL_PEN, pen.kb); SET(INPUT_PROP_DIRECT, pen.pr);
    /* sii9234_rcp : beaucoup de touches, aucun axe (BTN_TOUCH compris par prudence) */
    for (int k = 1; k < 250; k++) SET(k, rcp.kb);
    SET(BTN_TOUCH, rcp.kb);
    SET(KEY_POWER, keys.kb); SET(KEY_VOLUMEUP, keys.kb);
    SET(ABS_MT_POSITION_X, mta.ab); SET(ABS_MT_POSITION_Y, mta.ab);
    SET(ABS_X, st.ab); SET(ABS_Y, st.ab); SET(BTN_TOUCH, st.kb);
    assert(touch_score(ts.ab, ts.kb, ts.pr, 1) == 4);
    assert(touch_score(ts.ab, ts.kb, ts.pr, 0) == 3);   /* EVIOCGPROP absent (noyau < 2.6.38) */
    assert(touch_score(pen.ab, pen.kb, pen.pr, 1) == 0); /* stylet : jamais la surface principale */
    assert(touch_score(rcp.ab, rcp.kb, rcp.pr, 1) == 0); /* touches sans axes */
    assert(touch_score(keys.ab, keys.kb, keys.pr, 1) == 0);
    assert(touch_score(mta.ab, mta.kb, mta.pr, 1) == 2);
    assert(touch_score(st.ab, st.kb, st.pr, 1) == 1);
    /* option sat.touch : seules event0..event31 canoniques */
    const char *ok[] = {"sat.touch=event1", "sat.touch=event0", "sat.touch=event31"};
    const char *ko[] = {"sat.touch=event32", "sat.touch=event01", "sat.touch=event-1", "sat.touch=event1x", "sat.touch=event", "sat.touch=../mem"};
    for (unsigned i = 0; i < 3; i++) { Opts o; memset(&o, 0, sizeof o); char b[64]; snprintf(b, sizeof b, "%s", ok[i]); parse_tok(&o, b); assert(o.touch[0]); }
    for (unsigned i = 0; i < 6; i++) { Opts o; memset(&o, 0, sizeof o); char b[64]; snprintf(b, sizeof b, "%s", ko[i]); parse_tok(&o, b); assert(!o.touch[0]); }
    const char *fok[] = {"sat.fb=fb0", "sat.fb=fb3", "sat.fb=fb15"}, *fko[] = {"sat.fb=fb16", "sat.fb=fb03", "sat.fb=fb", "sat.fb=../mem", "sat.fb=fb1x"};
    for (unsigned i = 0; i < 3; i++) { Opts o; memset(&o, 0, sizeof o); char b[64]; snprintf(b, sizeof b, "%s", fok[i]); parse_tok(&o, b); assert(o.fb[0]); }
    for (unsigned i = 0; i < 5; i++) { Opts o; memset(&o, 0, sizeof o); char b[64]; snprintf(b, sizeof b, "%s", fko[i]); parse_tok(&o, b); assert(!o.fb[0]); }
    /* sat.fbpan (SM-T560, sprdfb) : jeton exact seulement */
    { Opts o; memset(&o, 0, sizeof o); char b[] = "sat.fbpan"; parse_tok(&o, b); assert(o.fbpan == 1); }
    const char *pko[] = {"sat.fbpan=1", "sat.fbpanx", "sat.fbpa", "sat.fbpan=0"};
    for (unsigned i = 0; i < 4; i++) { Opts o; memset(&o, 0, sizeof o); char b[64]; snprintf(b, sizeof b, "%s", pko[i]); parse_tok(&o, b); assert(!o.fbpan); }
    /* sat.drm (noyau amont, GT-P5110) : jeton exact seulement */
    { Opts o; memset(&o, 0, sizeof o); char b[] = "sat.drm"; parse_tok(&o, b); assert(o.drm == 1); }
    const char *dko[] = {"sat.drm=1", "sat.drmx", "sat.dr"};
    for (unsigned i = 0; i < 3; i++) { Opts o; memset(&o, 0, sizeof o); char b[64]; snprintf(b, sizeof b, "%s", dko[i]); parse_tok(&o, b); assert(!o.drm); }
    /* sat.power, sat.backlight=NOM (caractères de classe sysfs, 1..64, pas de « . » initial) */
    { Opts o; memset(&o, 0, sizeof o); char b[] = "sat.power"; parse_tok(&o, b); assert(o.power == 1); }
    { Opts o; memset(&o, 0, sizeof o); char b[] = "sat.backlight=panel-backlight"; parse_tok(&o, b); assert(!strcmp(o.bl, "panel-backlight")); }
    const char *bko[] = {"sat.backlight=", "sat.backlight=../x", "sat.backlight=a/b", "sat.backlight=.hidden", "sat.backlight=a b",
                         "sat.backlight=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"};
    for (unsigned i = 0; i < 6; i++) { Opts o; memset(&o, 0, sizeof o); char b[96]; snprintf(b, sizeof b, "%s", bko[i]); parse_tok(&o, b); assert(!o.bl[0]); }
    /* Archos A70S (sonde 0.4, 30/12) : accéléromètre MMA7660 (ABS_X/Y sans BTN_TOUCH) ignoré ;
     * « UNITEC USB Touch (Win7) » MT A + TRACKING_ID + ABS_X/Y + BTN_TOUCH, EVIOCGPROP absent → 2 */
    { Dev acc = {0}, uni = {0};
      SET(ABS_X, acc.ab); SET(ABS_Y, acc.ab);
      SET(ABS_X, uni.ab); SET(ABS_Y, uni.ab); SET(ABS_MT_POSITION_X, uni.ab); SET(ABS_MT_POSITION_Y, uni.ab);
      SET(ABS_MT_TRACKING_ID, uni.ab); SET(ABS_MT_TOUCH_MAJOR, uni.ab); SET(BTN_TOUCH, uni.kb);
      assert(touch_score(acc.ab, acc.kb, acc.pr, 0) == 0);
      assert(touch_score(uni.ab, uni.kb, uni.pr, 0) == 2); }
    /* repli /dev sans devtmpfs (2.6.29, A70S) : nœuds caractère seulement, noms filtrés */
    if (getuid() == 0) {
        char sr[] = "/tmp/satsys-XXXXXX", dr[] = "/tmp/satdev-XXXXXX"; assert(mkdtemp(sr) && mkdtemp(dr));
        const char *ent[][3] = {{"graphics", "fb0", "29:0"}, {"input", "event3", "13:67"}, {"input", "mice", "13:63"},
                                {"input", "event01", "13:65"}, {"mem", "null", "1:3"}, {"mem", "kmem", "1:2"}, {"mem", "mem", "1:1"},
                                {"tty", "ttyS2", "4:66"}, {"tty", "console", "5:1"}, {"tty", "tty63", "4:63"}, {"tty", "ptmx", "5:2"},
                                {"block", "mmcblk0", "179:0"}};
        for (unsigned i = 0; i < sizeof ent / sizeof ent[0]; i++) {
            char q[256]; snprintf(q, sizeof q, "%s/class/%s", sr, ent[i][0]); mkdir(q, 0755);
            snprintf(q, sizeof q, "%s/class/%s", sr, ent[i][0]); mkdir(q, 0755);
            snprintf(q, sizeof q, "%s/class", sr); mkdir(q, 0755);
            snprintf(q, sizeof q, "%s/class/%s", sr, ent[i][0]); mkdir(q, 0755);
            snprintf(q, sizeof q, "%s/class/%s/%s", sr, ent[i][0], ent[i][1]); mkdir(q, 0755);
            snprintf(q, sizeof q, "%s/class/%s/%s/dev", sr, ent[i][0], ent[i][1]);
            FILE *f = fopen(q, "w"); assert(f); fprintf(f, "%s\n", ent[i][2]); fclose(f);
        }
        assert(dev_populate(sr, dr) == 6);     /* fb0 ×2 (fb0, graphics/fb0), event3, null, ttyS2, console */
        const char *yes[][2] = {{"fb0", "29:0"}, {"graphics/fb0", "29:0"}, {"input/event3", "13:67"}, {"null", "1:3"}, {"ttyS2", "4:66"}, {"console", "5:1"}};
        for (unsigned i = 0; i < 6; i++) { char q[256]; struct stat st; snprintf(q, sizeof q, "%s/%s", dr, yes[i][0]);
            assert(!lstat(q, &st) && S_ISCHR(st.st_mode)); char m[16]; snprintf(m, sizeof m, "%u:%u", major(st.st_rdev), minor(st.st_rdev)); assert(!strcmp(m, yes[i][1])); }
        const char *no[] = {"input/mice", "input/event01", "kmem", "mem", "tty63", "ptmx", "mmcblk0"};
        for (unsigned i = 0; i < 7; i++) { char q[256]; struct stat st; snprintf(q, sizeof q, "%s/%s", dr, no[i]); assert(lstat(q, &st) < 0); }
        char cmd[128]; snprintf(cmd, sizeof cmd, "rm -rf %s %s", sr, dr); assert(system(cmd) == 0);
        puts("repli /dev (2.6.29) : 6 nœuds caractère attendus, kmem/mem/ptmx/mice/bloc refusés, OK");
    } else puts("repli /dev (2.6.29) : non testé (mknod demande root)");
    /* SM-T560 (sonde du 25/12) : sec_touchscreen MT B direct 5 slots = même profil que ts ; touches seules ignorées */
    puts("RÉSUMÉ choix du tactile et du framebuffer : 9 profils GT-N5110/SM-T560/A70S + 9 options sat.touch + 8 options sat.fb + 5 options sat.fbpan + 4 options sat.drm + 8 options sat.power/backlight, OK");
    return 0;
}
