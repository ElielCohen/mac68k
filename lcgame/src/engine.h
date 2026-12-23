/* Pip's Island: portable 3D engine and game rules (no Toolbox calls, no floating point). */
#ifndef ENGINE_H
#define ENGINE_H

#include <stdint.h>

#define KEY_LEFT  1
#define KEY_RIGHT 2
#define KEY_UP    4
#define KEY_DOWN  8
#define KEY_JUMP  16
#define KEY_FINE  32                         /* held with a turn key: quarter steps */

/* Things that just happened, for sounds (eng_events returns them once). */
#define EV_JUMP 1
#define EV_GEM 2
#define EV_STOMP 4
#define EV_FALL 8
#define EV_SPRING 16
#define EV_CHECK 32
#define EV_WIN 64
#define EV_STAR 128

#define ENG_MAX_W 512
#define ENG_MAX_H 384

typedef struct {
    int gems, total;        /* gems collected, gems in the level */
    int32_t ticks;          /* play time in 1/60 s (stops when the game is won) */
    int falls;              /* times the player fell in the water */
    int won;
    int par;                /* time to beat, in seconds */
    int star;               /* the level's sun shard: 0 none (or already owned), 1 still there, 2 taken in this run */
    const char *name;       /* level name */
} EngStatus;

/* Loads a level ('LVL6' data). Returns 0 on success. */
int eng_load(const unsigned char *data, long len);
/* Sets the picture: 8-bit pixels (Mac system palette), w a multiple of 4, buf 4-byte aligned. */
void eng_view(unsigned char *buf, int rowBytes, int w, int h);

/* Interlacing: each eng_render draws only the even rows or only the odd rows, in turn, and
   leaves the others as they were. eng_field() tells which rows the last eng_render drew
   (0 even, 1 odd), or -1 when interlacing is off. */
void eng_interlace(int on);
int eng_field(void);
/* Restarts the level. */
void eng_reset(void);
/* Advances the game by a number of 1/60 s ticks with the given keys held. KEY_LEFT and
   KEY_RIGHT only repeat the turn while they stay down: the press itself is given to eng_turn. */
void eng_step(int ticks, unsigned keys);
/* Turns the hero at once by a number of steps (negative: to the left). A step is 1/16 of a
   turn (22.5 degrees), or a quarter of that (1/64 of a turn) when fine is set. Call it once
   for each press of a turn key. */
void eng_turn(int steps, int fine);
/* Turns the hero to the nearest of the four directions of the level (a multiple of a quarter
   turn). */
void eng_square(void);
/* Draws the current frame. */
void eng_render(void);
void eng_status(EngStatus *out);
unsigned eng_events(void);

/* The hero's looks: fur 0..7, outfit 0..5 (none, scarf, cap, shades, cape, crown). */
void eng_hero(int fur, int outfit);
/* Draws the hero alone, turned by angle (1024 a turn), in a box of the picture. */
void eng_portrait(int angle, int x0, int y0, int w, int h);
/* Tells the engine the player already owns this level's sun shard (it is then not shown).
   Call after eng_load. */
void eng_star_owned(int owned);
/* For tests: where the shard is (1/256 unit); returns 0 when there is none to take. */
int eng_star_pos(int32_t *pos);

/* Memory moves by longs: n bytes, a multiple of 4, even addresses. */
void eng_copy(void *to, const void *from, long n);
void eng_fill(void *to, uint32_t v, long n);

/* For tests: player position (1/256 unit), state, and a box's current bounds. */
void eng_debug(int32_t *pos, int *facing, int *onGround, int *standOn);
void eng_box(int i, int32_t *mn, int32_t *mx);
void eng_debug_win(void);

/* Profiling: set eng_clock to a tick counter; eng_prof then adds up the ticks spent on
   0 background, 1 backdrop, 2 visibility and order, 3 picking the next object, 4 boxes, 5 models. */
extern uint32_t (*eng_clock)(void);
extern int32_t eng_prof[6];

#endif
