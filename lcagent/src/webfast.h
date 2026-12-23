/* The two inner loops of the Web browser, in 68020 assembly (C versions for test builds). */
#ifndef WEBFAST_H
#define WEBFAST_H

/* Unpacks one LZ4 block of exactly (oend - op) bytes. Returns 1, or 0 if the block is damaged. */
long lz4_unpack(const unsigned char *ip, const unsigned char *iend, unsigned char *op, unsigned char *oend);

/* Copies `rows` rows of `width` bytes; each pointer then moves on by its own row length. */
void copy_rows(const unsigned char *src, unsigned char *dst, long width, long rows, long srcRow, long dstRow);

#endif
