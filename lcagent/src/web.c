/*
 * Web - a thin web browser for a 68k Macintosh running System 7 with MacTCP.
 * A gateway on another computer runs a real browser engine; this program shows
 * the visible part of the page as a picture and sends back clicks, typing and
 * scrolling. The gateway address is in the 'STR ' resource 128.
 *
 * Live version: ONE connection stays open. The gateway sends a frame whenever the page's
 * picture changes, holding only the rectangles that differ; this program unpacks them
 * (68020 assembly, webfast.c), copies them into its picture and straight into screen memory,
 * and acknowledges, which lets the next frame come. Scrolling moves the picture here at
 * once; the gateway then sends only the rows that came into view.
 *
 * To the gateway, one line each: HELLO w h, GO text, CLICK x y, KEY chars, SCROLL dy (already
 * done here), BACK, FORWARD, RELOAD, STOP, ZOOM n, ACK frame.
 * From the gateway: 'W' 'F' frame, scroll position, page height (32-bit each), flags (8-bit:
 * 1 = loading, 2 = a text field has the focus), SCROLL lines taken into account (16-bit),
 * rectangles (16-bit), unpacked and packed lengths (32-bit), then x, y, width, height (16-bit)
 * per rectangle, then their pixels as one LZ4 block; and 'W' 'T' address length, title
 * length (8-bit), address, title.
 */
#include <Multiverse.h>
#include <string.h>
#include "web_icons.h"
#include "webfast.h"

#define GATEWAY_PORT 6802
#define DEFAULT_HOST "10.0.0.110"
#define RCV_BUF_SIZE 49152L
#define BAR_HEIGHT 25
#define BUTTONS 7
#define SCROLL_UNIT 15
#define TMP_SLACK 4096L
#define MAX_RECTS 200
#define RETRY_TICKS 180

enum { mApple = 128, mFile = 129, mEdit = 130 };

static WindowPtr gWin;
static TEHandle gURL;
static ControlHandle gScroll;
static Rect gBtn[BUTTONS];            /* Back, Forward, Reload, Stop, Home, zoom out, zoom in */
static Rect gUrlRect, gPageRect;
static Boolean gQuit, gUrlFocus, gHaveFrame;
static Boolean gEditing;         /* a text field on the page has the focus */
static Boolean gSameColours;     /* the screen uses the picture's colours: bytes can be copied as they are */

static Ptr gBuf;                 /* the page picture: 3 x gH rows of gW bytes, of which gH are shown */
static long gView;               /* the first row shown; the rows above and below it are read ahead */
static unsigned long gMovedTick; /* when the picture last moved */
static Ptr gTmp;                 /* an arriving frame: packed at the end, unpacked at the start */
static PixMap gPix;
static short gW, gH;
static long gScrollY, gPageH;
static short gRects[MAX_RECTS][4];

/* Scrolls done here that the gateway may not have taken into account yet. */
static unsigned short gScrolls;
static long gScrollBy[32];

static char gOut[1024];          /* lines waiting to be sent */
static short gOutLen;

static short gDrv;
static StreamPtr gStream;
static TCPiopb gPB, gRcvPB;
static unsigned long gHost;
static unsigned char gIn[4096];
static short gInPos, gInLen;
static Boolean gConnected, gPending, gNetFail, gInMessage;
static unsigned long gRetryTick;

/* ---------- helpers ---------- */

static unsigned long parse_ip(const char *s)
{
    unsigned long ip = 0, part = 0;
    int dots = 0;
    for (; *s; s++) {
        if (*s >= '0' && *s <= '9') part = part * 10 + (unsigned long)(*s - '0');
        else if (*s == '.') { ip = (ip << 8) | (part & 255); part = 0; dots++; }
        else break;
    }
    ip = (ip << 8) | (part & 255);
    return dots == 3 ? ip : 0;
}

static char *fmt_num(char *p, long v)
{
    char tmp[12];
    int i = 0;
    unsigned long u = (unsigned long)(v < 0 ? -v : v);
    if (v < 0) *p++ = '-';
    do { tmp[i++] = (char)('0' + u % 10); u /= 10; } while (u);
    while (i) *p++ = tmp[--i];
    *p = 0;
    return p;
}

static void set_title(const char *text, short len)
{
    Str255 t;
    if (len > 60) len = 60;
    if (len <= 0) { text = "Web"; len = 3; }
    t[0] = (unsigned char)len;
    memcpy(t + 1, text, (size_t)len);
    SetWTitle(gWin, t);
}

static void net_flush(void);

/* Adds a line for the gateway; it leaves at the next turn of the main loop. */
static void queue_line(const char *text)
{
    short len = (short)strlen(text);
    if (gConnected && gOutLen + len + 1 > (short)sizeof gOut) net_flush();
    if (!gConnected || gOutLen + len + 1 > (short)sizeof gOut) return;
    memcpy(gOut + gOutLen, text, (size_t)len);
    gOutLen = (short)(gOutLen + len);
    gOut[gOutLen++] = '\n';
}

static void queue_cmd(const char *name, long value, Boolean withValue)
{
    char line[64], *p;
    strcpy(line, name);
    if (withValue) {
        p = line + strlen(line);
        *p++ = ' ';
        fmt_num(p, value);
    }
    queue_line(line);
}

/* TextEdit's private scrap lives in low memory: handle at 0x0AB4, length at 0x0AB0. */
static void te_to_scrap(void)
{
    Handle h = *(Handle *)0x0AB4;
    long len = *(unsigned short *)0x0AB0;
    if (!h) return;
    HLock(h);
    PutScrap(len, 0x54455854L, *h);
    HUnlock(h);
}

static void te_from_scrap(void)
{
    long offset = 0;
    long len = GetScrap(*(Handle *)0x0AB4, 0x54455854L, &offset);
    if (len >= 0) *(unsigned short *)0x0AB0 = (unsigned short)len;
}

/* ---------- drawing ---------- */

/* Copies part of the picture to the window. When the window is in front, whole, and the
   screen uses the same colours, the bytes go straight into screen memory. */
static void draw_part(short x, short y, short w, short h)
{
    Rect src, dst;
    GDHandle gd;
    RgnHandle vis = gWin->visRgn;
    if (!gHaveFrame || w <= 0 || h <= 0) return;
    gd = GetMainDevice();
    if (gSameColours && gd && FrontWindow() == gWin && (**vis).rgnSize == 10 &&
        (**vis).rgnBBox.left <= gPageRect.left && (**vis).rgnBBox.top <= gPageRect.top &&
        (**vis).rgnBBox.right >= gPageRect.right && (**vis).rgnBBox.bottom >= gPageRect.bottom) {
        PixMapHandle pm = (**gd).gdPMap;
        Point p;
        long rowBytes = (**pm).rowBytes & 0x3FFF;
        p.h = (short)(gPageRect.left + x);
        p.v = (short)(gPageRect.top + y);
        LocalToGlobal(&p);
        if (p.h >= (**pm).bounds.left && p.v >= (**pm).bounds.top &&
            p.h + w <= (**pm).bounds.right && p.v + h <= (**pm).bounds.bottom &&
            (**pm).pixelSize == 8 && (**(**pm).pmTable).ctSeed == (**gPix.pmTable).ctSeed) {
            Rect r;
            Point zero;
            Byte mode = 1;
            SetRect(&r, p.h, p.v, (short)(p.h + w), (short)(p.v + h));
            zero.h = 0; zero.v = 0;
            ShieldCursor(&r, zero);
            SwapMMUMode(&mode);
            copy_rows((unsigned char *)gBuf + (gView + y) * gW + x,
                      (unsigned char *)(**pm).baseAddr + (long)(p.v - (**pm).bounds.top) * rowBytes + (p.h - (**pm).bounds.left),
                      w, h, gW, rowBytes);
            SwapMMUMode(&mode);
            ShowCursor();
            return;
        }
    }
    SetRect(&src, x, y, (short)(x + w), (short)(y + h));
    dst = src;
    OffsetRect(&dst, gPageRect.left, gPageRect.top);
    CopyBits((BitMap *)&gPix, &gWin->portBits, &src, &dst, srcCopy, NULL);
}

static void draw_button(short i, Boolean pressed)
{
    BitMap bm;
    Rect src, dst;
    EraseRoundRect(&gBtn[i], 6, 6);
    FrameRoundRect(&gBtn[i], 6, 6);
    bm.baseAddr = (Ptr)gToolIcons[i];
    bm.rowBytes = 2;
    SetRect(&bm.bounds, 0, 0, 16, 16);
    src = bm.bounds;
    SetRect(&dst, gBtn[i].left + 3, gBtn[i].top + 2, gBtn[i].left + 19, gBtn[i].top + 18);
    CopyBits(&bm, &gWin->portBits, &src, &dst, srcCopy, NULL);
    if (pressed) InvertRoundRect(&gBtn[i], 6, 6);
}

/* Follows the mouse while it is held on a button; true if released inside. */
static Boolean track_button(short i)
{
    Boolean in = true, now;
    Point pt;
    draw_button(i, true);
    while (StillDown()) {
        GetMouse(&pt);
        now = PtInRect(pt, &gBtn[i]);
        if (now != in) { in = now; draw_button(i, in); }
    }
    if (in) draw_button(i, false);
    return in;
}

static void draw_window(void)
{
    short b;
    Rect r, src, dst;
    SetPort(gWin);
    r = gWin->portRect;
    r.bottom = (short)(gPageRect.top - 1);
    EraseRect(&r);
    r = gUrlRect;
    InsetRect(&r, -3, -2);
    FrameRect(&r);
    MoveTo(0, gPageRect.top - 1);
    LineTo(gWin->portRect.right, gPageRect.top - 1);
    TEUpdate(&gUrlRect, gURL);
    DrawControls(gWin);
    for (b = 0; b < BUTTONS; b++) draw_button(b, false);
    r = gWin->portRect;                         /* the strip under and beside the picture */
    r.top = gPageRect.bottom;
    r.right = (short)(r.right - 15);
    EraseRect(&r);
    r = gWin->portRect;
    r.top = gPageRect.top; r.left = gPageRect.right; r.right = (short)(r.right - 15);
    EraseRect(&r);
    if (gHaveFrame) {                           /* an update: only the uncovered part, so through QuickDraw */
        SetRect(&src, 0, 0, gW, gH);
        dst = gPageRect;
        CopyBits((BitMap *)&gPix, &gWin->portBits, &src, &dst, srcCopy, NULL);
    } else EraseRect(&gPageRect);
}

static void focus_url(Boolean on, Boolean selectAll)
{
    SetPort(gWin);
    if (on) {
        if (!gUrlFocus) TEActivate(gURL);
        if (selectAll) TESetSelect(0, 32767, gURL);
    } else if (gUrlFocus) {
        TESetSelect(0, 0, gURL);
        TEDeactivate(gURL);
    }
    gUrlFocus = on;
}

static void net_flush(void);

static void sync_scroll(void)
{
    long max = (gPageH - gH + SCROLL_UNIT - 1) / SCROLL_UNIT;
    long val = gScrollY / SCROLL_UNIT;
    if (max < 0) max = 0;
    if (max > 32000) max = 32000;
    if (val > max) val = max;
    SetControlMaximum(gScroll, (short)max);
    SetControlValue(gScroll, (short)val);
}

/* Shows the picture from row `view` of the buffer. While that stays inside the buffer nothing
   is copied: the rows read ahead are simply shown. Otherwise the contents move so that the
   shown part is in the middle again, and the rows that come in are blank. The gateway keeps
   the same buffer by the same rule, so it knows which rows are here. */
static void set_view(long view, Boolean centre)
{
    long total = 3L * gH, d;
    if (centre || view < 0 || view > 2L * gH) {
        d = view - gH;
        if (d >= total || d <= -total) memset(gBuf, 0, (size_t)(total * gW));
        else if (d > 0) {
            BlockMoveData(gBuf + d * gW, gBuf, (total - d) * gW);
            memset(gBuf + (total - d) * gW, 0, (size_t)(d * gW));
        } else {
            BlockMoveData(gBuf, gBuf - d * gW, (total + d) * gW);
            memset(gBuf, 0, (size_t)(-d * gW));
        }
        view = gH;
    }
    gView = view;
    gPix.baseAddr = gBuf + gView * gW;
}

/* Moves the picture by dy rows at once and tells the gateway, which then sends only the
   rows it has not sent yet. Steps are multiples of 3 rows: the page is reduced by an exact
   ratio, and rows moved by a multiple of 3 are the very same rows after the move. */
static void scroll_by(long dy)
{
    long max = gPageH - gH, to = gScrollY + dy, rows;
    if (!gHaveFrame || !gConnected) return;
    if (max < 0) max = 0;
    if (to > max) to = max;
    if (to < 0) to = 0;
    dy = to - gScrollY;
    dy -= dy % 3;
    if (dy == 0) return;
    (void)rows;
    set_view(gView + dy, false);
    gMovedTick = TickCount();
    gScrollY += dy;
    gScrolls++;
    gScrollBy[gScrolls & 31] = dy;
    queue_cmd("SCROLL", dy, true);
    net_flush();                               /* the gateway gets to work while the picture moves here */
    SetPort(gWin);
    draw_part(0, 0, gW, gH);
    sync_scroll();
}

static void service(void);

/* Draws the part of some rows that is on screen; rows read ahead are not. */
static void draw_rows(long x, long y, long w, long h)
{
    if (y < 0) { h += y; y = 0; }
    if (y + h > gH) h = gH - y;
    if (h > 0) draw_part((short)x, (short)y, (short)w, (short)h);
}

/* While an arrow or the grey part of the scroll bar is held: the picture moves at once and
   the rows that come into view arrive as the mouse is still down. */
static pascal void scroll_action(ControlHandle ctl, short part)
{
    (void)ctl;
    if (part == 20) scroll_by(-45L);
    else if (part == 21) scroll_by(45L);
    else if (part == 22) scroll_by(-(long)(gH - 30));
    else if (part == 23) scroll_by((long)(gH - 30));
    else return;
    service();
}

/* ---------- events ---------- */

static void do_menu(long choice);

/* Keys for the page leave at once; several typed in a row share one line. */
static void type_key(char ch)
{
    if (!gConnected) return;
    if (ch == '\n') ch = '\r';
    if (gOutLen >= 6 && gOutLen + 1 < (short)sizeof gOut && gOut[gOutLen - 1] == '\n') {
        short i = (short)(gOutLen - 2);
        while (i > 0 && gOut[i - 1] != '\n') i--;
        if (strncmp(gOut + i, "KEY ", 4) == 0) {
            gOut[gOutLen - 1] = ch;
            gOut[gOutLen++] = '\n';
            return;
        }
    }
    if (gOutLen + 6 < (short)sizeof gOut) {
        memcpy(gOut + gOutLen, "KEY ", 4);
        gOut[gOutLen + 4] = ch;
        gOut[gOutLen + 5] = '\n';
        gOutLen = (short)(gOutLen + 6);
    }
}

static void go_from_url(void)
{
    char line[400];
    long len = (**gURL).teLength;
    if (len <= 0) return;
    if (len > 380) len = 380;
    strcpy(line, "GO ");
    memcpy(line + 3, *(**gURL).hText, (size_t)len);
    line[3 + len] = 0;
    queue_line(line);
    focus_url(false, false);
}

static void handle_event(EventRecord *ev)
{
    WindowPtr w;
    short part;
    char ch;
    switch (ev->what) {
    case mouseDown:
        part = FindWindow(ev->where, &w);
        if (part == inMenuBar) do_menu(MenuSelect(ev->where));
        else if (part == inSysWindow) SystemClick(ev, w);
        else if (part == inDrag) DragWindow(w, ev->where, &qd.screenBits.bounds);
        else if (part == inGoAway) { if (TrackGoAway(w, ev->where)) gQuit = true; }
        else if (part == inContent) {
            if (w != FrontWindow()) SelectWindow(w);
            else {
                Point pt = ev->where;
                ControlHandle ctl;
                short cpart, which;
                SetPort(gWin);
                GlobalToLocal(&pt);
                cpart = FindControl(pt, gWin, &ctl);
                for (which = 0; which < BUTTONS; which++)
                    if (PtInRect(pt, &gBtn[which])) break;
                if (which < BUTTONS) {
                    if (track_button(which)) {
                        if (which == 0) queue_line("BACK");
                        else if (which == 1) queue_line("FORWARD");
                        else if (which == 2) queue_line("RELOAD");
                        else if (which == 3) queue_line("STOP");
                        else if (which == 4) queue_line("GO about:start");
                        else if (which == 5) queue_cmd("ZOOM", -1, true);
                        else if (which == 6) queue_cmd("ZOOM", 1, true);
                    }
                } else if (PtInRect(pt, &gUrlRect)) {
                    focus_url(true, false);
                    TEClick(pt, (ev->modifiers & shiftKey) != 0, gURL);
                } else if (PtInRect(pt, &gPageRect)) {
                    char line[40], *p;
                    focus_url(false, false);
                    strcpy(line, "CLICK ");
                    p = fmt_num(line + 6, pt.h - gPageRect.left);
                    *p++ = ' ';
                    fmt_num(p, pt.v - gPageRect.top);
                    queue_line(line);
                    net_flush();
                } else if (cpart && ctl == gScroll) {
                    short before = GetControlValue(ctl);
                    if (cpart == 129) TrackControl(ctl, pt, NULL);
                    else TrackControl(ctl, pt, (ControlActionUPP)scroll_action);
                    if (cpart == 129 && GetControlValue(ctl) != before)
                        scroll_by((long)GetControlValue(ctl) * SCROLL_UNIT - gScrollY);
                }
            }
        }
        break;
    case keyDown:
    case autoKey:
        ch = (char)(ev->message & charCodeMask);
        if (ev->modifiers & cmdKey) {
            if (ch == '.') queue_line("STOP");
            else if (ev->what == keyDown) do_menu(MenuKey(ch));
        } else if (ch == 0x0B) scroll_by(-(long)(gH - 30));                       /* page up */
        else if (ch == 0x0C) scroll_by((long)(gH - 30));                          /* page down */
        else if (gUrlFocus) {
            if (ch == '\r' || ch == 0x03) go_from_url();
            else { SetPort(gWin); if ((**gURL).teLength < 380 || ch == 0x08) TEKey(ch, gURL); }
        } else if (ch == 0x1E && !gEditing) scroll_by(-45L);                      /* up arrow */
        else if (ch == 0x1F && !gEditing) scroll_by(45L);                         /* down arrow */
        else if (ch == ' ' && (!gEditing || (ev->modifiers & optionKey)))
            scroll_by((ev->modifiers & shiftKey) ? -(long)(gH - 30) : (long)(gH - 30));
        else type_key(ch);
        break;
    case updateEvt:
        w = (WindowPtr)ev->message;
        BeginUpdate(w);
        if (w == gWin) draw_window();
        EndUpdate(w);
        break;
    case activateEvt:
        if ((WindowPtr)ev->message == gWin) {
            SetPort(gWin);
            if (gUrlFocus) { if (ev->modifiers & activeFlag) TEActivate(gURL); else TEDeactivate(gURL); }
            HiliteControl(gScroll, (ev->modifiers & activeFlag) ? 0 : 255);
        }
        break;
    default:
        break;
    }
}

static void do_menu(long choice)
{
    short menu = (short)(choice >> 16), item = (short)(choice & 0xFFFF);
    Str255 name;
    if (menu == mApple && item > 2) {
        GetMenuItemText(GetMenuHandle(mApple), item, name);
        OpenDeskAcc(name);
    } else if (menu == mFile) {
        if (item == 1) focus_url(true, true);
        else if (item == 2) queue_line("RELOAD");
        else if (item == 4) queue_line("BACK");
        else if (item == 5) queue_line("FORWARD");
        else if (item == 6) queue_line("GO about:start");
        else if (item == 8) queue_cmd("ZOOM", 1, true);
        else if (item == 9) queue_cmd("ZOOM", -1, true);
        else if (item == 11) gQuit = true;
    } else if (menu == mEdit) {
        SetPort(gWin);
        if (!SystemEdit(item - 1) && gUrlFocus) {
            if (item == 3) { TECut(gURL); ZeroScrap(); te_to_scrap(); }
            else if (item == 4) { TECopy(gURL); ZeroScrap(); te_to_scrap(); }
            else if (item == 5) { te_from_scrap(); TEPaste(gURL); }
            else if (item == 6) TEDelete(gURL);
        }
    }
    HiliteMenu(0);
}

static void pump(long sleep)
{
    EventRecord ev;
    if (WaitNextEvent(everyEvent, &ev, sleep, NULL)) handle_event(&ev);
    else if (gUrlFocus && FrontWindow() == gWin) { SetPort(gWin); TEIdle(gURL); }
}

/* ---------- network ---------- */

static OSErr tcp_call(TCPiopb *pb, short code, Boolean async)
{
    pb->ioCompletion = NULL;
    pb->ioCRefNum = gDrv;
    pb->csCode = code;
    pb->tcpStream = gStream;
    if (async) return PBControlAsync((ParmBlkPtr)pb);
    return PBControlSync((ParmBlkPtr)pb);
}

static OSErr net_open(void)
{
    Ptr rcv;
    OSErr err = OpenDriver("\p.IPP", &gDrv);
    if (err != noErr) return err;
    rcv = NewPtr(RCV_BUF_SIZE);
    if (!rcv) return memFullErr;
    memset(&gPB, 0, sizeof gPB);
    gPB.csParam.create.rcvBuff = rcv;
    gPB.csParam.create.rcvBuffLen = RCV_BUF_SIZE;
    gStream = NULL;
    err = tcp_call(&gPB, TCPCreate, false);
    if (err == noErr) gStream = gPB.tcpStream;
    return err;
}

static void net_drop(void)
{
    memset(&gPB, 0, sizeof gPB);
    tcp_call(&gPB, TCPAbort, false);          /* also ends a receive that is waiting */
    gConnected = false;
    gPending = false;
    gInPos = gInLen = 0;
    gOutLen = 0;
    gRetryTick = TickCount() + RETRY_TICKS;
}

static OSErr net_send(const char *data, unsigned short len)
{
    wdsEntry wds[2];
    wds[0].length = len;
    wds[0].ptr = (Ptr)data;
    wds[1].length = 0;
    wds[1].ptr = NULL;
    memset(&gPB, 0, sizeof gPB);
    gPB.csParam.send.ulpTimeoutValue = 20;
    gPB.csParam.send.ulpTimeoutAction = 1;
    gPB.csParam.send.validityFlags = 0xC0;
    gPB.csParam.send.pushFlag = 1;
    gPB.csParam.send.wdsPtr = (Ptr)wds;
    return tcp_call(&gPB, TCPSend, false);
}

static void net_flush(void)
{
    if (gConnected && gOutLen > 0) {
        short len = gOutLen;
        gOutLen = 0;
        if (net_send(gOut, (unsigned short)len) != noErr) gNetFail = true;
    }
}

static void net_connect(void)
{
    char line[40], *p;
    OSErr err;
    set_title("Connecting to the gateway", 25);
    memset(&gPB, 0, sizeof gPB);
    gPB.csParam.open.ulpTimeoutValue = 6;
    gPB.csParam.open.ulpTimeoutAction = 1;
    gPB.csParam.open.validityFlags = 0xC0;
    gPB.csParam.open.remoteHost = gHost;
    gPB.csParam.open.remotePort = GATEWAY_PORT;
    err = tcp_call(&gPB, TCPActiveOpen, false);
    if (err != noErr) {
        net_drop();
        set_title("Cannot reach the gateway on the other computer", 46);
        return;
    }
    gConnected = true;
    gNetFail = false;
    gPending = false;
    gInPos = gInLen = 0;
    gScrolls = 0;
    memset(gBuf, 0, (size_t)(3L * gW * gH));
    set_view(gH, false);
    strcpy(line, "HELLO ");
    p = fmt_num(line + 6, gW);
    *p++ = ' ';
    fmt_num(p, gH);
    queue_line(line);
    net_flush();
}

static void rcv_start(Ptr buf, unsigned short len)
{
    memset(&gRcvPB, 0, sizeof gRcvPB);
    gRcvPB.csParam.receive.rcvBuff = buf;
    gRcvPB.csParam.receive.rcvBuffLen = len;
    tcp_call(&gRcvPB, TCPRcv, true);
    gPending = true;
}

/* Waits for the receive under way; events keep being handled when the wait drags on. */
static Boolean rcv_wait(void)
{
    unsigned long next = TickCount() + 4, giveUp = TickCount() + 1800;
    while (gRcvPB.ioResult == 1) {
        if (gQuit || TickCount() > giveUp) { gNetFail = true; return false; }
        if (TickCount() >= next) { pump(0); next = TickCount() + 4; }
    }
    gPending = false;
    if (gRcvPB.ioResult != noErr) { gNetFail = true; return false; }
    return true;
}

/* True when bytes from the gateway are waiting; never blocks. */
static Boolean net_poll(void)
{
    if (gInPos < gInLen) return true;
    if (!gPending) rcv_start((Ptr)gIn, sizeof gIn);
    if (gRcvPB.ioResult == 1) return false;
    return true;
}

static Boolean net_fill(void)
{
    if (gNetFail) return false;
    if (!gPending) rcv_start((Ptr)gIn, sizeof gIn);
    if (!rcv_wait()) return false;
    gInPos = 0;
    gInLen = (short)gRcvPB.csParam.receive.rcvBuffLen;
    return gInLen > 0;
}

static unsigned char get_byte(void)
{
    if (gInPos >= gInLen && !net_fill()) return 0;
    return gIn[gInPos++];
}

/* Reads n bytes. What the small buffer already holds is copied; the rest is received
   straight into place. */
static void get_bytes(unsigned char *dst, long n)
{
    long have = gInLen - gInPos;
    if (have > n) have = n;
    if (have > 0) {
        BlockMoveData(gIn + gInPos, dst, have);
        gInPos = (short)(gInPos + have);
        dst += have;
        n -= have;
    }
    while (n > 0 && !gNetFail) {
        long got;
        rcv_start((Ptr)dst, (unsigned short)(n > 32000 ? 32000 : n));
        if (!rcv_wait()) return;
        got = gRcvPB.csParam.receive.rcvBuffLen;
        if (got <= 0) { gNetFail = true; return; }
        dst += got;
        n -= got;
    }
}

static long get_num(short bytes)
{
    long v = 0;
    while (bytes--) v = (v << 8) | get_byte();
    return v;
}

/* Takes one message from the gateway and acts on it. */
static void read_message(void)
{
    unsigned char a = get_byte(), b = get_byte();
    if (gNetFail) return;
    if (a == 'W' && b == 'T') {
        static char url[256], title[256];
        short urlLen = get_byte(), titleLen = get_byte();
        get_bytes((unsigned char *)url, urlLen);
        get_bytes((unsigned char *)title, titleLen);
        if (gNetFail) return;
        SetPort(gWin);
        if (!gUrlFocus) {
            TESetText(url, urlLen, gURL);
            EraseRect(&gUrlRect);
            TEUpdate(&gUrlRect, gURL);
        }
        set_title(title, titleLen);
    } else if (a == 'W' && b == 'F') {
        unsigned long seq = (unsigned long)get_num(4), t0 = TickCount(), tNet, tUnpack;
        long scrollY = get_num(4), pageH = get_num(4), rawLen, packedLen, shift = 0;
        short flags = get_byte(), i, nrect;
        unsigned short seen = (unsigned short)get_num(2), behind;
        unsigned char *from;
        char line[64];
        nrect = (short)get_num(2);
        rawLen = get_num(4);
        packedLen = get_num(4);
        if (gNetFail || nrect < 0 || nrect > MAX_RECTS || rawLen < 0 || rawLen > (long)gW * gH ||
            packedLen < 0 || packedLen > (long)gW * gH + TMP_SLACK / 2) { gNetFail = true; return; }
        for (i = 0; i < nrect; i++) {
            gRects[i][0] = (short)get_num(2); gRects[i][1] = (short)get_num(2);
            gRects[i][2] = (short)get_num(2); gRects[i][3] = (short)get_num(2);
        }
        from = (unsigned char *)gTmp + (long)gW * gH + TMP_SLACK - packedLen;
        get_bytes(from, packedLen);
        tNet = TickCount() - t0;
        if (gNetFail) return;
        /* Scrolls done here since the gateway made this frame: its rectangles are moved by as much. */
        behind = (unsigned short)(gScrolls - seen);
        if (behind > 30) { gNetFail = true; return; }
        while (behind) { shift += gScrollBy[(gScrolls - behind + 1) & 31]; behind--; }
        if (flags & 8) {
            /* A new page: the rows read ahead belong to the old one. Everything but what the
               gateway saw on screen when it made this frame is blanked. */
            long keep0 = gView - shift, keep1 = keep0 + gH, total = 3L * gH;
            if (keep0 < 0) keep0 = 0;
            if (keep1 > total) keep1 = total;
            if (keep1 <= keep0) memset(gBuf, 0, (size_t)(total * gW));
            else {
                memset(gBuf, 0, (size_t)(keep0 * gW));
                memset(gBuf + keep1 * gW, 0, (size_t)((total - keep1) * gW));
            }
        }
        if ((flags & 4) && shift == 0 && nrect > 0 && gRects[0][0] == 0 && gRects[0][2] == gW &&
            gView + gRects[0][1] >= 0 && (gView + gRects[0][1]) * gW + rawLen <= 3L * gW * gH && rawLen % gW == 0) {
            /* Whole rows that follow one another, and nothing has moved since: unpack them
               straight into the picture and draw them in one go. */
            unsigned char *to = (unsigned char *)gBuf + (gView + gRects[0][1]) * gW;
            if (!lz4_unpack(from, from + packedLen, to, to + rawLen)) { gNetFail = true; return; }
            tUnpack = TickCount() - t0 - tNet;
            gRects[0][3] = (short)(rawLen / gW);
            nrect = -1;
        } else {
            if (rawLen > 0 && !lz4_unpack(from, from + packedLen, (unsigned char *)gTmp, (unsigned char *)gTmp + rawLen)) {
                gNetFail = true;
                return;
            }
            tUnpack = TickCount() - t0 - tNet;
        }
        gHaveFrame = true;
        gEditing = (flags & 2) != 0;
        gPageH = pageH;
        gScrollY = scrollY + shift;
        SetPort(gWin);
        from = (unsigned char *)gTmp;
        if (nrect < 0) draw_rows(0, gRects[0][1], gW, gRects[0][3]);
        for (i = 0; i < nrect; i++) {
            long x = gRects[i][0], y = gRects[i][1], w = gRects[i][2], h = gRects[i][3], skip = 0;
            unsigned char *px = from;
            from += w * h;
            if (w <= 0 || h <= 0 || x < 0 || x + w > gW || y < -3L * gH || y > 3L * gH || h > 3L * gH ||
                from > (unsigned char *)gTmp + rawLen) { gNetFail = true; return; }
            y += gView - shift;                       /* now a row of the buffer */
            if (y < 0) { skip = -y; y = 0; }
            if (y + (h - skip) > 3L * gH) h = 3L * gH - y + skip;
            if (h - skip <= 0) continue;
            copy_rows(px + skip * w, (unsigned char *)gBuf + y * gW + x, w, h - skip, w, gW);
            draw_rows(x, y - gView, w, h - skip);
        }
        {
            /* The acknowledgement also says how many ticks went into receiving, unpacking
               and drawing: the gateway can log them when tuning. */
            char *q;
            strcpy(line, "ACK ");
            q = fmt_num(line + 4, (long)seq); *q++ = ' ';
            q = fmt_num(q, (long)tNet); *q++ = ' ';
            q = fmt_num(q, (long)tUnpack); *q++ = ' ';
            fmt_num(q, (long)(TickCount() - t0 - tNet - tUnpack));
        }
        queue_line(line);
        net_flush();
        sync_scroll();
        if (*(unsigned char *)0x17B & 2) {
            /* Caps Lock down: the title shows ticks spent receiving, unpacking and drawing,
               and the bytes received, for tuning. */
            char tt[60], *q;
            q = fmt_num(tt, (long)tNet); *q++ = ' ';
            q = fmt_num(q, (long)tUnpack); *q++ = ' ';
            q = fmt_num(q, (long)(TickCount() - t0 - tNet - tUnpack)); *q++ = ' ';
            q = fmt_num(q, packedLen);
            set_title(tt, (short)(q - tt));
        }
    } else gNetFail = true;
}

/* One turn of the conversation with the gateway: send what is waiting, take what has come. */
static void service(void)
{
    if (!gConnected || gInMessage) return;
    gInMessage = true;
    net_flush();
    if (!gNetFail && net_poll()) read_message();
    gInMessage = false;
}

/* ---------- main ---------- */

int main(void)
{
    MenuHandle m;
    Rect r, sb;
    StringHandle host;
    char hostText[64];

    MaxApplZone();
    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    m = NewMenu(mApple, "\p\024");
    AppendMenu(m, "\pWeb for Macintosh;(-");
    AppendResMenu(m, 0x44525652L);
    InsertMenu(m, 0);
    m = NewMenu(mFile, "\pFile");
    AppendMenu(m, "\pOpen Location/L;Reload/R;(-;Back/[;Forward/];Start Page/H;(-;Zoom In/=;Zoom Out/-;(-;Quit/Q");
    InsertMenu(m, 0);
    m = NewMenu(mEdit, "\pEdit");
    AppendMenu(m, "\pUndo/Z;(-;Cut/X;Copy/C;Paste/V;Clear");
    InsertMenu(m, 0);
    DrawMenuBar();

    r = qd.screenBits.bounds;
    r.top += 40; r.left += 1; r.right -= 1; r.bottom -= 2;
    gWin = NewCWindow(NULL, &r, "\pWeb", true, noGrowDocProc, (WindowPtr)-1, true, 0);
    SetPort(gWin);
    TextFont(3);
    TextSize(9);

    /* Multiples of 12 and 3, as the gateway wants them (it reduces the page by an exact ratio). */
    gW = (short)((gWin->portRect.right - 15) / 12 * 12);
    gH = (short)((gWin->portRect.bottom - BAR_HEIGHT) / 3 * 3);
    if (gW > 504) gW = 504;
    if (gH > 342) gH = 342;
    SetRect(&gPageRect, 0, BAR_HEIGHT, gW, BAR_HEIGHT + gH);
    {
        short i, x = 4;
        for (i = 0; i < BUTTONS; i++) {
            SetRect(&gBtn[i], x, 2, x + 22, 22);
            x = (short)(x + ((i == 1 || i == 4) ? 29 : 24));     /* small gaps between groups */
        }
        SetRect(&gUrlRect, x + 6, 6, gWin->portRect.right - 6, 6 + 13);
    }
    r = gUrlRect;
    r.right = 3000;                           /* one long line, no wrapping */
    gURL = TENew(&r, &gUrlRect);
    (**gURL).crOnly = -1;
    TEAutoView(true, gURL);

    sb = gWin->portRect;
    sb.left = (short)(sb.right - 15);
    sb.right = (short)(sb.right + 1);
    sb.top = (short)(BAR_HEIGHT - 1);
    sb.bottom = (short)(sb.bottom + 1);
    gScroll = NewControl(gWin, &sb, "\p", true, 0, 0, 0, scrollBarProc, 0);

    gBuf = NewPtrClear(3L * gW * gH);
    gTmp = NewPtrClear((long)gW * gH + TMP_SLACK + 16);    /* 16 blank bytes end a damaged block */
    if (!gTmp) gBuf = NULL;
    memset(&gPix, 0, sizeof gPix);
    gView = gH;
    gPix.baseAddr = gBuf + gView * gW;
    gPix.rowBytes = (short)(gW | 0x8000);
    SetRect(&gPix.bounds, 0, 0, gW, gH);
    gPix.hRes = 0x00480000L;
    gPix.vRes = 0x00480000L;
    gPix.pixelSize = 8;
    gPix.cmpCount = 1;
    gPix.cmpSize = 8;
    gPix.pmTable = GetCTable(72);             /* standard 8-bit system colours */
    {
        /* When the screen uses exactly these colours, share its seed so that CopyBits
           copies bytes straight across instead of translating every pixel. */
        GDHandle gd = GetMainDevice();
        CTabHandle scr = gd ? (**(**gd).gdPMap).pmTable : NULL;
        CTabHandle own = gPix.pmTable;
        if (scr && own && (**(**gd).gdPMap).pixelSize == 8 && (**scr).ctSize == 255 && (**own).ctSize == 255) {
            short i;
            Boolean same = true;
            for (i = 0; i < 256 && same; i++) {
                RGBColor a = (**scr).ctTable[i].rgb, b = (**own).ctTable[i].rgb;
                if (a.red != b.red || a.green != b.green || a.blue != b.blue) same = false;
            }
            if (same) { (**own).ctSeed = (**scr).ctSeed; gSameColours = true; }
        }
    }

    strcpy(hostText, DEFAULT_HOST);
    host = GetString(128);
    if (host && (*host)[0] > 6 && (*host)[0] < 60) {
        memcpy(hostText, *host + 1, (*host)[0]);
        hostText[(*host)[0]] = 0;
    }
    gHost = parse_ip(hostText);

    draw_window();
    if (!gBuf) set_title("Not enough memory", 17);
    else if (net_open() != noErr) { set_title("MacTCP could not be opened", 26); gBuf = NULL; }

    while (!gQuit) {
        pump(gConnected ? 0 : 10);
        if (!gBuf) continue;
        if (!gConnected) {
            if (TickCount() >= gRetryTick) net_connect();
            continue;
        }
        service();
        if (gView != gH && !Button() && TickCount() - gMovedTick > 30) {
            /* Scrolling has stopped: put the shown part back in the middle, so that there
               is as much read ahead above as below. The gateway does the same. */
            set_view(gView, true);
            gScrolls++;
            gScrollBy[gScrolls & 31] = 0;
            queue_line("CENTER");
        }
        if (gNetFail) {
            net_drop();
            set_title("Connection to the gateway lost", 30);
        }
    }
    if (gStream) {
        memset(&gPB, 0, sizeof gPB);
        tcp_call(&gPB, TCPRelease, false);
    }
    return 0;
}
