/* Writes the game's sounds as WAV files so they can be heard on the MacBook. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/sound.h"
static void wav(const char *name, const unsigned char *d, long n)
{
    FILE *f = fopen(name, "wb");
    unsigned int v; unsigned short s; int lo = 255, hi = 0; long i;
    for (i = 0; i < n; i++) { if (d[i] < lo) lo = d[i]; if (d[i] > hi) hi = d[i]; }
    fwrite("RIFF", 1, 4, f); v = 36 + n; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); s = 1; fwrite(&s, 2, 1, f); fwrite(&s, 2, 1, f);
    v = SND_RATE; fwrite(&v, 4, 1, f); fwrite(&v, 4, 1, f); s = 1; fwrite(&s, 2, 1, f); s = 8; fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f); v = n; fwrite(&v, 4, 1, f); fwrite(d, 1, n, f); fclose(f);
    printf("%-18s %6ld samples (%.1f s), levels %d..%d\n", name, n, n / (double)SND_RATE, lo, hi);
}
int main(void)
{
    unsigned char *b = malloc(SND_MUSIC_MAX);
    static const char *fx[] = { "jump", "gem", "stomp", "fall", "spring", "check", "win" };
    char name[64]; int i;
    for (i = 0; i < FX_COUNT; i++) { long n = snd_effect(i, b); if (n > SND_FX_MAX) puts("TOO LONG"); sprintf(name, "sounds/fx-%s.wav", fx[i]); wav(name, b, n); }
    for (i = 0; i < 4; i++) { long n = snd_music(i, b); if (n > SND_MUSIC_MAX) puts("TOO LONG"); sprintf(name, "sounds/music-world%d.wav", i + 1); wav(name, b, n); }
    return 0;
}
