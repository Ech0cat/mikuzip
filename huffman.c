#include "huffman.h"
#include <stdlib.h>
#include <string.h>

/* ─── Min-heap ────────────────────────────────────────────────────────────── */

typedef struct {
    HNode **d;
    int     n, cap;
} Heap;

static Heap *heap_new(int cap) {
    Heap *h   = malloc(sizeof *h);
    h->d      = malloc((size_t)cap * sizeof *h->d);
    h->n = 0; h->cap = cap;
    return h;
}

static void heap_push(Heap *h, HNode *node) {
    int i = h->n++;
    h->d[i] = node;
    while (i > 0) {
        int p = (i - 1) / 2;
        if (h->d[p]->freq > h->d[i]->freq) {
            HNode *t = h->d[p]; h->d[p] = h->d[i]; h->d[i] = t;
            i = p;
        } else break;
    }
}

static HNode *heap_pop(Heap *h) {
    HNode *top  = h->d[0];
    h->d[0]     = h->d[--h->n];
    int i = 0;
    for (;;) {
        int l = 2*i+1, r = 2*i+2, s = i;
        if (l < h->n && h->d[l]->freq < h->d[s]->freq) s = l;
        if (r < h->n && h->d[r]->freq < h->d[s]->freq) s = r;
        if (s == i) break;
        HNode *t = h->d[i]; h->d[i] = h->d[s]; h->d[s] = t;
        i = s;
    }
    return top;
}

static HNode *new_node(uint64_t freq, int sym) {
    HNode *n = calloc(1, sizeof *n);
    n->freq = freq;
    n->sym  = sym;
    return n;
}

/* ─── Build tree ──────────────────────────────────────────────────────────── */

HNode *huff_build(const uint64_t freq[ALPHA_SIZE]) {
    Heap *h = heap_new(ALPHA_SIZE * 2);

    for (int i = 0; i < ALPHA_SIZE; i++)
        if (freq[i]) heap_push(h, new_node(freq[i], i));

    if (h->n == 0) {                        /* empty file          */
        free(h->d); free(h);
        return NULL;
    }
    if (h->n == 1) {                        /* single-symbol file  */
        HNode *only = heap_pop(h);
        HNode *root = new_node(only->freq, -1);
        root->left  = only;                 /* code = "0"          */
        free(h->d); free(h);
        return root;
    }

    while (h->n > 1) {
        HNode *a = heap_pop(h), *b = heap_pop(h);
        HNode *p = new_node(a->freq + b->freq, -1);
        p->left = a; p->right = b;
        heap_push(h, p);
    }

    HNode *root = heap_pop(h);
    free(h->d); free(h);
    return root;
}

/* ─── Generate codes (MSB-first bit packing) ─────────────────────────────── */

static void gen_rec(const HNode *n, HCode out[ALPHA_SIZE],
                    uint8_t *buf, int depth) {
    if (!n->left && !n->right) {
        /* Leaf: store code */
        int len = depth ? depth : 1;        /* single-symbol edge case */
        out[n->sym].len = len;
        memcpy(out[n->sym].data, buf, (size_t)((len + 7) / 8));
        return;
    }
    if (n->left) {
        /* path bit = 0 */
        buf[depth / 8] &= (uint8_t)~(0x80u >> (depth % 8));
        gen_rec(n->left,  out, buf, depth + 1);
    }
    if (n->right) {
        /* path bit = 1 */
        buf[depth / 8] |= (uint8_t)(0x80u >> (depth % 8));
        gen_rec(n->right, out, buf, depth + 1);
    }
}

void huff_codes(const HNode *root, HCode out[ALPHA_SIZE]) {
    memset(out, 0, ALPHA_SIZE * sizeof(HCode));
    if (!root) return;
    uint8_t buf[MAX_CODE_BYTES] = {0};
    gen_rec(root, out, buf, 0);
}

/* ─── Free tree ───────────────────────────────────────────────────────────── */

void huff_free(HNode *n) {
    if (!n) return;
    huff_free(n->left);
    huff_free(n->right);
    free(n);
}