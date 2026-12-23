/* Pip's Island: portable 3D engine and game rules.
 *
 * Written for a 16 MHz 68020 without a floating point unit:
 *  - all maths in 32-bit integers (render positions 24.8, physics 20.12, angles 1024 per turn)
 *  - flat polygons, clipped to the view volume, filled with 2x2 ordered-dither patterns so the
 *    216 fixed colours of the Mac system palette give smooth shades
 *  - no depth buffer: boxes are drawn back to front, ordered by separating planes
 */
#include <string.h>
#include "engine.h"
#include "sintab.h"

#define SIN(a) ((int32_t)sintab[(a) & 1023])
#define COS(a) ((int32_t)sintab[((a) + 256) & 1023])

#define U8(x)  ((int32_t)((x) * 256))       /* world units to render units */
#define U12(x) ((int32_t)((x) * 4096))      /* world units to physics units */

#define MAX_BOXES 128
#define MAX_GEMS 32
#define MAX_CRABS 8
#define MAX_SPARKS 24
#define MAX_SKY 24
#define MAX_VIS 160

#define T_SOLID 0
#define T_MOVING 1
#define T_GOAL 2
#define T_CLOUD 3
#define T_DECAL 4
#define T_CHECK 5
#define T_SPRING 6

#define NEARZ U8(0.3)
#define FARZ U8(32)
#define PITCH 40                             /* camera looks down by 40/1024 of a turn */
#define CAM_BACK U8(6.5)
#define CAM_UP U8(2.7)

#define P_R U12(0.3)                         /* player half width */
#define P_H U12(1.2)                         /* player height */
#define STEP_GROUND U12(0.4)
#define STEP_AIR U12(0.1)
#define SPEED 341                            /* 5 units per second */
/* Pip turns by fixed steps of a sixteenth of a turn (22.5 degrees), so four steps are exactly
   a right angle and the hero can always be put back square with the level. */
#define TURN_STEP 64
#define TURN_FINE 16                         /* a quarter step, with KEY_FINE */
#define TURN_HOLD 18                         /* ticks a turn key is held before it repeats */
#define TURN_REPEAT 7                        /* ticks between two repeated steps */
#define GRAVITY 42
#define JUMP_V 945
#define MAX_FALL 1400
#define WORLD_LIMIT U12(110)

typedef struct { uint8_t px[2][2]; uint32_t lw[2][2]; } Mat;   /* lw[row][0]: starting on an even column, [1]: odd */
typedef struct { int32_t mn[3], mx[3]; } Bounds;

typedef struct {
    int32_t b0[3], b1[3];                    /* rest position */
    Bounds bb;                               /* current position */
    int32_t radius;
    uint8_t type, axis, solid, taper, detail;
    uint8_t child;                           /* drawn with the box before it, not sorted on its own */
    uint8_t nkids, ngem, ncrab, gem[6], crab[2];   /* what is drawn with this box */
    Bounds vb;                               /* everything drawn with it: for the in-view test */
    int32_t vradius;
    int32_t range, period, off, doff;
    Mat mat[3][6];                           /* three haze levels; +x -x +y -y +z -z */
    Mat alt;                                 /* goal pad: second top colour */
} Box;

typedef struct { int32_t p[3]; uint8_t taken; int8_t held; } Gem;      /* held: drawn with a box */
typedef struct { int32_t base[3], p[3]; int32_t range, period; uint8_t axis, dead; int8_t held; int16_t facing, squash; } Crab;
typedef struct { int32_t p[3], v[3]; int16_t life; } Spark;
typedef struct { int16_t az, hw, height; uint8_t kind; Mat body, dark, cap; } Sky;

typedef struct { Bounds bb; int32_t depth; uint8_t kind, whole; int16_t index; int16_t x0, x1, y0, y1; uint32_t cols; } Vis;

static Box gBox[MAX_BOXES];
static Gem gGem[MAX_GEMS];
static Crab gCrab[MAX_CRABS];
static Spark gSpark[MAX_SPARKS];
static Sky gSky[MAX_SKY];
static int gSkyCount, gHorizon;
static unsigned gEvents;
static int gBoxCount, gGemCount, gCrabCount, gGoal;
static int gStar = -1, gStarTaken, gStarOwned, gPar;     /* the sun shard: which gem it is (-1: none), taken in this run, already owned */
static int gFur, gOutfit;
#define GEM_TOTAL (gGemCount - (gStar >= 0))
static uint32_t gSeed = 12345;
static int32_t gStart[3], gStart0[3];
static int gStartFacing, gStartFacing0, gCheck, gBounce;
static uint8_t gTheme[5][3], gGlint;       /* sky top, sky low, sea far, sea near, haze */
static char gName[25];

/* Player and game state */
static int32_t gPx, gPy, gPz, gVy;
static int gTurnHeld, gTurnDir;
void eng_turn(int steps, int fine);
static int gFacing, gOnGround, gStandOn, gPrevJump, gWalk, gMoving, gCoyote, gJumpBuf;
static int32_t gShadowY;
static int gGems, gFalls, gWon;
static int32_t gTicks, gClock;

/* Camera */
static int32_t gCam[3];
static int gCamYaw;
static int32_t gSy, gCy, gSp, gCp;           /* sines and cosines of yaw and pitch, 2.14 */

/* Picture */
static unsigned char *gBuf;
static int gRow, gW, gH, gHW, gHH, gF;
static uint32_t gBack[ENG_MAX_H];            /* sky and water, one pattern per row */

/* eng_copy: copies n bytes; eng_fill: writes the long v over n bytes. n is a multiple of 4
   and the addresses are even. Plain unrolled loops: on the LC these measured faster than
   MOVEM block moves (tried 2026-12-22: 9 frames a second against 10). */
void eng_copy(void *to, const void *from, long n)
{
    uint32_t *d = (uint32_t *)to;
    const uint32_t *s = (const uint32_t *)from;
    for (; n >= 32; n -= 32) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3]; d[4] = s[4]; d[5] = s[5]; d[6] = s[6]; d[7] = s[7]; d += 8; s += 8; }
    for (; n > 0; n -= 4) *d++ = *s++;
}

void eng_fill(void *to, uint32_t v, long n)
{
    uint32_t *p = (uint32_t *)to;
    for (; n >= 32; n -= 32) { p[0] = v; p[1] = v; p[2] = v; p[3] = v; p[4] = v; p[5] = v; p[6] = v; p[7] = v; p += 8; }
    for (; n > 0; n -= 4) *p++ = v;
}
#define copy_longs eng_copy

static unsigned char gSkyBuf[ENG_MAX_W * 160L];
static uint32_t gSkyKey = 0xFFFFFFFFu;        /* which direction and moment gSkyBuf shows */

uint32_t (*eng_clock)(void);                 /* optional: a tick counter, for profiling */
int32_t eng_prof[6];
static uint32_t gMark;
#define MARK(k) do { if (eng_clock) { uint32_t t_ = eng_clock(); eng_prof[k] += (int32_t)(t_ - gMark); gMark = t_; } } while (0)

static int gNoClip;                          /* the object being drawn is wholly inside the view */

static const int32_t kLight[3] = { 4915, 13107, -8520 };   /* direction to the sun, 2.14 */

/* ---------------------------------------------------------------- colours */

static uint8_t cube_index(int r, int g, int b)
{
    int i = (5 - r) * 36 + (5 - g) * 6 + (5 - b);
    return (uint8_t)(i == 215 ? 255 : i);
}

/* A dither pattern for an RGB colour: four pixels of a 2x2 cell, each a palette colour. */
static void make_mat(Mat *m, int r, int g, int b)
{
    static const uint8_t thr[2][2] = { { 0, 2 }, { 3, 1 } };
    int v[3], y, x;
    v[0] = (r * 20 + 127) / 255; v[1] = (g * 20 + 127) / 255; v[2] = (b * 20 + 127) / 255;
    for (y = 0; y < 2; y++) {
        uint8_t four[4];
        for (x = 0; x < 2; x++) {
            int t = thr[y][x];
            m->px[y][x] = cube_index((v[0] >> 2) + (t < (v[0] & 3)), (v[1] >> 2) + (t < (v[1] & 3)),
                                     (v[2] >> 2) + (t < (v[2] & 3)));
        }
        four[0] = four[2] = m->px[y][0];
        four[1] = four[3] = m->px[y][1];
        memcpy(&m->lw[y][0], four, 4);
        four[0] = four[2] = m->px[y][1];
        four[1] = four[3] = m->px[y][0];
        memcpy(&m->lw[y][1], four, 4);
    }
}

/* Brightness (0..256) of a surface whose normal is n (2.14). */
static int shade(int32_t nx, int32_t ny, int32_t nz)
{
    int32_t d = (nx * kLight[0] + ny * kLight[1] + nz * kLight[2]) >> 14;
    return 190 + ((66 * d) >> 14);
}

static void lit_mat(Mat *m, const uint8_t *rgb, int bright)
{
    make_mat(m, (rgb[0] * bright) >> 8, (rgb[1] * bright) >> 8, (rgb[2] * bright) >> 8);
}

/* ---------------------------------------------------------------- level */

static void build_back(void);
static void burst(const int32_t *p, int count);

static int16_t rd16(const unsigned char *p) { return (int16_t)((p[0] << 8) | p[1]); }

static void place_box(Box *b)
{
    int k;
    for (k = 0; k < 3; k++) { b->bb.mn[k] = b->b0[k]; b->bb.mx[k] = b->b1[k]; }
    b->bb.mn[b->axis] += b->off;
    b->bb.mx[b->axis] += b->off;
}

int eng_load(const unsigned char *d, long len)
{
    int i, k, nb, ng;
    static const int32_t nrm[6][3] = { { 16384, 0, 0 }, { -16384, 0, 0 }, { 0, 16384, 0 },
                                       { 0, -16384, 0 }, { 0, 0, 16384 }, { 0, 0, -16384 } };
    int nc, lv;
    const uint8_t *haze = gTheme[4];
    int ns;
    if (len < 64 || memcmp(d, "LVL6", 4) != 0) return -1;
    nb = rd16(d + 4); ng = rd16(d + 6); nc = rd16(d + 8); ns = rd16(d + 58);
    if (nb < 0 || nb > MAX_BOXES || ng < 0 || ng > MAX_GEMS || nc < 0 || nc > MAX_CRABS || ns < 0 || ns > MAX_SKY ||
        len < 64 + nb * 26L + ng * 6L + nc * 12L + ns * 14L) return -1;
    gPar = rd16(d + 60);
    gStar = (rd16(d + 62) && ng > 0) ? ng - 1 : -1;        /* the shard is the last gem of the list */
    for (k = 0; k < 3; k++) gStart0[k] = (int32_t)rd16(d + 10 + k * 2) << 8;    /* physics units */
    gStartFacing0 = rd16(d + 16);
    memcpy(gTheme, d + 18, 15);
    gGlint = d[33];
    memcpy(gName, d + 34, 24); gName[24] = 0;
    d += 64;
    gGoal = -1;
    for (i = 0; i < nb; i++, d += 26) {
        Box *b = &gBox[i];
        int32_t s = 0;
        memset(b, 0, sizeof *b);
        for (k = 0; k < 3; k++) {
            b->b0[k] = (int32_t)rd16(d + k * 2) << 4;
            b->b1[k] = (int32_t)rd16(d + 6 + k * 2) << 4;
            if (b->b1[k] - b->b0[k] > s) s = b->b1[k] - b->b0[k];
        }
        b->radius = s;                       /* generous: the longest side */
        b->type = d[12];
        b->axis = (uint8_t)(d[13] % 3);
        b->range = (int32_t)rd16(d + 14) << 4;
        b->period = rd16(d + 16);
        b->taper = d[24];
        b->solid = (uint8_t)((b->type <= T_GOAL || b->type >= T_CHECK) && !(d[25] & 1));
        b->detail = (uint8_t)((d[25] >> 1) & 1);        /* small scenery, left out when far away */
        b->child = (uint8_t)((d[25] >> 2) & 1);
        for (lv = 0; lv < 3; lv++)
            for (k = 0; k < 6; k++) {
                const uint8_t *c = (k == 2) ? d + 18 : d + 21;
                uint8_t mix[3];
                int bright = shade(nrm[k][0], nrm[k][1], nrm[k][2]), ch;
                if (b->type == T_CLOUD && k != 2) bright = 236;
                for (ch = 0; ch < 3; ch++) {
                    int v = (c[ch] * bright) >> 8;
                    if (v > 255) v = 255;
                    mix[ch] = (uint8_t)(v + ((haze[ch] - v) * lv * 3) / 10);
                }
                make_mat(&b->mat[lv][k], mix[0], mix[1], mix[2]);
            }
        if (b->type == T_GOAL) gGoal = i;
        make_mat(&b->alt, 255, 255, 255);
        place_box(b);
    }
    for (i = 0; i < ng; i++, d += 6) {
        for (k = 0; k < 3; k++) gGem[i].p[k] = (int32_t)rd16(d + k * 2) << 4;
        gGem[i].taken = 0;
    }
    for (i = 0; i < nc; i++, d += 12) {
        Crab *c = &gCrab[i];
        for (k = 0; k < 3; k++) c->base[k] = (int32_t)rd16(d + k * 2) << 4;
        c->axis = (uint8_t)(d[6] ? 2 : 0);
        c->range = (int32_t)rd16(d + 8) << 4;
        c->period = rd16(d + 10);
    }
    for (i = 0; i < ns; i++, d += 14) {
        Sky *k = &gSky[i];
        k->az = rd16(d); k->hw = rd16(d + 2); k->height = rd16(d + 4); k->kind = d[6];
        make_mat(&k->body, d[8], d[9], d[10]);
        make_mat(&k->dark, (d[8] * 200) >> 8, (d[9] * 200) >> 8, (d[10] * 210) >> 8);
        make_mat(&k->cap, d[11], d[12], d[13]);
    }
    gBoxCount = nb; gGemCount = ng; gCrabCount = nc; gSkyCount = ns;
    gSkyKey = 0xFFFFFFFFu;
    {
        /* Groups: a box takes with it the "child" boxes that follow it, and the gems and crabs
           that sit on it. One in-view test and one place in the drawing order for the lot. */
        int parent = -1, j;
        for (i = 0; i < nb; i++) {
            Box *b = &gBox[i];
            if (b->child && parent >= 0) {
                Box *p = &gBox[parent];
                p->nkids++;
                for (k = 0; k < 3; k++) {
                    if (b->bb.mn[k] < p->vb.mn[k]) p->vb.mn[k] = b->bb.mn[k];
                    if (b->bb.mx[k] > p->vb.mx[k]) p->vb.mx[k] = b->bb.mx[k];
                }
            } else { b->child = 0; b->vb = b->bb; parent = i; }
        }
        for (i = 0; i < ng + nc; i++) {
            const int32_t *p = i < ng ? gGem[i].p : gCrab[i - ng].base;
            int best = -1;
            for (j = 0; j < nb; j++) {
                const Box *b = &gBox[j];
                if (b->child || !b->solid || b->type == T_MOVING || b->bb.mx[1] > p[1] + 8) continue;
                if (p[0] < b->bb.mn[0] || p[0] > b->bb.mx[0] || p[2] < b->bb.mn[2] || p[2] > b->bb.mx[2]) continue;
                if (best < 0 || b->bb.mx[1] > gBox[best].bb.mx[1]) best = j;
            }
            if (i < ng) gGem[i].held = 0; else gCrab[i - ng].held = 0;
            if (best < 0) continue;
            if (i < ng && gBox[best].ngem < 6) {
                gBox[best].gem[gBox[best].ngem++] = (uint8_t)i; gGem[i].held = 1;
                if (p[1] + U8(1.1) > gBox[best].vb.mx[1]) gBox[best].vb.mx[1] = p[1] + U8(1.1);
            } else if (i >= ng && gBox[best].ncrab < 2) {
                gBox[best].crab[gBox[best].ncrab++] = (uint8_t)(i - ng); gCrab[i - ng].held = 1;
                if (p[1] + U8(0.7) > gBox[best].vb.mx[1]) gBox[best].vb.mx[1] = p[1] + U8(0.7);
            }
        }
        for (i = 0; i < nb; i++) {
            Box *b = &gBox[i];
            int32_t s = 0;
            for (k = 0; k < 3; k++) if (b->vb.mx[k] - b->vb.mn[k] > s) s = b->vb.mx[k] - b->vb.mn[k];
            b->vradius = s;
        }
    }
    eng_reset();
    if (gBuf) build_back();
    return 0;
}

static void place_player(void)
{
    gPx = gStart[0]; gPy = gStart[1]; gPz = gStart[2];
    gVy = 0; gFacing = gStartFacing & 1023; gOnGround = 0; gStandOn = -1;
    gTurnHeld = gTurnDir = 0;
    gShadowY = gPy;
}

static void place_camera(void)
{
    gCamYaw = gFacing;
    gCam[0] = (gPx >> 4) - ((CAM_BACK * SIN(gCamYaw)) >> 14);
    gCam[2] = (gPz >> 4) - ((CAM_BACK * COS(gCamYaw)) >> 14);
    gCam[1] = (gPy >> 4) + CAM_UP;
}

void eng_reset(void)
{
    int i;
    for (i = 0; i < gGemCount; i++) gGem[i].taken = 0;
    gStarTaken = 0;
    if (gStar >= 0 && gStarOwned) gGem[gStar].taken = 1;
    for (i = 0; i < gBoxCount; i++) { gBox[i].off = gBox[i].doff = 0; place_box(&gBox[i]); }
    for (i = 0; i < gCrabCount; i++) { gCrab[i].dead = 0; gCrab[i].squash = 0; memcpy(gCrab[i].p, gCrab[i].base, sizeof gCrab[i].p); }
    for (i = 0; i < MAX_SPARKS; i++) gSpark[i].life = 0;
    gCoyote = gJumpBuf = 0;
    memcpy(gStart, gStart0, sizeof gStart); gStartFacing = gStartFacing0; gCheck = -1; gBounce = 0;
    gGems = gFalls = gWon = 0;
    gTicks = gClock = 0;
    gPrevJump = 0; gWalk = 0; gMoving = 0;
    place_player();
    place_camera();
}

void eng_star_owned(int owned)
{
    gStarOwned = owned != 0;
    if (gStar >= 0 && !gStarTaken) gGem[gStar].taken = (uint8_t)gStarOwned;
}

int eng_star_pos(int32_t *pos)
{
    if (gStar < 0 || gGem[gStar].taken) return 0;
    pos[0] = gGem[gStar].p[0]; pos[1] = gGem[gStar].p[1]; pos[2] = gGem[gStar].p[2];
    return 1;
}

void eng_status(EngStatus *out)
{
    out->gems = gGems; out->total = GEM_TOTAL; out->par = gPar; out->star = gStar < 0 ? 0 : (gStarTaken ? 2 : 1); out->ticks = gTicks; out->falls = gFalls; out->won = gWon;
    out->name = gName;
}

/* ---------------------------------------------------------------- game rules */

static int over_box(const Box *b, int32_t x, int32_t z)
{
    return x + P_R > (b->bb.mn[0] << 4) && x - P_R < (b->bb.mx[0] << 4) &&
           z + P_R > (b->bb.mn[2] << 4) && z - P_R < (b->bb.mx[2] << 4);
}

static int blocked(int32_t x, int32_t y, int32_t z)
{
    int i;
    int32_t step = gOnGround ? STEP_GROUND : STEP_AIR;
    for (i = 0; i < gBoxCount; i++) {
        const Box *b = &gBox[i];
        if (!b->solid || !over_box(b, x, z)) continue;
        if (y + step < (b->bb.mx[1] << 4) && y + P_H > (b->bb.mn[1] << 4)) return 1;
    }
    return 0;
}

static int rnd(int range)
{
    gSeed = gSeed * 1103515245u + 12345u;
    return (int)((gSeed >> 16) % (uint32_t)range);
}

static void burst(const int32_t *p, int count)
{
    int i;
    for (i = 0; i < MAX_SPARKS && count > 0; i++) {
        Spark *s = &gSpark[i];
        if (s->life > 0) continue;
        s->p[0] = p[0]; s->p[1] = p[1]; s->p[2] = p[2];
        s->v[0] = rnd(17) - 8; s->v[1] = 6 + rnd(12); s->v[2] = rnd(17) - 8;
        s->life = (int16_t)(22 + rnd(14));
        count--;
    }
}

static void one_tick(unsigned keys)
{
    int i, floorBox = -1;
    int32_t sp = 0, dx, dz, ny, floorY = 0, step;

    gClock++;
    if (!gWon) gTicks++;

    for (i = 0; i < gBoxCount; i++) {
        Box *b = &gBox[i];
        int32_t off;
        if (b->type != T_MOVING || b->period <= 0) continue;
        off = (b->range * SIN((gClock * 1024L / b->period) & 1023)) >> 14;
        b->doff = off - b->off;
        b->off = off;
        place_box(b);
        if (gStandOn == i) {
            if (b->axis == 0) gPx += b->doff << 4;
            else if (b->axis == 1) gPy += b->doff << 4;
            else gPz += b->doff << 4;
        }
    }

    /* A press turns by one step (eng_turn); a key kept down repeats after a moment. */
    {
        int dir = ((keys & KEY_RIGHT) ? 1 : 0) - ((keys & KEY_LEFT) ? 1 : 0);
        if (dir != gTurnDir) { gTurnDir = dir; gTurnHeld = 0; }
        else if (dir && ++gTurnHeld >= TURN_HOLD) { gTurnHeld -= TURN_REPEAT; eng_turn(dir, (keys & KEY_FINE) != 0); }
    }
    if (keys & KEY_UP) sp = SPEED;
    else if (keys & KEY_DOWN) sp = -SPEED / 2;
    gMoving = sp != 0;
    if (sp) {
        gWalk = (gWalk + (sp > 0 ? 44 : 30)) & 1023;
        dx = (sp * SIN(gFacing)) >> 14;
        dz = (sp * COS(gFacing)) >> 14;
        if (dx && !blocked(gPx + dx, gPy, gPz)) gPx += dx;
        if (dz && !blocked(gPx, gPy, gPz + dz)) gPz += dz;
        if (gPx > WORLD_LIMIT) gPx = WORLD_LIMIT;
        if (gPx < -WORLD_LIMIT) gPx = -WORLD_LIMIT;
        if (gPz > WORLD_LIMIT) gPz = WORLD_LIMIT;
        if (gPz < -WORLD_LIMIT) gPz = -WORLD_LIMIT;
    } else gWalk = 0;

    if (gWon) {                              /* victory dance */
        gFacing = (gFacing + 24) & 1023;
        if (gOnGround) { gVy = JUMP_V / 2; gOnGround = 0; gStandOn = -1; }
    }
    /* A jump still counts a moment after leaving an edge, or pressed a moment before landing. */
    if (gOnGround) gCoyote = 6; else if (gCoyote > 0) gCoyote--;
    if ((keys & KEY_JUMP) && !gPrevJump) gJumpBuf = 6; else if (gJumpBuf > 0) gJumpBuf--;
    gPrevJump = (keys & KEY_JUMP) != 0;
    if (gJumpBuf > 0 && gCoyote > 0) { gEvents |= EV_JUMP; gVy = JUMP_V; gOnGround = 0; gStandOn = -1; gCoyote = gJumpBuf = 0; }

    gVy -= GRAVITY;
    if (gVy > 0 && !(keys & KEY_JUMP) && !gWon && !gBounce) gVy -= GRAVITY;        /* short press, short jump */
    if (gVy < -MAX_FALL) gVy = -MAX_FALL;
    ny = gPy + gVy;
    step = gOnGround ? STEP_GROUND : STEP_AIR;
    for (i = 0; i < gBoxCount; i++) {
        const Box *b = &gBox[i];
        int32_t top, bot;
        if (!b->solid || !over_box(b, gPx, gPz)) continue;
        top = b->bb.mx[1] << 4; bot = b->bb.mn[1] << 4;
        if (top <= gPy + step && top > floorY) { floorY = top; floorBox = i; }
        if (gVy > 0 && bot >= gPy + P_H - U12(0.05) && ny + P_H > bot) { ny = bot - P_H; gVy = 0; }
    }
    gShadowY = floorY;
    if (ny <= floorY) {
        ny = floorY; gVy = 0;
        if (floorBox < 0) {                  /* the water: back to the start */
            gEvents |= EV_FALL;
            gFalls++;
            place_player();
            return;
        }
        gOnGround = 1; gStandOn = floorBox; gBounce = 0;
        if (gBox[floorBox].type == T_CHECK && gCheck != floorBox) {
            const Box *b = &gBox[floorBox];
            gCheck = floorBox;
            gEvents |= EV_CHECK;
            gStart[0] = (b->bb.mn[0] + b->bb.mx[0]) << 3; gStart[1] = b->bb.mx[1] << 4;
            gStart[2] = (b->bb.mn[2] + b->bb.mx[2]) << 3;
            gStartFacing = gFacing;
            {
                int32_t at[3];
                at[0] = (b->bb.mn[0] + b->bb.mx[0]) >> 1; at[1] = b->bb.mx[1] + U8(0.6); at[2] = (b->bb.mn[2] + b->bb.mx[2]) >> 1;
                burst(at, 8);
            }
        }
        if (gBox[floorBox].type == T_SPRING && !gWon) {
            gEvents |= EV_SPRING;
            gVy = (JUMP_V * 8) / 5; gOnGround = 0; gStandOn = -1; gBounce = 1; gCoyote = 0;
        }
    } else { gOnGround = 0; gStandOn = -1; }
    gPy = ny;

    for (i = 0; i < gGemCount; i++) {
        Gem *g = &gGem[i];
        int32_t ex, ey, ez;
        if (g->taken) continue;
        ex = (g->p[0] << 4) - gPx; ey = (g->p[1] << 4) - gPy; ez = (g->p[2] << 4) - gPz;
        if (ex < U12(0.75) && ex > -U12(0.75) && ez < U12(0.75) && ez > -U12(0.75) &&
            ey > -U12(0.4) && ey < U12(1.7)) {
            g->taken = 1;
            if (i == gStar) { gStarTaken = 1; gEvents |= EV_STAR; burst(g->p, 16); }
            else { gGems++; gEvents |= EV_GEM; burst(g->p, 10); }
        }
    }
    for (i = 0; i < gCrabCount; i++) {
        Crab *c = &gCrab[i];
        int32_t ph, ex, ey, ez;
        if (c->dead) continue;
        if (c->squash) { if (++c->squash > 40) c->dead = 1; continue; }
        ph = (gClock * 1024L / (c->period > 0 ? c->period : 1)) & 1023;
        memcpy(c->p, c->base, sizeof c->p);
        c->p[c->axis] += (c->range * SIN(ph)) >> 14;
        c->facing = (int16_t)((c->axis == 0 ? 256 : 0) + (COS(ph) < 0 ? 512 : 0));
        ex = (c->p[0] << 4) - gPx; ey = gPy - (c->p[1] << 4); ez = (c->p[2] << 4) - gPz;
        if (ex < U12(0.62) && ex > -U12(0.62) && ez < U12(0.62) && ez > -U12(0.62) && ey > -U12(1.0) && ey < U12(0.5)) {
            if (gVy < -60 && ey > U12(0.12)) { c->squash = 1; gEvents |= EV_STOMP; gVy = (JUMP_V * 3) / 4; gBounce = 1; burst(c->p, 6); }
            else { gEvents |= EV_FALL; gFalls++; place_player(); return; }
        }
    }
    for (i = 0; i < MAX_SPARKS; i++) {
        Spark *s = &gSpark[i];
        if (s->life <= 0) continue;
        s->life--;
        s->p[0] += s->v[0]; s->p[1] += s->v[1]; s->p[2] += s->v[2];
        s->v[1] -= 1;
    }
    if (!gWon && gGems == GEM_TOTAL && gGoal >= 0 && gStandOn == gGoal) { gWon = 1; gEvents |= EV_WIN; }

    {   /* the camera follows from behind, with a little lag */
        int d = ((gFacing - gCamYaw + 512) & 1023) - 512;
        int32_t ty, e;
        if (d && !gWon) { int s = d / 6; if (!s) s = d > 0 ? 1 : -1; gCamYaw = (gCamYaw + s) & 1023; }
        gCam[0] = (gPx >> 4) - ((CAM_BACK * SIN(gCamYaw)) >> 14);
        gCam[2] = (gPz >> 4) - ((CAM_BACK * COS(gCamYaw)) >> 14);
        ty = (gPy >> 4) + CAM_UP;
        e = ty - gCam[1];
        if (e) { int32_t s = e / 8; if (!s) s = e > 0 ? 1 : -1; gCam[1] += s; }
    }
}

void eng_turn(int steps, int fine)
{
    if (gWon) return;
    /* Fine steps divide the big ones, so the facing always stays on the fine grid. */
    gFacing = ((gFacing & ~(TURN_FINE - 1)) + steps * (fine ? TURN_FINE : TURN_STEP)) & 1023;
}

void eng_square(void)
{
    if (!gWon) gFacing = (gFacing + 128) & 0x300;
}

void eng_step(int ticks, unsigned keys)
{
    if (ticks > 10) ticks = 10;
    while (ticks-- > 0) one_tick(keys);
}

/* ---------------------------------------------------------------- picture set-up */

static void build_back(void)
{
    int y, hy, ch;
    Mat m;
    hy = gHH - (gF * gSp) / gCp;             /* row of the horizon */
    if (hy < 1) hy = 1;
    if (hy > gH - 1) hy = gH - 1;
    gHorizon = hy;
    for (y = 0; y < gH; y++) {
        int c[3];
        const uint8_t *from = y < hy ? gTheme[0] : gTheme[2], *to = y < hy ? gTheme[1] : gTheme[3];
        int t = y < hy ? (y * 256) / hy : ((y - hy) * 256) / (gH - hy);
        for (ch = 0; ch < 3; ch++) c[ch] = from[ch] + (((to[ch] - from[ch]) * t) >> 8);
        make_mat(&m, c[0], c[1], c[2]);
        gBack[y] = m.lw[y & 1][0];
    }
}

static void sprites_reset(void);

void eng_view(unsigned char *buf, int rowBytes, int w, int h)
{
    if (w > ENG_MAX_W) w = ENG_MAX_W;
    if (h > ENG_MAX_H) h = ENG_MAX_H;
    gBuf = buf; gRow = rowBytes; gW = w & ~3; gH = h;
    gHW = gW / 2; gHH = gH / 2;
    gF = (gW * 27) / 32;
    gSp = SIN(PITCH); gCp = COS(PITCH);
    build_back();
    sprites_reset();
    gSkyKey = 0xFFFFFFFFu;
}

unsigned eng_events(void)
{
    unsigned e = gEvents;
    gEvents = 0;
    return e;
}

void eng_debug(int32_t *pos, int *facing, int *onGround, int *standOn)
{
    pos[0] = gPx >> 4; pos[1] = gPy >> 4; pos[2] = gPz >> 4;
    *facing = gFacing; *onGround = gOnGround; *standOn = gStandOn;
}

void eng_box(int i, int32_t *mn, int32_t *mx)
{
    memcpy(mn, gBox[i].bb.mn, sizeof gBox[i].bb.mn);
    memcpy(mx, gBox[i].bb.mx, sizeof gBox[i].bb.mx);
}

/* ---------------------------------------------------------------- polygons */

/* One stretch of rows of a polygon: left and right sides as 16.16 numbers with their steps,
   the first row's address, the dither patterns for this row and the next (each a pair: for a
   row starting on an even column, then on an odd one), and the picture's width. */
typedef struct {
    int32_t ax, adx, bx, bdx, rows;
    unsigned char *row;
    int32_t rowBytes;
    const uint32_t *pat, *patNext;
    int32_t width;
} RowJob;

#ifdef __m68k__
/* The 68020 versions. d0/d1 the two sides, d2/d3 their steps, d4 rows left, d5 length,
   d6 the pattern, d7 a counter; a0/a4 the two pattern pairs, a1 the row, a2 where to write,
   a3 the distance to the next row, a6 the width. Longs are written at whatever address the
   row starts. fill_rows_clip also keeps each row inside 0..width. */
void fill_rows(const RowJob *job);
void fill_rows_clip(const RowJob *job);
__asm__(
"   .text\n"
"   .align 2\n"
"   .globl fill_rows\n"
"fill_rows:\n"
"   moveml %d2-%d7/%a2-%a4/%a6,%sp@-\n"
"   moveal %sp@(44),%a0\n"
"   movel %a0@+,%d0\n"
"   movel %a0@+,%d2\n"
"   movel %a0@+,%d1\n"
"   movel %a0@+,%d3\n"
"   movel %a0@+,%d4\n"
"   moveal %a0@+,%a1\n"
"   moveal %a0@+,%a3\n"
"   moveal %a0@(8),%a6\n"
"   moveal %a0@(4),%a4\n"
"   moveal %a0@,%a0\n"
"1: movel %d0,%d6\n"
"   swap %d6\n"
"   extl %d6\n"
"   movel %d1,%d5\n"
"   swap %d5\n"
"   extl %d5\n"
"   subl %d6,%d5\n"
"   bles 5f\n"
"   lea %a1@(0,%d6:l),%a2\n"
"   andiw #1,%d6\n"
"   lslw #2,%d6\n"
"   movel %a0@(0,%d6:w),%d6\n"
"   movew %d5,%d7\n"
"   lsrw #4,%d7\n"
"   beqs 3f\n"
"   subqw #1,%d7\n"
"2: movel %d6,%a2@+\n"
"   movel %d6,%a2@+\n"
"   movel %d6,%a2@+\n"
"   movel %d6,%a2@+\n"
"   dbra %d7,2b\n"
"3: btst #3,%d5\n"
"   beqs 4f\n"
"   movel %d6,%a2@+\n"
"   movel %d6,%a2@+\n"
"4: btst #2,%d5\n"
"   beqs 8f\n"
"   movel %d6,%a2@+\n"
"8: andiw #3,%d5\n"
"   beqs 5f\n"
"   roll #8,%d6\n"
"   moveb %d6,%a2@+\n"
"   subqw #1,%d5\n"
"   beqs 5f\n"
"   roll #8,%d6\n"
"   moveb %d6,%a2@+\n"
"   subqw #1,%d5\n"
"   beqs 5f\n"
"   roll #8,%d6\n"
"   moveb %d6,%a2@\n"
"5: addl %d2,%d0\n"
"   addl %d3,%d1\n"
"   addal %a3,%a1\n"
"   exg %a0,%a4\n"
"   subql #1,%d4\n"
"   bnes 1b\n"
"   moveml %sp@+,%d2-%d7/%a2-%a4/%a6\n"
"   rts\n");
__asm__(
"   .text\n"
"   .align 2\n"
"   .globl fill_rows_clip\n"
"fill_rows_clip:\n"
"   moveml %d2-%d7/%a2-%a4/%a6,%sp@-\n"
"   moveal %sp@(44),%a0\n"
"   movel %a0@+,%d0\n"
"   movel %a0@+,%d2\n"
"   movel %a0@+,%d1\n"
"   movel %a0@+,%d3\n"
"   movel %a0@+,%d4\n"
"   moveal %a0@+,%a1\n"
"   moveal %a0@+,%a3\n"
"   moveal %a0@(8),%a6\n"
"   moveal %a0@(4),%a4\n"
"   moveal %a0@,%a0\n"
"1: movel %d0,%d6\n"
"   swap %d6\n"
"   extl %d6\n"
"   bpls 6f\n"
"   moveq #0,%d6\n"
"6: movel %d1,%d5\n"
"   swap %d5\n"
"   extl %d5\n"
"   cmpl %a6,%d5\n"
"   bles 7f\n"
"   movel %a6,%d5\n"
"7: subl %d6,%d5\n"
"   bles 5f\n"
"   lea %a1@(0,%d6:l),%a2\n"
"   andiw #1,%d6\n"
"   lslw #2,%d6\n"
"   movel %a0@(0,%d6:w),%d6\n"
"   movew %d5,%d7\n"
"   lsrw #4,%d7\n"
"   beqs 3f\n"
"   subqw #1,%d7\n"
"2: movel %d6,%a2@+\n"
"   movel %d6,%a2@+\n"
"   movel %d6,%a2@+\n"
"   movel %d6,%a2@+\n"
"   dbra %d7,2b\n"
"3: btst #3,%d5\n"
"   beqs 4f\n"
"   movel %d6,%a2@+\n"
"   movel %d6,%a2@+\n"
"4: btst #2,%d5\n"
"   beqs 8f\n"
"   movel %d6,%a2@+\n"
"8: andiw #3,%d5\n"
"   beqs 5f\n"
"   roll #8,%d6\n"
"   moveb %d6,%a2@+\n"
"   subqw #1,%d5\n"
"   beqs 5f\n"
"   roll #8,%d6\n"
"   moveb %d6,%a2@+\n"
"   subqw #1,%d5\n"
"   beqs 5f\n"
"   roll #8,%d6\n"
"   moveb %d6,%a2@\n"
"5: addl %d2,%d0\n"
"   addl %d3,%d1\n"
"   addal %a3,%a1\n"
"   exg %a0,%a4\n"
"   subql #1,%d4\n"
"   bnes 1b\n"
"   moveml %sp@+,%d2-%d7/%a2-%a4/%a6\n"
"   rts\n");
#else
/* The same in C, for the test builds on other machines. */
static void fill_rows_any(const RowJob *job, int clamp)
{
    int32_t ax = job->ax, bx = job->bx, rows = job->rows;
    unsigned char *row = job->row;
    const uint32_t *pat = job->pat, *other = job->patNext;
    for (; rows > 0; rows--, row += job->rowBytes, ax += job->adx, bx += job->bdx) {
        int x0 = (int)(ax >> 16), x1 = (int)(bx >> 16), len;
        const uint32_t *t = pat;
        if (clamp) { if (x0 < 0) x0 = 0; if (x1 > job->width) x1 = job->width; }
        len = x1 - x0;
        if (len > 0) {
            uint32_t v = pat[x0 & 1];
            unsigned char *p = row + x0, b[4];
            memcpy(b, &v, 4);
            for (; len >= 4; len -= 4, p += 4) memcpy(p, &v, 4);
            if (len > 0) { p[0] = b[0]; if (len > 1) { p[1] = b[1]; if (len > 2) p[2] = b[0]; } }
        }
        pat = other; other = t;
    }
}
static void fill_rows(const RowJob *job) { fill_rows_any(job, 0); }
static void fill_rows_clip(const RowJob *job) { fill_rows_any(job, 1); }
#endif

/* Fills a convex polygon given in screen coordinates (m == NULL draws a shadow).
   Walks the two sides down from the top corner. The dither repeats every two pixels, so a
   row is written as whole longs from wherever it starts (the 68020 allows odd addresses),
   with the pattern turned by one pixel when the row starts on an odd column. */
/* Interlacing: when on, each frame draws only the rows of one field (even rows, then odd
   rows, in turn); the other rows keep the frame before. gLaceNow is switched off while
   something that must be whole is drawn (the kept sky, Pip's sprite pictures). */
static int gLace, gLaceNow, gField;

void eng_interlace(int on) { gLace = on != 0; gLaceNow = 0; }
int eng_field(void) { return gLace ? gField : -1; }

static void fill_poly_any(const int32_t *sx, const int32_t *sy, int n, const Mat *m, int clip)
{
    int i, top = 0, y, ymax, li, ri, ly1, ry1, guard = 0;
    int32_t lx = 0, rx = 0, ldx = 0, rdx = 0;
    int side = 0;                                /* 1: the "index - 1" side is the left one, -1: the right one */
    unsigned char *row;

    y = ymax = (int)sy[0];
    for (i = 1; i < n; i++) {
        if (sy[i] < y) { y = (int)sy[i]; top = i; }
        if (sy[i] > ymax) ymax = (int)sy[i];
    }
    if (ymax <= y) return;
    if (clip) { if (ymax > gH) ymax = gH; if (ymax <= 0 || y >= gH) return; }
    li = ri = top; ly1 = ry1 = y;
    row = gBuf + (long)y * gRow;
    while (y < ymax) {
        int until;
        while (ly1 <= y) {                       /* next edge down the "index - 1" side */
            int nx = li ? li - 1 : n - 1;
            if (++guard > 2 * n) return;
            ly1 = (int)sy[nx];
            if (ly1 > y) { lx = (sx[li] << 16) + 0x8000; ldx = ((sx[nx] - sx[li]) << 16) / (ly1 - (int)sy[li]); }
            li = nx;
        }
        while (ry1 <= y) {                       /* and down the "index + 1" side */
            int nx = ri + 1 == n ? 0 : ri + 1;
            if (++guard > 2 * n) return;
            ry1 = (int)sy[nx];
            if (ry1 > y) { rx = (sx[ri] << 16) + 0x8000; rdx = ((sx[nx] - sx[ri]) << 16) / (ry1 - (int)sy[ri]); }
            ri = nx;
        }
        until = ly1 < ry1 ? ly1 : ry1;
        if (until > ymax) until = ymax;
        {
            /* One stretch of rows between corners; a and b are the left and right sides. */
            register int32_t ax, bx, adx, bdx;
            register int rows = until - y;
            if (!side) side = (lx < rx || (lx == rx && ldx < rdx)) ? 1 : -1;
            if (side > 0) { ax = lx; adx = ldx; bx = rx; bdx = rdx; }
            else { ax = rx; adx = rdx; bx = lx; bdx = ldx; }
            lx += ldx * rows; rx += rdx * rows;
            if (y < 0) {                             /* (only when clipping) rows above the picture */
                int skip = -y < rows ? -y : rows;
                ax += adx * skip; bx += bdx * skip; y += skip; row += (long)skip * gRow; rows -= skip;
                if (!rows) continue;
            }
            if (gLaceNow) {
                /* only the rows of this field: every other one, with the steps doubled */
                int odd = (y ^ gField) & 1, n2 = (rows - odd + 1) >> 1;
                if (n2 > 0) {
                    unsigned char *r2 = odd ? row + gRow : row;
                    if (odd) { ax += adx; bx += bdx; }
                    if (!m) {
                        int yy = y + odd;
                        for (; n2 > 0; n2--, r2 += 2 * gRow, ax += 2 * adx, bx += 2 * bdx) {
                            int x0 = (int)(ax >> 16), x1 = (int)(bx >> 16), x = x0 + ((x0 + yy) & 1);
                            for (; x < x1; x += 2) r2[x] = 255;
                        }
                    } else {
                        RowJob job;
                        job.ax = ax; job.adx = adx * 2; job.bx = bx; job.bdx = bdx * 2; job.rows = n2;
                        job.row = r2; job.rowBytes = gRow * 2;
                        job.pat = job.patNext = m->lw[gField]; job.width = gW;
                        if (clip) fill_rows_clip(&job); else fill_rows(&job);
                    }
                }
                y += rows; row += (long)rows * gRow;
            } else if (!m) {
                for (; rows > 0; rows--, y++, row += gRow, ax += adx, bx += bdx) {                    int x0 = (int)(ax >> 16), x1 = (int)(bx >> 16), x = x0 + ((x0 + y) & 1);
                    for (; x < x1; x += 2) row[x] = 255;
                }
            } else {
                RowJob job;
                job.ax = ax; job.adx = adx; job.bx = bx; job.bdx = bdx; job.rows = rows;
                job.row = row; job.rowBytes = gRow;
                job.pat = m->lw[y & 1]; job.patNext = m->lw[(y + 1) & 1]; job.width = gW;
                if (clip) fill_rows_clip(&job); else fill_rows(&job);
                y += rows; row += (long)rows * gRow;
            }
        }
    }
}

static void fill_poly(const int32_t *sx, const int32_t *sy, int n, const Mat *m) { fill_poly_any(sx, sy, n, m, 0); }

/* Draws a convex polygon given in camera space (m == NULL draws a shadow), cut against the
   view planes named in 'planes' (bit k = plane k of plane_dist). */
static void draw_poly(int32_t (*in)[3], int n, const Mat *m, unsigned planes)
{
    int32_t a[12][3], b[12][3], sx[12], sy[12], d[12];
    int32_t (*src)[3] = in, (*dst)[3] = a;
    int k, i;

    for (k = 0; k < 5 && planes; k++) {
        int out = 0, inside = 0, prev;
        if (!(planes & (1u << k))) continue;
        if (n < 3) return;
        for (i = 0; i < n; i++) {
            const int32_t *p = src[i];
            int32_t v;
            switch (k) {
            case 0: v = p[2] - NEARZ; break;
            case 1: v = p[0] * gF + p[2] * gHW; break;
            case 2: v = p[2] * gHW - p[0] * gF; break;
            case 3: v = p[2] * gHH - p[1] * gF; break;
            default: v = p[1] * gF + p[2] * gHH; break;
            }
            d[i] = v;
            if (v < 0) out++;
        }
        if (out == 0) continue;
        if (out == n) return;
        prev = n - 1;
        for (i = 0; i < n; i++) {
            const int32_t *cur = src[i], *pv = src[prev];
            if ((d[prev] < 0) != (d[i] < 0)) {
                int32_t s = d[prev], den = d[prev] - d[i], t;
                while (den > 0x7FFFF || den < -0x7FFFF) { den >>= 1; s >>= 1; }
                if (den == 0) den = 1;
                t = (s << 11) / den;                     /* 0..2048: how far along the edge */
                if (t < 0) t = 0;
                if (t > 2048) t = 2048;
                dst[inside][0] = pv[0] + (((cur[0] - pv[0]) * t) >> 11);
                dst[inside][1] = pv[1] + (((cur[1] - pv[1]) * t) >> 11);
                dst[inside][2] = pv[2] + (((cur[2] - pv[2]) * t) >> 11);
                inside++;
            }
            if (d[i] >= 0) { dst[inside][0] = cur[0]; dst[inside][1] = cur[1]; dst[inside][2] = cur[2]; inside++; }
            prev = i;
        }
        n = inside;
        src = dst;
        dst = (dst == a) ? b : a;
    }
    if (n < 3) return;
    for (i = 0; i < n; i++) {
        int32_t z = src[i][2], x, y;
        if (z < NEARZ / 2) z = NEARZ / 2;
        x = gHW + (src[i][0] * gF) / z;
        y = gHH - (src[i][1] * gF) / z;
        sx[i] = x < 0 ? 0 : (x > gW ? gW : x);
        sy[i] = y < 0 ? 0 : (y > gH ? gH : y);
    }
    fill_poly(sx, sy, n, m);
}

/* ---------------------------------------------------------------- camera maths */

/* World direction to camera space (rotation only). */
static void rot(int32_t dx, int32_t dy, int32_t dz, int32_t *c)
{
    int32_t z1 = (dx * gSy + dz * gCy) >> 14;
    c[0] = (dx * gCy - dz * gSy) >> 14;
    c[1] = (dy * gCp + z1 * gSp) >> 14;
    c[2] = (z1 * gCp - dy * gSp) >> 14;
}

static void xform(int32_t x, int32_t y, int32_t z, int32_t *c)
{
    rot(x - gCam[0], y - gCam[1], z - gCam[2], c);
}

static const uint8_t kFace[6][4] = { { 1, 3, 7, 5 }, { 0, 2, 6, 4 }, { 2, 3, 7, 6 },
                                     { 0, 1, 5, 4 }, { 4, 5, 7, 6 }, { 0, 1, 3, 2 } };

/* For the eight corners of a box: which view planes each is outside of (bit k = plane k of
   plane_dist), and the screen position of every corner in front of the near plane. */
static uint8_t gCode[8];

static void prep8(int32_t (*c)[3], int32_t *sx, int32_t *sy)
{
    int i;
    for (i = 0; i < 8; i++) {
        int32_t z = c[i][2], xf = c[i][0] * gF, yf = c[i][1] * gF, x, y;
        unsigned code = 0;
        if (gNoClip) {
            x = gHW + xf / z; y = gHH - yf / z;
            sx[i] = x < 0 ? 0 : (x > gW ? gW : x);
            sy[i] = y < 0 ? 0 : (y > gH ? gH : y);
        } else {
            int32_t zw = z * gHW, zh = z * gHH;
            if (z < NEARZ) code = 1;
            else {
                /* in front of the viewer: its place on (or off) the screen is always worked out */
                x = gHW + xf / z; y = gHH - yf / z;
                if (x < -12000 || x > 12000 || y < -12000 || y > 12000) code = 32;     /* too far off for the filler */
                sx[i] = x; sy[i] = y;
            }
            if (xf + zw < 0) code |= 2;
            if (zw - xf < 0) code |= 4;
            if (zh - yf < 0) code |= 8;
            if (yf + zh < 0) code |= 16;
        }
        gCode[i] = (uint8_t)code;
    }
}

/* One face of the box. All four corners in view: straight to the filler. All beyond the same
   edge: nothing. Some off the sides only: the filler trims each row. Only a face that crosses
   the plane of the viewer's eye is cut in 3D. */
static void face8(int32_t (*c)[3], const int32_t *sx, const int32_t *sy, int f, const Mat *m)
{
    const uint8_t *k = kFace[f];
    unsigned any = gCode[k[0]] | gCode[k[1]] | gCode[k[2]] | gCode[k[3]];
    int i;
    if (any && (gCode[k[0]] & gCode[k[1]] & gCode[k[2]] & gCode[k[3]] & 31)) return;
    if (!(any & 33)) {
        int32_t x[4], y[4];
        for (i = 0; i < 4; i++) { x[i] = sx[k[i]]; y[i] = sy[k[i]]; }
        fill_poly_any(x, y, 4, m, any != 0);
    } else {
        int32_t q[4][3];
        for (i = 0; i < 4; i++) { q[i][0] = c[k[i]][0]; q[i][1] = c[k[i]][1]; q[i][2] = c[k[i]][2]; }
        draw_poly(q, 4, m, any & 31);
    }
}

#define FACE(f, m) face8(c, sx, sy, f, m)

/* A level box. Plain boxes are axis-aligned, so the camera position alone says which
   faces show; tapered ones (roofs, trees, mountains) test each face. */
static void draw_box(const Box *b, int lv)
{
    int32_t c[8][3], sx[8], sy[8], ex[3], ey[3], ez[3], tx[3], tz[3];
    const Mat *mat = b->mat[lv];
    int i, k, f, goalLit;
    int32_t dx = b->bb.mx[0] - b->bb.mn[0], dy = b->bb.mx[1] - b->bb.mn[1], dz = b->bb.mx[2] - b->bb.mn[2], z1;

    /* One full transform, then the other corners by adding the three edge vectors. */
    xform(b->bb.mn[0], b->bb.mn[1], b->bb.mn[2], c[0]);
    z1 = (dx * gSy) >> 14;
    ex[0] = (dx * gCy) >> 14; ex[1] = (z1 * gSp) >> 14; ex[2] = (z1 * gCp) >> 14;
    ey[0] = 0; ey[1] = (dy * gCp) >> 14; ey[2] = -((dy * gSp) >> 14);
    z1 = (dz * gCy) >> 14;
    ez[0] = -((dz * gSy) >> 14); ez[1] = (z1 * gSp) >> 14; ez[2] = (z1 * gCp) >> 14;
    for (k = 0; k < 3; k++) { tx[k] = (ex[k] * b->taper) >> 9; tz[k] = (ez[k] * b->taper) >> 9; }
    for (i = 1; i < 8; i++)
        for (k = 0; k < 3; k++) {
            int32_t v = c[0][k];
            if (i & 2) v += ey[k] + ((i & 1) ? ex[k] - tx[k] : tx[k]) + ((i & 4) ? ez[k] - tz[k] : tz[k]);
            else v += ((i & 1) ? ex[k] : 0) + ((i & 4) ? ez[k] : 0);
            c[i][k] = v;
        }
    prep8(c, sx, sy);
    if (b->taper <= 64) {                   /* (a slight slope shows the same faces as a plain box) */
        goalLit = (b->type == T_GOAL && gGems == GEM_TOTAL && ((gClock >> 4) & 1)) ||
                  (b->type == T_CHECK && gCheck == (int)(b - gBox) && ((gClock >> 3) & 3) == 0) ||
                  (b->type == T_SPRING && ((gClock >> 3) & 1));
        if (gCam[0] > b->bb.mx[0]) FACE(0, &mat[0]);
        else if (gCam[0] < b->bb.mn[0]) FACE(1, &mat[1]);
        if (gCam[2] > b->bb.mx[2]) FACE(4, &mat[4]);
        else if (gCam[2] < b->bb.mn[2]) FACE(5, &mat[5]);
        if (gCam[1] > b->bb.mx[1]) FACE(2, goalLit ? &b->alt : &mat[2]);
        else if (gCam[1] < b->bb.mn[1]) FACE(3, &mat[3]);
        return;
    }
    {
        int32_t mid[3];
        for (i = 0; i < 3; i++) mid[i] = (c[0][i] + c[7][i]) >> 1;
        for (f = 0; f < 6; f++) {
            const int32_t *q0 = c[kFace[f][0]], *q1 = c[kFace[f][1]], *q3 = c[kFace[f][3]];
            int32_t e1[3], e2[3], n[3], out, see;
            for (i = 0; i < 3; i++) { e1[i] = (q1[i] - q0[i]) >> 5; e2[i] = (q3[i] - q0[i]) >> 5; }
            n[0] = (e1[1] * e2[2] - e1[2] * e2[1]) >> 8;
            n[1] = (e1[2] * e2[0] - e1[0] * e2[2]) >> 8;
            n[2] = (e1[0] * e2[1] - e1[1] * e2[0]) >> 8;
            out = n[0] * ((q0[0] - mid[0]) >> 4) + n[1] * ((q0[1] - mid[1]) >> 4) + n[2] * ((q0[2] - mid[2]) >> 4);
            see = n[0] * (q0[0] >> 2) + n[1] * (q0[1] >> 2) + n[2] * (q0[2] >> 2);
            if (out == 0 || see == 0) continue;
            if ((out > 0) == (see < 0)) FACE(f, &mat[f]);
        }
    }
}

/* A box turned by an angle around the vertical axis, lit for that angle. */
static void draw_turned(int32_t x, int32_t y, int32_t z, int32_t hx, int32_t hy, int32_t hz,
                        int angle, const uint8_t *rgb)
{
    int32_t C[3], U[3], V[3], W[3], c[8][3], sx[8], sy[8];
    int32_t sn = SIN(angle), cs = COS(angle);
    int32_t n[3][3];
    Mat m;
    int i, k;

    n[0][0] = cs; n[0][1] = 0; n[0][2] = -sn;           /* local x in the world */
    n[1][0] = 0; n[1][1] = 16384; n[1][2] = 0;
    n[2][0] = sn; n[2][1] = 0; n[2][2] = cs;            /* local z (forward) in the world */
    xform(x, y, z, C);
    rot((n[0][0] * hx) >> 14, 0, (n[0][2] * hx) >> 14, U);
    rot(0, hy, 0, V);
    rot((n[2][0] * hz) >> 14, 0, (n[2][2] * hz) >> 14, W);
    for (i = 0; i < 8; i++)
        for (k = 0; k < 3; k++)
            c[i][k] = C[k] + ((i & 1) ? U[k] : -U[k]) + ((i & 2) ? V[k] : -V[k]) + ((i & 4) ? W[k] : -W[k]);
    prep8(c, sx, sy);
    for (i = 0; i < 3; i++) {
        const int32_t *A = i == 0 ? U : (i == 1 ? V : W);
        int32_t d = A[0] * C[0] + A[1] * C[1] + A[2] * C[2];
        int32_t s = A[0] * A[0] + A[1] * A[1] + A[2] * A[2];
        if (d + s < 0) {                                 /* the + face looks at the camera */
            lit_mat(&m, rgb, shade(n[i][0], n[i][1], n[i][2]));
            FACE(i * 2, &m);
        } else if (d - s > 0) {
            lit_mat(&m, rgb, shade(-n[i][0], -n[i][1], -n[i][2]));
            FACE(i * 2 + 1, &m);
        }
    }
}

/* ---------------------------------------------------------------- the character */

typedef struct { int16_t x, y, z, hx, hy, hz; uint8_t rgb[3]; uint8_t tag; } Part;
#define MAX_PARTS 20

#define L(v) ((int16_t)((v) * 256))
enum { P_FOOT_L = 1, P_FOOT_R, P_EYE, P_TAIL, P_CLAW };
static const Part kPip[] = {
    { L(0), L(0.47), L(0), L(0.27), L(0.25), L(0.22), { 240, 132, 44 }, 0 },          /* body */
    { L(0), L(0.43), L(0.21), L(0.17), L(0.17), L(0.03), { 252, 230, 180 }, 0 },      /* belly */
    { L(0), L(0.93), L(0.03), L(0.24), L(0.21), L(0.22), { 240, 132, 44 }, 0 },       /* head */
    { L(0), L(0.86), L(0.29), L(0.11), L(0.08), L(0.06), { 252, 230, 180 }, 0 },      /* muzzle */
    { L(0), L(0.90), L(0.36), L(0.04), L(0.03), L(0.02), { 40, 30, 40 }, 0 },         /* nose */
    { L(-0.12), L(0.99), L(0.255), L(0.035), L(0.05), L(0.012), { 40, 30, 40 }, P_EYE },
    { L(0.12), L(0.99), L(0.255), L(0.035), L(0.05), L(0.012), { 40, 30, 40 }, P_EYE },
    { L(-0.15), L(1.21), L(0), L(0.07), L(0.09), L(0.05), { 196, 92, 34 }, 0 },       /* ears */
    { L(0.15), L(1.21), L(0), L(0.07), L(0.09), L(0.05), { 196, 92, 34 }, 0 },
    { L(-0.14), L(0.11), L(0.03), L(0.10), L(0.11), L(0.15), { 104, 60, 36 }, P_FOOT_L },
    { L(0.14), L(0.11), L(0.03), L(0.10), L(0.11), L(0.15), { 104, 60, 36 }, P_FOOT_R },
    { L(0), L(0.42), L(-0.34), L(0.07), L(0.07), L(0.13), { 240, 132, 44 }, P_TAIL },
    { L(0), L(0.50), L(-0.53), L(0.065), L(0.065), L(0.07), { 255, 255, 255 }, P_TAIL },
};
#define PIP_PARTS ((int)(sizeof kPip / sizeof kPip[0]))

static const Part kCrab[] = {
    { L(0), L(0.2), L(0), L(0.34), L(0.14), L(0.24), { 226, 74, 54 }, 0 },             /* shell */
    { L(-0.14), L(0.42), L(0.12), L(0.05), L(0.08), L(0.05), { 255, 255, 255 }, 0 },   /* eye stalks */
    { L(0.14), L(0.42), L(0.12), L(0.05), L(0.08), L(0.05), { 255, 255, 255 }, 0 },
    { L(-0.14), L(0.44), L(0.18), L(0.025), L(0.03), L(0.012), { 30, 30, 40 }, 0 },    /* pupils */
    { L(0.14), L(0.44), L(0.18), L(0.025), L(0.03), L(0.012), { 30, 30, 40 }, 0 },
    { L(-0.44), L(0.22), L(0.2), L(0.1), L(0.09), L(0.12), { 186, 52, 42 }, P_CLAW },
    { L(0.44), L(0.22), L(0.2), L(0.1), L(0.09), L(0.12), { 186, 52, 42 }, P_CLAW },
};
#define CRAB_PARTS ((int)(sizeof kCrab / sizeof kCrab[0]))

/* Draws a model made of boxes, standing at a world position and turned by an angle. */
static void draw_parts(const Part *parts, int n, int32_t px, int32_t py, int32_t pz, int facing)
{
    int32_t wx[MAX_PARTS], wy[MAX_PARTS], wz[MAX_PARTS], depth[MAX_PARTS];
    int order[MAX_PARTS];
    int32_t sn = SIN(facing), cs = COS(facing);
    int i, j;
    for (i = 0; i < n; i++) {
        const Part *p = &parts[i];
        int32_t c[3];
        wx[i] = px + ((p->x * cs + p->z * sn) >> 14);
        wy[i] = py + p->y;
        wz[i] = pz + ((p->z * cs - p->x * sn) >> 14);
        xform(wx[i], wy[i], wz[i], c);
        depth[i] = c[2];
        order[i] = i;
    }
    for (i = 1; i < n; i++) {                /* far parts first */
        int o = order[i];
        for (j = i; j > 0 && depth[order[j - 1]] < depth[o]; j--) order[j] = order[j - 1];
        order[j] = o;
    }
    for (i = 0; i < n; i++) {
        const Part *p = &parts[order[i]];
        int o = order[i];
        draw_turned(wx[o], wy[o], wz[o], p->hx, p->hy, p->hz, facing, p->rgb);
    }
}

static void draw_shadow(int32_t x, int32_t y, int32_t z, int32_t r)
{
    int32_t q[4][3];
    if (gCam[1] <= y) return;
    xform(x - r, y, z - r, q[0]); xform(x + r, y, z - r, q[1]);
    xform(x + r, y, z + r, q[2]); xform(x - r, y, z + r, q[3]);
    draw_poly(q, 4, NULL, gNoClip ? 0 : 31);
}

/* ---- Pip is drawn in 3D once for each pose and direction, kept as a small picture, and
   stamped on the screen after that: the chase camera keeps Pip at the same distance, so the
   picture is always the right size. */

#define SPR_MAX 96                           /* largest picture, in pixels each way */
#define SPR_SLOTS 20
#define SPR_POOL 120000L
#define SPR_KEY 250                          /* a palette colour no material uses: "nothing here" */

typedef struct { uint32_t key, used; int16_t ax, ay, h; uint8_t *data; } Sprite;
static Sprite gSpr[SPR_SLOTS];
static uint8_t gSprPool[SPR_POOL], gSprRaw[SPR_MAX * SPR_MAX];
static int gSprSlots;                        /* how many pictures fit in the pool at this view size */
static long gSprSlotBytes;
static uint32_t gSprClock;

static void sprites_reset(void)
{
    int i, side = (int)((gF * U8(2.3)) / CAM_BACK) + 8;
    if (side > SPR_MAX) side = SPR_MAX;
    gSprSlotBytes = (long)side * side + 12L * side;          /* worst case: every pixel, 6 runs a row */
    gSprSlots = (int)(SPR_POOL / gSprSlotBytes);
    if (gSprSlots > SPR_SLOTS) gSprSlots = SPR_SLOTS;
    for (i = 0; i < SPR_SLOTS; i++) { gSpr[i].key = 0xFFFFFFFFu; gSpr[i].used = 0; gSpr[i].data = gSprPool + i * gSprSlotBytes; }
}

/* The hero's looks: a fur colour (body, ears) and an outfit made of up to three more boxes. */
#define FURS 8
#define OUTFITS 6
static const uint8_t kFur[FURS][2][3] = {
    { { 240, 132, 44 }, { 196, 92, 34 } },      /* orange */
    { { 150, 152, 164 }, { 100, 102, 116 } },   /* grey */
    { { 242, 242, 248 }, { 190, 198, 216 } },   /* snow */
    { { 64, 60, 76 }, { 38, 34, 48 } },         /* night */
    { { 84, 144, 232 }, { 52, 98, 184 } },      /* blue */
    { { 240, 132, 184 }, { 198, 86, 138 } },    /* pink */
    { { 112, 192, 92 }, { 72, 142, 62 } },      /* green */
    { { 250, 204, 64 }, { 204, 144, 34 } },     /* gold */
};
static const Part kOutfit[OUTFITS][3] = {
    { { 0 } },
    { { L(0), L(0.72), L(0.02), L(0.265), L(0.05), L(0.235), { 222, 52, 52 }, 0 },          /* scarf */
      { L(0.13), L(0.60), L(-0.25), L(0.05), L(0.11), L(0.03), { 190, 40, 44 }, 0 } },
    { { L(0), L(1.17), L(0.03), L(0.25), L(0.05), L(0.23), { 60, 110, 220 }, 0 },           /* cap */
      { L(0), L(1.14), L(0.31), L(0.18), L(0.02), L(0.08), { 40, 80, 180 }, 0 } },
    { { L(0), L(0.99), L(0.262), L(0.21), L(0.05), L(0.014), { 24, 22, 30 }, 0 } },         /* shades */
    { { L(0), L(0.47), L(-0.25), L(0.25), L(0.27), L(0.03), { 150, 60, 200 }, 0 },          /* cape */
      { L(0), L(0.72), L(0.02), L(0.265), L(0.04), L(0.235), { 120, 44, 170 }, 0 } },
    { { L(0), L(1.20), L(0.03), L(0.16), L(0.07), L(0.16), { 255, 206, 50 }, 0 },           /* crown */
      { L(0), L(1.21), L(0.19), L(0.04), L(0.04), L(0.01), { 230, 50, 60 }, 0 } },
};
static int gPipParts;                        /* how many parts pip_parts gave last time */

static void pip_parts(Part *parts, int32_t swing, int air, int blink, int32_t wag)
{
    int i, n = PIP_PARTS;
    memcpy(parts, kPip, sizeof kPip);
    for (i = 0; i < 3; i++) if (kOutfit[gOutfit][i].hx) parts[n++] = kOutfit[gOutfit][i];
    gPipParts = n;
    for (i = 0; i < PIP_PARTS; i++) {
        Part *p = &parts[i];
        if (!memcmp(p->rgb, kFur[0][0], 3)) memcpy(p->rgb, kFur[gFur][0], 3);
        else if (!memcmp(p->rgb, kFur[0][1], 3)) memcpy(p->rgb, kFur[gFur][1], 3);
        if (p->tag == P_FOOT_L) p->z = (int16_t)(p->z + swing - (air ? U8(0.08) : 0));
        else if (p->tag == P_FOOT_R) p->z = (int16_t)(p->z - swing + (air ? U8(0.08) : 0));
        if (p->tag == P_EYE && blink) p->hy = 3;
        if (p->tag == P_TAIL) p->x = (int16_t)(p->x + (p->z < L(-0.4) ? wag * 2 : wag));
    }
}

/* Draws Pip into the scratch square with a camera at the usual place behind, then packs the
   result: for each row a count of runs, then for each run its start, length and pixels. */
static void sprite_make(Sprite *sp, int facing, int yaw, int32_t swing, int air, int blink, int32_t wag)
{
    Part parts[MAX_PARTS];
    unsigned char *oldBuf = gBuf;
    int oldRow = gRow, oldW = gW, oldH = gH, oldHW = gHW, oldHH = gHH, oldClip = gNoClip;
    int32_t oldCam[3], oldSy = gSy, oldCy = gCy, c[3];
    int side = (int)((gF * U8(2.3)) / CAM_BACK) + 8, x, y;
    uint8_t *out = sp->data;

    if (side > SPR_MAX) side = SPR_MAX;
    side &= ~3;
    memcpy(oldCam, gCam, sizeof gCam);
    gCam[0] = -((CAM_BACK * SIN(yaw)) >> 14); gCam[1] = CAM_UP; gCam[2] = -((CAM_BACK * COS(yaw)) >> 14);
    gSy = SIN(yaw); gCy = COS(yaw);
    xform(0, 0, 0, c);
    gBuf = gSprRaw; gRow = SPR_MAX; gW = side; gH = side; gHW = side / 2;
    sp->ax = (int16_t)(side / 2); sp->ay = (int16_t)((side * 4) / 5); sp->h = (int16_t)side;
    gHH = sp->ay + (int)((c[1] * gF) / c[2]);            /* so that Pip's feet land on row ay */
    for (y = 0; y < side; y++) memset(gSprRaw + y * SPR_MAX, SPR_KEY, (size_t)side);
    gNoClip = 1;
    pip_parts(parts, swing, air, blink, wag);
    draw_parts(parts, gPipParts, 0, 0, 0, facing);
    for (y = 0; y < side; y++) {
        const uint8_t *row = gSprRaw + y * SPR_MAX;
        uint8_t *count = out++;
        *count = 0;
        for (x = 0; x < side; ) {
            int x0;
            while (x < side && row[x] == SPR_KEY) x++;
            if (x >= side) break;
            x0 = x;
            while (x < side && row[x] != SPR_KEY) x++;
            (*count)++;
            *out++ = (uint8_t)x0; *out++ = (uint8_t)(x - x0);
            memcpy(out, row + x0, (size_t)(x - x0)); out += x - x0;
        }
    }
    gBuf = oldBuf; gRow = oldRow; gW = oldW; gH = oldH; gHW = oldHW; gHH = oldHH; gNoClip = oldClip;
    memcpy(gCam, oldCam, sizeof gCam); gSy = oldSy; gCy = oldCy;
}

static void sprite_stamp(const Sprite *sp, int32_t left, int32_t top)
{
    const uint8_t *in = sp->data;
    int y;
    for (y = 0; y < sp->h; y++) {
        int runs = *in++, sy = (int)top + y;
        unsigned char *row = gBuf + (long)sy * gRow;
        while (runs-- > 0) {
            int x = (int)left + in[0], len = in[1];
            const uint8_t *px = in + 2;
            in += 2 + len;
            if (sy < 0 || sy >= gH || (gLaceNow && ((sy ^ gField) & 1))) continue;
            if (x < 0) { px -= x; len += x; x = 0; }
            if (x + len > gW) len = gW - x;
            if (len > 0) { unsigned char *d = row + x; do *d++ = *px++; while (--len); }
        }
    }
}

static void draw_player(void)
{
    int facing = gFacing & ~7, yaw = gCamYaw & ~7, air = !gOnGround, blink = 0, pose, i, pick = 0;
    int32_t swing = 0, wag = 0, c[3];
    uint32_t key;
    Sprite *sp = NULL;

    draw_shadow(gPx >> 4, (gShadowY >> 4) + 3, gPz >> 4, U8(0.34));
    if (air) pose = 16;
    else if (gMoving) { pose = (gWalk & 1023) >> 7; swing = (U8(0.16) * SIN(pose * 128 + 64)) >> 14; }
    else {
        int w = (int)((gClock * 22) & 1023) >> 8;            /* tail: left, middle, right, middle */
        blink = (gClock % 230) < 7;
        wag = w == 0 ? U8(0.05) : (w == 2 ? -U8(0.05) : 0);
        pose = 8 + (w == 3 ? 1 : w) + blink * 3;
    }
    key = (uint32_t)(facing >> 3) | ((uint32_t)(yaw >> 3) << 8) | ((uint32_t)pose << 16);
    gSprClock++;
    for (i = 0; i < gSprSlots; i++) {
        if (gSpr[i].key == key) { sp = &gSpr[i]; break; }
        if (gSpr[i].used < gSpr[pick].used) pick = i;
    }
    if (!sp) {
        if (gSprSlots < 1) return;
        sp = &gSpr[pick];
        sp->key = key;
        gLaceNow = 0;
        sprite_make(sp, facing, yaw, swing, air, blink, wag);
        gLaceNow = gLace;
    }
    sp->used = gSprClock;
    xform(gPx >> 4, gPy >> 4, gPz >> 4, c);
    if (c[2] < NEARZ) return;
    sprite_stamp(sp, gHW + (c[0] * gF) / c[2] - sp->ax, gHH - (c[1] * gF) / c[2] - sp->ay);
}

static void draw_crab(const Crab *c)
{
    Part parts[MAX_PARTS];
    int i;
    int32_t snap = (U8(0.06) * SIN(gClock * 30)) >> 14;
    draw_shadow(c->p[0], c->p[1] + 3, c->p[2], U8(0.4));
    memcpy(parts, kCrab, sizeof kCrab);
    for (i = 0; i < CRAB_PARTS; i++) {
        Part *p = &parts[i];
        if (c->squash) { p->y = (int16_t)(p->y / 4); p->hy = (int16_t)(p->hy / 4 + 1); }
        else if (p->tag == P_CLAW) p->y = (int16_t)(p->y + (p->x < 0 ? snap : -snap));
    }
    draw_parts(parts, CRAB_PARTS, c->p[0], c->p[1], c->p[2], c->facing);
}

/* A gem: an eight-sided diamond, spinning and bobbing. */
/* A gem: a spinning diamond drawn straight on the screen from its centre. The four corners
   of its waist go round a circle; the one nearest the viewer is the seam between two facets. */
static void draw_gem(const Gem *g, int n)
{
    static const uint8_t gold[3] = { 255, 222, 40 }, pale[3] = { 190, 240, 255 };
    static Mat mat[4], smat[4];
    const Mat *use = mat;
    static int ready;
    int32_t c[3], x, y, hh, hw, xa, xb, xs, px[4], py[4];
    int a = (int)(gClock * 10 + n * 90), front = 0, i, best = -20000;
    int32_t wy = g->p[1] + ((U8(0.12) * SIN(gClock * 12 + n * 170)) >> 14);

    if (!ready) { static const int lit[4] = { 250, 214, 170, 132 }; for (i = 0; i < 4; i++) { lit_mat(&mat[i], gold, lit[i]); lit_mat(&smat[i], pale, lit[i] + (i ? 0 : 5)); } ready = 1; }
    xform(g->p[0], wy, g->p[2], c);
    if (c[2] < NEARZ * 2) return;
    x = gHW + (c[0] * gF) / c[2]; y = gHH - (c[1] * gF) / c[2];
    hh = (U8(0.36) * gF) / c[2]; hw = (U8(0.27) * gF) / c[2];
    if (n == gStar) { hh = (hh * 3) / 2; hw = (hw * 3) / 2; use = smat; a *= 2; }      /* the sun shard: bigger, pale blue, spins faster */
    if (hh < 2) hh = 2;
    if (hw < 1) hw = 1;
    if (x - hw < 0 || x + hw > gW || y - hh < 0 || y + hh > gH) return;
    for (i = 0; i < 4; i++) { int v = SIN(a + i * 256); if (v > best) { best = v; front = i; } }
    xs = (hw * COS(a + front * 256)) >> 14;
    xa = (hw * COS(a + (front + 1) * 256)) >> 14;
    xb = (hw * COS(a + (front + 3) * 256)) >> 14;
    /* The whole diamond in one colour, then the facet on one side of the seam in another. */
    px[0] = x; py[0] = y - hh; px[1] = x + xa; py[1] = y; px[2] = x; py[2] = y + hh; px[3] = x + xb; py[3] = y;
    fill_poly(px, py, 4, &use[0]);
    px[1] = x + xs;
    fill_poly(px, py, 4, &use[2]);
}

static void put_block(int x, int y, int w, int h, uint8_t colour)
{
    int i, j;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > gW) w = gW - x;
    if (y + h > gH) h = gH - y;
    for (j = 0; j < h; j++) {
        unsigned char *p = gBuf + (long)(y + j) * gRow + x;
        for (i = 0; i < w; i++) p[i] = colour;
    }
}

static void draw_sparks(void)
{
    int i;
    for (i = 0; i < MAX_SPARKS; i++) {
        const Spark *s = &gSpark[i];
        int32_t c[3];
        int size;
        if (s->life <= 0) continue;
        xform(s->p[0], s->p[1], s->p[2], c);
        if (c[2] < NEARZ) continue;
        size = s->life > 12 ? 3 : 2;
        put_block((int)(gHW + (c[0] * gF) / c[2]) - 1, (int)(gHH - (c[1] * gF) / c[2]) - 1, size, size,
                  (uint8_t)((i & 1) ? 0 : 5));                      /* white and yellow */
    }
}

/* Glints on the water: fixed spots of the sea that twinkle in turn. */
static void draw_glints(void)
{
    int gx, gz;
    int32_t cx = gCam[0] >> 11, cz = gCam[2] >> 11;          /* 8-unit cells */
    for (gz = -4; gz <= 4; gz++)
        for (gx = -4; gx <= 4; gx++) {
            uint32_t h = (uint32_t)((cx + gx) * 73856093) ^ (uint32_t)((cz + gz) * 19349663);
            int32_t c[3];
            int len, x, y;
            h ^= h >> 13;
            if (((h + (uint32_t)(gClock >> 3)) & 7) > 1) continue;
            xform(((cx + gx) << 11) + (int32_t)(h & 2047), 0, ((cz + gz) << 11) + (int32_t)((h >> 11) & 2047), c);
            if (c[2] < U8(3)) continue;
            len = (int)((U8(0.7) * gF) / c[2]);
            if (len < 2) len = 2;
            x = (int)(gHW + (c[0] * gF) / c[2]); y = (int)(gHH - (c[1] * gF) / c[2]);
            if (y < 0 || y >= gH) continue;
            put_block(x - len / 2, y, len, 1, gGlint);
        }
}

/* Far mountains, mesas and clouds: flat shapes on the horizon, placed by compass direction. */
static int32_t sky_x(int a)
{
    if (a > 230) a = 230;
    if (a < -230) a = -230;
    return gHW + (gF * SIN(a)) / COS(a);
}

static void sky_quad(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t x3, int32_t y3, const Mat *m)
{
    int32_t x[4], y[4];
    int i;
    x[0] = x0; y[0] = y0; x[1] = x1; y[1] = y1; x[2] = x2; y[2] = y2; x[3] = x3; y[3] = y3;
    for (i = 0; i < 4; i++) {
        if (x[i] < 0) x[i] = 0;
        if (x[i] > gW) x[i] = gW;
        if (y[i] < 0) y[i] = 0;
        if (y[i] > gH) y[i] = gH;
    }
    fill_poly(x, y, 4, m);
}

static void draw_sky(void)
{
    int i;
    for (i = 0; i < gSkyCount; i++) {
        const Sky *k = &gSky[i];
        int d = k->az + (k->kind == 2 ? (int)(gClock >> 6) : 0) - gCamYaw;
        int32_t xl, xr, h, base = gHorizon;
        d = ((d + 512) & 1023) - 512;
        if (d - k->hw > 150 || d + k->hw < -150) continue;
        h = (gF * k->height) >> 8;
        xl = sky_x(d - k->hw); xr = sky_x(d + k->hw);
        if (k->kind == 2) {                              /* cloud */
            int32_t y = base - h, t = (xr - xl) / 7 + 2, q = (xr - xl) / 5;
            sky_quad(xl, y, xl + q, y - t, xr - q, y - t, xr, y, &k->cap);
            sky_quad(xl, y, xr, y, xr - q, y + t / 2, xl + q, y + t / 2, &k->body);
        } else {
            int tw = k->kind == 1 ? (k->hw * 3) / 4 : k->hw / 5;
            int32_t tl = sky_x(d - tw), tr = sky_x(d + tw), top = base - h;
            int32_t rt = sky_x(d + tw / 3), rb = sky_x(d + k->hw / 4);
            sky_quad(xl, base, rb, base, rt, top, tl, top, &k->body);
            sky_quad(rb, base, xr, base, tr, top, rt, top, &k->dark);
            if (k->kind == 0) {                          /* snow cap on the top third */
                int32_t cy = top + h / 3;
                sky_quad(xl + ((tl - xl) * 2) / 3, cy, xr + ((tr - xr) * 2) / 3, cy, tr, top, tl, top, &k->cap);
            } else sky_quad(tl, top, tr, top, tr, top + h / 6 + 1, tl, top + h / 6 + 1, &k->cap);
        }
    }
}

/* ---------------------------------------------------------------- drawing order */

/* 1: a must be drawn before b; 2: b before a; 0: either way. */
static int order_of(const Bounds *a, const Bounds *b)
{
    int k;
    for (k = 0; k < 3; k++) {
        if (a->mx[k] <= b->mn[k]) {
            if (gCam[k] >= a->mx[k]) return gCam[k] <= b->mn[k] ? 0 : 1;
            return 2;
        }
        if (b->mx[k] <= a->mn[k]) {
            if (gCam[k] >= b->mx[k]) return gCam[k] <= a->mn[k] ? 0 : 2;
            return 1;
        }
    }
    return 0;
}

static int gWhole;                           /* set by in_view: nothing of it is outside the view */
static int16_t gRect[4];                     /* set by in_view: a screen rectangle that contains it */

static int in_view(const Bounds *bb, int32_t radius, int32_t farz, int32_t *depth)
{
    int32_t c[3], cx, cy;
    xform((bb->mn[0] + bb->mx[0]) >> 1, (bb->mn[1] + bb->mx[1]) >> 1, (bb->mn[2] + bb->mx[2]) >> 1, c);
    *depth = c[2];
    if (c[2] + radius < NEARZ || c[2] - radius > farz) return 0;
    cx = c[0]; cy = c[1];
    if (c[0] < 0) c[0] = -c[0];
    if (c[1] < 0) c[1] = -c[1];
    if ((c[0] - radius) * gF > (c[2] + radius) * gHW) return 0;
    if ((c[1] - radius) * gF > (c[2] + radius) * gHH) return 0;
    gWhole = c[2] - radius > NEARZ && (c[0] + radius) * gF < (c[2] - radius) * gHW &&
             (c[1] + radius) * gF < (c[2] - radius) * gHH;
    if (c[2] - radius > NEARZ) {
        /* The widest the ball can look: its near side for points off-centre, its far side otherwise. */
        int32_t zn = c[2] - radius, zf = c[2] + radius, v;
        v = (cx - radius) * gF; v = gHW + (v < 0 ? v / zn : v / zf); gRect[0] = (int16_t)(v < -2000 ? -2000 : v);
        v = (cx + radius) * gF; v = gHW + (v > 0 ? v / zn : v / zf); gRect[1] = (int16_t)(v > 2000 ? 2000 : v);
        v = (cy + radius) * gF; v = gHH - (v > 0 ? v / zn : v / zf); gRect[2] = (int16_t)(v < -2000 ? -2000 : v);
        v = (cy - radius) * gF; v = gHH - (v < 0 ? v / zn : v / zf); gRect[3] = (int16_t)(v > 2000 ? 2000 : v);
    } else { gRect[0] = gRect[2] = -2000; gRect[1] = gRect[3] = 2000; }
    return 1;
}

static Vis gVis[MAX_VIS];
#define MAX_EDGES 1200
static int gEdgeCount;
static uint8_t gDone[MAX_VIS];
static int16_t gHead[MAX_VIS], gSorted[MAX_VIS], gStack[MAX_VIS], gEdgeNode[MAX_EDGES], gEdgeNext[MAX_EDGES];

void eng_render(void)
{
    int i, j, n = 0, y, drawn;
    int32_t depth;

    if (!gBuf) return;
    if (eng_clock) gMark = eng_clock();
    gSy = SIN(gCamYaw); gCy = COS(gCamYaw);

    {
        /* The part above the horizon (sky, mountains, clouds) is kept from one frame to the
           next and copied back while the camera still looks the same way. */
        uint32_t key = (uint32_t)gCamYaw | ((uint32_t)(gClock >> 6) << 10);
        int keep = gHorizon <= 160, top = (keep && key == gSkyKey) ? gHorizon : 0;
        int whole = !top && keep ? gHorizon : 0;             /* rows that are drawn in full to be kept */
        if (gLace) gField ^= 1;
        gLaceNow = gLace;
        if (gLace) {
            for (y = gField; y < top; y += 2) copy_longs(gBuf + (long)y * gRow, gSkyBuf + (long)y * ENG_MAX_W, gW);
            for (y = top; y < whole; y++) eng_fill(gBuf + (long)y * gRow, gBack[y], gW);
            for (y = (top > whole ? top : whole), y += (y ^ gField) & 1; y < gH; y += 2) eng_fill(gBuf + (long)y * gRow, gBack[y], gW);
        } else {
            for (y = 0; y < top; y++) copy_longs(gBuf + (long)y * gRow, gSkyBuf + (long)y * ENG_MAX_W, gW);
            for (y = top; y < gH; y++) eng_fill(gBuf + (long)y * gRow, gBack[y], gW);
        }
        MARK(0);
        if (!top) {
            if (keep) gLaceNow = 0;
            draw_sky();
            gLaceNow = gLace;
            if (keep) {
                for (y = 0; y < gHorizon; y++) copy_longs(gSkyBuf + (long)y * ENG_MAX_W, gBuf + (long)y * gRow, gW);
                gSkyKey = key;
            }
        }
    }
    draw_glints();
    for (i = 0; i < gBoxCount; i++) {        /* clouds and far mountains: behind everything, far first */
        if (gBox[i].type != T_CLOUD || n >= MAX_VIS || !in_view(&gBox[i].bb, gBox[i].radius, U8(220), &depth)) continue;
        for (j = n; j > 0 && gVis[j - 1].depth < depth; j--) gVis[j] = gVis[j - 1];
        gVis[j].depth = depth; gVis[j].index = (int16_t)i; gVis[j].whole = (uint8_t)gWhole; n++;
    }
    for (i = 0; i < n; i++) { gNoClip = gVis[i].whole; draw_box(&gBox[gVis[i].index], 2); }
    gNoClip = 0;
    n = 0;
    MARK(1);

    for (i = 0; i < gBoxCount && n < MAX_VIS - 1; i++) {
        const Box *b = &gBox[i];
        int group = b->nkids || b->ngem || b->ncrab;
        if (b->type == T_CLOUD || b->child) continue;
        if (!in_view(group ? &b->vb : &b->bb, group ? b->vradius : b->radius, b->solid ? FARZ : U8(26), &depth)) continue;
        gVis[n].bb = b->solid ? b->bb : b->vb;         /* (Pip can stand on a solid one: its own shape orders it) */ gVis[n].depth = depth; gVis[n].kind = 0; gVis[n].whole = (uint8_t)gWhole; gVis[n].index = (int16_t)i; memcpy(&gVis[n].x0, gRect, sizeof gRect); n++;
    }
    for (i = 0; i < gGemCount && n < MAX_VIS - 1; i++) {
        const Gem *g = &gGem[i];
        Bounds bb;
        int k;
        if (g->taken || g->held) continue;
        for (k = 0; k < 3; k++) { bb.mn[k] = g->p[k] - U8(0.3); bb.mx[k] = g->p[k] + U8(0.3); }
        bb.mn[1] -= U8(0.12); bb.mx[1] += U8(0.12);
        if (!in_view(&bb, U8(0.6), FARZ, &depth)) continue;
        gVis[n].bb = bb; gVis[n].depth = depth; gVis[n].kind = 1; gVis[n].whole = (uint8_t)gWhole; gVis[n].index = (int16_t)i; memcpy(&gVis[n].x0, gRect, sizeof gRect); n++;
    }
    for (i = 0; i < gCrabCount && n < MAX_VIS - 1; i++) {
        const Crab *c = &gCrab[i];
        Bounds bb;
        if (c->dead || c->held) continue;
        bb.mn[0] = c->p[0] - U8(0.5); bb.mx[0] = c->p[0] + U8(0.5);
        bb.mn[2] = c->p[2] - U8(0.5); bb.mx[2] = c->p[2] + U8(0.5);
        bb.mn[1] = c->p[1] + U8(0.05); bb.mx[1] = c->p[1] + U8(0.55);
        if (!in_view(&bb, U8(0.8), FARZ, &depth)) continue;
        gVis[n].bb = bb; gVis[n].depth = depth; gVis[n].kind = 3; gVis[n].whole = (uint8_t)gWhole; gVis[n].index = (int16_t)i; memcpy(&gVis[n].x0, gRect, sizeof gRect); n++;
    }
    {
        Vis *v = &gVis[n];
        int32_t c[3];
        v->bb.mn[0] = (gPx >> 4) - U8(0.28); v->bb.mx[0] = (gPx >> 4) + U8(0.28);
        v->bb.mn[2] = (gPz >> 4) - U8(0.28); v->bb.mx[2] = (gPz >> 4) + U8(0.28);
        v->bb.mn[1] = (gPy >> 4) + U8(0.1); v->bb.mx[1] = (gPy >> 4) + U8(1.3);
        xform(gPx >> 4, (gPy >> 4) + U8(0.6), gPz >> 4, c);
        v->depth = c[2]; v->kind = 2; v->whole = 0; v->index = 0;
        if (in_view(&v->bb, U8(1.0), FARZ, &depth)) { memcpy(&v->x0, gRect, sizeof gRect); v->whole = (uint8_t)gWhole; }
        else { v->x0 = v->y0 = -2000; v->x1 = v->y1 = 2000; }
        n++;
    }

    /* Order: two objects are compared only when they overlap on the screen. Each object keeps
       a list of the ones that must be drawn before it; then the objects are taken far to near,
       each one first drawing whatever it is waiting for. */
    gEdgeCount = 0;
    for (i = 0; i < n; i++) {                /* which of 32 strips across the screen each one touches */
        int a = gVis[i].x0 < 0 ? 0 : (gVis[i].x0 << 5) / gW, b = gVis[i].x1 >= gW ? 31 : (gVis[i].x1 << 5) / gW;
        gHead[i] = -1; gDone[i] = 0;
        if (b < 0) b = 0;
        if (a > 31) a = 31;
        gVis[i].cols = (0xFFFFFFFFu >> a) & (0xFFFFFFFFu << (31 - b));
    }
    for (i = 0; i < n; i++) {
        const Vis *a = &gVis[i];
        for (j = i + 1; j < n; j++) {
            const Vis *b = &gVis[j];
            int r;
            if (!(a->cols & b->cols) || a->y1 < b->y0 || b->y1 < a->y0) continue;
            r = order_of(&a->bb, &b->bb);
            if (!r || gEdgeCount >= MAX_EDGES) continue;
            if (r == 1) { gEdgeNode[gEdgeCount] = (int16_t)i; gEdgeNext[gEdgeCount] = gHead[j]; gHead[j] = (int16_t)gEdgeCount++; }
            else { gEdgeNode[gEdgeCount] = (int16_t)j; gEdgeNext[gEdgeCount] = gHead[i]; gHead[i] = (int16_t)gEdgeCount++; }
        }
    }
    for (i = 0; i < n; i++) {                /* far to near */
        int o = i;
        for (j = i; j > 0 && gVis[gSorted[j - 1]].depth < gVis[o].depth; j--) gSorted[j] = gSorted[j - 1];
        gSorted[j] = (int16_t)o;
    }
    MARK(2);
    for (drawn = 0; drawn < n; drawn++) {
        int sp = 0;
        if (gDone[gSorted[drawn]]) continue;
        gStack[sp++] = gSorted[drawn]; gDone[gSorted[drawn]] = 1;
        while (sp > 0) {
            int best = gStack[sp - 1], e, pushed = 0;
            for (e = gHead[best]; e >= 0; e = gEdgeNext[e]) {
                int w = gEdgeNode[e];
                gHead[best] = gEdgeNext[e];              /* each wait is looked at once */
                if (!gDone[w]) { gDone[w] = 1; gStack[sp++] = (int16_t)w; pushed = 1; break; }
            }
            if (pushed) continue;                        /* (one already on the stack is a cycle: skipped) */
            sp--;
            MARK(3);
            gNoClip = gVis[best].whole;
            if (gVis[best].kind == 0) {
                const Box *b = &gBox[gVis[best].index];
                int lv = gVis[best].depth > U8(25) ? 2 : (gVis[best].depth > U8(17) ? 1 : 0), far = gVis[best].depth > U8(15);
                draw_box(b, lv);
                for (j = 1; j <= b->nkids; j++) if (!(far && b[j].detail)) draw_box(&b[j], lv);
                for (j = 0; j < b->ncrab; j++) if (!gCrab[b->crab[j]].dead) draw_crab(&gCrab[b->crab[j]]);
                for (j = 0; j < b->ngem; j++) if (!gGem[b->gem[j]].taken) draw_gem(&gGem[b->gem[j]], b->gem[j]);
            }
            else if (gVis[best].kind == 1) draw_gem(&gGem[gVis[best].index], gVis[best].index);
            else if (gVis[best].kind == 3) draw_crab(&gCrab[gVis[best].index]);
            else draw_player();
            gNoClip = 0;
            MARK(gVis[best].kind == 0 ? 4 : 5);
        }
    }
    draw_sparks();
}

/* ---------------------------------------------------------------- the hero's looks */

void eng_hero(int fur, int outfit)
{
    gFur = fur < 0 || fur >= FURS ? 0 : fur;
    gOutfit = outfit < 0 || outfit >= OUTFITS ? 0 : outfit;
    sprites_reset();
}

void eng_portrait(int angle, int x0, int y0, int w, int h)
{
    Part parts[MAX_PARTS];
    int oldHW = gHW, oldHH = gHH, oldClip = gNoClip, y;
    int32_t oldCam[3], oldSy = gSy, oldCy = gCy, c[3], dist;
    Mat back;

    if (!gBuf || w < 8 || h < 8) return;
    x0 &= ~3; w &= ~3;
    make_mat(&back, 34, 44, 92);
    for (y = y0; y < y0 + h && y < gH; y++) eng_fill(gBuf + (long)y * gRow + x0, back.lw[y & 1][0], w);
    memcpy(oldCam, gCam, sizeof gCam);
    dist = (U8(1.3) * gF * 8) / (h * 5);                 /* the hero fills about five eighths of the height */
    gCam[0] = 0; gCam[1] = (dist * CAM_UP) / CAM_BACK; gCam[2] = -dist;
    gSy = SIN(0); gCy = COS(0);
    xform(0, 0, 0, c);
    gHW = x0 + w / 2;
    gHH = y0 + (h * 27) / 32 + (int)((c[1] * gF) / c[2]);
    gNoClip = 1; gLaceNow = 0;
    pip_parts(parts, 0, 0, 0, 0);
    draw_parts(parts, gPipParts, 0, 0, 0, angle);
    gHW = oldHW; gHH = oldHH; gNoClip = oldClip; gLaceNow = gLace;
    memcpy(gCam, oldCam, sizeof gCam); gSy = oldSy; gCy = oldCy;
}

/* For tests: ends the level as if every gem had been found and the golden pad reached. */
void eng_debug_win(void)
{
    if (!gWon) { gGems = GEM_TOTAL; gWon = 1; gEvents |= EV_WIN; }
}
