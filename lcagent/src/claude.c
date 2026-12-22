/*
 * Claude - a chat client for a 68k Macintosh running System 7 with MacTCP.
 * It sends what the user types to a relay running on another computer and
 * shows the reply. The relay address is in the 'STR ' resource 128.
 *
 * Protocol: connect, send "ASK <length>\n" followed by the text (MacRoman),
 * then read the reply text until the relay closes the connection.
 */
#include <Multiverse.h>
#include <string.h>

#define RELAY_PORT 6801
#define DEFAULT_HOST "10.0.0.110"
#define RCV_BUF_SIZE 16384L
#define TEXT_LIMIT 28000L

enum { mApple = 128, mFile = 129, mEdit = 130 };

static WindowPtr gWin;
static TEHandle gLog, gInput;
static ControlHandle gScroll;

/* Picture popup: an 8-bit image in the standard system colours. */
static WindowPtr gPic;
static Ptr gPicBuf;
static PixMap gPix;
static CTabHandle gColors;
static short gPicW, gPicH;
static long gPicGot;
static Boolean gPicLoading, gWantPic;
static void picture_close(void);
static void picture_draw(short fromRow);
static Rect gLogRect, gInputRect;
static Boolean gQuit, gBusy, gCancel;

static short gDrv;
static StreamPtr gStream;
static TCPiopb gPB, gRcvPB;
static char gNet[2048];
static char gOut[1100];
static unsigned long gHost;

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

/* ---------- transcript ---------- */

/* Keeps the scroll bar in step with the transcript. */
static void scroll_sync(void)
{
    short lineH = (**gLog).lineHeight;
    short visible = (short)((gLogRect.bottom - gLogRect.top) / lineH);
    short max = (short)((**gLog).nLines - visible);
    short top = (short)(((**gLog).viewRect.top - (**gLog).destRect.top) / lineH);
    if (!gScroll) return;
    if (max < 0) max = 0;
    if (top > max) max = top;
    SetControlMaximum(gScroll, max);
    SetControlValue(gScroll, top);
}

/* Scrolls the transcript so that the given line is at the top. */
static void scroll_to(short line)
{
    short lineH = (**gLog).lineHeight;
    short top = (short)(((**gLog).viewRect.top - (**gLog).destRect.top) / lineH);
    short max = gScroll ? (**gScroll).contrlMax : 0;
    if (line < 0) line = 0;
    if (line > max) line = max;
    if (line != top) TEScroll(0, (short)((top - line) * lineH), gLog);
    if (gScroll) SetControlValue(gScroll, line);
}

static pascal void scroll_action(ControlHandle ctl, short part)
{
    short page = (short)((gLogRect.bottom - gLogRect.top) / (**gLog).lineHeight - 1);
    short value = GetControlValue(ctl);
    if (part == 20) scroll_to((short)(value - 1));
    else if (part == 21) scroll_to((short)(value + 1));
    else if (part == 22) scroll_to((short)(value - page));
    else if (part == 23) scroll_to((short)(value + page));
}

static void log_trim(void)
{
    long len = (**gLog).teLength;
    if (len > TEXT_LIMIT) {
        TESetSelect(0, len - TEXT_LIMIT + 4000, gLog);
        TEDelete(gLog);
    }
}

static void log_append(const char *text, long len)
{
    GrafPtr save;
    if (len <= 0) return;
    GetPort(&save);
    SetPort(gWin);
    log_trim();
    TESetSelect(32767, 32767, gLog);
    TEInsert((Ptr)text, len, gLog);
    TESelView(gLog);
    scroll_sync();
    SetPort(save);
}

static void log_str(const char *s) { log_append(s, (long)strlen(s)); }

static void log_scroll(short lines)
{
    GrafPtr save;
    GetPort(&save);
    SetPort(gWin);
    scroll_to((short)(GetControlValue(gScroll) - lines));
    SetPort(save);
}

static void draw_window(void)
{
    GrafPtr save;
    GetPort(&save);
    SetPort(gWin);
    EraseRect(&gWin->portRect);
    MoveTo(0, gInputRect.top - 4);
    LineTo(gWin->portRect.right, gInputRect.top - 4);
    TEUpdate(&gLogRect, gLog);
    TEUpdate(&gInputRect, gInput);
    DrawControls(gWin);
    SetPort(save);
}

/* ---------- events ---------- */

static void do_menu(long choice);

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
        else if (part == inGoAway) {
            if (TrackGoAway(w, ev->where)) { if (w == gPic) picture_close(); else gQuit = true; }
        }
        else if (part == inContent && w == gPic) {
            if (w != FrontWindow()) SelectWindow(w); else picture_close();
        }
        else if (part == inContent) {
            if (w != FrontWindow()) SelectWindow(w);
            else {
                Point pt = ev->where;
                SetPort(gWin);
                GlobalToLocal(&pt);
                if (PtInRect(pt, &gInputRect)) TEClick(pt, (ev->modifiers & shiftKey) != 0, gInput);
                else {
                    ControlHandle ctl;
                    short cpart = FindControl(pt, gWin, &ctl);
                    if (cpart && ctl == gScroll) {
                        if (cpart == 129) {
                            if (TrackControl(ctl, pt, NULL)) scroll_to(GetControlValue(ctl));
                        } else TrackControl(ctl, pt, (ControlActionUPP)scroll_action);
                    }
                }
            }
        }
        break;
    case keyDown:
    case autoKey:
        ch = (char)(ev->message & charCodeMask);
        if (gPic && FrontWindow() == gPic && !(ev->modifiers & cmdKey)) {
            picture_close();
            break;
        }
        if (ev->modifiers & cmdKey) {
            if (ch == '.') gCancel = true;
            else if (ch == 0x1E) log_scroll(8);          /* command-up */
            else if (ch == 0x1F) log_scroll(-8);         /* command-down */
            else if (ev->what == keyDown) do_menu(MenuKey(ch));
        } else if (ch == 0x0B) log_scroll(16);           /* page up */
        else if (ch == 0x0C) log_scroll(-16);            /* page down */
        else if (ch == '\r' || ch == 0x03) {
            if (!gBusy) gCancel = false, gBusy = true;   /* picked up by the main loop */
        } else {
            SetPort(gWin);
            if ((**gInput).teLength < 1000 || ch == 0x08) TEKey(ch, gInput);
        }
        break;
    case updateEvt:
        w = (WindowPtr)ev->message;
        BeginUpdate(w);
        if (w == gWin) draw_window();
        else if (w == gPic) picture_draw(0);
        EndUpdate(w);
        break;
    case activateEvt:
        if ((WindowPtr)ev->message == gWin) {
            SetPort(gWin);
            if (ev->modifiers & activeFlag) TEActivate(gInput); else TEDeactivate(gInput);
            if (gScroll) HiliteControl(gScroll, (ev->modifiers & activeFlag) ? 0 : 255);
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
        if (item == 1) log_str("\r[new conversation]\r"), strcpy(gOut, "/new"), gBusy = true;
        else if (item == 2) { if (!gBusy) gWantPic = true; }
        else if (item == 4) gQuit = true;
    } else if (menu == mEdit) {
        SetPort(gWin);
        if (!SystemEdit(item - 1)) {
            if (item == 3) { TECut(gInput); ZeroScrap(); te_to_scrap(); }
            else if (item == 4) { TECopy(gInput); ZeroScrap(); te_to_scrap(); }
            else if (item == 5) { te_from_scrap(); TEPaste(gInput); }
            else if (item == 6) TEDelete(gInput);
        }
    }
    HiliteMenu(0);
}

static void pump(long sleep)
{
    EventRecord ev;
    if (WaitNextEvent(everyEvent, &ev, sleep, NULL)) handle_event(&ev);
    else if (FrontWindow() == gWin) { SetPort(gWin); TEIdle(gInput); }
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

/* Sends gOut and shows the reply as it arrives. */
static void ask(void)
{
    char head[32], *p;
    long len = (long)strlen(gOut), dots = 0, got = 0;
    unsigned long nextDot;
    OSErr err;

    if (!gStream) { log_str("[MacTCP is not available]\r"); return; }

    memset(&gPB, 0, sizeof gPB);
    gPB.csParam.open.ulpTimeoutValue = 15;
    gPB.csParam.open.ulpTimeoutAction = 1;
    gPB.csParam.open.validityFlags = 0xC0;
    gPB.csParam.open.remoteHost = gHost;
    gPB.csParam.open.remotePort = RELAY_PORT;
    err = tcp_call(&gPB, TCPActiveOpen, false);
    if (err != noErr) {
        log_str("[cannot reach the relay on the other computer - is it running?]\r");
        net_abort();
        return;
    }
    strcpy(head, "ASK ");
    p = fmt_num(head + 4, len);
    *p++ = '\n';
    err = net_send(head, (unsigned short)(p - head));
    if (err == noErr && len) err = net_send(gOut, (unsigned short)len);
    if (err != noErr) { log_str("[send failed]\r"); net_abort(); return; }

    log_str("\r");
    nextDot = TickCount() + 60;
    for (;;) {
        memset(&gRcvPB, 0, sizeof gRcvPB);
        gRcvPB.csParam.receive.rcvBuff = gNet;
        gRcvPB.csParam.receive.rcvBuffLen = sizeof gNet;
        tcp_call(&gRcvPB, TCPRcv, true);
        while (gRcvPB.ioResult == 1 && !gCancel && !gQuit) {
            pump(4);
            if (!got && TickCount() >= nextDot && dots < 60) {
                log_str(".");
                dots++;
                nextDot = TickCount() + 60;
            }
        }
        if (gRcvPB.ioResult == 1) {            /* cancelled */
            net_abort();
            log_str("\r[stopped]\r");
            return;
        }
        if (gRcvPB.ioResult != noErr) break;   /* closed by the relay: reply complete */
        if (!got && dots) log_str("\r");
        got += gRcvPB.csParam.receive.rcvBuffLen;
        log_append(gNet, gRcvPB.csParam.receive.rcvBuffLen);
    }
    memset(&gPB, 0, sizeof gPB);
    gPB.csParam.close.ulpTimeoutValue = 5;
    gPB.csParam.close.ulpTimeoutAction = 1;
    gPB.csParam.close.validityFlags = 0xC0;
    tcp_call(&gPB, TCPClose, false);
    net_abort();
    if (!got) log_str("[no reply]\r");
    log_str("\r");
}

/* ---------- picture popup ---------- */

static void picture_draw(short fromRow)
{
    GrafPtr save;
    Rect r;
    short rows;
    if (!gPic || !gPicBuf) return;
    rows = (short)(gPicGot / gPicW);
    if (rows <= fromRow) return;
    GetPort(&save);
    SetPort(gPic);
    SetRect(&r, 0, fromRow, gPicW, rows);
    CopyBits((BitMap *)&gPix, &gPic->portBits, &r, &r, srcCopy, NULL);
    SetPort(save);
}

static void picture_close(void)
{
    if (gPicLoading) { gCancel = true; return; }   /* the download loop closes it */
    if (gPic) { DisposeWindow(gPic); gPic = NULL; }
    if (gPicBuf) { DisposePtr(gPicBuf); gPicBuf = NULL; }
    gPicGot = 0;
}

static OSErr net_recv(Ptr p, unsigned short want, unsigned short *got)
{
    memset(&gRcvPB, 0, sizeof gRcvPB);
    gRcvPB.csParam.receive.rcvBuff = p;
    gRcvPB.csParam.receive.rcvBuffLen = want;
    tcp_call(&gRcvPB, TCPRcv, true);
    while (gRcvPB.ioResult == 1 && !gCancel && !gQuit) pump(2);
    if (gRcvPB.ioResult == 1) { net_abort(); return -1; }
    *got = gRcvPB.csParam.receive.rcvBuffLen;
    return gRcvPB.ioResult;
}

/* Asks the relay for a picture: the one not shown yet, or the last one again. */
static void fetch_picture(Boolean last)
{
    unsigned char head[4];
    unsigned short n, have = 0;
    long total;
    short shown = 0, rows;
    Rect r;
    OSErr err;

    if (!gStream) return;
    memset(&gPB, 0, sizeof gPB);
    gPB.csParam.open.ulpTimeoutValue = 15;
    gPB.csParam.open.ulpTimeoutAction = 1;
    gPB.csParam.open.validityFlags = 0xC0;
    gPB.csParam.open.remoteHost = gHost;
    gPB.csParam.open.remotePort = RELAY_PORT;
    err = tcp_call(&gPB, TCPActiveOpen, false);
    if (err == noErr) err = net_send(last ? "IMG 1\n" : "IMG 0\n", 6);
    while (err == noErr && have < 4) {
        err = net_recv((Ptr)head + have, (unsigned short)(4 - have), &n);
        if (err == noErr) have = (unsigned short)(have + n);
    }
    if (err != noErr) { if (err != -1) net_abort(); if (last) log_str("[could not get the picture]\r"); return; }
    gPicW = (short)((head[0] << 8) | head[1]);
    gPicH = (short)((head[2] << 8) | head[3]);
    if (gPicW <= 0 || gPicH <= 0 || gPicW > 512 || gPicH > 342 || (gPicW & 1)) {
        net_abort();
        if (last) log_str("[there is no picture to show]\r");
        return;
    }
    picture_close();
    total = (long)gPicW * gPicH;
    gPicBuf = NewPtr(total);
    if (!gPicBuf) { net_abort(); log_str("[not enough memory for the picture]\r"); return; }

    memset(&gPix, 0, sizeof gPix);
    gPix.baseAddr = gPicBuf;
    gPix.rowBytes = (short)(gPicW | 0x8000);
    SetRect(&gPix.bounds, 0, 0, gPicW, gPicH);
    gPix.hRes = 0x00480000L;
    gPix.vRes = 0x00480000L;
    gPix.pixelSize = 8;
    gPix.cmpCount = 1;
    gPix.cmpSize = 8;
    if (!gColors) gColors = GetCTable(72);      /* standard 8-bit system colours */
    gPix.pmTable = gColors;

    r.left = (short)((qd.screenBits.bounds.right - gPicW) / 2);
    r.top = (short)(30 + (qd.screenBits.bounds.bottom - 30 - gPicH) / 2);
    r.right = (short)(r.left + gPicW);
    r.bottom = (short)(r.top + gPicH);
    gPic = NewCWindow(NULL, &r, "\pPicture", true, noGrowDocProc, (WindowPtr)-1, true, 0);
    if (!gPic) { net_abort(); picture_close(); return; }

    gPicLoading = true;
    gPicGot = 0;
    while (gPicGot < total) {
        long want = total - gPicGot;
        if (want > 8192) want = 8192;
        err = net_recv(gPicBuf + gPicGot, (unsigned short)want, &n);
        if (err != noErr) break;
        gPicGot += n;
        rows = (short)(gPicGot / gPicW);
        if (rows - shown >= 16 || gPicGot >= total) { picture_draw(shown); shown = rows; }
    }
    gPicLoading = false;
    if (err != -1) net_abort();
    if (gPicGot < total) { picture_close(); log_str("[picture stopped]\r"); }
}

static void submit(void)
{
    long len;
    if (gOut[0] == 0) {                        /* text comes from the input field */
        len = (**gInput).teLength;
        if (len <= 0) return;
        if (len > 1000) len = 1000;
        memcpy(gOut, *(**gInput).hText, (size_t)len);
        gOut[len] = 0;
        log_str("\r> ");
        log_append(gOut, len);
        log_str("\r");
        SetPort(gWin);
        TESetSelect(0, 32767, gInput);
        TEDelete(gInput);
    }
    ask();
    gOut[0] = 0;
}

/* ---------- main ---------- */

int main(void)
{
    MenuHandle m;
    Rect r;
    StringHandle host;
    char hostText[64];
    OSErr err;

    MaxApplZone();
    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    m = NewMenu(mApple, "\p\024");
    AppendMenu(m, "\pClaude for Macintosh;(-");
    AppendResMenu(m, 0x44525652L);
    InsertMenu(m, 0);
    m = NewMenu(mFile, "\pFile");
    AppendMenu(m, "\pNew Conversation/N;Show Last Picture/P;(-;Quit/Q");
    InsertMenu(m, 0);
    m = NewMenu(mEdit, "\pEdit");
    AppendMenu(m, "\pUndo/Z;(-;Cut/X;Copy/C;Paste/V;Clear");
    InsertMenu(m, 0);
    DrawMenuBar();

    r = qd.screenBits.bounds;
    r.top += 42; r.left += 6; r.right -= 6; r.bottom -= 8;
    gWin = NewWindow(NULL, &r, "\pClaude", true, noGrowDocProc, (WindowPtr)-1, true, 0);
    SetPort(gWin);
    TextFont(4);
    TextSize(9);

    gInputRect = gWin->portRect;
    gInputRect.top = (short)(gInputRect.bottom - 40);
    InsetRect(&gInputRect, 6, 3);
    gLogRect = gWin->portRect;
    gLogRect.bottom = (short)(gWin->portRect.bottom - 48);
    InsetRect(&gLogRect, 6, 4);
    gLogRect.right = (short)(gLogRect.right - 14);
    gLog = TENew(&gLogRect, &gLogRect);
    {
        Rect sb = gWin->portRect;
        sb.left = (short)(sb.right - 15);
        sb.top = (short)(sb.top - 1);
        sb.right = (short)(sb.right + 1);
        sb.bottom = (short)(sb.bottom - 43);
        gScroll = NewControl(gWin, &sb, "\p", true, 0, 0, 0, scrollBarProc, 0);
    }
    gInput = TENew(&gInputRect, &gInputRect);
    TEAutoView(true, gLog);
    TEAutoView(true, gInput);
    TEActivate(gInput);

    strcpy(hostText, DEFAULT_HOST);
    host = GetString(128);
    if (host && (*host)[0] > 6 && (*host)[0] < 60) {
        memcpy(hostText, *host + 1, (*host)[0]);
        hostText[(*host)[0]] = 0;
    }
    gHost = parse_ip(hostText);

    log_str("Claude for Macintosh\rRelay: ");
    log_str(hostText);
    log_str(" port 6801\rType below and press Return. Command-period stops a reply.\rCommand-up and Command-down scroll.\r");
    err = net_open();
    if (err != noErr) log_str("[MacTCP could not be opened]\r");
    draw_window();

    while (!gQuit) {
        pump(gBusy ? 1 : 10);
        if (gWantPic && !gBusy) {
            gWantPic = false;
            gBusy = true;
            fetch_picture(true);
            gBusy = false;
            gCancel = false;
        }
        if (gBusy) {
            submit();
            gCancel = false;
            fetch_picture(false);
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
