/*
 * LCAgent - a small remote-control agent for a 68k Macintosh running
 * System 7 with MacTCP.  It listens on a TCP port and answers simple
 * tab-separated text commands (files, processes, screen capture, input).
 *
 * Protocol: one command per line, fields separated by TAB, terminated by LF.
 * Replies start with "OK" or "ERR <code> <text>" and a LF; some commands
 * follow the reply line with binary data whose length the line announces.
 */
#include <Multiverse.h>
#include <string.h>

#define AGENT_VERSION "12"
#define AGENT_PORT 6800

#define RCV_BUF_SIZE 16384L
#define IO_BUF_SIZE 8192
#define ROW_MAX 2048

/* Low-memory globals not wrapped by the headers. */
#define LM_MBSTATE (*(unsigned char *)0x0172)
#define LM_KEYMAP ((unsigned char *)0x0174)
#define LM_MTEMP (*(Point *)0x0828)
#define LM_RAWMOUSE (*(Point *)0x082C)
#define LM_CRSRNEW (*(unsigned char *)0x08CE)
#define LM_CRSRCOUPLE (*(unsigned char *)0x08CF)

enum { stIdle, stListening, stConnected };

static short gDrv;
static StreamPtr gStream;
static TCPiopb gOpenPB, gRcvPB, gPB;
static int gState = stIdle;
static Boolean gDead, gQuit;
static unsigned long gRetryAt;

static char gIn[1024];
static unsigned short gInLen, gInPos;
static char gOut[4096];
static unsigned short gOutLen;
static char gBuf[IO_BUF_SIZE];
static unsigned char gRow[ROW_MAX];
static unsigned char gPacked[ROW_MAX + ROW_MAX / 64 + 16];

static WindowPtr gWin;
static ControlHandle gSoundButton;
static Boolean gToneBusy, gToneStop;
static OSErr cmd_tone(long seconds, long mode);
static char gStatus[80] = "starting";
static char gLast[80] = "";
static long gCmdCount;
static unsigned long gMyIP;

static void handle_event(EventRecord *ev);

/* Missing from the headers: _OSDispatch selector 0x39 with a leading -1 long. */
pascal OSErr GetFrontProcess(ProcessSerialNumber *psn) M68K_INLINE(0x70FF, 0x2F00, 0x3F3C, 0x0039, 0xA88F);

/* _PostEvent (A02F) is register based: A0 = event code, D0 = message. */
static OSErr post_event(short code, long msg)
{
    register long a0 __asm__("%a0") = code;
    register long d0 __asm__("%d0") = msg;
    __asm__ volatile(".short 0xA02F" : "+d"(d0), "+a"(a0) : : "%a1", "%d1", "%d2", "cc", "memory");
    return (OSErr)d0;
}

/* ---------- small helpers ---------- */

static void c2p(const char *s, StringPtr p)
{
    size_t n = strlen(s);
    if (n > 255) n = 255;
    p[0] = (unsigned char)n;
    memcpy(p + 1, s, n);
}

static void set_text(char *dst, const char *s)
{
    strncpy(dst, s, 79);
    dst[79] = 0;
}

static char *fmt_num(char *p, long v)
{
    char tmp[12];
    int i = 0;
    unsigned long u;
    if (v < 0) { *p++ = '-'; u = (unsigned long)(-v); } else u = (unsigned long)v;
    do { tmp[i++] = (char)('0' + u % 10); u /= 10; } while (u);
    while (i) *p++ = tmp[--i];
    *p = 0;
    return p;
}

static long parse_long(const char *s)
{
    long v = 0;
    int neg = 0;
    if (!s) return 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        unsigned long u = 0;
        for (s += 2; *s; s++) {
            char c = *s;
            if (c >= '0' && c <= '9') u = (u << 4) | (unsigned long)(c - '0');
            else if (c >= 'a' && c <= 'f') u = (u << 4) | (unsigned long)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') u = (u << 4) | (unsigned long)(c - 'A' + 10);
            else break;
        }
        return (long)u;
    }
    if (*s == '-') { neg = 1; s++; }
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}

static void redraw(void)
{
    Str255 p;
    GrafPtr save;
    if (!gWin) return;
    GetPort(&save);
    SetPort(gWin);
    EraseRect(&gWin->portRect);
    TextFont(3);
    TextSize(9);
    c2p(gStatus, p);
    MoveTo(8, 16);
    DrawString(p);
    c2p(gLast, p);
    MoveTo(8, 32);
    DrawString(p);
    DrawControls(gWin);
    SetPort(save);
}

static void status(const char *s, long code)
{
    char *p;
    set_text(gStatus, s);
    if (code) {
        p = gStatus + strlen(gStatus);
        if (p - gStatus < 60) { *p++ = ' '; fmt_num(p, code); }
    }
    redraw();
}

static void yield_ticks(long ticks)
{
    EventRecord ev;
    unsigned long until = TickCount() + (unsigned long)ticks;
    do {
        if (WaitNextEvent(everyEvent, &ev, 1, NULL)) handle_event(&ev);
    } while (TickCount() < until && !gQuit);
}

/* ---------- TCP ---------- */

static OSErr tcp_call(TCPiopb *pb, short code, Boolean async)
{
    pb->ioCompletion = NULL;
    pb->ioCRefNum = gDrv;
    pb->csCode = code;
    pb->tcpStream = gStream;
    if (async) return PBControlAsync((ParmBlkPtr)pb);
    return PBControlSync((ParmBlkPtr)pb);
}

static void start_listen(void)
{
    memset(&gOpenPB, 0, sizeof gOpenPB);
    gOpenPB.csParam.open.localPort = AGENT_PORT;
    tcp_call(&gOpenPB, TCPPassiveOpen, true);
    gState = stListening;
    gInLen = gInPos = 0;
    gOutLen = 0;
    gDead = false;
}

static void start_rcv(void)
{
    memset(&gRcvPB, 0, sizeof gRcvPB);
    gRcvPB.csParam.receive.rcvBuff = gIn + gInLen;
    gRcvPB.csParam.receive.rcvBuffLen = (unsigned short)(sizeof gIn - gInLen);
    tcp_call(&gRcvPB, TCPRcv, true);
}

static void drop_connection(void)
{
    memset(&gPB, 0, sizeof gPB);
    tcp_call(&gPB, TCPAbort, false);
    gState = stIdle;
    gRetryAt = TickCount() + 30;
}

static void send_raw(const char *data, unsigned short len)
{
    wdsEntry wds[2];
    if (gDead || !len) return;
    wds[0].length = len;
    wds[0].ptr = (Ptr)data;
    wds[1].length = 0;
    wds[1].ptr = NULL;
    memset(&gPB, 0, sizeof gPB);
    gPB.csParam.send.ulpTimeoutValue = 40;
    gPB.csParam.send.ulpTimeoutAction = 1;
    gPB.csParam.send.validityFlags = 0xC0;
    gPB.csParam.send.pushFlag = 1;
    gPB.csParam.send.wdsPtr = (Ptr)wds;
    if (tcp_call(&gPB, TCPSend, false) != noErr) gDead = true;
}

static void out_flush(void)
{
    if (gOutLen) send_raw(gOut, gOutLen);
    gOutLen = 0;
}

static void out_bytes(const void *data, long len)
{
    const char *p = (const char *)data;
    while (len > 0) {
        long room = (long)sizeof gOut - gOutLen;
        long n = len < room ? len : room;
        memcpy(gOut + gOutLen, p, (size_t)n);
        gOutLen = (unsigned short)(gOutLen + n);
        p += n;
        len -= n;
        if (gOutLen == sizeof gOut) out_flush();
    }
}

static void out_s(const char *s) { out_bytes(s, (long)strlen(s)); }
static void out_c(char c) { out_bytes(&c, 1); }

static void out_n(long v)
{
    char tmp[14];
    fmt_num(tmp, v);
    out_s(tmp);
}

static void out_hex(unsigned long v)
{
    static const char digits[] = "0123456789abcdef";
    char tmp[9];
    int i;
    for (i = 7; i >= 0; i--) { tmp[i] = digits[v & 15]; v >>= 4; }
    tmp[8] = 0;
    out_s(tmp);
}

static void out_pstr(ConstStringPtr p) { out_bytes(p + 1, p[0]); }

static void out_kv(const char *k, long v)
{
    out_s(k); out_c('='); out_n(v); out_c('\n');
}

static void reply_err(long code, const char *text)
{
    out_s("ERR "); out_n(code); out_c(' '); out_s(text); out_c('\n');
}

/* Read exactly len payload bytes: buffered leftovers first, then the wire. */
static OSErr in_read(char *dst, long len)
{
    while (len > 0) {
        if (gInPos < gInLen) {
            long n = gInLen - gInPos;
            if (n > len) n = len;
            memcpy(dst, gIn + gInPos, (size_t)n);
            gInPos = (unsigned short)(gInPos + n);
            dst += n;
            len -= n;
            continue;
        }
        memset(&gPB, 0, sizeof gPB);
        gPB.csParam.receive.commandTimeoutValue = 40;
        gPB.csParam.receive.rcvBuff = dst;
        gPB.csParam.receive.rcvBuffLen = (unsigned short)(len > 8192 ? 8192 : len);
        if (tcp_call(&gPB, TCPRcv, false) != noErr) { gDead = true; return gPB.ioResult; }
        dst += gPB.csParam.receive.rcvBuffLen;
        len -= gPB.csParam.receive.rcvBuffLen;
    }
    return noErr;
}

/* ---------- files ---------- */

static OSErr make_spec(const char *path, FSSpec *spec)
{
    Str255 p;
    if (!path || !*path) return bdNamErr;
    c2p(path, p);
    return FSMakeFSSpec(0, 0, p, spec);
}

static OSErr cat_info(FSSpec *spec, CInfoPBRec *pb, StringPtr name)
{
    memset(pb, 0, sizeof *pb);
    memcpy(name, spec->name, (size_t)spec->name[0] + 1);
    pb->hFileInfo.ioNamePtr = name;
    pb->hFileInfo.ioVRefNum = spec->vRefNum;
    pb->hFileInfo.ioDirID = spec->parID;
    pb->hFileInfo.ioFDirIndex = 0;
    return PBGetCatInfoSync(pb);
}

static void out_cat_entry(CInfoPBRec *pb, StringPtr name)
{
    if (pb->hFileInfo.ioFlAttrib & 0x10) {
        out_s("D\t"); out_pstr(name);
        out_s("\t-\t-\t0\t0\t");
        out_n((long)pb->dirInfo.ioDrMdDat);
    } else {
        out_s("F\t"); out_pstr(name); out_c('\t');
        out_hex(pb->hFileInfo.ioFlFndrInfo.fdType); out_c('\t');
        out_hex(pb->hFileInfo.ioFlFndrInfo.fdCreator); out_c('\t');
        out_n(pb->hFileInfo.ioFlLgLen); out_c('\t');
        out_n(pb->hFileInfo.ioFlRLgLen); out_c('\t');
        out_n((long)pb->hFileInfo.ioFlMdDat);
    }
    out_c('\n');
}

static void cmd_list(const char *path)
{
    FSSpec spec;
    CInfoPBRec pb;
    Str255 name;
    long dirID;
    short index;
    OSErr err = make_spec(path, &spec);
    if (err == noErr) err = cat_info(&spec, &pb, name);
    if (err != noErr) { reply_err(err, "path"); return; }
    if (!(pb.hFileInfo.ioFlAttrib & 0x10)) {
        out_s("OK\n");
        out_cat_entry(&pb, name);
        out_s(".\n");
        return;
    }
    dirID = pb.dirInfo.ioDrDirID;
    out_s("OK\n");
    for (index = 1; !gDead; index++) {
        memset(&pb, 0, sizeof pb);
        name[0] = 0;
        pb.hFileInfo.ioNamePtr = name;
        pb.hFileInfo.ioVRefNum = spec.vRefNum;
        pb.hFileInfo.ioDirID = dirID;
        pb.hFileInfo.ioFDirIndex = index;
        if (PBGetCatInfoSync(&pb) != noErr) break;
        out_cat_entry(&pb, name);
    }
    out_s(".\n");
}

static void cmd_vols(void)
{
    HParamBlockRec pb;
    Str255 name;
    short index;
    out_s("OK\n");
    for (index = 1;; index++) {
        memset(&pb, 0, sizeof pb);
        name[0] = 0;
        pb.volumeParam.ioNamePtr = name;
        pb.volumeParam.ioVolIndex = index;
        if (PBHGetVInfoSync(&pb) != noErr) break;
        out_pstr(name); out_c('\t');
        out_n(pb.volumeParam.ioVRefNum); out_c('\t');
        out_n((long)pb.volumeParam.ioVAlBlkSiz); out_c('\t');
        out_n((long)pb.volumeParam.ioVNmAlBlks); out_c('\t');
        out_n((long)pb.volumeParam.ioVFrBlk); out_c('\t');
        out_n(pb.volumeParam.ioVDRefNum); out_c('\t');
        out_n(pb.volumeParam.ioVFndrInfo[0]); out_c('\n');
    }
    out_s(".\n");
}

static OSErr open_fork(FSSpec *spec, const char *fork, SignedByte perm, short *ref)
{
    if (fork && fork[0] == 'r') return FSpOpenRF(spec, perm, ref);
    return FSpOpenDF(spec, perm, ref);
}

static void cmd_get(const char *path, const char *fork)
{
    FSSpec spec;
    FInfo info;
    short ref;
    long size, left, n;
    OSErr err = make_spec(path, &spec);
    if (err == noErr) err = FSpGetFInfo(&spec, &info);
    if (err == noErr) err = open_fork(&spec, fork, fsRdPerm, &ref);
    if (err != noErr) { reply_err(err, "open"); return; }
    GetEOF(ref, &size);
    out_s("OK "); out_n(size); out_c(' ');
    out_hex(info.fdType); out_c(' ');
    out_hex(info.fdCreator); out_c(' ');
    out_hex(info.fdFlags); out_c('\n');
    out_flush();
    left = size;
    while (left > 0 && !gDead) {
        n = left > IO_BUF_SIZE ? IO_BUF_SIZE : left;
        err = FSRead(ref, &n, gBuf);
        if (n <= 0) { memset(gBuf, 0, IO_BUF_SIZE); n = left > IO_BUF_SIZE ? IO_BUF_SIZE : left; }
        send_raw(gBuf, (unsigned short)n);
        left -= n;
    }
    FSClose(ref);
}

/* Marks the folder holding `spec` as changed just now, which makes the Finder read it again:
   new files, new names and new icons then show without anybody closing the window. */
static void touch_parent(const FSSpec *spec)
{
    CInfoPBRec pb;
    Str63 name;
    memset(&pb, 0, sizeof pb);
    name[0] = 0;
    pb.dirInfo.ioNamePtr = name;
    pb.dirInfo.ioVRefNum = spec->vRefNum;
    pb.dirInfo.ioDrDirID = spec->parID;
    pb.dirInfo.ioFDirIndex = -1;
    if (PBGetCatInfoSync(&pb) != noErr) return;
    pb.dirInfo.ioDrDirID = spec->parID;
    GetDateTime(&pb.dirInfo.ioDrMdDat);
    PBSetCatInfoSync(&pb);
}

/* Enters an application's icons in the disk's desktop database, which is where the Finder
   looks for them. The Finder only does this itself for files it sees arrive in certain ways;
   an application written here fork by fork would keep the plain application icon. */
static void register_app(const FSSpec *spec, OSType creator)
{
    static const struct { OSType type; SignedByte kind; long size; } kIcons[6] = {
        { 0x49434E23L, 1, 256 }, { 0x69636C34L, 2, 512 }, { 0x69636C38L, 3, 1024 },
        { 0x69637323L, 4, 64 }, { 0x69637334L, 5, 128 }, { 0x69637338L, 6, 256 } };
    DTPBRec dt;
    short ref, saved = CurResFile(), i;
    memset(&dt, 0, sizeof dt);
    dt.ioVRefNum = spec->vRefNum;
    if (PBDTGetPath(&dt) != noErr) return;
    ref = FSpOpenResFile((FSSpecPtr)spec, fsRdPerm);
    if (ref != -1) {
        for (i = 0; i < 6; i++) {
            Handle h = Get1Resource(kIcons[i].type, 128);
            if (h && GetHandleSize(h) >= kIcons[i].size) {
                HLock(h);
                dt.ioTagInfo = 0;
                dt.ioDTBuffer = *h;
                dt.ioDTReqCount = kIcons[i].size;
                dt.ioIconType = kIcons[i].kind;
                dt.ioFileCreator = creator;
                dt.ioFileType = 0x4150504CL;
                PBDTAddIconSync(&dt);
                HUnlock(h);
            }
        }
        CloseResFile(ref);
        UseResFile(saved);
    }
    dt.ioNamePtr = (StringPtr)spec->name;
    dt.ioDirID = spec->parID;
    dt.ioFileCreator = creator;
    PBDTAddAPPLSync(&dt);
    PBDTFlushSync(&dt);
}

static void cmd_icon(const char *path)
{
    FSSpec spec;
    FInfo info;
    OSErr err = make_spec(path, &spec);
    if (err == noErr) err = FSpGetFInfo(&spec, &info);
    if (err != noErr) { reply_err(err, "icon"); return; }
    if (info.fdType == 0x4150504CL) {
        info.fdFlags = (unsigned short)((info.fdFlags | 0x2000) & ~0x0100);
        FSpSetFInfo(&spec, &info);
        register_app(&spec, info.fdCreator);
        touch_parent(&spec);
    }
    {
        /* Report what the desktop database now holds for this creator. */
        DTPBRec dt;
        char icon[256];
        OSErr e1, e2;
        memset(&dt, 0, sizeof dt);
        dt.ioVRefNum = spec.vRefNum;
        e1 = PBDTGetPath(&dt);
        dt.ioDTBuffer = icon;
        dt.ioDTReqCount = 256;
        dt.ioIconType = 1;
        dt.ioFileCreator = info.fdCreator;
        dt.ioFileType = 0x4150504CL;
        e2 = PBDTGetIconSync(&dt);
        out_s("OK path "); out_n(e1); out_s(" ref "); out_n(dt.ioDTRefNum);
        out_s(" icon "); out_n(e2); out_s(" size "); out_n(dt.ioDTActCount);
        out_s(" flags "); out_hex(info.fdFlags); out_c('\n');
    }
}

static void cmd_put(const char *path, const char *fork, long size, long type, long creator)
{
    FSSpec spec;
    FInfo info;
    short ref = 0;
    long left = size, n, w;
    Boolean isRes = fork && fork[0] == 'r';
    OSErr err = make_spec(path, &spec);
    if (err == fnfErr) {
        err = FSpCreate(&spec, (OSType)(creator ? creator : 0x3F3F3F3FL),
                        (OSType)(type ? type : 0x3F3F3F3FL), 0);
    }
    if (err == noErr) err = open_fork(&spec, fork, fsRdWrPerm, &ref);
    if (err == noErr) err = SetEOF(ref, 0);
    while (left > 0) {
        n = left > IO_BUF_SIZE ? IO_BUF_SIZE : left;
        if (in_read(gBuf, n) != noErr) break;
        if (err == noErr) { w = n; err = FSWrite(ref, &w, gBuf); }
        left -= n;
    }
    if (ref) FSClose(ref);
    if (err == noErr && (type || creator) && FSpGetFInfo(&spec, &info) == noErr) {
        if (type) info.fdType = (OSType)type;
        if (creator) info.fdCreator = (OSType)creator;
        if (info.fdType == 0x4150504CL) {
            /* An application: say that it has a bundle, and that the Finder has not looked
               at it yet. Without this the Finder never reads its icon and shows the plain
               application icon. */
            info.fdFlags = (unsigned short)((info.fdFlags | 0x2000) & ~0x0100);
        }
        FSpSetFInfo(&spec, &info);
        if (info.fdType == 0x4150504CL && isRes) register_app(&spec, info.fdCreator);
        touch_parent(&spec);
    }
    FlushVol(NULL, spec.vRefNum);
    if (err != noErr) reply_err(err, "write");
    else { out_s("OK "); out_n(size); out_c('\n'); }
}

static void cmd_simple_file(int what, const char *path, const char *arg)
{
    FSSpec spec;
    Str255 p;
    long id;
    OSErr err = make_spec(path, &spec);
    if (what == 0) {                       /* DEL */
        if (err == noErr) err = FSpDelete(&spec);
    } else if (what == 1) {                /* MKDIR */
        if (err == fnfErr) err = FSpDirCreate(&spec, 0, &id);
        else if (err == noErr) err = dupFNErr;
    } else {                               /* RENAME */
        if (err == noErr) { c2p(arg ? arg : "", p); err = FSpRename(&spec, p); }
    }
    if (err != noErr) reply_err(err, "file");
    else out_s("OK\n");
    FlushVol(NULL, spec.vRefNum);
}

/* ---------- processes ---------- */

static OSErr find_process(OSType sig, ProcessSerialNumber *out)
{
    ProcessSerialNumber psn;
    ProcessInfoRec info;
    psn.highLongOfPSN = 0;
    psn.lowLongOfPSN = kNoProcess;
    while (GetNextProcess(&psn) == noErr) {
        memset(&info, 0, sizeof info);
        info.processInfoLength = sizeof info;
        if (GetProcessInformation(&psn, &info) == noErr && info.processSignature == sig) {
            *out = psn;
            return noErr;
        }
    }
    return procNotFound;
}

static void cmd_procs(void)
{
    ProcessSerialNumber psn, front;
    ProcessInfoRec info;
    Str63 name;
    Boolean same;
    GetFrontProcess(&front);
    psn.highLongOfPSN = 0;
    psn.lowLongOfPSN = kNoProcess;
    out_s("OK\n");
    while (GetNextProcess(&psn) == noErr) {
        memset(&info, 0, sizeof info);
        info.processInfoLength = sizeof info;
        name[0] = 0;
        info.processName = name;
        if (GetProcessInformation(&psn, &info) != noErr) continue;
        same = false;
        SameProcess(&psn, &front, &same);
        out_pstr(name); out_c('\t');
        out_hex(info.processSignature); out_c('\t');
        out_hex(info.processType); out_c('\t');
        out_n((long)info.processSize); out_c('\t');
        out_n((long)info.processFreeMem); out_c('\t');
        out_hex(info.processMode); out_c('\t');
        out_n(same ? 1 : 0); out_c('\n');
    }
    out_s(".\n");
}

static OSErr launch_path(const char *path)
{
    FSSpec spec;
    LaunchParamBlockRec lp;
    OSErr err = make_spec(path, &spec);
    if (err != noErr) return err;
    memset(&lp, 0, sizeof lp);
    lp.launchBlockID = 0x4C43;                       /* extendedBlock */
    lp.launchEPBLength = 32;                         /* extendedBlockLen */
    lp.launchControlFlags = 0x4000 | 0x0800;         /* continue, no file flags */
    lp.launchAppSpec = &spec;
    return LaunchApplication(&lp);
}

static OSErr send_event(OSType sig, OSType cls, OSType id)
{
    AEAddressDesc target;
    AppleEvent ev, reply;
    OSErr err = AECreateDesc(0x7369676EL /* 'sign' */, &sig, 4, &target);
    if (err != noErr) return err;
    err = AECreateAppleEvent(cls, id, &target, -1, 0, &ev);
    if (err == noErr) {
        err = AESend(&ev, &reply, 1 /* no reply */, 0, -1, NULL, NULL);
        AEDisposeDesc(&ev);
    }
    AEDisposeDesc(&target);
    return err;
}

/* ---------- screen and input ---------- */

static void cmd_shot(long y0, long rows)
{
    GDHandle gd = GetMainDevice();
    PixMapHandle pm;
    CTabHandle ct;
    Ptr base;
    long rowBytes, width, height, depth, colors, y, i;
    Boolean swap;
    SignedByte mode;
    unsigned char hdr[2];

    if (!gd) { reply_err(-1, "no device"); return; }
    pm = (**gd).gdPMap;
    base = (**pm).baseAddr;
    rowBytes = (**pm).rowBytes & 0x3FFF;
    width = (**pm).bounds.right - (**pm).bounds.left;
    height = (**pm).bounds.bottom - (**pm).bounds.top;
    depth = (**pm).pixelSize;
    swap = (**pm).pmVersion == 4;
    if (rowBytes > ROW_MAX) { reply_err(-2, "row too wide"); return; }
    if (y0 < 0) y0 = 0;
    if (y0 > height) y0 = height;
    if (rows <= 0 || y0 + rows > height) rows = height - y0;

    ct = (**pm).pmTable;
    colors = (depth <= 8 && ct) ? (long)(**ct).ctSize + 1 : 0;
    if (colors > 256) colors = 256;

    out_s("OK "); out_n(width); out_c(' '); out_n(rows); out_c(' ');
    out_n(depth); out_c(' '); out_n(rowBytes); out_c(' '); out_n(colors); out_c(' ');
    out_n(y0); out_c('\n');
    for (i = 0; i < colors; i++) {
        unsigned char rgb[3];
        rgb[0] = (unsigned char)((**ct).ctTable[i].rgb.red >> 8);
        rgb[1] = (unsigned char)((**ct).ctTable[i].rgb.green >> 8);
        rgb[2] = (unsigned char)((**ct).ctTable[i].rgb.blue >> 8);
        out_bytes(rgb, 3);
    }
    for (y = y0; y < y0 + rows && !gDead; y++) {
        unsigned char *src = (unsigned char *)base + y * rowBytes;
        unsigned char *dst = gRow;
        Ptr sp, dp;
        long n = rowBytes, packed;
        if (swap) { mode = 1; SwapMMUMode(&mode); }
        while (n--) *dst++ = *src++;
        if (swap) SwapMMUMode(&mode);
        sp = (Ptr)gRow;
        dp = (Ptr)gPacked;
        n = rowBytes;
        while (n > 0) {                 /* PackBits takes at most 127 bytes on old ROMs */
            short chunk = (short)(n > 127 ? 127 : n);
            PackBits(&sp, &dp, chunk);
            n -= chunk;
        }
        packed = dp - (Ptr)gPacked;
        hdr[0] = (unsigned char)(packed >> 8);
        hdr[1] = (unsigned char)packed;
        out_bytes(hdr, 2);
        out_bytes(gPacked, packed);
    }
}

static void move_mouse(long h, long v)
{
    Point pt;
    pt.h = (short)h;
    pt.v = (short)v;
    LM_MTEMP = pt;
    LM_RAWMOUSE = pt;
    LM_CRSRNEW = LM_CRSRCOUPLE;
}

static void set_key(int code, Boolean down)
{
    if (down) LM_KEYMAP[code >> 3] |= (unsigned char)(1 << (code & 7));
    else LM_KEYMAP[code >> 3] &= (unsigned char)~(1 << (code & 7));
}

/* mods: 1 = command, 2 = shift, 4 = option, 8 = control */
static void set_mods(long mods, Boolean down)
{
    if (mods & 1) set_key(0x37, down);
    if (mods & 2) set_key(0x38, down);
    if (mods & 4) set_key(0x3A, down);
    if (mods & 8) set_key(0x3B, down);
}

static void cmd_key(long ch, long code, long mods)
{
    long msg = ((code & 0xFF) << 8) | (ch & 0xFF);
    set_mods(mods, true);
    post_event(keyDown, msg);
    yield_ticks(mods ? 12 : 4);
    post_event(keyUp, msg);
    set_mods(mods, false);
}

/* ---------- info ---------- */

static void out_gestalt(const char *label, OSType sel)
{
    long v = 0;
    OSErr err = Gestalt(sel, &v);
    out_s(label); out_c('=');
    if (err != noErr) { out_s("err"); out_n(err); } else out_n(v);
    out_c('\n');
}

static void cmd_info(void)
{
    GDHandle gd = GetMainDevice();
    out_s("OK\n");
    out_s("agent=" AGENT_VERSION "\n");
    out_gestalt("sysv", 0x73797376L);
    out_gestalt("mach", 0x6D616368L);
    out_gestalt("proc", 0x70726F63L);
    out_gestalt("cput", 0x63707574L);
    out_gestalt("fpu", 0x66707520L);
    out_gestalt("mmu", 0x6D6D7520L);
    out_gestalt("ram", 0x72616D20L);
    out_gestalt("lram", 0x6C72616DL);
    out_gestalt("addr", 0x61646472L);
    out_gestalt("vm", 0x766D2020L);
    out_gestalt("qd", 0x71642020L);
    out_gestalt("snd", 0x736E6420L);
    out_gestalt("kbd", 0x6B626420L);
    out_gestalt("mtcp", 0x6D746370L);
    out_gestalt("atkv", 0x61746B76L);
    out_kv("appfree", FreeMem());
    out_kv("sysfree", FreeMemSys());
    out_kv("tempfree", TempFreeMem());
    out_kv("ticks", (long)TickCount());
    out_s("ip=0x"); out_hex(gMyIP); out_c('\n');
    if (gd) {
        PixMapHandle pm = (**gd).gdPMap;
        out_kv("width", (**pm).bounds.right - (**pm).bounds.left);
        out_kv("height", (**pm).bounds.bottom - (**pm).bounds.top);
        out_kv("depth", (**pm).pixelSize);
        out_kv("rowbytes", (**pm).rowBytes & 0x3FFF);
        out_kv("pmversion", (**pm).pmVersion);
    }
    out_s(".\n");
}

/* ---------- slots and file moves ---------- */

typedef struct {
    long spResult;
    Ptr spsPointer;
    long spSize;
    long spOffsetData;
    Ptr spIOFileName;
    Ptr spsExecPBlk;
    long spParamData;
    long spMisc;
    long spReserved;
    short spIOReserved;
    short spRefNum;
    short spCategory;
    short spCType;
    short spDrvrSW;
    short spDrvrHW;
    signed char spTBMask;
    signed char spSlot;
    signed char spID;
    signed char spExtDev;
    signed char spHwDev;
    signed char spByteLanes;
    signed char spFlags;
    signed char spKey;
} SlotBlock;

typedef struct {
    Ptr siDirPtr;
    short siInitStatusA;
    short siInitStatusV;
    signed char siState;
    signed char siCPUByteLanes;
    signed char siTopOfROM;
    signed char siStatusFlags;
    short siTOConst;
    signed char siReserved[2];
    Ptr siROMAddr;
    signed char siSlot;
    signed char siPadding[3];
} SlotInfo;

/* _SlotManager (A06E): A0 = parameter block, D0 = selector. */
static OSErr slot_call(SlotBlock *pb, long selector)
{
    register long a0 __asm__("%a0") = (long)pb;
    register long d0 __asm__("%d0") = selector;
    __asm__ volatile(".short 0xA06E" : "+d"(d0), "+a"(a0) : : "%a1", "%d1", "%d2", "cc", "memory");
    return (OSErr)d0;
}

static void cmd_slots(void)
{
    SlotBlock pb;
    SlotInfo info;
    int slot, guard;
    OSErr err;
    out_s("OK\n");
    for (slot = 0; slot <= 14; slot++) {
        if (slot > 0 && slot < 9) continue;
        memset(&pb, 0, sizeof pb);
        memset(&info, 0, sizeof info);
        pb.spSlot = (signed char)slot;
        pb.spResult = (long)&info;
        err = slot_call(&pb, 0x10);                 /* SReadInfo */
        out_s("slot\t"); out_n(slot); out_c('\t'); out_n(err); out_c('\t');
        out_n(info.siInitStatusA); out_c('\t'); out_n(info.siInitStatusV); out_c('\t');
        out_n(info.siState); out_c('\t'); out_hex((unsigned long)info.siROMAddr); out_c('\n');
    }
    memset(&pb, 0, sizeof pb);
    pb.spParamData = 1;                              /* include disabled resources */
    pb.spTBMask = 0x0F;                              /* match any type */
    for (guard = 0; guard < 64; guard++) {
        err = slot_call(&pb, 0x15);                  /* SNextTypeSRsrc */
        if (err != noErr) break;
        out_s("rsrc\t"); out_n(pb.spSlot); out_c('\t'); out_n((unsigned char)pb.spID); out_c('\t');
        out_n(pb.spCategory); out_c('\t'); out_n(pb.spCType); out_c('\t');
        out_n(pb.spDrvrSW); out_c('\t'); out_n(pb.spDrvrHW); out_c('\t');
        out_n(pb.spRefNum); out_c('\t');
        {
            SlotBlock nb = pb;
            nb.spID = 2;                             /* sRsrcName */
            if (slot_call(&nb, 0x03) == noErr && nb.spResult) {   /* SGetCString */
                out_s((char *)nb.spResult);
                DisposePtr((Ptr)nb.spResult);
            }
        }
        out_c('\n');
    }
    out_s(".\n");
}

static void cmd_move_file(const char *path, const char *destDir)
{
    FSSpec src, dst;
    CInfoPBRec ci;
    CMovePBRec mv;
    Str255 name;
    OSErr err = make_spec(path, &src);
    if (err == noErr) err = make_spec(destDir, &dst);
    if (err == noErr) err = cat_info(&dst, &ci, name);
    if (err == noErr && !(ci.hFileInfo.ioFlAttrib & 0x10)) err = dirNFErr;
    if (err == noErr) {
        memset(&mv, 0, sizeof mv);
        mv.ioNamePtr = src.name;
        mv.ioVRefNum = src.vRefNum;
        mv.ioDirID = src.parID;
        mv.ioNewName = NULL;
        mv.ioNewDirID = ci.dirInfo.ioDrDirID;
        err = PBCatMoveSync(&mv);
    }
    if (err != noErr) reply_err(err, "move");
    else out_s("OK\n");
    FlushVol(NULL, src.vRefNum);
}

/* ---------- sound test ---------- */

/* Plays a repeating four-note square-wave pattern for the given number of seconds. */
static OSErr cmd_tone(long seconds, long mode)
{
    static const short notes[4] = { 60, 64, 67, 72 };
    SndChannelPtr chan = NULL;
    SndCommand c;
    long i;
    OSErr err;
    if (seconds < 1) seconds = 1;
    if (seconds > 120) seconds = 120;
    if (mode == 1) {                       /* plain system beeps */
        for (i = 0; i < seconds && !gQuit && !gToneStop; i++) { SysBeep(30); yield_ticks(30); }
        return noErr;
    }
    err = SndNewChannel(&chan, 1 /* squareWaveSynth */, 0, NULL);
    if (err != noErr) return err;
    c.cmd = 43; c.param1 = 255; c.param2 = 0;          /* ampCmd */
    SndDoCommand(chan, &c, false);
    for (i = 0; i < seconds * 2 && !gQuit && !gToneStop; i++) {
        c.cmd = 40;                                     /* freqDurationCmd */
        c.param1 = 1000;                                /* half-milliseconds */
        c.param2 = notes[i & 3];
        err = SndDoCommand(chan, &c, false);
        if (err != noErr) break;
        yield_ticks(30);
    }
    SndDisposeChannel(chan, true);
    return err;
}

/* Started from the window button or the menu; a second press stops it. */
static void local_sound_test(void)
{
    if (gToneBusy) { gToneStop = true; return; }
    gToneBusy = true;
    gToneStop = false;
    if (gSoundButton) SetControlTitle(gSoundButton, "\pStop Sound");
    set_text(gLast, "sound test (20 s)");
    redraw();
    cmd_tone(20, 0);
    gToneBusy = false;
    gToneStop = false;
    if (gSoundButton) SetControlTitle(gSoundButton, "\pSound Test");
    set_text(gLast, "sound test done");
    redraw();
}

/* ---------- System Folder and startup disk ---------- */

/* _GetDefaultStartup (A07D) and _SetDefaultStartup (A07E): A0 = record pointer. */
static void default_startup(DefStartRec *rec, Boolean set)
{
    register long a0 __asm__("%a0") = (long)rec;
    if (set) __asm__ volatile(".short 0xA07E" : "+a"(a0) : : "%a1", "%d0", "%d1", "%d2", "cc", "memory");
    else __asm__ volatile(".short 0xA07D" : "+a"(a0) : : "%a1", "%d0", "%d1", "%d2", "cc", "memory");
}

static OSErr vol_info(short vRefNum, HParamBlockRec *pb, StringPtr name)
{
    memset(pb, 0, sizeof *pb);
    name[0] = 0;
    pb->volumeParam.ioNamePtr = name;
    pb->volumeParam.ioVRefNum = vRefNum;
    pb->volumeParam.ioVolIndex = 0;
    return PBHGetVInfoSync(pb);
}

/* Makes the given folder the volume's System Folder. */
static void cmd_bless(const char *path)
{
    FSSpec spec;
    CInfoPBRec ci;
    HParamBlockRec pb;
    Str255 name;
    long old = 0;
    OSErr err = make_spec(path, &spec);
    if (err == noErr) err = cat_info(&spec, &ci, name);
    if (err == noErr && !(ci.hFileInfo.ioFlAttrib & 0x10)) err = dirNFErr;
    if (err == noErr) err = vol_info(spec.vRefNum, &pb, name);
    if (err == noErr) {
        old = pb.volumeParam.ioVFndrInfo[0];
        pb.volumeParam.ioVFndrInfo[0] = ci.dirInfo.ioDrDirID;
        pb.volumeParam.ioNamePtr = NULL;
        err = PBSetVInfoSync(&pb);
    }
    if (err == noErr) err = FlushVol(NULL, spec.vRefNum);
    if (err != noErr) reply_err(err, "bless");
    else { out_s("OK "); out_n(ci.dirInfo.ioDrDirID); out_c(' '); out_n(old); out_c('\n'); }
}

/* With no argument reports the current startup device; with a volume path selects it. */
static void cmd_startup(const char *path)
{
    DefStartRec rec;
    FSSpec spec;
    HParamBlockRec pb;
    Str255 name;
    OSErr err = noErr;
    if (path) {
        err = make_spec(path, &spec);
        if (err == noErr) err = vol_info(spec.vRefNum, &pb, name);
        if (err == noErr) {
            memset(&rec, 0, sizeof rec);
            rec.scsiDev.sdRefNum = pb.volumeParam.ioVDRefNum;
            default_startup(&rec, true);
        }
    }
    if (err != noErr) { reply_err(err, "startup"); return; }
    memset(&rec, 0, sizeof rec);
    default_startup(&rec, false);
    out_s("OK "); out_n(rec.scsiDev.sdRefNum); out_c(' ');
    out_hex(*(unsigned long *)&rec); out_c('\n');
}

/* ---------- command dispatch ---------- */

static void run_command(char *line)
{
    char *argv[8];
    int argc = 0, i;
    char *p = line;
    Boolean relaunch = false;
    OSErr err;

    for (i = 0; i < 8; i++) argv[i] = NULL;
    while (argc < 8) {
        argv[argc++] = p;
        while (*p && *p != '\t') p++;
        if (!*p) break;
        *p++ = 0;
    }
    gCmdCount++;
    set_text(gLast, argv[0]);
    if (argv[1]) {
        size_t n = strlen(gLast);
        if (n < 70) { gLast[n] = ' '; strncpy(gLast + n + 1, argv[1], 78 - n); gLast[79] = 0; }
    }
    redraw();

#define IS(name) (strcmp(argv[0], name) == 0)
#define NUM(k) parse_long(argv[k])
    if (IS("PING")) out_s("OK LCAgent " AGENT_VERSION "\n");
    else if (IS("INFO")) cmd_info();
    else if (IS("VOLS")) cmd_vols();
    else if (IS("LIST")) cmd_list(argv[1]);
    else if (IS("GET")) cmd_get(argv[1], argv[2]);
    else if (IS("PUT")) cmd_put(argv[1], argv[2], NUM(3), NUM(4), NUM(5));
    else if (IS("DEL")) cmd_simple_file(0, argv[1], NULL);
    else if (IS("MKDIR")) cmd_simple_file(1, argv[1], NULL);
    else if (IS("RENAME")) cmd_simple_file(2, argv[1], argv[2]);
    else if (IS("ICON")) cmd_icon(argv[1]);
    else if (IS("PROCS")) cmd_procs();
    else if (IS("REBOOT")) {
        /* Direct restart through the Shutdown Manager; volumes are flushed and unmounted. */
        out_s("OK\n");
        out_flush();
        memset(&gPB, 0, sizeof gPB);
        gPB.csParam.close.ulpTimeoutValue = 5;
        gPB.csParam.close.ulpTimeoutAction = 1;
        gPB.csParam.close.validityFlags = 0xC0;
        tcp_call(&gPB, TCPClose, false);
        yield_ticks(60);
        if (argv[1] && argv[1][0] == 'o') ShutDwnPower(); else ShutDwnStart();
    }
    else if (IS("BLESS")) cmd_bless(argv[1]);
    else if (IS("STARTUP")) cmd_startup(argv[1]);
    else if (IS("VOL")) {
        long v = (((unsigned long)SndSoundManagerVersion()) >> 24) & 0xFF;
        long level = 0, beep = 0;
        if (v < 3) reply_err(-4, "needs Sound Manager 3");
        else {
            err = noErr;
            if (argv[1]) err = SetDefaultOutputVolume(NUM(1));
            if (argv[2]) SetSysBeepVolume(NUM(2));
            GetDefaultOutputVolume(&level);
            GetSysBeepVolume(&beep);
            out_s("OK "); out_n(v); out_c(' '); out_hex((unsigned long)level); out_c(' ');
            out_hex((unsigned long)beep); out_c(' '); out_n(err); out_c('\n');
        }
    }
    else if (IS("TONE")) {
        err = cmd_tone(NUM(1), NUM(2));
        if (err != noErr) reply_err(err, "sound"); else out_s("OK\n");
    }
    else if (IS("SLOTS")) cmd_slots();
    else if (IS("MVFILE")) cmd_move_file(argv[1], argv[2]);
    else if (IS("SHOT")) cmd_shot(NUM(1), NUM(2));
    else if (IS("LAUNCH")) {
        err = launch_path(argv[1]);
        if (err != noErr) reply_err(err, "launch"); else out_s("OK\n");
    }
    else if (IS("RELAUNCH")) { out_s("OK\n"); relaunch = true; }
    else if (IS("AEVT")) {
        err = send_event((OSType)NUM(1), (OSType)NUM(2), (OSType)NUM(3));
        if (err != noErr) reply_err(err, "event"); else out_s("OK\n");
    }
    else if (IS("FRONT")) {
        ProcessSerialNumber psn;
        err = find_process((OSType)NUM(1), &psn);
        if (err == noErr) err = SetFrontProcess(&psn);
        if (err != noErr) reply_err(err, "front"); else out_s("OK\n");
    }
    else if (IS("MOVE")) { move_mouse(NUM(1), NUM(2)); out_s("OK\n"); }
    else if (IS("MDOWN")) { LM_MBSTATE = 0x00; post_event(mouseDown, 0); out_s("OK\n"); }
    else if (IS("MUP")) { LM_MBSTATE = 0x80; post_event(mouseUp, 0); out_s("OK\n"); }
    else if (IS("CLICK")) {
        long count = argv[3] ? NUM(3) : 1;
        move_mouse(NUM(1), NUM(2));
        yield_ticks(3);
        while (count-- > 0) {
            /* Queue press and release together: a program tracking the press spins
               without yielding, so the release must already be waiting for it. */
            post_event(mouseDown, 0);
            post_event(mouseUp, 0);
            LM_MBSTATE = 0x80;
            yield_ticks(6);
        }
        out_s("OK\n");
    }
    else if (IS("KEY")) { cmd_key(NUM(1), NUM(2), NUM(3)); out_s("OK\n"); }
    else if (IS("TYPE")) {
        const char *t = argv[1] ? argv[1] : "";
        for (; *t; t++) {
            post_event(keyDown, (long)(unsigned char)*t);
            post_event(keyUp, (long)(unsigned char)*t);
            yield_ticks(2);
        }
        out_s("OK\n");
    }
    else if (IS("PEEK")) {
        long n = NUM(2);
        if (n < 0 || n > 4096) reply_err(-3, "length");
        else { out_s("OK "); out_n(n); out_c('\n'); out_bytes((void *)NUM(1), n); }
    }
    else if (IS("QUIT")) { out_s("OK\n"); gQuit = true; }
    else reply_err(-100, "unknown command");
#undef IS
#undef NUM
    out_flush();

    if (relaunch) {
        /* Free the port, start the replacement, then leave. */
        memset(&gPB, 0, sizeof gPB);
        gPB.csParam.close.ulpTimeoutValue = 10;
        gPB.csParam.close.ulpTimeoutAction = 1;
        gPB.csParam.close.validityFlags = 0xC0;
        tcp_call(&gPB, TCPClose, false);
        memset(&gPB, 0, sizeof gPB);
        tcp_call(&gPB, TCPRelease, false);
        gStream = NULL;
        launch_path(argv[1]);
        gQuit = true;
    }
}

static void process_input(void)
{
    for (;;) {
        unsigned short i, end = 0;
        Boolean found = false;
        for (i = 0; i < gInLen; i++) {
            if (gIn[i] == '\n') { found = true; end = i; break; }
        }
        if (!found) {
            if (gInLen >= sizeof gIn) gInLen = 0;   /* overlong line: discard */
            return;
        }
        gIn[end] = 0;
        if (end > 0 && gIn[end - 1] == '\r') gIn[end - 1] = 0;
        gInPos = (unsigned short)(end + 1);
        run_command(gIn);
        if (gDead || gQuit || !gStream) return;
        if (gInPos < gInLen) memmove(gIn, gIn + gInPos, (size_t)(gInLen - gInPos));
        gInLen = (unsigned short)(gInLen > gInPos ? gInLen - gInPos : 0);
        gInPos = 0;
    }
}

static void net_idle(void)
{
    if (!gStream) return;
    if (gState == stIdle) {
        if (TickCount() >= gRetryAt) { start_listen(); }
    } else if (gState == stListening) {
        if (gOpenPB.ioResult == 1) return;
        if (gOpenPB.ioResult == noErr) {
            gState = stConnected;
            status("connected", 0);
            start_rcv();
        } else {
            status("listen error", gOpenPB.ioResult);
            drop_connection();
            gRetryAt = TickCount() + 180;
        }
    } else {
        if (gRcvPB.ioResult == 1) return;
        if (gRcvPB.ioResult != noErr) {
            drop_connection();
            status("listening on port 6800", 0);
            return;
        }
        gInLen = (unsigned short)(gInLen + gRcvPB.csParam.receive.rcvBuffLen);
        process_input();
        if (gQuit || !gStream) return;
        if (gDead) { drop_connection(); status("listening on port 6800", 0); return; }
        start_rcv();
    }
}

static void net_open(void)
{
    GetAddrParamBlock ab;
    Ptr rcv;
    OSErr err = OpenDriver("\p.IPP", &gDrv);
    if (err != noErr) { status("MacTCP driver error", err); return; }

    memset(&ab, 0, sizeof ab);
    ab.ioCRefNum = gDrv;
    ab.csCode = ipctlGetAddr;
    if (PBControlSync((ParmBlkPtr)&ab) == noErr) gMyIP = ab.ourAddress;

    rcv = NewPtr(RCV_BUF_SIZE);
    if (!rcv) { status("out of memory", 0); return; }
    memset(&gPB, 0, sizeof gPB);
    gPB.csParam.create.rcvBuff = rcv;
    gPB.csParam.create.rcvBuffLen = RCV_BUF_SIZE;
    gStream = NULL;
    err = tcp_call(&gPB, TCPCreate, false);
    if (err != noErr) { status("TCPCreate error", err); return; }
    gStream = gPB.tcpStream;
    {
        char text[80], *p;
        strcpy(text, "listening on ");
        p = text + strlen(text);
        p = fmt_num(p, (gMyIP >> 24) & 255); *p++ = '.';
        p = fmt_num(p, (gMyIP >> 16) & 255); *p++ = '.';
        p = fmt_num(p, (gMyIP >> 8) & 255); *p++ = '.';
        p = fmt_num(p, gMyIP & 255);
        strcpy(p, " port 6800");
        status(text, 0);
    }
    start_listen();
}

static void net_close(void)
{
    if (!gStream) return;
    memset(&gPB, 0, sizeof gPB);
    tcp_call(&gPB, TCPRelease, false);
    gStream = NULL;
}

/* ---------- application shell ---------- */

static void do_menu(long choice)
{
    short menu = (short)(choice >> 16), item = (short)(choice & 0xFFFF);
    Str255 name;
    if (menu == 128 && item > 2) {
        GetMenuItemText(GetMenuHandle(128), item, name);
        OpenDeskAcc(name);
    } else if (menu == 129 && item == 1) {
        HiliteMenu(0);
        local_sound_test();
    } else if (menu == 129 && item == 3) {
        gQuit = true;
    }
    HiliteMenu(0);
}

static void handle_event(EventRecord *ev)
{
    WindowPtr w;
    short part;
    switch (ev->what) {
    case mouseDown:
        part = FindWindow(ev->where, &w);
        if (part == inMenuBar) do_menu(MenuSelect(ev->where));
        else if (part == inSysWindow) SystemClick(ev, w);
        else if (part == inDrag) DragWindow(w, ev->where, &qd.screenBits.bounds);
        else if (part == inContent) {
            ControlHandle ctl;
            Point pt = ev->where;
            GrafPtr save;
            if (w != FrontWindow()) SelectWindow(w);
            GetPort(&save);
            SetPort(w);
            GlobalToLocal(&pt);
            if (w == gWin && FindControl(pt, w, &ctl) && ctl == gSoundButton && TrackControl(ctl, pt, NULL)) {
                SetPort(save);
                local_sound_test();
            } else SetPort(save);
        }
        break;
    case keyDown:
        if (ev->modifiers & cmdKey) do_menu(MenuKey((short)(ev->message & charCodeMask)));
        break;
    case updateEvt:
        w = (WindowPtr)ev->message;
        BeginUpdate(w);
        if (w == gWin) redraw();
        EndUpdate(w);
        break;
    default:
        break;
    }
}

int main(void)
{
    EventRecord ev;
    MenuHandle m;
    Rect r;

    MaxApplZone();
    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    m = NewMenu(128, "\p\024");
    AppendMenu(m, "\pLCAgent;(-");
    AppendResMenu(m, 0x44525652L);
    InsertMenu(m, 0);
    m = NewMenu(129, "\pFile");
    AppendMenu(m, "\pSound Test/T;(-;Quit/Q");
    InsertMenu(m, 0);
    DrawMenuBar();

    SetRect(&r, 8, 44, 328, 116);
    gWin = NewWindow(NULL, &r, "\pLCAgent", true, noGrowDocProc, (WindowPtr)-1, false, 0);
    SetRect(&r, 8, 42, 128, 62);
    gSoundButton = NewControl(gWin, &r, "\pSound Test", true, 0, 0, 1, pushButProc, 0);
    redraw();

    net_open();

    while (!gQuit) {
        long sleep = (gState == stConnected) ? 1 : 6;
        if (WaitNextEvent(everyEvent, &ev, sleep, NULL)) handle_event(&ev);
        net_idle();
    }
    net_close();
    return 0;
}
