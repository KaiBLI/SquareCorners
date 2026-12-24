/*
 * Corner Probe - prints everything Square Corners depends on, and saves it to
 * "Corner Probe.txt" beside the application. Read-only: changes nothing.
 */
#include <Quickdraw.h>
#include <Windows.h>
#include <Devices.h>
#include <Gestalt.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

static FILE *gFile;

static void out(const char *f, ...)
{
    char s[256];
    va_list a;
    va_start(a, f);
    vsnprintf(s, sizeof s, f, a);
    va_end(a);
    printf("%s\n", s);
    if (gFile)
        fprintf(gFile, "%s\r", s);
}

static int in(short h, short v)
{
    Point p;
    p.h = h;
    p.v = v;
    return PtInRgn(p, *(RgnHandle *)0x09EE) ? 1 : 0;
}

int main(void)
{
    long v = 0;
    int n = 0;
    GDHandle gd;

    gFile = fopen("Corner Probe.txt", "w");
    Gestalt('sysv', &v);
    out("System version       %04lx", v);
    v = 0;
    Gestalt('mach', &v);
    out("Machine ID           %ld", v);
    out("Round-menu byte B3E  %02x   (00 = square)", *(unsigned char *)0x0B3E);
    out("HwCfgFlags B22       %04x", *(unsigned short *)0x0B22);
    v = 0;
    Gestalt('misc', &v);
    out("Gestalt misc         %08lx   square bit = %ld", v, (v >> 2) & 1);
    if (Gestalt('SqCn', &v) == noErr) {
        long *c = (long *)v;
        out("Square Corners       loaded, version %lx", c[0]);
        out("  frames squared %ld  corner paints skipped %ld  erases squared %ld",
            c[1], c[2], c[3]);
        out("  byte clears %ld  bar redraws %ld  desktop repairs %ld",
            c[4], c[5], c[6]);
    } else
        out("Square Corners       1.1 or later not loaded");
    out("jGNEFilter           %08lx", *(long *)0x029A);

    for (gd = *(GDHandle *)0x08A8; gd; gd = (GDHandle)(*gd)->gdNextGD) {
        Rect r = (*gd)->gdRect;
        unsigned short f = (*gd)->gdFlags;
        struct { unsigned short type; unsigned char tag, data;
                 unsigned long flags, comp, reserved; } info;
        CntrlParam pb;
        void *ip = &info;
        OSErr err;

        out("Screen %d  (%d,%d)-(%d,%d)  gdFlags %04x  rounded = %d", ++n,
            r.left, r.top, r.right, r.bottom, f, (f >> 5) & 1);
        out("  corner in GrayRgn: TL %d  TR %d  BL %d  BR %d",
            in(r.left, r.top), in(r.right - 1, r.top),
            in(r.left, r.bottom - 1), in(r.right - 1, r.bottom - 1));
        memset(&pb, 0, sizeof pb);
        memset(&info, 0, sizeof info);
        pb.ioCRefNum = (*gd)->gdRefNum;
        pb.csCode = 12;                     /* cscGetConnection */
        memcpy(&pb.csParam, &ip, sizeof ip);
        err = PBStatusSync((ParmBlkPtr)&pb);
        out("  driver connection type %d (err %d)", info.type, err);
    }
    if (gFile)
        fclose(gFile);
    printf("\nSaved to \"Corner Probe.txt\". Press Return to quit.\n");
    getchar();
    return 0;
}
