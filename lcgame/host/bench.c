/* Renders frames of a level and prints a checksum of each: the same program is built for the
   MacBook and for a 68020 (run in an emulator) to check the two give the same picture.
   usage: bench <level> <frames> [w h] [walk] */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "../src/engine.h"
int main(int argc, char **argv)
{
    static unsigned char buf[512 * 384], lvl[65536];
    char name[64]; FILE *f; long n; int i, k, frames = argc > 2 ? atoi(argv[2]) : 1;
    int w = argc > 4 ? atoi(argv[3]) : 256, h = argc > 4 ? atoi(argv[4]) : 192, walk = argc > 5;
    uint32_t sum = 0;
    sprintf(name, "level%02d.bin", atoi(argv[1]));
    f = fopen(name, "rb"); if (!f) return 2; n = (long)fread(lvl, 1, sizeof lvl, f); fclose(f);
    eng_view(buf, 512, w, h);
    if (getenv("LACE")) eng_interlace(1);
    if (eng_load(lvl, n)) return 1;
    for (i = 0; i < 30; i++) eng_step(1, 0);
    for (k = 0; k < frames; k++) {
        eng_step(7, walk ? (KEY_UP | ((k % 9) == 4 ? KEY_JUMP : 0) | ((k / 12) % 3 == 1 ? KEY_LEFT : 0)) : 0);
        eng_render();
        for (i = 0; i < 512 * h; i++) sum = sum * 31 + buf[i];
    }
    printf("level %s frames %d checksum %08x\n", argv[1], frames, (unsigned)sum);
    return 0;
}
