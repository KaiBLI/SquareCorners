/*
 * Square Corners - a Mac OS 8/9 system extension (68K 'INIT', runs on PowerPC
 * through the built-in emulator) that stops the system rounding the corners of
 * the screen.
 *
 * Two independent bits of system state cause the rounding:
 *
 *  1. Menu bar: a low-memory byte at $0B3E. Zero means "square". It is what
 *     Gestalt('misc') bit 2, gestaltSquareMenuBar, reports.
 *  2. Desktop: the corners are missing from GrayRgn (the region windows and the
 *     desktop may occupy), and roundedDevice is set in each GDevice's gdFlags,
 *     which makes the Display Manager paint those corners black.
 *
 * The Display Manager recomputes both on a resolution or monitor change, and
 * copies the new GrayRgn into the visRgn of a private port that it paints the
 * desktop through. Repairing GrayRgn afterwards does not reach that copy, so
 * (since 1.1) we also stop the rounding where it happens: FrameRoundRect and
 * EraseRoundRect are patched, and act as FrameRect / EraseRect (or do nothing,
 * for the black corner paint) when given exactly a screen's rectangle and the
 * system's corner sizes. Every other call goes straight through.
 *
 * A jGNEFilter clears the menu bar byte, redraws the bar, and still repairs the
 * desktop if anything gets past the patches.
 */
#include <Quickdraw.h>
#include <Windows.h>
#include <Menus.h>
#include <Events.h>
#include <Processes.h>
#include <Resources.h>
#include <Memory.h>
#include <Gestalt.h>
#include <OSUtils.h>
#include "Retro68Runtime.h"

#ifndef M68K_INLINE             /* defined by Retro68's open-source headers */
#define M68K_INLINE(...) = { __VA_ARGS__ }
#endif

#define LM_Ticks       (*(volatile unsigned long *)0x016A)
#define LM_JGNEFilter  (*(volatile long *)0x029A)
#define LM_DeviceList  (*(GDHandle *)0x08A8)
#define LM_WindowList  (*(void **)0x09D6)     /* fits either header set */
#define LM_GrayRgn     (*(RgnHandle *)0x09EE)
#define LM_RoundMenus  (*(volatile unsigned char *)0x0B3E)

enum {
    kRoundedDevice = 1 << 5,    /* gdFlags bits, from Quickdraw.h */
    kScreenDevice  = 1 << 13,
    kScreenActive  = 1 << 15,
    kCheckTicks    = 30,        /* look at the desktop twice a second */
    kPatch         = 11,        /* size of the square repaired per corner */
    kProbe         = 12,        /* distance to the "is this edge usable" probe */
    kBarRedraws    = 2,         /* redraw the bar now, and again a second later */
    kBarTicks      = 60
};

/* Initialised data lives inside the locked code resource itself. */
long gOldFilter   __attribute__((section(".data"))) = 0;
static unsigned long gNextCheck __attribute__((section(".data"))) = 0;
static short gBusy       __attribute__((section(".data"))) = 0;
static short gDeskDirty  __attribute__((section(".data"))) = 0;
static short gBarDirty   __attribute__((section(".data"))) = 0;
static unsigned long gBarAt __attribute__((section(".data"))) = 0;
long gOldFrame __attribute__((section(".data"))) = 0;
long gOldErase __attribute__((section(".data"))) = 0;

/* Counters that Corner Probe reads through Gestalt('SqCn'). */
static struct {
    long version, framesSquared, paintsSkipped, erasesSquared;
    long byteClears, barRedraws, deskRepairs;
} gStats __attribute__((section(".data"))) = { 0x0110, 0, 0, 0, 0, 0, 0 };

extern void FilterEntry(void);

/* GetFrontProcess, spelled out because the open-source headers omit it. The
   real call pushes an extra -1 after the PSN pointer. */
pascal OSErr FrontPSN(ProcessSerialNumber *psn)
    M68K_INLINE(0x70FF, 0x2F00, 0x3F3C, 0x0039, 0xA88F);

/* jGNEFilter entry: every register must survive, then chain to the old one. */
__asm__(
    "   .text\n"
    "   .even\n"
    "   .globl FilterEntry\n"
    "FilterEntry:\n"
    "   movem.l %d0-%d2/%a0-%a1,-(%sp)\n"
    "   jsr     FilterBody\n"
    "   movem.l (%sp)+,%d0-%d2/%a0-%a1\n"
    "   tst.l   gOldFilter\n"
    "   beq.s   1f\n"
    "   move.l  gOldFilter,-(%sp)\n"
    "1: rts\n");

/*
 * Patches. On entry the stack is: return address, oval sizes (long), Rect *.
 *   verdict  0: not ours, run the original with everything untouched
 *   verdict  1: drop the ovals and run FrameRect / EraseRect instead
 *   verdict -1: drop the arguments and return
 * $ACA1 / $ACA3 are _FrameRect / _EraseRect with the auto-pop bit, so they
 * return directly to the original caller.
 */
extern void FrameEntry(void);
extern void EraseEntry(void);
__asm__(
    "   .text\n"
    "   .even\n"
    "   .globl FrameEntry\n"
    "FrameEntry:\n"
    "   movem.l %d0-%d2/%a0-%a1,-(%sp)\n"
    "   move.l  28(%sp),-(%sp)\n"
    "   move.l  28(%sp),-(%sp)\n"
    "   jsr     FrameVerdict\n"
    "   addq.l  #8,%sp\n"
    "   tst.w   %d0\n"
    "   movem.l (%sp)+,%d0-%d2/%a0-%a1\n"
    "   beq.s   1f\n"
    "   bmi.s   2f\n"
    "   move.l  (%sp)+,(%sp)\n"
    "   .short  0xACA1\n"
    "1: move.l  gOldFrame,-(%sp)\n"
    "   rts\n"
    "2: move.l  (%sp)+,4(%sp)\n"
    "   addq.l  #4,%sp\n"
    "   rts\n"
    "   .globl EraseEntry\n"
    "EraseEntry:\n"
    "   movem.l %d0-%d2/%a0-%a1,-(%sp)\n"
    "   move.l  28(%sp),-(%sp)\n"
    "   move.l  28(%sp),-(%sp)\n"
    "   jsr     EraseVerdict\n"
    "   addq.l  #8,%sp\n"
    "   tst.w   %d0\n"
    "   movem.l (%sp)+,%d0-%d2/%a0-%a1\n"
    "   beq.s   1f\n"
    "   move.l  (%sp)+,(%sp)\n"
    "   .short  0xACA3\n"
    "1: move.l  gOldErase,-(%sp)\n"
    "   rts\n");

/* Is r an active screen's rectangle, grown by "by" pixels on each side? */
static Boolean IsScreenRect(const Rect *r, short by)
{
    GDHandle gd;

    for (gd = LM_DeviceList; gd; gd = (GDHandle)(*gd)->gdNextGD) {
        const Rect *d = &(*gd)->gdRect;
        if (((*gd)->gdFlags & kScreenDevice)
            && r->left == d->left - by && r->top == d->top - by
            && r->right == d->right + by && r->bottom == d->bottom + by)
            return true;
    }
    return false;
}

short FrameVerdict(long ovals, const Rect *r)
{
    if (ovals == 0x00100010 && IsScreenRect(r, 0)) {    /* building GrayRgn */
        gStats.framesSquared++;
        return 1;
    }
    if (ovals == 0x00160016 && IsScreenRect(r, 3)) {    /* painting them black */
        gStats.paintsSkipped++;
        return -1;
    }
    return 0;
}

short EraseVerdict(long ovals, const Rect *r)
{
    if (ovals == 0x00100010 && IsScreenRect(r, 0)) {    /* menu bar background */
        gStats.erasesSquared++;
        return 1;
    }
    return 0;
}

static pascal OSErr StatsGestalt(OSType selector, long *response)
{
    *response = (long)&gStats;
    return noErr;
}

static Boolean InGray(short h, short v)
{
    Point p;
    p.h = h;
    p.v = v;
    return PtInRgn(p, LM_GrayRgn);
}

/*
 * True if this corner has been rounded off: the corner pixel is missing while
 * both edges next to it are present. A corner that is missing because the menu
 * bar, a dock or a game took the whole strip does not match, so it is left
 * alone. On success r is the square to give back.
 */
static Boolean CornerIsRounded(const Rect *dev, short which, Rect *r)
{
    Boolean right  = (which & 1) != 0;
    Boolean bottom = (which & 2) != 0;
    short h  = right  ? dev->right - 1  : dev->left;
    short v  = bottom ? dev->bottom - 1 : dev->top;

    if (InGray(h, v)
        || !InGray(right ? h - kProbe : h + kProbe, v)
        || !InGray(h, bottom ? v - kProbe : v + kProbe))
        return false;

    r->left   = right  ? dev->right - kPatch  : dev->left;
    r->top    = bottom ? dev->bottom - kPatch : dev->top;
    r->right  = r->left + kPatch;
    r->bottom = r->top + kPatch;
    return true;
}

/* Finds rounded corners. With a region, also collects them and clears flags. */
static Boolean ScanScreens(RgnHandle collect)
{
    Boolean found = false;
    GDHandle gd;

    for (gd = LM_DeviceList; gd; gd = (GDHandle)(*gd)->gdNextGD) {
        Rect dev = (*gd)->gdRect;
        unsigned short flags = (*gd)->gdFlags;
        short i;

        if ((flags & (kScreenDevice | kScreenActive)) != (kScreenDevice | kScreenActive))
            continue;
        if (flags & kRoundedDevice) {
            found = true;
            if (collect)
                (*gd)->gdFlags = flags & ~kRoundedDevice;
        }
        for (i = 0; i < 4; i++) {
            Rect r;
            if (CornerIsRounded(&dev, i, &r)) {
                found = true;
                if (collect) {
                    RgnHandle one = NewRgn();
                    if (one) {
                        RectRgn(one, &r);
                        UnionRgn(collect, one, collect);
                        DisposeRgn(one);
                    }
                }
            }
        }
    }
    return found;
}

/* Other extensions may pump events before the Process Manager is running. */
static Boolean HaveProcessMgr(void)
{
    return GetToolTrapAddress(0xA88F /* _OSDispatch */)
        != GetToolTrapAddress(0xA89F /* _Unimplemented */);
}

static Boolean IsFinder(void)
{
    ProcessSerialNumber psn;
    ProcessInfoRec info;

    if (GetCurrentProcess(&psn) != noErr)
        return false;
    info.processInfoLength = sizeof info;
    info.processName = nil;
    info.processAppSpec = nil;
    return GetProcessInformation(&psn, &info) == noErr
        && info.processSignature == 'MACS';
}

static Boolean IsFrontProcess(void)
{
    ProcessSerialNumber me, front;
    Boolean same = false;

    return GetCurrentProcess(&me) == noErr
        && FrontPSN(&front) == noErr
        && SameProcess(&me, &front, &same) == noErr
        && same;
}

/* Runs only inside the Finder, which owns the desktop. */
static void RepairDesktop(void)
{
    GrafPtr savedPort;
    RgnHandle corners = NewRgn();

    if (!corners)
        return;
    GetPort(&savedPort);
    gStats.deskRepairs++;
    ScanScreens(corners);
    if (!EmptyRgn(corners)) {
        UnionRgn(LM_GrayRgn, corners, LM_GrayRgn);
        if (LM_WindowList) {
            PaintBehind(LM_WindowList, corners);
            CalcVisBehind(LM_WindowList, corners);
        }
    }
    SetPort(savedPort);
    DisposeRgn(corners);
}

void FilterBody(void)
{
    if (gBusy)
        return;
    gBusy = 1;

    if (!HaveProcessMgr()) {
        gBusy = 0;
        return;
    }

    if (LM_RoundMenus != 0) {
        LM_RoundMenus = 0;
        gStats.byteClears++;
        gBarDirty = kBarRedraws;
        gBarAt = LM_Ticks;
    }
    if (gBarDirty && (long)(LM_Ticks - gBarAt) >= 0 && IsFrontProcess()) {
        gBarDirty--;
        gBarAt = LM_Ticks + kBarTicks;
        gStats.barRedraws++;
        DrawMenuBar();
    }

    if (!gDeskDirty && (long)(LM_Ticks - gNextCheck) >= 0) {
        gNextCheck = LM_Ticks + kCheckTicks;
        if (LM_GrayRgn && LM_DeviceList && ScanScreens(nil))
            gDeskDirty = 1;
    }
    if (gDeskDirty && IsFinder()) {
        gDeskDirty = 0;
        RepairDesktop();
    }
    gBusy = 0;
}

void _start(void)
{
    long v;
    Handle self;

    RETRO68_RELOCATE();

    if (Gestalt('sysv', &v) != noErr || v < 0x0800)
        return;
    if (Gestalt('bbox', &v) == noErr)       /* Classic inside Mac OS X */
        return;
    self = Get1Resource('INIT', 128);
    if (!self)
        return;
    DetachResource(self);                   /* stay resident, already locked */

    LM_RoundMenus = 0;
    gNextCheck = LM_Ticks;
    gOldFilter = LM_JGNEFilter;
    LM_JGNEFilter = (long)FilterEntry;

    gOldFrame = (long)GetToolTrapAddress(0xA8B0);
    SetToolTrapAddress((ProcPtr)FrameEntry, 0xA8B0);
    gOldErase = (long)GetToolTrapAddress(0xA8B2);
    SetToolTrapAddress((ProcPtr)EraseEntry, 0xA8B2);
    NewGestalt('SqCn', (void *)StatsGestalt);
}
