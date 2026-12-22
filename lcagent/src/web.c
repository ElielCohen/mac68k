/*
 * Web - a thin web browser for a 68k Macintosh running System 7 with MacTCP.
 * A gateway on another computer runs a real browser engine; this program shows
 * the visible part of the page as a picture and sends back clicks, typing and
 * scrolling. The gateway address is in the 'STR ' resource 128.
 *
 * One command per connection: "<width> <height> <last frame number> <COMMAND> [arguments]\n".
 * The reply is one frame: 'W' 'E', width, height (16-bit), scroll position and
 * page height (32-bit), url length and title length (16-bit), rows to move the old
 * picture by (16-bit), frame number (32-bit), flags (8-bit: 1 = come back for more,
 * 2 = a text field has the focus), the packed length (32-bit), url, title, then one byte per row (1 = changed), then the changed
 * rows together as one LZ4 block, in the standard 8-bit system colours.
 */
#include <Multiverse.h>
#include <string.h>
#include "web_icons.h"

#define GATEWAY_PORT 6802
#define DEFAULT_HOST "10.0.0.110"
#define RCV_BUF_SIZE 16384L
#define BAR_HEIGHT 25
#define BUTTONS 7
#define SCROLL_UNIT 16
#define TMP_SLACK 4096L

enum { mApple = 128, mFile = 129, mEdit = 130 };

static WindowPtr gWin;
static TEHandle gURL;
static ControlHandle gScroll;
static Rect gBtn[BUTTONS];            /* Back, Forward, Reload, Stop, Home, zoom out, zoom in */
static Rect gUrlRect, gPageRect;
static Boolean gQuit, gBusy, gCancel, gUrlFocus, gHaveFrame, gCmdPending;
static char gCmd[400];

static Ptr gBuf;                 /* the page picture, gW x gH bytes */
static Ptr gTmp;                 /* changed rows of an arriving frame, same size */
static unsigned char gFlags[344];
static Boolean gEditing;         /* a text field on the page has the focus */
static Ptr gNext;                /* read-ahead: the screen one page further down */
static unsigned long gNextSeq;   /* its frame number, 0 if none */
static unsigned long gNextBase;  /* the frame it was fetched for */
static long gNextScroll;
static unsigned long gPeekTick;  /* when to fetch the read-ahead */
static PixMap gPix;
static short gW, gH;
static long gScrollY, gPageH;
static unsigned long gSeq;       /* number of the complete frame held in gBuf, 0 if none */
static unsigned long gPollTick;  /* when to ask the gateway for an updated frame */
static short gPolls;

static char gType[200];          /* keys typed into the page, sent in batches */
static short gTypeLen;
static unsigned long gTypeTick;

static short gDrv;
static StreamPtr gStream;
static TCPiopb gPB, gRcvPB;
static unsigned long gHost;
static unsigned char gIn[8192];
static short gInPos, gInLen;
static Boolean gNetFail;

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

static void queue_cmd(const char *name, long value, Boolean withValue)
{
    char *p;
    strcpy(gCmd, name);
    if (withValue) {
        p = gCmd + strlen(gCmd);
        *p++ = ' ';
        fmt_num(p, value);
    }
    gCmdPending = true;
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

static void draw_page(short fromRow, short toRow)
{
    Rect src, dst;
    if (!gHaveFrame || toRow <= fromRow) return;
    SetRect(&src, 0, fromRow, gW, toRow);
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
    Rect r;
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
    if (gHaveFrame) draw_page(0, gH);
    else EraseRect(&gPageRect);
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

static pascal void scroll_action(ControlHandle ctl, short part)
{
    short page = (short)((gH - 32) / SCROLL_UNIT);
    short v = GetControlValue(ctl);
    if (part == 20) v = (short)(v - 3);
    else if (part == 21) v = (short)(v + 3);
    else if (part == 22) v = (short)(v - page);
    else if (part == 23) v = (short)(v + page);
    else return;
    SetControlValue(ctl, v);
}

/* ---------- events ---------- */

static void do_menu(long choice);

static void type_key(char ch)
{
    if (gTypeLen < (short)sizeof gType - 1) gType[gTypeLen++] = ch;
    gTypeTick = (ch == '\r' || ch == 0x03 || ch == '\t') ? 0 : TickCount();
}

static void go_from_url(void)
{
    long len = (**gURL).teLength;
    if (len <= 0) return;
    if (len > 380) len = 380;
    strcpy(gCmd, "GO ");
    memcpy(gCmd + 3, *(**gURL).hText, (size_t)len);
    gCmd[3 + len] = 0;
    gCmdPending = true;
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
                short cpart;
                SetPort(gWin);
                GlobalToLocal(&pt);
                short which;
                cpart = FindControl(pt, gWin, &ctl);
                for (which = 0; which < BUTTONS; which++)
                    if (PtInRect(pt, &gBtn[which])) break;
                if (which < BUTTONS) {
                    if (track_button(which)) {
                        if (which == 0) queue_cmd("BACK", 0, false);
                        else if (which == 1) queue_cmd("FORWARD", 0, false);
                        else if (which == 2) queue_cmd("RELOAD", 0, false);
                        else if (which == 3) gCancel = true;
                        else if (which == 4) queue_cmd("GO about:start", 0, false);
                        else if (which == 5) queue_cmd("ZOOM", -1, true);
                        else if (which == 6) queue_cmd("ZOOM", 1, true);
                    }
                } else if (PtInRect(pt, &gUrlRect)) {
                    focus_url(true, false);
                    TEClick(pt, (ev->modifiers & shiftKey) != 0, gURL);
                } else if (PtInRect(pt, &gPageRect)) {
                    char *p;
                    focus_url(false, false);
                    strcpy(gCmd, "CLICK ");
                    p = fmt_num(gCmd + 6, pt.h - gPageRect.left);
                    *p++ = ' ';
                    fmt_num(p, pt.v - gPageRect.top);
                    gCmdPending = true;
                } else if (cpart && ctl == gScroll) {
                    short before = GetControlValue(ctl);
                    if (cpart == 129) TrackControl(ctl, pt, NULL);
                    else TrackControl(ctl, pt, (ControlActionUPP)scroll_action);
                    if (GetControlValue(ctl) != before)
                        queue_cmd("SCROLLTO", (long)GetControlValue(ctl) * SCROLL_UNIT, true);
                }
            }
        }
        break;
    case keyDown:
    case autoKey:
        ch = (char)(ev->message & charCodeMask);
        if (ev->modifiers & cmdKey) {
            if (ch == '.') gCancel = true;
            else if (ev->what == keyDown) do_menu(MenuKey(ch));
        } else if (ch == 0x0B) queue_cmd("SCROLL", -(long)(gH - 32), true);       /* page up */
        else if (ch == 0x0C) queue_cmd("SCROLL", (long)(gH - 32), true);          /* page down */
        else if (gUrlFocus) {
            if (ch == '\r' || ch == 0x03) go_from_url();
            else { SetPort(gWin); if ((**gURL).teLength < 380 || ch == 0x08) TEKey(ch, gURL); }
        } else if (ch == 0x1E) queue_cmd("SCROLL", -64L, true);                   /* up arrow */
        else if (ch == 0x1F) queue_cmd("SCROLL", 64L, true);                      /* down arrow */
        else if (ch == ' ' && gTypeLen == 0 && (!gEditing || (ev->modifiers & optionKey)))
            queue_cmd("SCROLL", (ev->modifiers & shiftKey) ? -(long)(gH - 32) : (long)(gH - 32), true);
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
        else if (item == 2) queue_cmd("RELOAD", 0, false);
        else if (item == 4) queue_cmd("BACK", 0, false);
        else if (item == 5) queue_cmd("FORWARD", 0, false);
        else if (item == 6) queue_cmd("GO about:start", 0, false);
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

static void net_abort(void)
{
    memset(&gPB, 0, sizeof gPB);
    tcp_call(&gPB, TCPAbort, false);
}

static OSErr net_send(const char *data, unsigned short len)
{
    wdsEntry wds[2];
    wds[0].length = len;
    wds[0].ptr = (Ptr)data;
    wds[1].length = 0;
    wds[1].ptr = NULL;
    memset(&gPB, 0, sizeof gPB);
    gPB.csParam.send.ulpTimeoutValue = 30;
    gPB.csParam.send.ulpTimeoutAction = 1;
    gPB.csParam.send.validityFlags = 0xC0;
    gPB.csParam.send.pushFlag = 1;
    gPB.csParam.send.wdsPtr = (Ptr)wds;
    return tcp_call(&gPB, TCPSend, false);
}

/* Refills the input buffer; events keep being handled while waiting. */
static Boolean net_fill(void)
{
    if (gNetFail) return false;
    memset(&gRcvPB, 0, sizeof gRcvPB);
    gRcvPB.csParam.receive.rcvBuff = (Ptr)gIn;
    gRcvPB.csParam.receive.rcvBuffLen = sizeof gIn;
    tcp_call(&gRcvPB, TCPRcv, true);
    {
        /* Data usually arrives within a moment: watch for it closely, and hand time to
           the rest of the system only when the wait drags on. */
        unsigned long next = TickCount() + 6;
        while (gRcvPB.ioResult == 1 && !gCancel && !gQuit) {
            if (TickCount() >= next) { pump(0); next = TickCount() + 6; }
        }
    }
    if (gRcvPB.ioResult != noErr) { gNetFail = true; return false; }
    gInPos = 0;
    gInLen = (short)gRcvPB.csParam.receive.rcvBuffLen;
    return gInLen > 0;
}

static unsigned char get_byte(void)
{
    if (gInPos >= gInLen && !net_fill()) return 0;
    return gIn[gInPos++];
}

static void get_bytes(unsigned char *dst, long n)
{
    while (n > 0) {
        long have = gInLen - gInPos;
        if (have <= 0) { if (!net_fill()) return; continue; }
        if (have > n) have = n;
        BlockMoveData(gIn + gInPos, dst, have);
        gInPos = (short)(gInPos + have);
        dst += have;
        n -= have;
    }
}

static long get_num(short bytes)
{
    long v = 0;
    while (bytes--) v = (v << 8) | get_byte();
    return v;
}

/* Unpacks one LZ4 block. Kept free of anything but the copying itself: on this
   processor every extra step per sequence shows. */
static Boolean lz4_unpack(register unsigned char *ip, unsigned char *iend,
                          register unsigned char *op, unsigned char *oend)
{
    register unsigned char *src;
    register unsigned long len;
    register unsigned short token, b;
    unsigned char *obase = op;

    for (;;) {
        token = *ip++;
        len = token >> 4;
        if (len) {
            if (len == 15) do { b = *ip++; len += b; } while (b == 255);
            if (len > (unsigned long)(oend - op)) return false;
            while (len >= 4) { *(unsigned long *)op = *(unsigned long *)ip; op += 4; ip += 4; len -= 4; }
            while (len) { *op++ = *ip++; len--; }
        }
        if (op >= oend) return true;
        if (ip >= iend) return false;
        b = *ip++;
        b = (unsigned short)(b | (*ip++ << 8));
        len = token & 15;
        if (len == 15) { register unsigned short c; do { c = *ip++; len += c; } while (c == 255); }
        len += 4;
        src = op - b;
        if (b == 0 || src < obase || len > (unsigned long)(oend - op)) return false;
        if (b >= 4) {
            while (len >= 4) { *(unsigned long *)op = *(unsigned long *)src; op += 4; src += 4; len -= 4; }
            while (len) { *op++ = *src++; len--; }
        } else if (b == 1) {
            register unsigned long v = *src;
            v |= v << 8;
            v |= v << 16;
            while (len >= 4) { *(unsigned long *)op = v; op += 4; len -= 4; }
            while (len) { *op++ = (unsigned char)v; len--; }
        } else do { *op++ = *src++; } while (--len);
    }
}

/* Sends one command and shows the frame that comes back. */
enum { kNormal = 0, kQuiet = 1, kPeek = 2 };

static void request(const char *cmd, short mode)
{
    Boolean quiet = mode != kNormal, peek = mode == kPeek;
    long scrollY, pageH;
    Ptr target = peek ? gNext : gBuf;
    char line[440], text[256], *p;
    short w, h, urlLen, titleLen, row, shift;
    unsigned long newSeq;
    Boolean more;
    long packedLen;
    unsigned long tStart = TickCount(), tNet = 0, tUnpack = 0, tDraw;
    OSErr err;

    gPollTick = 0;
    gPeekTick = 0;
    if (!gStream) { set_title("MacTCP is not available", 23); return; }
    p = fmt_num(line, gW);
    *p++ = ' ';
    p = fmt_num(p, gH);
    *p++ = ' ';
    p = fmt_num(p, (long)gSeq);
    *p++ = ' ';
    strcpy(p, cmd);
    p += strlen(p);
    *p++ = '\n';

    if (!quiet) SetCursor(*GetCursor(watchCursor));
    memset(&gPB, 0, sizeof gPB);
    gPB.csParam.open.ulpTimeoutValue = 15;
    gPB.csParam.open.ulpTimeoutAction = 1;
    gPB.csParam.open.validityFlags = 0xC0;
    gPB.csParam.open.remoteHost = gHost;
    gPB.csParam.open.remotePort = GATEWAY_PORT;
    err = tcp_call(&gPB, TCPActiveOpen, false);
    if (err == noErr) err = net_send(line, (unsigned short)(p - line));
    if (err != noErr) {
        net_abort();
        InitCursor();
        set_title("Cannot reach the gateway on the other computer", 46);
        return;
    }
    gInPos = gInLen = 0;
    gNetFail = false;
    if (get_byte() != 'W' || get_byte() != 'E') gNetFail = true;
    w = (short)get_num(2);
    h = (short)get_num(2);
    scrollY = get_num(4);
    pageH = get_num(4);
    urlLen = (short)get_num(2);
    titleLen = (short)get_num(2);
    shift = (short)get_num(2);
    newSeq = (unsigned long)get_num(4);
    row = get_byte();
    more = (row & 1) != 0;
    if (!peek) gEditing = (row & 2) != 0;
    packedLen = get_num(4);
    if (shift <= -gH || shift >= gH) gNetFail = true;
    if (gNetFail || w != gW || h != gH || urlLen < 0 || urlLen > 255 || titleLen < 0 || titleLen > 255) {
        net_abort();
        InitCursor();
        if (!gCancel && !peek) set_title("No answer from the gateway", 26);
        return;
    }
    if (peek && (newSeq == 0 || packedLen <= 0)) { net_abort(); return; }   /* nothing further down */
    get_bytes((unsigned char *)text, urlLen);
    SetPort(gWin);
    if (!gUrlFocus && !gNetFail && !peek) {
        TESetText(text, urlLen, gURL);
        EraseRect(&gUrlRect);
        TEUpdate(&gUrlRect, gURL);
    }
    get_bytes((unsigned char *)text, titleLen);
    if (!gNetFail && !peek) set_title(text, titleLen);

    if (peek) shift = 0;
    else {
        gScrollY = scrollY;
        gPageH = pageH;
        gHaveFrame = true;
        gSeq = 0;                              /* the picture is in flux until complete */
    }
    if (shift > 0)
        memmove(gBuf, gBuf + (long)shift * gW, (size_t)((long)(gH - shift) * gW));
    else if (shift < 0)
        memmove(gBuf + (long)(-shift) * gW, gBuf, (size_t)((long)(gH + shift) * gW));
    get_bytes(gFlags, gH);
    {
        long total = 0;
        short first = -1, last = -1;
        for (row = 0; row < gH; row++)
            if (gFlags[row]) { total += gW; if (first < 0) first = row; last = row; }
        if (total > 0 && !gNetFail) {
            /* The changed rows arrive as one LZ4 block. It is read into the end of gTmp
               and unpacked towards its start, which is safe with the slack it has. */
            unsigned char *packed = (unsigned char *)gTmp + (long)gW * gH + TMP_SLACK - packedLen;
            if (packedLen <= 0 || packedLen > (long)gW * gH + TMP_SLACK / 2) gNetFail = true;
            else {
                tUnpack = TickCount();
                get_bytes(packed, packedLen);
                tNet = TickCount() - tUnpack;
                tUnpack = TickCount();
                if (peek && !gNetFail) {
                    /* Unpacking takes most of a second: give way if the user has acted. */
                    EventRecord ev;
                    if (EventAvail(mDownMask | keyDownMask | autoKeyMask, &ev)) { net_abort(); return; }
                }
                if (gNetFail || !lz4_unpack(packed, packed + packedLen, (unsigned char *)gTmp,
                                            (unsigned char *)gTmp + total)) gNetFail = true;
                else {
                    unsigned char *from = (unsigned char *)gTmp;
                    for (row = first; row <= last; row++)
                        if (gFlags[row]) {
                            BlockMoveData(from, target + (long)row * gW, gW);
                            from += gW;
                        }
                }
                tUnpack = TickCount() - tUnpack;
            }
        }
        if (peek) {
            net_abort();
            if (!gNetFail && total == (long)gW * gH) {
                gNextSeq = newSeq;
                gNextBase = gSeq;
                gNextScroll = scrollY;
            }
            return;
        }
        SetPort(gWin);
        tDraw = TickCount();
        if (!gNetFail) {
            if (shift != 0) draw_page(0, gH);
            else if (first >= 0) draw_page(first, (short)(last + 1));
        }
        if (!gNetFail && !quiet && (*(unsigned char *)0x17B & 2)) {
            /* Caps Lock down: the title shows ticks spent in total, receiving,
               unpacking and drawing, for tuning. */
            char tt[60], *q;
            q = fmt_num(tt, (long)(TickCount() - tStart)); *q++ = ' ';
            q = fmt_num(q, (long)tNet); *q++ = ' ';
            q = fmt_num(q, (long)tUnpack); *q++ = ' ';
            q = fmt_num(q, (long)(TickCount() - tDraw));
            set_title(tt, (short)(q - tt));
        }
    }
    net_abort();
    if (!gNetFail) {
        gSeq = newSeq;
        if (more && gPolls < 10) { gPolls++; gPollTick = TickCount() + 30; }
        else if (gNext && (gNextSeq == 0 || gNextBase != gSeq)) gPeekTick = TickCount() + 15;
    }
    sync_scroll();
    if (!quiet) InitCursor();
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

    gW = (short)((gWin->portRect.right - 15) & ~1);
    gH = (short)(gWin->portRect.bottom - BAR_HEIGHT);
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

    gBuf = NewPtrClear((long)gW * gH);
    gTmp = NewPtr((long)gW * gH + TMP_SLACK);
    if (!gTmp) gBuf = NULL;
    else gNext = NewPtr((long)gW * gH);       /* optional: without it there is no read-ahead */
    memset(&gPix, 0, sizeof gPix);
    gPix.baseAddr = gBuf;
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
            if (same) (**own).ctSeed = (**scr).ctSeed;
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
    else if (net_open() != noErr) set_title("MacTCP could not be opened", 26);
    else queue_cmd("FRAME", 0, false);

    while (!gQuit) {
        pump(gCmdPending || gTypeLen || gPollTick || gPeekTick ? 1 : 10);
        if (gBusy || !gBuf) continue;
        if (gTypeLen && (TickCount() - gTypeTick > 40 || gTypeLen > 150)) {
            char cmd[220];
            strcpy(cmd, "TYPE ");
            memcpy(cmd + 5, gType, (size_t)gTypeLen);
            cmd[5 + gTypeLen] = 0;
            gTypeLen = 0;
            gBusy = true;
            gPolls = 0;
            request(cmd, kQuiet);
            gBusy = false;
            gCancel = false;
        } else if (gCmdPending && !gTypeLen) {
            char cmd[400];
            strcpy(cmd, gCmd);
            gCmdPending = false;
            gBusy = true;
            gPolls = 0;
            {
                char page[24], *q;
                short mode = kNormal;
                strcpy(page, "SCROLL ");
                q = fmt_num(page + 7, (long)(gH - 32));
                if (gNext && gNextSeq && gNextBase == gSeq && gSeq && strcmp(cmd, page) == 0) {
                    /* The next screen is already here: show it now, then let the gateway
                       catch up and send whatever differs. */
                    Ptr swap = gBuf;
                    gBuf = gNext;
                    gNext = swap;
                    gPix.baseAddr = gBuf;
                    gScrollY = gNextScroll;
                    gSeq = gNextSeq;
                    gNextSeq = 0;
                    SetPort(gWin);
                    draw_page(0, gH);
                    sync_scroll();
                    mode = kQuiet;
                }
                request(cmd, mode);
            }
            gBusy = false;
            gCancel = false;
        } else if (gPollTick && TickCount() >= gPollTick) {
            gBusy = true;                      /* the page was still loading: fetch what changed */
            request("FRAME", kQuiet);
            gBusy = false;
            gCancel = false;
        } else if (gPeekTick && TickCount() >= gPeekTick) {
            char peekCmd[24];
            strcpy(peekCmd, "PEEK ");
            fmt_num(peekCmd + 5, (long)(gH - 32));
            gBusy = true;                      /* idle: fetch the next screen ahead of time */
            request(peekCmd, kPeek);
            gBusy = false;
            gCancel = false;
        }
    }
    if (gStream) {
        memset(&gPB, 0, sizeof gPB);
        tcp_call(&gPB, TCPRelease, false);
    }
    return 0;
}
