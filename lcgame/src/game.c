/* Pip's Island for 68k Macintosh (System 7, 256 colours): window, keyboard, menus, sound,
   the screens around the game (title, saved games, level map, hero, settings, story) and the
   saved file. The game itself is in engine.c, the sound synthesis in sound.c. */
#include <Multiverse.h>
#include <string.h>
#include <stddef.h>
#include "engine.h"
#include "sound.h"

enum { mApple = 128, mGame, mView, mSound };
#define HUD_H 18
#define MAX_LEVELS 32
#define PER_WORLD 6
#define SLOTS 3
#define LEVL 0x4C45564CL

/* What is kept of one level: bit 0 finished, bit 1 sun shard found, bit 2 finished within the
   time to beat. Each bit is one star. */
enum { F_DONE = 1, F_SHARD = 2, F_FAST = 4 };

typedef struct {
    short used, unlocked, level, fur, outfit, spare;
    long best[MAX_LEVELS];              /* best time per level in ticks, 0 = not finished yet */
    unsigned char flags[MAX_LEVELS];
} Slot;

typedef struct {
    long magic;                         /* 'PipP' */
    short version, slot, size, interlace, music, effects;
    Slot slots[SLOTS];
} Prefs;

enum { S_PLAY, S_TITLE, S_NEW, S_LOAD, S_MAP, S_HERO, S_SETTINGS, S_PAUSE, S_RESULT, S_STORY };

static WindowPtr gWin;
static PixMap gPix;
static Ptr gBuf;
static short gW, gH;
static Boolean gQuit, gFront = true, gShowFps, gWasWon, gSameColours;
static long gLastTick, gFpsTick, gHudTick, gEventTick, gAboutUntil, gWonAt;
static short gFrames, gFps, gLevel, gLevelCount;
static char gHudText[128];
static volatile long gOptLast;           /* tick of the last press of Option, 0 for none */
static long gVirt[5];                   /* typed keys count as held for a moment */
static long gT[4], gTShow[4], gPShow[6];
static Prefs gPrefs;
static char gNames[MAX_LEVELS][28];

#define SLOT (gPrefs.slots[gPrefs.slot])

static SndChannelPtr gFxChan, gMusicChan;
static Ptr gFx[FX_COUNT], gMusic;
static short gMusicWorld = -1;
static long gMusicTicks, gMusicUntil;
static Boolean gMusicOn;

static const short kSizes[4][2] = { { 256, 192 }, { 384, 256 }, { 512, 320 }, { 256, 144 } };
static const char *kSizeNames[4] = { "Small", "Medium", "Large", "Wide" };
static const char *kWorlds[4] = { "Meadow", "Dunes", "Peaks", "Ember Isles" };
static const char *kFurs[8] = { "Orange", "Grey", "Snow", "Night", "Blue", "Pink", "Green", "Gold" };
static const short kFurStars[8] = { 0, 0, 4, 8, 12, 18, 24, 36 };
static const char *kOutfits[6] = { "None", "Scarf", "Cap", "Shades", "Cape", "Crown" };
static const short kOutfitStars[6] = { 0, 6, 15, 27, 42, 0 };       /* the crown: all four crystal pieces */

static uint32_t clock_ticks(void) { return (uint32_t)TickCount(); }

/* ---------------------------------------------------------------- saved file */

static OSErr prefs_open(short *ref, Boolean create)
{
    short v;
    long d;
    OSErr e = FindFolder((short)-32768, 0x70726566L, true, &v, &d);       /* Preferences folder */
    if (e) return e;
    e = HOpen(v, d, "\pPip's Island Prefs", 3, ref);
    if (e == -43 && create) {                                              /* file not found */
        e = HCreate(v, d, "\pPip's Island Prefs", 0x50697049L, 0x70726566L);
        if (!e) e = HOpen(v, d, "\pPip's Island Prefs", 3, ref);
    }
    return e;
}

static void prefs_load(void)
{
    static Prefs p;
    short ref, i;
    long n = sizeof gPrefs;
    memset(&gPrefs, 0, sizeof gPrefs);
    gPrefs.magic = 0x50697050L; gPrefs.version = 3; gPrefs.effects = 1;    /* music off: it costs about one frame a second on an LC */
    if (prefs_open(&ref, false)) return;
    memset(&p, 0, sizeof p);
    if (!FSRead(ref, &n, &p) && n == sizeof p && p.magic == 0x50697050L && p.version == 3) gPrefs = p;
    FSClose(ref);
    if (gPrefs.size < 0 || gPrefs.size > 3) gPrefs.size = 0;
    if (gPrefs.slot < 0 || gPrefs.slot >= SLOTS) gPrefs.slot = 0;
    for (i = 0; i < SLOTS; i++) {
        Slot *s = &gPrefs.slots[i];
        if (s->unlocked < 0 || s->unlocked >= gLevelCount) s->unlocked = (short)(s->unlocked < 0 ? 0 : gLevelCount - 1);
        if (s->level < 0 || s->level > s->unlocked) s->level = s->unlocked;
        if (s->fur < 0 || s->fur > 7) s->fur = 0;
        if (s->outfit < 0 || s->outfit > 5) s->outfit = 0;
    }
}

static void prefs_save(void)
{
    short ref;
    long n = sizeof gPrefs;
    if (prefs_open(&ref, true)) return;
    SetFPos(ref, 1, 0);
    FSWrite(ref, &n, &gPrefs);
    SetEOF(ref, sizeof gPrefs);
    FSClose(ref);
}

/* Stars, sun shards and crystal pieces of a saved game. */
static short count_flag(const Slot *s, short flag)
{
    short i, n = 0;
    for (i = 0; i < gLevelCount; i++) if (s->flags[i] & flag) n++;
    return n;
}
static short stars_of(const Slot *s) { return (short)(count_flag(s, F_DONE) + count_flag(s, F_SHARD) + count_flag(s, F_FAST)); }
static short crystals_of(const Slot *s)
{
    short w, n = 0;
    for (w = 0; (w + 1) * PER_WORLD <= gLevelCount; w++) if (s->flags[w * PER_WORLD + PER_WORLD - 1] & F_DONE) n++;
    return n;
}
static short world_count(void) { return (short)((gLevelCount + PER_WORLD - 1) / PER_WORLD); }
static Boolean fur_open(short k) { return stars_of(&SLOT) >= kFurStars[k]; }
static Boolean outfit_open(short k) { return k == 5 ? crystals_of(&SLOT) >= world_count() : stars_of(&SLOT) >= kOutfitStars[k]; }

/* ---------------------------------------------------------------- sound */

#define HEADER ((long)offsetof(SoundHeader, sampleArea))

static Ptr sound_block(long samples)
{
    Ptr p = NewPtrClear(HEADER + samples);
    if (p) {
        SoundHeader *h = (SoundHeader *)p;
        h->sampleRate = 0x56EE8BA3L;                 /* 22254.5 Hz */
        h->baseFrequency = 60;
    }
    return p;
}

static void sound_init(void)
{
    short i;
    if (SndNewChannel(&gFxChan, sampledSynth, 0x80, NULL)) { gFxChan = NULL; return; }
    if (SndNewChannel(&gMusicChan, sampledSynth, 0x80, NULL)) gMusicChan = NULL;
    gMusic = sound_block(SND_MUSIC_MAX);
    if (!gMusic) return;
    for (i = 0; i < FX_COUNT; i++) {                 /* worked out in the music block, then cut to size */
        long n = snd_effect(i, (unsigned char *)gMusic + HEADER);
        gFx[i] = sound_block(n);
        if (gFx[i]) { ((SoundHeader *)gFx[i])->length = n; BlockMove(gMusic + HEADER, gFx[i] + HEADER, n); }
    }
}

static void channel_stop(SndChannelPtr c)
{
    SndCommand cmd;
    if (!c) return;
    cmd.cmd = flushCmd; cmd.param1 = 0; cmd.param2 = 0;
    SndDoImmediate(c, &cmd);
    cmd.cmd = quietCmd;
    SndDoImmediate(c, &cmd);
}

static void channel_play(SndChannelPtr c, Ptr block)
{
    SndCommand cmd;
    cmd.cmd = bufferCmd; cmd.param1 = 0; cmd.param2 = (long)block;
    SndDoCommand(c, &cmd, true);
}

static void play_fx(short which)
{
    if (!gFxChan || !gPrefs.effects || !gFx[which]) return;
    channel_stop(gFxChan);
    channel_play(gFxChan, gFx[which]);
}

static void music_stop(void)
{
    if (gMusicOn) channel_stop(gMusicChan);
    gMusicOn = false;
}

/* Starts (or restarts) the tune of the current world. */
static void music_start(void)
{
    short world = (short)((gLevel / PER_WORLD) & 3);
    music_stop();
    if (!gMusicChan || !gMusic || !gPrefs.music) return;
    if (world != gMusicWorld) {
        long n = snd_music(world, (unsigned char *)gMusic + HEADER);
        ((SoundHeader *)gMusic)->length = n;
        gMusicTicks = (n * 59) / SND_RATE;             /* a little short, so the queue never runs dry */
        gMusicWorld = world;
    }
    channel_play(gMusicChan, gMusic);
    channel_play(gMusicChan, gMusic);
    gMusicUntil = TickCount() + 2 * gMusicTicks;
    gMusicOn = true;
}

static void music_idle(long now)
{
    if (gMusicOn && gMusicUntil - now < gMusicTicks) { channel_play(gMusicChan, gMusic); gMusicUntil += gMusicTicks; }
}

/* ---------------------------------------------------------------- status bar */

static void num(char **p, long v, short digits)
{
    char t[12];
    short n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v > 0 || n < digits);
    while (n > 0) *(*p)++ = t[--n];
}

static void text(char **p, const char *s) { while (*s) *(*p)++ = *s++; }

static void clock_text(char **p, long ticks)
{
    long secs = ticks / 60;
    num(p, secs / 60, 1); *(*p)++ = ':'; num(p, secs % 60, 2);
}

static void draw_hud(Boolean force)
{
    EngStatus st;
    char line[160], *p = line;
    Rect r;
    Str255 ps;
    Boolean wide = gW > 300;

    eng_status(&st);
    if (TickCount() < gAboutUntil) text(&p, wide ? "Pip's Island: find every gem, then stand on the golden pad" : "Find the gems, then the gold pad");
    else if (st.won) {
        if (wide) { text(&p, st.name); text(&p, " done in "); } else text(&p, "Done in ");
        clock_text(&p, st.ticks);
        text(&p, "!  Press Return");
    } else if (gShowFps) {
        short i;
        num(&p, gFps, 1); text(&p, " fps");
        for (i = 0; i < 4; i++) { *p++ = ' '; num(&p, gTShow[i], 1); }
        text(&p, " |");
        for (i = 0; i < 6; i++) { *p++ = ' '; num(&p, gPShow[i], 1); }
    } else {
        if (wide) { text(&p, st.name); text(&p, "    "); }
        else { *p++ = st.name[0]; *p++ = st.name[1]; *p++ = st.name[2]; text(&p, "  "); }
        text(&p, "Gems "); num(&p, st.gems, 1); *p++ = '/'; num(&p, st.total, 1);
        text(&p, wide ? "    Time " : "  "); clock_text(&p, st.ticks);
        if (st.star == 2) text(&p, wide ? "    Sun shard!" : "  Shard!");
        if (st.gems == st.total) text(&p, wide ? "    Go to the golden pad!" : "  Gold pad!");
        else if (wide && st.par) { text(&p, "    Beat "); clock_text(&p, st.par * 60L); }
    }
    *p = 0;
    if (!force && strcmp(line, gHudText) == 0) return;
    strcpy(gHudText, line);
    SetPort(gWin);
    SetRect(&r, 0, gH, gW, gH + HUD_H);
    PaintRect(&r);
    ForeColor(whiteColor);
    ps[0] = (unsigned char)strlen(line);
    memcpy(ps + 1, line, ps[0]);
    MoveTo(6, gH + 13);
    DrawString(ps);
    ForeColor(blackColor);
}

/* Copies the picture straight into screen memory. Only when the window is in front and
   nothing covers it, the screen has our colours and the window starts on a 4-pixel boundary;
   returns false otherwise and CopyBits does the job. */
static Boolean gAllNext = true;                 /* copy every row next time, not just one field */

static Boolean blit_direct(Boolean all)
{
    GDHandle gd = GetMainDevice();
    PixMapHandle pm;
    RgnHandle vis = gWin->visRgn;
    Rect r, box;
    Point p;
    long rowBytes, words = gW >> 2;
    unsigned long *src, *dst;
    short y, step;
    Byte mode = 1;

    if (!gSameColours || !gd || FrontWindow() != gWin || (**vis).rgnSize != 10) return false;
    box = (**vis).rgnBBox;
    if (box.left > 0 || box.top > 0 || box.right < gW || box.bottom < gH + HUD_H) return false;
    pm = (**gd).gdPMap;
    p.h = 0; p.v = 0;
    LocalToGlobal(&p);
    if ((p.h & 3) || p.h < (**pm).bounds.left || p.v < (**pm).bounds.top ||
        p.h + gW > (**pm).bounds.right || p.v + gH > (**pm).bounds.bottom) return false;
    rowBytes = (**pm).rowBytes & 0x3FFF;
    SetRect(&r, p.h, p.v, (short)(p.h + gW), (short)(p.v + gH));
    p.h = 0; p.v = 0;
    ShieldCursor(&r, p);
    dst = (unsigned long *)(void *)((**pm).baseAddr + (r.top - (**pm).bounds.top) * rowBytes + (r.left - (**pm).bounds.left));
    src = (unsigned long *)(void *)gBuf;
    SwapMMUMode(&mode);
    if (all || eng_field() < 0) { y = 0; step = 1; }
    else {                                       /* interlaced: only the rows drawn this time */
        y = (short)eng_field(); step = 2;
        if (y) { src = (unsigned long *)(void *)((char *)src + ENG_MAX_W); dst = (unsigned long *)(void *)((char *)dst + rowBytes); }
    }
    for (; y < gH; y += step) {
        eng_copy(dst, src, words * 4);
        src = (unsigned long *)(void *)((char *)src + (long)ENG_MAX_W * step);
        dst = (unsigned long *)(void *)((char *)dst + rowBytes * step);
    }
    SwapMMUMode(&mode);
    ShowCursor();
    return true;
}

static void blit(void)
{
    Rect r;
    SetPort(gWin);
    if (blit_direct(gAllNext)) { gAllNext = false; return; }
    gAllNext = true;                             /* the screen may hold something else: next time, every row */
    SetRect(&r, 0, 0, gW, gH);
    CopyBits((BitMap *)&gPix, &gWin->portBits, &r, &r, srcCopy, NULL);
}

/* ---------------------------------------------------------------- levels */

static void play(void);

static void load_level(short n)
{
    Handle level;
    if (n < 0) n = 0;
    if (n >= gLevelCount) n = (short)(gLevelCount - 1);
    level = GetResource(LEVL, (short)(128 + n));
    if (!level) return;
    HLock(level);
    if (eng_load((unsigned char *)*level, GetHandleSize(level)) == 0) gLevel = n;
    HUnlock(level);
    eng_star_owned((SLOT.flags[gLevel] & F_SHARD) != 0);
    gWasWon = false;
    gHudText[0] = 0;
    if (SLOT.level != gLevel) { SLOT.level = gLevel; prefs_save(); }
    gLastTick = TickCount();
}

static void set_size(short size)
{
    Rect s = qd.screenBits.bounds;
    short w = kSizes[size][0], h = kSizes[size][1], i;
    MenuHandle m = GetMenuHandle(mView);
    if (w > s.right - s.left) w = (short)((s.right - s.left) & ~3);
    if (h + HUD_H > s.bottom - s.top - 42) h = (short)(s.bottom - s.top - 42 - HUD_H);
    gW = w; gH = h;
    SizeWindow(gWin, w, (short)(h + HUD_H), true);
    MoveWindow(gWin, (short)((s.right - s.left - w) / 2), (short)(40 + (s.bottom - s.top - 42 - h - HUD_H) / 2), false);
    gPix.rowBytes = (short)(ENG_MAX_W | 0x8000);
    SetRect(&gPix.bounds, 0, 0, ENG_MAX_W, ENG_MAX_H);
    eng_view((unsigned char *)gBuf, ENG_MAX_W, w, h);
    for (i = 0; i < 4; i++) CheckItem(m, (short)(i + 1), i == size);
    CheckItem(m, 6, gPrefs.interlace != 0);
    eng_interlace(gPrefs.interlace);
    gAllNext = true;
    gHudText[0] = 0;
    if (gPrefs.size != size) { gPrefs.size = size; prefs_save(); }
}

static void sound_menu(void)
{
    MenuHandle m = GetMenuHandle(mSound);
    CheckItem(m, 1, gPrefs.music != 0);
    CheckItem(m, 2, gPrefs.effects != 0);
}

/* ---------------------------------------------------------------- screens

   Everything outside the game itself is a list of rows drawn in the window: up and down move
   the bar, left and right change a value, Return (or a click) chooses, Esc goes back. */

#define MAX_ROWS 10
typedef struct { char text[56]; Boolean on, plain; } Row;      /* plain: a line of text, never chosen */

static short gScreen = S_TITLE, gBack = S_TITLE, gSel, gRowCount, gMapWorld, gConfirm = -1, gStory, gAngle = 512;
static short gTryFur, gTryOutfit;
static Row gRows[MAX_ROWS];
static char gTitle[48], gFoot[72];
static Boolean gDirty = true, gPortrait, gStoryNext;
static long gSpinTick;

static void row(const char *s, Boolean on)
{
    Row *r;
    if (gRowCount >= MAX_ROWS) return;
    r = &gRows[gRowCount++];
    { size_t n = strlen(s); if (n > sizeof r->text - 1) n = sizeof r->text - 1; memcpy(r->text, s, n); r->text[n] = 0; }
    r->on = on; r->plain = false;
}
static void line(const char *s) { row(s, false); gRows[gRowCount - 1].plain = true; }

static void slot_text(char *out, short i)
{
    const Slot *s = &gPrefs.slots[i];
    char *p = out;
    text(&p, "Game "); num(&p, i + 1, 1); text(&p, ": ");
    if (!s->used) text(&p, "empty");
    else {
        text(&p, kWorlds[(s->unlocked / PER_WORLD) & 3]); text(&p, ", "); num(&p, stars_of(s), 1); text(&p, " stars");
        if (i == gPrefs.slot) text(&p, " *");
    }
    *p = 0;
}

static void progress_text(char *out)
{
    char *p = out;
    text(&p, "Stars "); num(&p, stars_of(&SLOT), 1); *p++ = '/'; num(&p, gLevelCount * 3, 1);
    text(&p, "  Shards "); num(&p, count_flag(&SLOT, F_SHARD), 1); *p++ = '/'; num(&p, gLevelCount, 1);
    text(&p, "  Crystal "); num(&p, crystals_of(&SLOT), 1); *p++ = '/'; num(&p, world_count(), 1);
    *p = 0;
}

static const char *kStory[6][7] = {
    { "A storm has put out the lighthouse", "of Pip's Island. Its Sun Crystal", "broke in four and fell on the Meadow,",
      "the Dunes, the Peaks and the Ember", "Isles. Find the four pieces, Pip,", "and gather the sun shards on the way.", NULL },
    { "The Meadow's piece of the crystal", "is yours. Far away, the lighthouse", "gives a first faint glow.", "",
      "The Dunes are now open.", NULL },
    { "The Dunes' piece is found: two of", "four. Ships can see the lighthouse", "again on clear nights.", "",
      "The Peaks are now open.", NULL },
    { "Three pieces! The light now reaches", "the snow of the Peaks. One piece is", "left, in the fire of the Ember Isles.", "",
      "The Ember Isles are now open.", NULL },
    { "The four pieces are one again, and", "the lighthouse shines over all of", "Pip's Island. Well done, Pip!", "",
      "The crown is yours: see Hero.", "Sun shards left to find:", NULL },
    { "The four pieces are one again, and", "with every sun shard the light now", "reaches every shore. A perfect quest!", "",
      "The crown is yours: see Hero.", NULL },
};

static void build(void)
{
    char t[64], *p;
    short i;
    EngStatus st;
    gRowCount = 0; gFoot[0] = 0; gPortrait = false;
    switch (gScreen) {
    case S_TITLE:
        strcpy(gTitle, "Pip's Island");
        row("Continue", SLOT.used != 0);
        row("New Game", true); row("Load Game", true); row("Hero", SLOT.used != 0); row("Settings", true); row("Quit", true);
        if (SLOT.used) progress_text(gFoot); else strcpy(gFoot, "Relight the lighthouse!");
        gPortrait = true;
        break;
    case S_NEW:
    case S_LOAD:
        strcpy(gTitle, gScreen == S_NEW ? "New Game: where to keep it?" : "Load Game");
        for (i = 0; i < SLOTS; i++) {
            if (gScreen == S_NEW && gConfirm == i) { p = t; text(&p, "Game "); num(&p, i + 1, 1); text(&p, ": erase it? Return = yes"); *p = 0; }
            else slot_text(t, i);
            row(t, gScreen == S_NEW || gPrefs.slots[i].used);
        }
        row("Back", true);
        strcpy(gFoot, "The game is saved after every level.");
        break;
    case S_MAP:
        p = gTitle; text(&p, "World "); num(&p, gMapWorld + 1, 1); text(&p, ": "); text(&p, kWorlds[gMapWorld & 3]); *p = 0;
        for (i = 0; i < PER_WORLD && gMapWorld * PER_WORLD + i < gLevelCount; i++) {
            short n = (short)(gMapWorld * PER_WORLD + i);
            unsigned char f = SLOT.flags[n];
            p = t; text(&p, gNames[n]);
            if (n > SLOT.unlocked) text(&p, "  (locked)");
            else {
                text(&p, "  ");
                *p++ = (f & F_DONE) ? '*' : '-'; *p++ = (f & F_SHARD) ? '*' : '-'; *p++ = (f & F_FAST) ? '*' : '-';
                if (SLOT.best[n]) { text(&p, "  "); clock_text(&p, SLOT.best[n]); }
            }
            *p = 0;
            row(t, n <= SLOT.unlocked);
        }
        row("< Other world >", true);
        row("Back", true);
        progress_text(gFoot);
        break;
    case S_HERO:
        strcpy(gTitle, "Hero");
        p = t; text(&p, "Fur: "); text(&p, kFurs[gTryFur]);
        if (!fur_open(gTryFur)) { text(&p, " ("); num(&p, kFurStars[gTryFur], 1); text(&p, " stars)"); }
        *p = 0; row(t, true);
        p = t; text(&p, "Outfit: "); text(&p, kOutfits[gTryOutfit]);
        if (!outfit_open(gTryOutfit)) { if (gTryOutfit == 5) text(&p, " (4 crystals)"); else { text(&p, " ("); num(&p, kOutfitStars[gTryOutfit], 1); text(&p, " stars)"); } }
        *p = 0; row(t, true);
        row("Done", true);
        p = gFoot; text(&p, "Left/Right changes.  You have "); num(&p, stars_of(&SLOT), 1); text(&p, " stars."); *p = 0;
        gPortrait = true;
        break;
    case S_SETTINGS:
        strcpy(gTitle, "Settings");
        p = t; text(&p, "Picture: "); text(&p, kSizeNames[gPrefs.size]); *p = 0; row(t, true);
        row(gPrefs.interlace ? "Interlaced: on (faster)" : "Interlaced: off (sharper)", true);
        row(gPrefs.music ? "Music: on" : "Music: off (faster)", true);
        row(gPrefs.effects ? "Sound effects: on" : "Sound effects: off", true);
        row("Done", true);
        strcpy(gFoot, "Arrows or WASD: move.  Space: jump.");
        break;
    case S_PAUSE:
        strcpy(gTitle, "Paused");
        row("Resume", true); row("Restart level", true); row("Level map", true); row("Hero", true); row("Settings", true); row("Save and go to title", true);
        eng_status(&st);
        p = gFoot; text(&p, st.name); text(&p, "  Gems "); num(&p, st.gems, 1); *p++ = '/'; num(&p, st.total, 1); *p = 0;
        break;
    case S_RESULT:
        eng_status(&st);
        p = gTitle; text(&p, st.name); text(&p, " done!"); *p = 0;
        p = t; text(&p, "Time "); clock_text(&p, st.ticks); text(&p, "   to beat "); clock_text(&p, st.par * 60L); *p = 0; line(t);
        line("[*] level finished");
        line((SLOT.flags[gLevel] & F_SHARD) ? "[*] sun shard found" : "[  ] sun shard: still hidden here");
        line((SLOT.flags[gLevel] & F_FAST) ? "[*] time beaten" : "[  ] time not beaten yet");
        row(gStoryNext ? "Continue" : (gLevel + 1 < gLevelCount ? "Next level" : "Level map"), true);
        row("Play again", true);
        row("Level map", true);
        progress_text(gFoot);
        break;
    case S_STORY:
        strcpy(gTitle, gStory == 0 ? "The dark lighthouse" : (gStory >= 4 ? "The light is back!" : "A piece of the crystal"));
        for (i = 0; kStory[gStory][i]; i++) line(kStory[gStory][i]);
        if (gStory == 4) { p = gRows[gRowCount - 1].text + strlen(gRows[gRowCount - 1].text); *p++ = ' '; num(&p, gLevelCount - count_flag(&SLOT, F_SHARD), 1); *p = 0; }
        row("Continue", true);
        break;
    }
    if (gSel >= gRowCount) gSel = (short)(gRowCount - 1);
    while (gSel < gRowCount - 1 && (!gRows[gSel].on || gRows[gSel].plain)) gSel++;
    while (gSel > 0 && (!gRows[gSel].on || gRows[gSel].plain)) gSel--;
    gDirty = true;
}

static void open_screen(short s)
{
    if (gScreen == S_PLAY && s != S_PLAY) music_stop();
    gScreen = s; gSel = 0; gConfirm = -1;
    if (s == S_HERO) { gTryFur = SLOT.fur; gTryOutfit = SLOT.outfit; eng_hero(gTryFur, gTryOutfit); }
    if (s == S_MAP) gSel = (short)(SLOT.level % PER_WORLD);
    build();
}

static void play(void)
{
    gScreen = S_PLAY;
    eng_hero(SLOT.fur, SLOT.outfit);
    gHudText[0] = 0; gAllNext = true;
    gLastTick = TickCount();
    if (!gMusicOn || (gLevel / PER_WORLD) != gMusicWorld) music_start();
    SetPort(gWin);
    { Rect r; SetRect(&r, 0, 0, gW, gH + HUD_H); PaintRect(&r); }
}

/* Where the rows are drawn: a 256 by 162 area in the middle of the window. */
static short area_x(void) { return (short)((gW - 256) / 2); }
static short area_y(void) { return (short)((gH + HUD_H - 162) / 2); }
#define ROW_Y(i) ((short)(area_y() + 30 + (i) * 14))

static void colour(unsigned short r, unsigned short g, unsigned short b)
{
    RGBColor c;
    c.red = r; c.green = g; c.blue = b;
    RGBForeColor(&c);
}

static void say(short x, short y, const char *s)
{
    Str255 ps;
    ps[0] = (unsigned char)strlen(s);
    memcpy(ps + 1, s, ps[0]);
    MoveTo(x, y);
    DrawString(ps);
}

static void draw_portrait(void)
{
    Rect r;
    short x = (short)((area_x() + 152) & ~3), y = (short)(area_y() + 26);
    eng_portrait(gAngle, x, y, 96, 104);
    SetRect(&r, x, y, (short)(x + 96), (short)(y + 104));
    CopyBits((BitMap *)&gPix, &gWin->portBits, &r, &r, srcCopy, NULL);
    gAllNext = true;
}

static void draw_screen(void)
{
    Rect r;
    short i, x = (short)(area_x() + 12), wide = gPortrait ? 136 : 232;
    SetPort(gWin);
    ForeColor(blackColor);
    SetRect(&r, 0, 0, gW, gH + HUD_H);
    PaintRect(&r);
    TextFont(0); TextSize(12); TextFace(0);
    colour(0xFFFF, 0xD000, 0x3000);
    say(x, (short)(area_y() + 18), gTitle);
    TextFont(3); TextSize(9); TextFace(bold);
    for (i = 0; i < gRowCount; i++) {
        const Row *w = &gRows[i];
        if (i == gSel && w->on) {
            colour(0x2000, 0x5000, 0xC000);
            SetRect(&r, (short)(x - 4), (short)(ROW_Y(i) - 1), (short)(x + wide), (short)(ROW_Y(i) + 12));
            PaintRect(&r);
        }
        if (w->plain) colour(0xD800, 0xE400, 0xFFFF);
        else if (w->on) ForeColor(whiteColor);
        else colour(0x6000, 0x6000, 0x6800);
        say(x, (short)(ROW_Y(i) + 9), w->text);
    }
    colour(0x8000, 0xE000, 0xFFFF);
    say(x, (short)(area_y() + 156), gFoot);
    ForeColor(blackColor);
    if (gPortrait) draw_portrait();
    gDirty = false;
}

static void new_game(short slot)
{
    Slot *s = &gPrefs.slots[slot];
    memset(s, 0, sizeof *s);
    s->used = 1;
    gPrefs.slot = slot;
    prefs_save();
    load_level(0);
    gStory = 0; gStoryNext = false;
    open_screen(S_STORY);
}

/* dir: 0 the row is chosen, -1 / +1 left and right. */
static void act(short i, short dir)
{
    short n;
    if (i < 0 || i >= gRowCount || !gRows[i].on || gRows[i].plain) return;
    switch (gScreen) {
    case S_TITLE:
        if (dir) break;
        if (i == 0) { gMapWorld = (short)(SLOT.level / PER_WORLD); open_screen(S_MAP); }
        else if (i == 1) open_screen(S_NEW);
        else if (i == 2) open_screen(S_LOAD);
        else if (i == 3) { gBack = S_TITLE; open_screen(S_HERO); }
        else if (i == 4) { gBack = S_TITLE; open_screen(S_SETTINGS); }
        else gQuit = true;
        return;
    case S_NEW:
        if (dir) break;
        if (i == SLOTS) open_screen(S_TITLE);
        else if (gPrefs.slots[i].used && gConfirm != i) { gConfirm = i; build(); }
        else new_game(i);
        return;
    case S_LOAD:
        if (dir) break;
        if (i < SLOTS) { gPrefs.slot = i; prefs_save(); load_level(SLOT.level); gMapWorld = (short)(SLOT.level / PER_WORLD); open_screen(S_MAP); }
        else open_screen(S_TITLE);
        return;
    case S_MAP:
        n = (short)(gRowCount - 2);                      /* the "other world" row */
        if (i == n || (dir && i < n)) {
            short w = gMapWorld, tries = 0, step = (short)(dir < 0 ? -1 : 1);
            do { w = (short)((w + step + world_count()) % world_count()); } while (w * PER_WORLD > SLOT.unlocked && ++tries < 8);
            gMapWorld = w; build();
        } else if (dir) break;
        else if (i == n + 1) open_screen(S_TITLE);
        else { load_level((short)(gMapWorld * PER_WORLD + i)); play(); }
        return;
    case S_HERO:
        if (i == 0) { gTryFur = (short)((gTryFur + (dir < 0 ? 7 : 1)) % 8); }
        else if (i == 1) { gTryOutfit = (short)((gTryOutfit + (dir < 0 ? 5 : 1)) % 6); }
        else if (!dir) {
            eng_hero(SLOT.fur, SLOT.outfit);
            prefs_save();
            open_screen(gBack);
            return;
        }
        if (fur_open(gTryFur)) SLOT.fur = gTryFur;       /* a look still locked can be tried here but is not kept */
        if (outfit_open(gTryOutfit)) SLOT.outfit = gTryOutfit;
        eng_hero(gTryFur, gTryOutfit);
        build();
        return;
    case S_SETTINGS:
        if (i == 0) set_size((short)((gPrefs.size + (dir < 0 ? 3 : 1)) % 4));
        else if (i == 1) { gPrefs.interlace = !gPrefs.interlace; set_size(gPrefs.size); }
        else if (i == 2) gPrefs.music = !gPrefs.music;
        else if (i == 3) gPrefs.effects = !gPrefs.effects;
        else if (!dir) { prefs_save(); open_screen(gBack); return; }
        sound_menu();
        prefs_save();
        build();
        return;
    case S_PAUSE:
        if (dir) break;
        if (i == 0) play();
        else if (i == 1) { eng_reset(); gWasWon = false; play(); }
        else if (i == 2) { gMapWorld = (short)(gLevel / PER_WORLD); open_screen(S_MAP); }
        else if (i == 3) { gBack = S_PAUSE; open_screen(S_HERO); }
        else if (i == 4) { gBack = S_PAUSE; open_screen(S_SETTINGS); }
        else { prefs_save(); open_screen(S_TITLE); }
        return;
    case S_RESULT:
        if (dir) break;
        n = (short)(i - (gRowCount - 3));
        if (n == 1) { eng_reset(); gWasWon = false; play(); }
        else if (n == 0 && gStoryNext) { gStoryNext = false; open_screen(S_STORY); }
        else if (n == 0 && gLevel + 1 < gLevelCount) { load_level((short)(gLevel + 1)); play(); }
        else { gMapWorld = (short)(gLevel / PER_WORLD); open_screen(S_MAP); }
        return;
    case S_STORY:
        if (dir) break;
        if (gStory == 0) play();
        else {
            gMapWorld = (short)(gStory >= 4 ? gLevel / PER_WORLD : gStory);
            if (gStory < 4) SLOT.level = (short)(gStory * PER_WORLD);
            open_screen(S_MAP);
            if (gStory < 4) gSel = 0, build();
        }
        return;
    }
}

static void go_back(void)
{
    switch (gScreen) {
    case S_PLAY: open_screen(S_PAUSE); break;
    case S_PAUSE: play(); break;
    case S_HERO: act(2, 0); break;
    case S_SETTINGS: act(4, 0); break;
    case S_NEW: case S_LOAD: case S_MAP: open_screen(S_TITLE); break;
    default: break;
    }
}

static void move_bar(short step)
{
    short i = gSel, n;
    for (n = 0; n < gRowCount; n++) {
        i = (short)((i + step + gRowCount) % gRowCount);
        if (gRows[i].on && !gRows[i].plain) { gSel = i; gDirty = true; return; }
    }
}

static void screen_key(char ch)
{
    if (ch == 0x1E || ch == 'w' || ch == 'z') move_bar(-1);
    else if (ch == 0x1F || ch == 's') move_bar(1);
    else if (ch == 0x1C || ch == 'a' || ch == 'q') act(gSel, -1);
    else if (ch == 0x1D || ch == 'd') act(gSel, 1);
    else if (ch == 0x0D || ch == 0x03 || ch == ' ') act(gSel, 0);
    else if (ch == 0x1B) go_back();
}

static void screen_click(Point where)
{
    short i;
    SetPort(gWin);
    GlobalToLocal(&where);
    for (i = 0; i < gRowCount; i++)
        if (where.v >= ROW_Y(i) - 1 && where.v < ROW_Y(i) + 13 && gRows[i].on && !gRows[i].plain) { gSel = i; gDirty = true; act(i, 0); return; }
}

/* ---------------------------------------------------------------- menus and events */

static void do_menu(long choice)
{
    short menu = (short)(choice >> 16), item = (short)(choice & 0xFFFF);
    Str255 name;
    if (menu == mApple) {
        if (item == 1) { gAboutUntil = TickCount() + 360; gHudText[0] = 0; }
        else { GetMenuItemText(GetMenuHandle(mApple), item, name); OpenDeskAcc(name); }
    } else if (menu == mGame) {
        if (item == 1) open_screen(S_NEW);
        else if (item == 2) open_screen(S_LOAD);
        else if (item == 3) prefs_save();
        else if (item == 5) { if (SLOT.used) { eng_reset(); gWasWon = false; play(); } }
        else if (item == 6) { if (gScreen == S_PLAY) open_screen(S_PAUSE); else if (gScreen == S_PAUSE) play(); }
        else if (item == 7) { if (SLOT.used) { gMapWorld = (short)(gLevel / PER_WORLD); open_screen(S_MAP); } }
        else if (item == 9) { if (SLOT.used) { gBack = gScreen == S_PLAY ? S_PAUSE : (gScreen == S_PAUSE ? S_PAUSE : S_TITLE); open_screen(S_HERO); } }
        else if (item == 10) { gBack = (gScreen == S_PLAY || gScreen == S_PAUSE) ? S_PAUSE : S_TITLE; open_screen(S_SETTINGS); }
        else if (item == 12) gQuit = true;
    } else if (menu == mView) {
        if (item >= 1 && item <= 4) set_size((short)(item - 1));
        else if (item == 6) { gPrefs.interlace = !gPrefs.interlace; prefs_save(); set_size(gPrefs.size); }
        if (gScreen != S_PLAY) build();
    } else if (menu == mSound) {
        if (item == 1) { gPrefs.music = !gPrefs.music; if (gPrefs.music && gScreen == S_PLAY) music_start(); else music_stop(); }
        else if (item == 2) gPrefs.effects = !gPrefs.effects;
        sound_menu();
        prefs_save();
        if (gScreen != S_PLAY) build();
    }
    HiliteMenu(0);
    gLastTick = TickCount();
}

static pascal OSErr quit_event(const AppleEvent *event, AppleEvent *reply, long refcon)
{
    (void)event; (void)reply; (void)refcon;
    gQuit = true;
    return 0;
}

static void open_result(void)
{
    if (gScreen == S_PLAY) open_screen(S_RESULT);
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
        else if (part == inDrag) { DragWindow(w, ev->where, &qd.screenBits.bounds); gLastTick = TickCount(); }
        else if (part == inGoAway) { if (TrackGoAway(w, ev->where)) gQuit = true; }
        else if (part == inContent && w != FrontWindow()) SelectWindow(w);
        else if (part == inContent && w == gWin && gScreen != S_PLAY) screen_click(ev->where);
        break;
    case keyDown:
    case autoKey:
        if (ev->modifiers & cmdKey) { if (ev->what == keyDown) do_menu(MenuKey((char)(ev->message & charCodeMask))); }
        else {
            char ch = (char)(ev->message & charCodeMask);
            long until = TickCount() + 14;
            EngStatus st;
            if (gScreen != S_PLAY) { if (ev->what == keyDown || ch == 0x1E || ch == 0x1F) screen_key(ch); break; }
            if (ch == 0x1B) { open_screen(S_PAUSE); break; }
            if (ch == 0x09) { gShowFps = !gShowFps; gHudText[0] = 0; break; }      /* Tab: timing line, for development only (not in any menu) */
            if (ch == '!' && gShowFps) eng_debug_win();     /* test aid, only while the frame rate is shown: ends the level */
            eng_status(&st);
            if (st.won && (ch == 0x0D || ch == 0x03)) { open_result(); break; }
            /* One press of a turn key is one step; holding it is handled by the engine from
               read_keys, so repeated key events are not counted. */
            if (ev->what == keyDown) {
                short code = (short)((ev->message & keyCodeMask) >> 8);
                /* arrows by character; the letter and keypad keys by position, as in read_keys */
                short dir = ch == 0x1C ? -1 : ch == 0x1D ? 1 : (unsigned char)ch <= ' ' ? 0
                          : (code == 0x00 || code == 0x56) ? -1 : (code == 0x02 || code == 0x58) ? 1 : 0;
                if (dir) { eng_turn(dir, (ev->modifiers & optionKey) != 0); gOptLast = 0; }
            }
            if (ch == 0x1E || ch == 'w' || ch == 'z') gVirt[2] = until;
            if (ch == 0x1F || ch == 's') gVirt[3] = until;
            if (ch == ' ') gVirt[4] = until;
        }
        break;
    case updateEvt:
        w = (WindowPtr)ev->message;
        BeginUpdate(w);
        if (w == gWin) { if (gScreen == S_PLAY) { gAllNext = true; blit(); draw_hud(true); } else draw_screen(); }
        EndUpdate(w);
        break;
    case osEvt:
        if (((ev->message >> 24) & 0xFF) == 1) {
            gFront = (ev->message & 1) != 0;
            if (!gFront) music_stop(); else if (gScreen == S_PLAY) music_start();
            gLastTick = TickCount();
        }
        break;
    case kHighLevelEvent:
        AEProcessAppleEvent(ev);
        break;
    }
}

/* The Option key gives no event, and a quick tap would fall between two frames, so a task run
   at every screen refresh watches it. Two presses within 0.4 s ask to square up the hero. */
static VBLTask gVbl;
static volatile Boolean gOptWas, gSquare;

static pascal void option_watch(void)
{
    Boolean down = (*(volatile unsigned char *)(0x174 + 7) & 4) != 0;      /* KeyMap, key 0x3A */
    long now = *(volatile long *)0x16A;                                    /* Ticks */
    if (down && !gOptWas) {
        if (gOptLast && now - gOptLast <= 24) { gSquare = true; gOptLast = 0; }
        else gOptLast = now ? now : 1;
    }
    gOptWas = down;
    gVbl.vblCount = 1;
}

static unsigned read_keys(void)
{
    unsigned char km[16];
    const unsigned char *k = km;
    unsigned keys = 0;
    long now = TickCount();
    short i;
    GetKeys(km);
#define DOWN(c) ((k[(c) >> 3] >> ((c) & 7)) & 1)
    if (DOWN(0x7B) || DOWN(0x00) || DOWN(0x56)) keys |= KEY_LEFT;      /* arrow, A position, keypad 4 */
    if (DOWN(0x7C) || DOWN(0x02) || DOWN(0x58)) keys |= KEY_RIGHT;
    if (DOWN(0x7E) || DOWN(0x0D) || DOWN(0x5B)) keys |= KEY_UP;
    if (DOWN(0x7D) || DOWN(0x01) || DOWN(0x57)) keys |= KEY_DOWN;
    if (DOWN(0x31) || DOWN(0x52)) keys |= KEY_JUMP;                    /* space, keypad 0 */
    if (DOWN(0x3A)) keys |= KEY_FINE;                                  /* Option */
#undef DOWN
    for (i = 2; i < 5; i++) if (gVirt[i] > now) keys |= 1u << i;
    return keys;
}

/* Sounds and saved progress for what just happened in the game. */
static void game_events(void)
{
    unsigned e = eng_events();
    EngStatus st;
    unsigned char before;
    if (e & EV_WIN) play_fx(FX_WIN);
    else if (e & EV_FALL) play_fx(FX_FALL);
    else if (e & (EV_CHECK | EV_STAR)) play_fx(FX_CHECK);
    else if (e & EV_SPRING) play_fx(FX_SPRING);
    else if (e & EV_STOMP) play_fx(FX_STOMP);
    else if (e & EV_GEM) play_fx(FX_GEM);
    else if (e & EV_JUMP) play_fx(FX_JUMP);
    if (!(e & EV_WIN) || gWasWon) return;
    gWasWon = true;
    gWonAt = TickCount();
    eng_status(&st);
    before = SLOT.flags[gLevel];
    SLOT.flags[gLevel] |= F_DONE;
    if (st.star == 2) SLOT.flags[gLevel] |= F_SHARD;
    if (st.par > 0 && st.ticks <= st.par * 60L) SLOT.flags[gLevel] |= F_FAST;
    if (!SLOT.best[gLevel] || st.ticks < SLOT.best[gLevel]) SLOT.best[gLevel] = st.ticks;
    if (SLOT.unlocked < gLevel + 1 && gLevel + 1 < gLevelCount) SLOT.unlocked = (short)(gLevel + 1);
    /* The last level of a world, finished for the first time: a piece of the crystal. */
    gStoryNext = false;
    if (!(before & F_DONE) && gLevel % PER_WORLD == PER_WORLD - 1) {
        short world = (short)(gLevel / PER_WORLD + 1);
        gStoryNext = true;
        gStory = world >= world_count() ? (count_flag(&SLOT, F_SHARD) >= gLevelCount ? 5 : 4) : world;
    }
    prefs_save();
}

int main(void)
{
    MenuHandle m;
    Rect r;
    EventRecord ev;
    short i;

    Boolean vblOn = false;

    MaxApplZone();
    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    gLevelCount = CountResources(LEVL);
    if (gLevelCount > MAX_LEVELS) gLevelCount = MAX_LEVELS;
    gBuf = NewPtrClear((long)ENG_MAX_W * ENG_MAX_H);
    if (!gBuf || gLevelCount < 1) { SysBeep(10); return 1; }
    for (i = 0; i < gLevelCount; i++) {
        Handle h;
        short id;
        ResType type;
        Str255 name;
        SetResLoad(false);
        h = GetResource(LEVL, (short)(128 + i));
        SetResLoad(true);
        name[0] = 0;
        if (h) GetResInfo(h, &id, &type, name);
        if (name[0] > 27) name[0] = 27;
        memcpy(gNames[i], name + 1, name[0]);
        gNames[i][name[0]] = 0;
    }
    prefs_load();

    m = NewMenu(mApple, "\p\024");
    AppendMenu(m, "\pAbout Pip's Island;(-");
    AppendResMenu(m, 0x44525652L);
    InsertMenu(m, 0);
    m = NewMenu(mGame, "\pGame");
    AppendMenu(m, "\pNew Game.../N;Load Game.../O;Save Game/S;(-;Restart Level/R;Pause/P;Level Map/L;(-;Hero.../H;Settings.../,;(-;Quit/Q");
    InsertMenu(m, 0);
    m = NewMenu(mView, "\pView");
    AppendMenu(m, "\pSmall/1;Medium/2;Large/3;Wide/4;(-;Interlaced/I");
    InsertMenu(m, 0);
    m = NewMenu(mSound, "\pSound");
    AppendMenu(m, "\pMusic/M;Sound Effects/E");
    InsertMenu(m, 0);
    DrawMenuBar();
    sound_menu();
    AEInstallEventHandler(kCoreEventClass, kAEQuitApplication, (AEEventHandlerUPP)quit_event, 0, false);

    SetRect(&r, 60, 60, 60 + 256, 60 + 192 + HUD_H);
    gWin = NewCWindow(NULL, &r, "\pPip's Island", false, noGrowDocProc, (WindowPtr)-1, true, 0);
    if (!gWin) { SysBeep(10); return 1; }
    SetPort(gWin);
    TextFont(3);
    TextSize(9);
    TextFace(bold);

    memset(&gPix, 0, sizeof gPix);
    gPix.baseAddr = gBuf;
    gPix.hRes = 0x00480000L;
    gPix.vRes = 0x00480000L;
    gPix.pixelSize = 8;
    gPix.cmpCount = 1;
    gPix.cmpSize = 8;
    gPix.pmTable = GetCTable(72);                          /* standard 8-bit system colours */
    {
        /* When the screen uses exactly these colours, share its seed so that CopyBits
           copies bytes straight across instead of translating every pixel. */
        GDHandle gd = GetMainDevice();
        CTabHandle scr = gd ? (**(**gd).gdPMap).pmTable : NULL;
        CTabHandle own = gPix.pmTable;
        if (scr && own && (**(**gd).gdPMap).pixelSize == 8 && (**scr).ctSize == 255 && (**own).ctSize == 255) {
            Boolean same = true;
            for (i = 0; i < 256 && same; i++) {
                RGBColor a = (**scr).ctTable[i].rgb, b = (**own).ctTable[i].rgb;
                if (a.red != b.red || a.green != b.green || a.blue != b.blue) same = false;
            }
            if (same) { (**own).ctSeed = (**scr).ctSeed; gSameColours = true; }
        }
    }
    sound_init();
    gLevel = -1;
    load_level(SLOT.level);
    if (gLevel < 0) { SysBeep(10); return 1; }
    {
        short size = gPrefs.size;
        gPrefs.size = -1;                                  /* so that set_size records it */
        set_size(size);
    }
    eng_hero(SLOT.fur, SLOT.outfit);
    eng_clock = clock_ticks;
    open_screen(S_TITLE);
    ShowWindow(gWin);
    gLastTick = gFpsTick = TickCount();

    gVbl.qType = vType; gVbl.vblAddr = (ProcPtr)option_watch; gVbl.vblCount = 1; gVbl.vblPhase = 0;
    vblOn = VInstall(&gVbl) == noErr;
    while (!gQuit) {
        long now, t0 = TickCount(), t1, t2;
        Boolean playing = gFront && gScreen == S_PLAY;
        if (!playing || t0 - gEventTick >= 30 || Button()) {      /* events cost about 2 ticks each here */
            gEventTick = t0;
            if (WaitNextEvent(everyEvent, &ev, playing ? 0 : (gPortrait ? 4 : 15), NULL)) handle_event(&ev);
        }
        /* Key presses are read every frame without giving time to other programs. */
        while (playing && !gQuit && gScreen == S_PLAY && GetOSEvent(keyDownMask | autoKeyMask, &ev)) handle_event(&ev);
        if (gQuit) break;
        now = TickCount();
        gT[0] += now - t0;
        if (gScreen != S_PLAY) {
            gLastTick = now; gSquare = false;
            if (!gFront) continue;
            if (gDirty) draw_screen();
            else if (gPortrait && now - gSpinTick >= 6) { gSpinTick = now; gAngle = (short)((gAngle + 24) & 1023); SetPort(gWin); draw_portrait(); }
            continue;
        }
        if (!playing) { gLastTick = now; gSquare = false; continue; }
        if (now == gLastTick) continue;
        if (gSquare) { gSquare = false; eng_square(); }
        eng_step((int)(now - gLastTick), read_keys());
        gLastTick = now;
        game_events();
        music_idle(now);
        t1 = TickCount(); gT[1] += t1 - now;
        eng_render();
        t2 = TickCount(); gT[2] += t2 - t1;
        blit();
        gT[3] += TickCount() - t2;
        gFrames++;
        if (now - gFpsTick >= 360) {
            gFps = (short)((gFrames * 60L) / (now - gFpsTick));
            for (i = 0; i < 4; i++) { gTShow[i] = (gT[i] * 10) / gFrames; gT[i] = 0; }      /* tenths of a tick per frame */
            for (i = 0; i < 6; i++) { gPShow[i] = (eng_prof[i] * 10) / gFrames; eng_prof[i] = 0; }
            gFrames = 0; gFpsTick = now;
        }
        if (now - gHudTick >= 20) { gHudTick = now; draw_hud(false); }
        if (gWasWon && now - gWonAt > 240) open_result();          /* four seconds to enjoy it, then the result */
    }
    if (vblOn) VRemove(&gVbl);
    music_stop();
    if (gFxChan) SndDisposeChannel(gFxChan, true);
    if (gMusicChan) SndDisposeChannel(gMusicChan, true);
    prefs_save();
    return 0;
}
