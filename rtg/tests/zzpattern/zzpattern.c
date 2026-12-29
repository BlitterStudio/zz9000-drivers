/* SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2026 Thomas Suess
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

/* zzpattern - are tall fill patterns drawn correctly on a graphics card?
 *
 * Draws area patterns of 8 to 512 rows with RectFill() into a window, reads the pixels back and compares every one with
 * the pattern. Runs on the Workbench screen and on own 640x480 screens with 8, 16 and 24/32 bit.
 * Background: ZZ9000.card up to 3.0.0-rc2 drew nothing on Zorro II if the pattern had 256 rows or more
 * (BlitterStudio/zz9000-drivers#323).
 *
 * usage: zzpattern [WB]       (WB: only the Workbench screen)
 * The result is printed and also written to zzpattern.txt in the current directory. Return code 0 = all OK, 5 = errors.
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <intuition/intuition.h>
#include <graphics/gfxbase.h>
#include <graphics/gfxmacros.h>
#include <cybergraphx/cybergraphics.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/cybergraphics.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#define W 100                       /* area that is filled and checked */
#define MAXH 400

struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;
struct Library *CyberGfxBase;
extern struct ExecBase *SysBase;

static FILE *logf;
static UWORD *pat;                  /* chip memory, 512 words */
static UBYTE *pix;                  /* W * MAXH * 3 */
static int errors, tests;

static void out(const char *f, ...)
{
    va_list a;
    va_start(a, f); vprintf(f, a); va_end(a); fflush(stdout);
    if (logf) { va_start(a, f); vfprintf(logf, f, a); va_end(a); fflush(logf); }
}

static ULONG rgb(int x, int y) { UBYTE *p = pix + (y * W + x) * 3; return ((ULONG)p[0] << 16) | ((ULONG)p[1] << 8) | p[2]; }

static void readback(struct RastPort *rp, int x, int y, int h)
{
    memset(pix, 0x5a, (ULONG)W * h * 3);
    WaitBlit();
    ReadPixelArray(pix, 0, 0, W * 3, rp, x, y, W, h, RECTFMT_RGB);
}

static void fill(struct RastPort *rp, int x, int y, int h, int size, int mode)
{
    SetAPen(rp, 1); SetBPen(rp, 2); SetDrMd(rp, mode);
    if (size >= 0) SetAfPt(rp, pat, size);
    RectFill(rp, x, y, x + W - 1, y + h - 1);
    SetAfPt(rp, NULL, 0);
    SetDrMd(rp, JAM1);
}

static void clear(struct RastPort *rp, int x, int y, int h)
{
    SetAPen(rp, 0); SetDrMd(rp, JAM1);
    RectFill(rp, x, y, x + W - 1, y + h - 1);
}

/* number of wrong pixels if the pattern starts at ox,oy */
static ULONG compare(int h, int size, ULONG on, ULONG off, int ox, int oy, int *first)
{
    ULONG bad = 0;
    int x, y, mask = (1 << size) - 1;
    *first = -1;
    for (y = 0; y < h; y++) {
        UWORD row = pat[(y + oy) & mask];
        for (x = 0; x < W; x++)
            if (rgb(x, y) != ((row & (0x8000 >> ((x + ox) & 15))) ? on : off)) { if (*first < 0) *first = y; bad++; }
    }
    return bad;
}

static void test_screen(struct Screen *s, const char *name, int backdrop)
{
    static const struct { int mode; const char *name; } modes[] = { { JAM1, "JAM1" }, { JAM2, "JAM2" }, { COMPLEMENT, "COMPLEMENT" } };
    static const int sizes[] = { 3, 7, 8, 9 };
    struct Window *w;
    struct RastPort *rp;
    ULONG cgx, clr, pen2, fg[3];
    int x0, y0, h, m, i, bpp = 0;

    cgx = GetCyberMapAttr(s->RastPort.BitMap, CYBRMATTR_ISCYBERGFX);
    if (cgx) bpp = GetCyberMapAttr(s->RastPort.BitMap, CYBRMATTR_DEPTH);
    out("\n%s: %d x %d, %d bit%s\n", name, s->Width, s->Height, bpp ? bpp : (int)GetBitMapAttr(s->RastPort.BitMap, BMA_DEPTH),
        cgx ? "" : ", not a graphics card screen, skipped");
    if (!cgx) return;
    h = s->Height - s->BarHeight - 60;
    if (h > MAXH) h = MAXH;
    if (h < 257) { out("  screen too low, needs at least 330 rows, skipped\n"); return; }

    w = OpenWindowTags(NULL, WA_CustomScreen, (ULONG)s, WA_Left, 13, WA_Top, s->BarHeight + 6, WA_InnerWidth, W + 24,
                       WA_InnerHeight, h + 10, WA_Title, (ULONG)"zzpattern", WA_DragBar, !backdrop, WA_DepthGadget, !backdrop,
                       WA_SmartRefresh, TRUE, WA_NoCareRefresh, TRUE, WA_Activate, TRUE, TAG_DONE);
    if (!w) { out("  cannot open the window\n"); errors++; return; }
    ScreenToFront(s);
    Delay(25);
    rp = w->RPort;
    x0 = w->BorderLeft + 11; y0 = w->BorderTop + 5;

    /* the colours come from solid fills, so nothing about pens and pixel formats has to be known */
    clear(rp, x0, y0, h); readback(rp, x0, y0, h); clr = rgb(0, 0);
    SetAPen(rp, 2); RectFill(rp, x0, y0, x0 + W - 1, y0 + h - 1); readback(rp, x0, y0, h); pen2 = rgb(0, 0);
    for (m = 0; m < 3; m++) { clear(rp, x0, y0, h); fill(rp, x0, y0, h, -1, modes[m].mode); readback(rp, x0, y0, h); fg[m] = rgb(0, 0); }
    if (clr == pen2 || clr == fg[0] || pen2 == fg[0] || clr == fg[2]) {
        out("  colours 0-2 are not different (%06lx %06lx %06lx %06lx), cannot test\n", clr, fg[0], pen2, fg[2]);
        errors++; CloseWindow(w); return;
    }

    for (i = 0; i < 4; i++) for (m = 0; m < 3; m++) {
        ULONG on = fg[m], off = modes[m].mode == JAM2 ? pen2 : clr, bad, bad2;
        int first, first2, x, y, untouched = 1;
        clear(rp, x0, y0, h);
        fill(rp, x0, y0, h, sizes[i], modes[m].mode);
        readback(rp, x0, y0, h);
        /* the pattern starts at the corner of the window or at the corner of the screen */
        bad = compare(h, sizes[i], on, off, x0, y0, &first);
        bad2 = compare(h, sizes[i], on, off, x0 + w->LeftEdge, y0 + w->TopEdge, &first2);
        if (bad2 < bad) { bad = bad2; first = first2; }
        for (y = 0; y < h && untouched; y++) for (x = 0; x < W; x++) if (rgb(x, y) != clr) { untouched = 0; break; }
        tests++;
        out("  %3d rows  %-10s  ", 1 << sizes[i], modes[m].name);
        if (!bad) out("OK\n");
        else {
            errors++;
            if (untouched) out("ERROR: nothing was drawn\n");
            else out("ERROR: %lu of %lu pixels wrong, first in row %d\n", bad, (ULONG)W * h, first);
        }
        Delay(10);
    }
    CloseWindow(w);
}

static void card_info(void)
{
    static const char *names[] = { "ZZ9000.card", "rtg.library", "cybergraphics.library" };
    int i;
    for (i = 0; i < 3; i++) {
        struct Library *l;
        char id[100];
        id[0] = 0;
        Forbid();
        l = (struct Library *)FindName(&SysBase->LibList, (STRPTR)names[i]);
        if (l) sprintf(id, "%d.%d  %.70s", l->lib_Version, l->lib_Revision, l->lib_IdString ? (char *)l->lib_IdString : "");
        Permit();
        id[strcspn(id, "\r\n")] = 0;
        out("%-22s %s\n", names[i], l ? id : "not loaded");
    }
}

int main(int argc, char **argv)
{
    static const int depths[] = { 8, 16, 24 };
    static UWORD nopens[] = { (UWORD)~0 };
    struct Screen *s;
    int i, wbonly = argc > 1 && (!strcmp(argv[1], "WB") || !strcmp(argv[1], "wb"));

    IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 39);
    GfxBase = (struct GfxBase *)OpenLibrary("graphics.library", 39);
    CyberGfxBase = OpenLibrary("cybergraphics.library", 40);
    pat = AllocMem(1024, MEMF_CHIP);
    pix = AllocMem((ULONG)W * MAXH * 3, MEMF_ANY);
    if (!IntuitionBase || !GfxBase || !CyberGfxBase || !pat || !pix) {
        printf("zzpattern needs OS 3.0, Picasso96 or CyberGraphX, and about 130 KB of memory\n");
        errors = 1; goto end;
    }
    logf = fopen("zzpattern.txt", "w");
    /* every row is different, and row n differs from row n + 128, n + 256 */
    for (i = 0; i < 512; i++) pat[i] = (UWORD)(((ULONG)i * 40503UL + 0x1357) & 0xffff);

    out("zzpattern 1.0 (27.12.2026): fill patterns, drawn and read back\n");
    card_info();

    s = LockPubScreen(NULL);
    if (s) { test_screen(s, "Workbench", 0); UnlockPubScreen(NULL, s); }
    for (i = 0; i < 3 && !wbonly; i++) {
        char name[32];
        ULONG id = BestCModeIDTags(CYBRBIDTG_NominalWidth, 640, CYBRBIDTG_NominalHeight, 480, CYBRBIDTG_Depth, depths[i], TAG_DONE);
        sprintf(name, "Own screen, %d bit", depths[i]);
        if (id == INVALID_ID) { out("\n%s: no such screen mode, skipped\n", name); continue; }
        s = OpenScreenTags(NULL, SA_DisplayID, id, SA_Width, 640, SA_Height, 480, SA_Depth, depths[i], SA_Pens, (ULONG)nopens,
                           SA_Title, (ULONG)"zzpattern", SA_Type, CUSTOMSCREEN, TAG_DONE);
        if (!s) { out("\n%s: cannot open the screen, skipped\n", name); continue; }
        test_screen(s, name, 1);
        CloseScreen(s);
    }
    out("\n%s: %d of %d tests with errors\n", !tests ? "NOTHING TESTED" : errors ? "ERRORS" : "ALL OK", errors, tests);
end:
    if (logf) fclose(logf);
    if (pix) FreeMem(pix, (ULONG)W * MAXH * 3);
    if (pat) FreeMem(pat, 1024);
    if (CyberGfxBase) CloseLibrary(CyberGfxBase);
    if (GfxBase) CloseLibrary((struct Library *)GfxBase);
    if (IntuitionBase) CloseLibrary((struct Library *)IntuitionBase);
    return errors || !tests ? 5 : 0;
}
