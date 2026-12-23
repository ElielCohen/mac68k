/* Test harness for the MacBook.
   host <level number> bot [frame-every-ticks]   plays the level with the test player
   host <level number> "<script>"                letters l r u d j held for a number of ticks; s saves a frame */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../src/engine.h"

static unsigned char *buf;
static int W = 384, H = 256, frame;

static void save(void)
{
    char name[64]; FILE *o; int y;
    eng_render();
    sprintf(name, "f%02d.pgm", frame++);
    o = fopen(name, "wb"); fprintf(o, "P5 %d %d 255\n", W, H);
    for (y = 0; y < H; y++) fwrite(buf + y * 512, 1, W, o);
    fclose(o);
}

static double rect_gap(const int32_t *amn, const int32_t *amx, const int32_t *bmn, const int32_t *bmx)
{
    double dx = 0, dz = 0;
    if (bmn[0] > amx[0]) dx = bmn[0] - amx[0]; else if (amn[0] > bmx[0]) dx = amn[0] - bmx[0];
    if (bmn[2] > amx[2]) dz = bmn[2] - amx[2]; else if (amn[2] > bmx[2]) dz = amn[2] - bmx[2];
    return sqrt(dx * dx + dz * dz) / 256.0;
}

/* The test player turns as a person does: one press for one step of 1/16 of a turn, at most
   one press every 7 ticks. */
static void aim(int diff, int tick)
{
    static int last = -100;
    if (abs(diff) <= 32 || tick - last < 7) return;
    last = tick;
    eng_turn(diff > 0 ? 1 : -1, 0);
}

static int bot(int level, int every)
{
    int way[64][2], nway = 0, wp = 1, tick, lastFalls = 0, wasStand = -1;
    int32_t was[3] = { 0, 0, 0 };
    char name[64];
    FILE *f;
    EngStatus st;
    sprintf(name, "level%02d.way", level);
    f = fopen(name, "r");
    while (nway < 64 && fscanf(f, "%d %d", &way[nway][0], &way[nway][1]) == 2) nway++;
    fclose(f);
    for (tick = 0; tick < 60 * 400; tick++) {
        int32_t p[3], tmn[3], tmx[3], mmn[3], mmx[3];
        int facing, ground, stand, k, diff, aligned;
        unsigned keys = 0;
        double tx, tz, dist, want;
        eng_status(&st);
        if (st.won) break;
        eng_debug(p, &facing, &ground, &stand);
        if (st.falls != lastFalls) {
            lastFalls = st.falls;
            if (getenv("WHY") && st.falls <= 3)
                printf("  fall %d: was at %.1f %.1f %.1f going to way-point %d (box %d kind %d, after kind %d), stood on %d\n", st.falls,
                       was[0] / 256.0, was[1] / 256.0, was[2] / 256.0, wp, way[wp][0], way[wp][1], way[wp - 1][1], wasStand);
        }
        eng_debug(was, &facing, &ground, &stand);
        if (ground) wasStand = stand;
        if (ground)
            for (k = 0; k < nway; k++)
                if (way[k][0] == stand && (k + 1 < wp || (k == wp && 0))) { wp = k + 1; break; }
        if (wp >= nway) wp = nway - 1;
        eng_box(way[wp][0], tmn, tmx);
        tx = (tmn[0] + tmx[0]) / 2.0; tz = (tmn[2] + tmx[2]) / 2.0;
        dist = hypot(tx - p[0], tz - p[2]) / 256.0;
        if (ground && stand == way[wp][0] && (way[wp][1] != 0 || dist < 0.45) && wp + 1 < nway) { wp++; continue; }
        if (way[wp][1] == 2 && p[0] > tmn[0] && p[0] < tmx[0] && p[2] > tmn[2] && p[2] < tmx[2] && p[1] > tmx[1] + 128 && wp + 1 < nway) { wp++; continue; }
        if (getenv("TRACE") && tick < atoi(getenv("TRACE")))
            printf("t%3d pos %.2f %.2f %.2f f%d g%d s%d wp%d dist %.2f\n", tick, p[0] / 256.0, p[1] / 256.0, p[2] / 256.0, facing, ground, stand, wp, dist);
        {
            /* The sun shard: when it floats over the platform Pip stands on, go under it and jump. */
            int32_t sp[3];
            if (ground && eng_star_pos(sp) && stand >= 0) {
                int32_t smn[3], smx[3];
                eng_box(stand, smn, smx);
                if (sp[0] > smn[0] && sp[0] < smx[0] && sp[2] > smn[2] && sp[2] < smx[2] && sp[1] > smx[1] && sp[1] < smx[1] + 3 * 256) {
                    double sd = hypot(sp[0] - p[0], sp[2] - p[2]) / 256.0;
                    want = atan2(sp[0] - p[0], sp[2] - p[2]) * 1024.0 / (2 * M_PI);
                    diff = (((int)want - facing + 512) & 1023) - 512;
                    if (sd < 0.3) keys = KEY_JUMP;
                    else { aim(diff, tick); if (abs(diff) < 36) keys |= KEY_UP; }
                    eng_step(1, keys);
                    continue;
                }
            }
        }
        want = atan2(tx - p[0], tz - p[2]) * 1024.0 / (2 * M_PI);
        diff = (((int)want - facing + 512) & 1023) - 512;
        if (tick >= 3) aim(diff, tick);
        aligned = abs(diff) < 36;
        if (!ground) {
            keys |= KEY_JUMP;
            if (dist > 0.25 && abs(diff) < 160) keys |= KEY_UP;
        } else if (stand == way[wp][0]) {
            if (aligned && dist > 0.2) keys |= KEY_UP;
        } else if (stand >= 0) {
            double ax = p[0] + sin(facing * 2 * M_PI / 1024) * 0.45 * 256, az = p[2] + cos(facing * 2 * M_PI / 1024) * 0.45 * 256;
            double rise = (tmx[1] - p[1]) / 256.0;
            int edge, can;
            eng_box(stand, mmn, mmx);
            edge = ax < mmn[0] || ax > mmx[0] || az < mmn[2] || az > mmx[2];
            can = rect_gap(mmn, mmx, tmn, tmx) < 2.3 && rise < 1.45 && rise > -5;
            if (way[wp][1] == 0 && stand == way[wp - 1][0] && way[wp - 1][1] == 2) can = 1;
            if (!edge) { if (aligned) keys |= KEY_UP; }
            else if (aligned && can) keys |= KEY_UP | KEY_JUMP;
        }
        if (tick < 3) keys = 0;
        eng_step(1, keys);
        /* interlaced: also draw the frame before (5 ticks earlier), so that the picture mixes two
           neighbouring fields as the screen would */
        if (every > 12 && getenv("LACE") && (tick % every == every - 6 || tick % every == every - 11)) eng_render();
        if (every && tick % every == every - 1 && frame < 12) save();
    }
    eng_status(&st);
    if (!st.won && getenv("WHY")) {
        int32_t p[3], a[3], b[3]; int fa, g, sd;
        eng_debug(p, &fa, &g, &sd);
        eng_box(way[wp][0], a, b);
        printf("  at %.1f %.1f %.1f facing %d ground %d stand %d | target box %d kind %d: x %.1f..%.1f y %.1f z %.1f..%.1f | prev kind %d\n",
               p[0] / 256.0, p[1] / 256.0, p[2] / 256.0, fa, g, sd, way[wp][0], way[wp][1], a[0] / 256.0, b[0] / 256.0, b[1] / 256.0,
               a[2] / 256.0, b[2] / 256.0, way[wp - 1][1]);
        if (sd >= 0) { eng_box(sd, a, b); printf("  standing on x %.1f..%.1f y %.1f z %.1f..%.1f\n", a[0] / 256.0, b[0] / 256.0, b[1] / 256.0, a[2] / 256.0, b[2] / 256.0); }
    }
    printf("level %2d %-22s %s  time %3ds  falls %d  gems %d/%d  shard %s  way-point %d/%d\n", level, st.name,
           st.won ? "FINISHED" : "STUCK   ", (int)(st.ticks / 60), st.falls, st.gems, st.total, st.star == 2 ? "yes" : "NO ", wp, nway - 1);
    return st.won ? 0 : 1;
}

int main(int argc, char **argv)
{
    static unsigned char lvl[65536];
    char name[64];
    int level = argc > 1 ? atoi(argv[1]) : 1, i;
    const char *script = argc > 2 ? argv[2] : "s";
    FILE *f;
    long n;
    buf = aligned_alloc(16, 512 * 384);
    sprintf(name, "level%02d.bin", level);
    f = fopen(name, "rb");
    if (!f) { puts("no such level"); return 1; }
    n = fread(lvl, 1, sizeof lvl, f);
    fclose(f);
    if (eng_load(lvl, n)) { puts("bad level"); return 1; }
    eng_view(buf, 512, W, H);
    if (getenv("LACE")) eng_interlace(1);
    if (strcmp(script, "bot") == 0) return bot(level, argc > 3 ? atoi(argv[3]) : 0);
    for (;;) {
        unsigned keys = 0; int ticks;
        while (*script == ' ') script++;
        if (!*script) break;
        if (*script == 's') { save(); script++; continue; }
        while (*script && strchr("lrudj", *script)) {
            switch (*script++) { case 'l': keys |= KEY_LEFT; eng_turn(-1, 0); break; case 'r': keys |= KEY_RIGHT; eng_turn(1, 0); break;
            case 'u': keys |= KEY_UP; break; case 'd': keys |= KEY_DOWN; break; case 'j': keys |= KEY_JUMP; break; }
        }
        ticks = (int)strtol(script, (char **)&script, 10);
        for (i = 0; i < ticks; i++) eng_step(1, keys);
    }
    return 0;
}
