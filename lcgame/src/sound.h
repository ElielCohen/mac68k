/* Pip's Island: sound effects and music, synthesised as 8-bit samples (no Toolbox calls). */
#ifndef SOUND_H
#define SOUND_H

#define SND_RATE 22255              /* samples per second: the Mac's own rate, so nothing is converted */
enum { FX_JUMP, FX_GEM, FX_STOMP, FX_FALL, FX_SPRING, FX_CHECK, FX_WIN, FX_COUNT };
#define SND_FX_MAX 24000            /* longest effect, in samples */
#define SND_MUSIC_MAX 368000        /* longest tune, in samples */

/* Each writes unsigned 8-bit samples and returns how many. */
long snd_effect(int which, unsigned char *out);
long snd_music(int world, unsigned char *out);

#endif
