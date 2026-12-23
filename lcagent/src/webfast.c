/*
 * The two inner loops of the Web browser: unpacking an LZ4 block and copying rows of pixels.
 * On the 68020 nearly all the time between "the bytes have arrived" and "the picture is on
 * the screen" is spent here, so both are written by hand: whole long words wherever the data
 * starts (the 68020 allows odd addresses), counted loops with dbra, nothing else in the way.
 */
#include "webfast.h"

#if defined(__m68k__)
/* lz4_unpack: a0 input, a4 its end, a1 output, a3 its end, d3 its start, a2 the match source,
   d0 the token, d1 a length, d2 an offset or a count. Nothing is ever written outside the
   output, even by the two-long shortcuts. */
__asm__(
"   .text\n"
"   .align 2\n"
"   .globl lz4_unpack\n"
"lz4_unpack:\n"
"   moveml %d2-%d3/%a2-%a4,%sp@-\n"
"   moveal %sp@(24),%a0\n"
"   moveal %sp@(28),%a4\n"
"   moveal %sp@(32),%a1\n"
"   moveal %sp@(36),%a3\n"
"   movel %a1,%d3\n"
"10: moveq #0,%d0\n"                    /* next sequence: the token */
"   moveb %a0@+,%d0\n"
"   movel %d0,%d1\n"
"   lsrw #4,%d1\n"                      /* literal length */
"   jeq 20f\n"
"   cmpw #15,%d1\n"
"   jne 12f\n"
"11: moveq #0,%d2\n"
"   moveb %a0@+,%d2\n"
"   addl %d2,%d1\n"
"   cmpb #255,%d2\n"
"   jeq 11b\n"
"12: movel %a3,%d2\n"                   /* room in the output? */
"   subl %a1,%d2\n"
"   cmpl %d1,%d2\n"
"   jcs 90f\n"
"   moveal %d2,%a2\n"
"   movel %a4,%d2\n"                    /* and that much input left? */
"   subl %a0,%d2\n"
"   cmpl %d1,%d2\n"
"   jcs 90f\n"
"   cmpl #8,%d1\n"                      /* most literals are short: when eight bytes may be */
"   jhi 16f\n"                          /* read and written, copy two longs and step by the */
"   cmpl #8,%d2\n"                      /* true length; what was written too far is written */
"   jcs 16f\n"                          /* again by what follows */
"   cmpaw #8,%a2\n"
"   jcs 16f\n"
"   movel %a0@,%a1@\n"
"   movel %a0@(4),%a1@(4)\n"
"   addal %d1,%a0\n"
"   addal %d1,%a1\n"
"   jra 20f\n"
"16: movel %d1,%d2\n"
"   lsrl #2,%d2\n"
"   jeq 14f\n"
"   subql #1,%d2\n"
"13: movel %a0@+,%a1@+\n"
"   dbra %d2,13b\n"
"14: andiw #3,%d1\n"
"   jeq 20f\n"
"   subqw #1,%d1\n"
"15: moveb %a0@+,%a1@+\n"
"   dbra %d1,15b\n"
"20: cmpl %a3,%a1\n"                    /* output full: done */
"   jcc 80f\n"
"   cmpl %a4,%a0\n"
"   jcc 90f\n"
"   moveq #0,%d2\n"                     /* the match: offset, low byte first */
"   moveb %a0@+,%d2\n"
"   moveq #0,%d1\n"
"   moveb %a0@+,%d1\n"
"   lslw #8,%d1\n"
"   orw %d1,%d2\n"
"   jeq 90f\n"
"   moveal %a1,%a2\n"
"   subal %d2,%a2\n"
"   cmpl %d3,%a2\n"
"   jcs 90f\n"
"   moveq #15,%d1\n"
"   andw %d0,%d1\n"
"   cmpw #15,%d1\n"
"   jne 22f\n"
"21: moveq #0,%d0\n"
"   moveb %a0@+,%d0\n"
"   addl %d0,%d1\n"
"   cmpb #255,%d0\n"
"   jeq 21b\n"
"22: addql #4,%d1\n"
"   movel %a3,%d0\n"
"   subl %a1,%d0\n"
"   cmpl %d1,%d0\n"
"   jcs 90f\n"
"   cmpl #4,%d2\n"
"   jcs 30f\n"
"   cmpl #8,%d1\n"                      /* a short match, with room for eight bytes: the same */
"   jhi 25f\n"
"   cmpl #8,%d0\n"
"   jcs 25f\n"
"   movel %a2@,%a1@\n"
"   movel %a2@(4),%a1@(4)\n"
"   addal %d1,%a1\n"
"   jra 10b\n"
"25: movel %d1,%d2\n"                   /* far enough back: whole longs */
"   lsrl #2,%d2\n"
"   subql #1,%d2\n"
"23: movel %a2@+,%a1@+\n"
"   dbra %d2,23b\n"
"   andiw #3,%d1\n"
"   jeq 10b\n"
"   subqw #1,%d1\n"
"24: moveb %a2@+,%a1@+\n"
"   dbra %d1,24b\n"
"   jra 10b\n"
"30: cmpw #1,%d2\n"
"   jne 40f\n"
"   moveb %a2@,%d0\n"                   /* one byte repeated: a long of it */
"   moveb %d0,%d2\n"
"   lslw #8,%d2\n"
"   moveb %d0,%d2\n"
"   movew %d2,%d0\n"
"   swap %d2\n"
"   movew %d0,%d2\n"
"   movel %d1,%d0\n"
"   lsrl #2,%d0\n"
"   subql #1,%d0\n"
"31: movel %d2,%a1@+\n"
"   dbra %d0,31b\n"
"   andiw #3,%d1\n"
"   jeq 10b\n"
"   subqw #1,%d1\n"
"32: moveb %d2,%a1@+\n"
"   dbra %d1,32b\n"
"   jra 10b\n"
"40: moveb %a2@+,%a1@+\n"               /* two or three back: byte by byte */
"   subql #1,%d1\n"
"   jne 40b\n"
"   jra 10b\n"
"80: moveq #1,%d0\n"
"   jra 91f\n"
"90: moveq #0,%d0\n"
"91: moveml %sp@+,%d2-%d3/%a2-%a4\n"
"   rts\n"

/* copy_rows: a0 source, a1 destination, d0 width, d1 rows, d2/d3 what to add to each pointer
   at the end of a row, d4 longs per row, d5 bytes left over, d6 a counter. */
"   .align 2\n"
"   .globl copy_rows\n"
"copy_rows:\n"
"   moveml %d2-%d6,%sp@-\n"
"   moveal %sp@(24),%a0\n"
"   moveal %sp@(28),%a1\n"
"   movel %sp@(32),%d0\n"
"   movel %sp@(36),%d1\n"
"   movel %sp@(40),%d2\n"
"   movel %sp@(44),%d3\n"
"   tstl %d0\n"
"   jle 9f\n"
"   tstl %d1\n"
"   jle 9f\n"
"   subl %d0,%d2\n"
"   subl %d0,%d3\n"
"   movel %d0,%d4\n"
"   lsrl #2,%d4\n"
"   moveq #3,%d5\n"
"   andl %d0,%d5\n"
"   subql #1,%d1\n"
"1: movel %d4,%d6\n"
"   jeq 3f\n"
"   subql #1,%d6\n"
"2: movel %a0@+,%a1@+\n"
"   dbra %d6,2b\n"
"3: movel %d5,%d6\n"
"   jeq 5f\n"
"   subql #1,%d6\n"
"4: moveb %a0@+,%a1@+\n"
"   dbra %d6,4b\n"
"5: addal %d2,%a0\n"
"   addal %d3,%a1\n"
"   dbra %d1,1b\n"
"9: moveml %sp@+,%d2-%d6\n"
"   rts\n");
#else
/* The same in C, for test builds on other machines. */
long lz4_unpack(const unsigned char *ip, const unsigned char *iend, unsigned char *op, unsigned char *oend)
{
    unsigned char *obase = op;
    for (;;) {
        unsigned long token = *ip++, len = token >> 4, off, b;
        if (len) {
            if (len == 15) do { b = *ip++; len += b; } while (b == 255);
            if (len > (unsigned long)(oend - op) || len > (unsigned long)(iend - ip)) return 0;
            while (len--) *op++ = *ip++;
        }
        if (op >= oend) return 1;
        if (ip >= iend) return 0;
        off = ip[0] | ((unsigned long)ip[1] << 8);
        ip += 2;
        len = token & 15;
        if (len == 15) do { b = *ip++; len += b; } while (b == 255);
        len += 4;
        if (off == 0 || off > (unsigned long)(op - obase) || len > (unsigned long)(oend - op)) return 0;
        while (len--) { *op = *(op - off); op++; }
    }
}

void copy_rows(const unsigned char *src, unsigned char *dst, long width, long rows, long srcRow, long dstRow)
{
    long x;
    for (; rows > 0 && width > 0; rows--, src += srcRow, dst += dstRow)
        for (x = 0; x < width; x++) dst[x] = src[x];
}
#endif
