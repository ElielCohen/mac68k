/* Pip's Island: sound effects and music, synthesised as 8-bit samples.
   Integer maths only: a 16-bit phase counter per voice, triangle and square waves. */
#include "sound.h"

/* Phase step per sample for the twelve notes from middle C (C4), at SND_RATE. */
static const unsigned short kStep[12] = { 770, 816, 865, 916, 971, 1028, 1090, 1154, 1223, 1296, 1373, 1454 };

static unsigned long note_step(int semitone)        /* 0 = C4 */
{
    int oct = 0;
    while (semitone < 0) { semitone += 12; oct--; }
    while (semitone >= 12) { semitone -= 12; oct++; }
    return oct >= 0 ? (unsigned long)kStep[semitone] << oct : (unsigned long)kStep[semitone] >> -oct;
}

static unsigned long hz_step(long hz) { return (unsigned long)((hz * 65536L) / SND_RATE); }

static int triangle(unsigned long phase)            /* -127..127 */
{
    int p = (int)((phase >> 8) & 255);
    return (p < 128 ? p * 2 : (255 - p) * 2) - 127;
}

static int square(unsigned long phase) { return (phase & 0x8000) ? 100 : -100; }

/* One sweep from step0 to step1 over n samples, fading from loud to quiet. */
static long sweep(unsigned char *out, long at, long n, unsigned long step0, unsigned long step1, int wave, int loud)
{
    unsigned long phase = 0;
    long i;
    n *= 2;                                         /* lengths below were written for 11 kHz */
    for (i = 0; i < n; i++) {
        unsigned long step = step0 + (unsigned long)(((long)(step1 - step0) * i) / n);
        long amp = loud - (loud * 3 * i) / (n * 4);
        int v = wave ? square(phase) : triangle(phase);
        if (i < 40) amp = (amp * i) / 40;
        if (n - i < 60) amp = (amp * (n - i)) / 60;
        out[at + i] = (unsigned char)(128 + (v * amp) / 128);
        phase += step;
    }
    return at + n;
}

long snd_effect(int which, unsigned char *out)
{
    long n = 0;
    switch (which) {
    case FX_JUMP:   n = sweep(out, n, 1300, hz_step(330), hz_step(760), 0, 90); break;
    case FX_GEM:    n = sweep(out, n, 700, note_step(28), note_step(28), 0, 100);
                    n = sweep(out, n, 1700, note_step(33), note_step(33), 0, 100); break;
    case FX_STOMP:  n = sweep(out, n, 1500, hz_step(420), hz_step(90), 1, 70); break;
    case FX_FALL:   n = sweep(out, n, 4200, hz_step(560), hz_step(110), 0, 100); break;
    case FX_SPRING: n = sweep(out, n, 1100, hz_step(220), hz_step(1320), 0, 100);
                    n = sweep(out, n, 1500, hz_step(1320), hz_step(900), 0, 80); break;
    case FX_CHECK:  n = sweep(out, n, 800, note_step(16), note_step(16), 0, 90);
                    n = sweep(out, n, 800, note_step(21), note_step(21), 0, 90);
                    n = sweep(out, n, 1800, note_step(28), note_step(28), 0, 100); break;
    case FX_WIN:    n = sweep(out, n, 1300, note_step(12), note_step(12), 0, 100);
                    n = sweep(out, n, 1300, note_step(16), note_step(16), 0, 100);
                    n = sweep(out, n, 1300, note_step(19), note_step(19), 0, 100);
                    n = sweep(out, n, 4200, note_step(24), note_step(24), 0, 110); break;
    }
    return n;
}

#define R (-99)                                     /* a rest */
typedef struct { signed char note, len; } Note;     /* len in eighth notes */
typedef struct { const Note *tune; int notes; signed char bass[8]; int eighth; } Tune;

static const Note kMeadow[] = {
    {12,2},{16,2},{19,2},{16,2},  {21,2},{19,2},{16,4},  {17,2},{21,2},{19,2},{16,2},  {14,6},{R,2},
    {12,2},{16,2},{19,2},{24,2},  {23,2},{21,2},{19,4},  {17,1},{19,1},{21,2},{19,2},{14,2},  {12,6},{R,2} };
static const Note kDesert[] = {
    {9,2},{12,2},{16,2},{12,2},  {17,2},{16,2},{14,1},{12,1},{11,2},  {9,2},{12,2},{16,2},{21,2},  {20,2},{17,2},{16,4},
    {14,2},{17,2},{21,2},{17,2},  {16,2},{20,2},{23,4},  {21,1},{20,1},{17,2},{16,2},{14,2},  {9,6},{R,2} };
static const Note kSnow[] = {
    {14,4},{19,4},  {23,4},{21,2},{19,2},  {16,4},{19,4},  {14,8},
    {12,4},{16,4},  {19,4},{18,2},{16,2},  {14,2},{16,2},{18,2},{21,2},  {19,6},{R,2} };
static const Note kEmber[] = {
    {14,1},{14,1},{17,2},{21,2},{17,2},  {19,1},{19,1},{22,2},{21,4},  {14,1},{14,1},{17,2},{21,2},{26,2},  {24,2},{21,2},{17,4},
    {22,2},{21,2},{19,2},{17,2},  {16,2},{19,2},{21,4},  {26,1},{24,1},{21,2},{19,2},{16,2},  {14,6},{R,2} };

#define COUNT(a) ((int)(sizeof a / sizeof a[0]))
static const Tune kTunes[4] = {
    { kMeadow, COUNT(kMeadow), { -12, -12, -7, -5, -12, -15, -5, -12 }, 4600 },
    { kDesert, COUNT(kDesert), { -15, -10, -15, -8, -10, -8, -10, -15 }, 5000 },
    { kSnow,   COUNT(kSnow),   { -5, -5, -12, -5, -12, -12, -10, -5 }, 5600 },
    { kEmber,  COUNT(kEmber),  { -10, -5, -10, -7, -14, -15, -15, -10 }, 4000 },
};

long snd_music(int world, unsigned char *out)
{
    const Tune *t = &kTunes[world & 3];
    long total = 64L * t->eighth, at = 0, i;
    int k;
    for (i = 0; i < total; i++) out[i] = 128;
    for (k = 0; k < t->notes && at < total; k++) {  /* the melody: a soft triangle wave */
        long n = (long)t->tune[k].len * t->eighth;
        if (at + n > total) n = total - at;
        if (t->tune[k].note != R) {
            unsigned long step = note_step(t->tune[k].note), phase = 0;
            long level = 62L << 16, fade = (30L << 16) / n;     /* no division per sample */
            for (i = 0; i < n; i++) {
                long amp = level >> 16;
                level -= fade;
                if (i < 60) amp = (amp * i) / 60;
                if (n - i < 300) amp = (amp * (n - i)) / 300;
                out[at + i] = (unsigned char)(out[at + i] + (triangle(phase) * amp) / 128);
                phase += step;
            }
        }
        at += n;
    }
    for (k = 0; k < 32; k++) {                      /* the bass: root and fifth on the beats */
        unsigned long step = note_step(t->bass[k / 4] + ((k & 1) ? 7 : 0)), phase = 0;
        long n = (long)t->eighth * 2, len = n - n / 4;
        long level = 26L << 16, fade = (16L << 16) / len;
        at = (long)k * n;
        for (i = 0; i < len; i++) {
            long amp = level >> 16;
            level -= fade;
            if (i < 40) amp = (amp * i) / 40;
            if (len - i < 200) amp = (amp * (len - i)) / 200;
            out[at + i] = (unsigned char)(out[at + i] + (triangle(phase) * amp) / 128);
            phase += step;
        }
    }
    return total;
}
