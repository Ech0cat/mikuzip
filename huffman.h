#ifndef HUFFMAN_H
#define HUFFMAN_H

#include <stdint.h>
#include <string.h>

#define ALPHA_SIZE  256       /* byte alphabet  */
#define MAX_CODE_BYTES 32     /* max 256-bit code */

/* Huffman tree node */
typedef struct HNode {
    uint64_t     freq;
    int          sym;         /* -1 for internal nodes */
    struct HNode *left, *right;
} HNode;

/* Bit-packed code for one symbol */
typedef struct {
    uint8_t data[MAX_CODE_BYTES];
    int     len;              /* code length in bits */
} HCode;

/* Build a Huffman tree from byte frequencies.
   Returns NULL for an empty file. */
HNode *huff_build(const uint64_t freq[ALPHA_SIZE]);

/* Generate canonical codes for all symbols.
   out[] must be zeroed before this call. */
void huff_codes(const HNode *root, HCode out[ALPHA_SIZE]);

/* Free a Huffman tree. */
void huff_free(HNode *root);

#endif /* HUFFMAN_H */