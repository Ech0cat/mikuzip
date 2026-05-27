/* Enable 64-bit file offsets on Linux/glibc */
#define _FILE_OFFSET_BITS 64
#define _LARGEFILE_SOURCE

#include "archive.h"
#include "huffman.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <dirent.h>

#define MKDIR(p)     mkdir((p), 0755)
#define FSEEK(f,o,w) fseeko((f), (off_t)(o), (w))
#define FTELL(f)     ((int64_t)ftello(f))

static int _is_dir(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

#define MAGIC      "HUFARCH"
#define MAGIC_LEN  8
#define ARC_VER    1
#define MAX_PATH   4096
#define IO_BUF     (1 << 17)   /* 128 KB I/O buffer */

/* ─── Little-endian integer I/O ──────────────────────────────────────────── */

static void w16(FILE *f, uint16_t v) {
    fputc(v & 0xFF, f); fputc((v >> 8) & 0xFF, f);
}
static void w32(FILE *f, uint32_t v) {
    for (int i = 0; i < 4; i++) { fputc(v & 0xFF, f); v >>= 8; }
}
static void w64(FILE *f, uint64_t v) {
    for (int i = 0; i < 8; i++) { fputc(v & 0xFF, f); v >>= 8; }
}
static uint16_t r16(FILE *f) {
    uint16_t v = (uint8_t)fgetc(f);
    v |= (uint16_t)(uint8_t)fgetc(f) << 8;
    return v;
}
static uint32_t r32(FILE *f) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) v |= (uint32_t)(uint8_t)fgetc(f) << (8 * i);
    return v;
}
static uint64_t r64(FILE *f) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)(uint8_t)fgetc(f) << (8 * i);
    return v;
}

/* ─── Path utilities ──────────────────────────────────────────────────────── */

static void normalize(char *p) {
    for (; *p; p++) if (*p == '\\') *p = '/';
}

static const char *basename_of(const char *path) {
    const char *s = strrchr(path, '/');
    return s ? s + 1 : path;
}

/* Create all parent directories for a file path */
static void make_parent_dirs(const char *filepath) {
    char buf[MAX_PATH * 2];
    snprintf(buf, sizeof buf, "%s", filepath);
    for (char *p = buf + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            MKDIR(buf);
            *p = '/';
        }
    }
}

/* Human-readable byte size */
static void fmt_size(char *buf, uint64_t sz) {
    if      (sz >= (uint64_t)1 << 30)
        sprintf(buf, "%.2f GB", (double)sz / (double)(1u << 30));
    else if (sz >= (uint64_t)1 << 20)
        sprintf(buf, "%.2f MB", (double)sz / (double)(1u << 20));
    else if (sz >= 1024)
        sprintf(buf, "%.2f KB", (double)sz / 1024.0);
    else
        sprintf(buf, "%llu B",  (unsigned long long)sz);
}

/* Skip n bytes forward in f by reading and discarding */
static void skip_bytes(FILE *f, uint64_t n) {
    uint8_t tmp[4096];
    while (n > 0) {
        size_t chunk = (n < sizeof tmp) ? (size_t)n : sizeof tmp;
        if (fread(tmp, 1, chunk, f) != chunk) break;
        n -= chunk;
    }
}

/* ─── File-entry list ─────────────────────────────────────────────────────── */

typedef struct {
    char arc[MAX_PATH];  /* path stored in archive  */
    char fs [MAX_PATH];  /* real filesystem path    */
} FEntry;

typedef struct {
    FEntry *e;
    int     n, cap;
} FList;

static void fl_add(FList *fl, const char *arc, const char *fs) {
    if (fl->n == fl->cap) {
        fl->cap = fl->cap ? fl->cap * 2 : 64;
        fl->e   = realloc(fl->e, (size_t)fl->cap * sizeof(FEntry));
    }
    snprintf(fl->e[fl->n].arc, MAX_PATH, "%s", arc);
    snprintf(fl->e[fl->n].fs,  MAX_PATH, "%s", fs);
    fl->n++;
}

/* Recursively collect regular files into fl.
   fs  = filesystem path (for opening)
   arc = archive path    (stored in archive) */

static void collect(FList *fl, const char *fs, const char *arc) {
    if (_is_dir(fs)) {
        DIR *d = opendir(fs);
        if (!d) { fprintf(stderr, "  Warning: Cannot open dir '%s': %s\n",
                          fs, strerror(errno)); return; }
        struct dirent *ent;
        while ((ent = readdir(d))) {
            if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")) continue;
            char nfs[MAX_PATH], narc[MAX_PATH];
            snprintf(nfs,  sizeof nfs,  "%s/%s", fs,  ent->d_name);
            snprintf(narc, sizeof narc, "%s/%s", arc, ent->d_name);
            collect(fl, nfs, narc);
        }
        closedir(d);
    } else {
        fl_add(fl, arc, fs);
    }
}

/* ─── Wildcard expansion (* and ?) ───────────────────────────────────────── */

static int has_wildcards(const char *s) {
    return strchr(s, '*') != NULL || strchr(s, '?') != NULL;
}

/* Match one path-component name against a * / ? pattern. */
static int pat_match(const char *pat, const char *name) {
    for (;;) {
        if (*pat == '\0')
            return *name == '\0';
        if (*pat == '*') {
            pat++;
            if (*pat == '\0')
                return 1;
            for (; *name; name++)
                if (pat_match(pat, name))
                    return 1;
            return 0;
        }
        if (*name == '\0')
            return 0;
        if (*pat != '?' && *pat != *name)
            return 0;
        pat++;
        name++;
    }
}

static void join_path(char *out, size_t out_sz, const char *base, const char *part) {
    if (!base || !base[0] || (base[0] == '.' && base[1] == '\0'))
        snprintf(out, out_sz, "%s", part);
    else
        snprintf(out, out_sz, "%s/%s", base, part);
}

static int split_components(const char *pattern, char comps[][MAX_PATH], int max) {
    char buf[MAX_PATH * 2];
    int  n = 0;

    snprintf(buf, sizeof buf, "%s", pattern);
    normalize(buf);

    const char *p = buf;
    while (*p && n < max) {
        while (*p == '/')
            p++;
        if (!*p)
            break;
        const char *start = p;
        while (*p && *p != '/')
            p++;
        size_t len = (size_t)(p - start);
        if (len >= MAX_PATH)
            len = MAX_PATH - 1;
        memcpy(comps[n], start, len);
        comps[n][len] = '\0';
        n++;
    }
    return n;
}

static void glob_add_path(FList *fl, const char *fs, const char *arc) {
    char nfs[MAX_PATH], narc[MAX_PATH];
    snprintf(nfs,  sizeof nfs,  "%s", fs);
    snprintf(narc, sizeof narc, "%s", arc);
    normalize(nfs);
    normalize(narc);
    if (_is_dir(nfs))
        collect(fl, nfs, narc);
    else
        fl_add(fl, narc, nfs);
}

static void glob_recurse(FList *fl, char comps[][MAX_PATH], int ncomps, int idx,
                         const char *fs_base, const char *arc_base) {
    const char *comp = comps[idx];
    int         last = (idx == ncomps - 1);

    if (!has_wildcards(comp)) {
        char fs[MAX_PATH * 2], arc[MAX_PATH * 2];
        join_path(fs,  sizeof fs,  fs_base,  comp);
        join_path(arc, sizeof arc, arc_base, comp);
        if (last)
            glob_add_path(fl, fs, arc);
        else if (_is_dir(fs))
            glob_recurse(fl, comps, ncomps, idx + 1, fs, arc);
        return;
    }

    DIR *d = opendir(!fs_base[0] ||
                     (fs_base[0] == '.' && fs_base[1] == '\0') ? "." : fs_base);
    if (!d)
        return;

    struct dirent *ent;
    while ((ent = readdir(d))) {
        if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, ".."))
            continue;
        if (!pat_match(comp, ent->d_name))
            continue;

        char fs[MAX_PATH * 2], arc[MAX_PATH * 2];
        join_path(fs,  sizeof fs,  fs_base,  ent->d_name);
        join_path(arc, sizeof arc, arc_base, ent->d_name);

        if (last)
            glob_add_path(fl, fs, arc);
        else if (_is_dir(fs))
            glob_recurse(fl, comps, ncomps, idx + 1, fs, arc);
    }
    closedir(d);
}

/* Expand a glob pattern; returns number of top-level matches added. */
static int glob_expand(const char *pattern, FList *fl) {
    char comps[64][MAX_PATH];
    int  n = split_components(pattern, comps, 64);
    if (n == 0)
        return 0;

    int before = fl->n;
    glob_recurse(fl, comps, n, 0, ".", ".");
    return fl->n - before;
}

static int compress_one(FILE *arc, const FEntry *fe, int idx, int total,
                         uint64_t *p_orig, uint64_t *p_comp) {
    *p_orig = *p_comp = 0;

    FILE *in = fopen(fe->fs, "rb");
    if (!in) {
        fprintf(stderr, "  [%d/%d] %-38s  ERROR: %s\n",
                idx, total, fe->arc, strerror(errno));
        return -1;
    }

    /* ── Determine file size ── */
    FSEEK(in, 0, SEEK_END);
    uint64_t orig_size = (uint64_t)FTELL(in);
    FSEEK(in, 0, SEEK_SET);

    /* ── Count byte frequencies ── */
    uint64_t freq[ALPHA_SIZE] = {0};
    uint8_t *rbuf = malloc(IO_BUF);
    size_t   n;
    while ((n = fread(rbuf, 1, IO_BUF, in)) > 0)
        for (size_t i = 0; i < n; i++) freq[rbuf[i]]++;

    /* ── Write entry header ── */
    uint16_t plen = (uint16_t)strlen(fe->arc);
    w16(arc, plen);
    fwrite(fe->arc, 1, plen, arc);
    w64(arc, orig_size);
    for (int i = 0; i < ALPHA_SIZE; i++) w64(arc, freq[i]);

    if (orig_size == 0) {
        w64(arc, 0); fputc(0, arc);
        printf("  [%d/%d] %-38s  %8s ->  %8s (  n/a)\n",
               idx, total, fe->arc, "0 B", "0 B");
        free(rbuf); fclose(in);
        *p_orig = 0; *p_comp = 0;
        return 0;
    }

    /* ── Build Huffman codes ── */
    HNode *root = huff_build(freq);
    HCode  codes[ALPHA_SIZE];
    huff_codes(root, codes);
    huff_free(root);

    /* ── Reserve space for compressed_size + padding_bits ── */
    int64_t cpos = FTELL(arc);
    w64(arc, 0);       /* placeholder: compressed byte count */
    fputc(0, arc);     /* placeholder: padding bits          */

    /* ── Compress ── */
    FSEEK(in, 0, SEEK_SET);
    uint8_t  obyte     = 0;
    int      bpos      = 7;    /* next bit position in obyte, MSB first */
    uint64_t comp_bytes = 0;

    while ((n = fread(rbuf, 1, IO_BUF, in)) > 0) {
        for (size_t i = 0; i < n; i++) {
            const HCode *c = &codes[(uint8_t)rbuf[i]];
            for (int b = 0; b < c->len; b++) {
                int bit = (c->data[b / 8] >> (7 - b % 8)) & 1;
                if (bit) obyte |= (uint8_t)(1u << bpos);
                if (--bpos < 0) {
                    fputc(obyte, arc);
                    comp_bytes++;
                    obyte = 0;
                    bpos  = 7;
                }
            }
        }
    }

    uint8_t padding = 0;
    if (bpos < 7) {            /* partial byte left over */
        padding = (uint8_t)(bpos + 1);
        fputc(obyte, arc);
        comp_bytes++;
    }

    /* ── Patch in actual sizes ── */
    int64_t epos = FTELL(arc);
    FSEEK(arc, cpos, SEEK_SET);
    w64(arc, comp_bytes);
    fputc(padding, arc);
    FSEEK(arc, epos, SEEK_SET);

    double ratio = 100.0 * (double)comp_bytes / (double)orig_size;
    char s1[32], s2[32];
    fmt_size(s1, orig_size);
    fmt_size(s2, comp_bytes);
    printf("  [%d/%d] %-38s  %8s -> %8s (%5.1f%%)\n",
           idx, total, fe->arc, s1, s2, ratio);

    *p_orig = orig_size;
    *p_comp = comp_bytes;
    free(rbuf);
    fclose(in);
    return 0;
}

/* ─── archive_compress ────────────────────────────────────────────────────── */

int archive_compress(const char *arc_path, const char **inputs, int n_inputs) {
    printf("=== mikuzip v1.0 ===\n\n");
    printf("Collecting files...\n");

    FList fl = {0};
    for (int i = 0; i < n_inputs; i++) {
        char inp[MAX_PATH];
        snprintf(inp, sizeof inp, "%s", inputs[i]);

        if (has_wildcards(inp)) {
            if (glob_expand(inp, &fl) == 0)
                fprintf(stderr, "  Warning: No match for '%s'\n", inputs[i]);
            continue;
        }

        /* Strip trailing slashes for literal paths */
        int len = (int)strlen(inp);
        while (len > 1 && inp[len-1] == '/')
            inp[--len] = '\0';

        const char *arc_name = basename_of(inp);
        collect(&fl, inp, arc_name);
    }

    if (fl.n == 0) {
        fprintf(stderr, "Error: No files found to compress.\n");
        free(fl.e);
        return 1;
    }
    printf("Found %d file(s)\n\n", fl.n);

    FILE *arc = fopen(arc_path, "wb");
    if (!arc) {
        fprintf(stderr, "Error: Cannot create '%s': %s\n",
                arc_path, strerror(errno));
        free(fl.e);
        return -1;
    }

    /* Write archive header */
    fwrite(MAGIC, 1, MAGIC_LEN, arc);
    fputc(ARC_VER, arc);
    w32(arc, (uint32_t)fl.n);

    printf("Compressing:\n");
    uint64_t total_orig = 0, total_comp = 0;
    int      errors     = 0;

    for (int i = 0; i < fl.n; i++) {
        uint64_t orig, comp;
        if (compress_one(arc, &fl.e[i], i + 1, fl.n, &orig, &comp) == 0) {
            total_orig += orig;
            total_comp += comp;
        } else {
            errors++;
        }
    }

    fclose(arc);

    char s1[32], s2[32];
    fmt_size(s1, total_orig);
    fmt_size(s2, total_comp);
    printf("\n  Archive    : %s\n", arc_path);
    printf("  Original   : %s\n", s1);
    printf("  Compressed : %s\n", s2);
    if (total_orig > 0)
        printf("  Ratio      : %.1f%%\n", 100.0 * (double)total_comp / (double)total_orig);
    if (errors)
        printf("  Errors     : %d file(s) failed\n", errors);
    printf("\nDone. %d/%d file(s) compressed successfully.\n",
           fl.n - errors, fl.n);

    free(fl.e);
    return errors ? 1 : 0;
}

/* ─── archive_decompress ──────────────────────────────────────────────────── */

int archive_decompress(const char *arc_path, const char *out_dir) {
    printf("=== mikuzip v1.0 ===\n\n");

    FILE *arc = fopen(arc_path, "rb");
    if (!arc) {
        fprintf(stderr, "Error: Cannot open '%s': %s\n",
                arc_path, strerror(errno));
        return -1;
    }

    /* Verify magic + version */
    char magic[MAGIC_LEN];
    if (fread(magic, 1, MAGIC_LEN, arc) != MAGIC_LEN ||
        memcmp(magic, MAGIC, MAGIC_LEN) != 0) {
        fprintf(stderr, "Error: '%s' is not a valid Huffman archive.\n", arc_path);
        fclose(arc);
        return -1;
    }
    uint8_t  ver    = (uint8_t)fgetc(arc);
    uint32_t nfiles = r32(arc);

    if (ver != ARC_VER) {
        fprintf(stderr, "Error: Unsupported archive version %u.\n", ver);
        fclose(arc);
        return -1;
    }

    printf("Archive : %s  (%u file(s))\n", arc_path, nfiles);
    printf("Output  : %s\n\n", out_dir);
    MKDIR(out_dir);

    uint8_t *rbuf  = malloc(IO_BUF);
    int      errors = 0;

    for (uint32_t idx = 0; idx < nfiles; idx++) {
        /* ── Read entry header ── */
        uint16_t plen = r16(arc);
        char arc_entry[MAX_PATH];
        if (fread(arc_entry, 1, plen, arc) != plen) {
            fprintf(stderr, "Error: Truncated archive at entry %u.\n", idx + 1);
            errors++;
            break;
        }
        arc_entry[plen] = '\0';
        normalize(arc_entry);

        uint64_t orig_size = r64(arc);

        uint64_t freq[ALPHA_SIZE];
        for (int j = 0; j < ALPHA_SIZE; j++) freq[j] = r64(arc);

        uint64_t comp_bytes = r64(arc);
        uint8_t  padding    = (uint8_t)fgetc(arc);

        printf("  [%u/%u] %-40s ", idx + 1, nfiles, arc_entry);
        fflush(stdout);

        /* ── Construct output path and create parent dirs ── */
        char out_path[MAX_PATH * 2];
        snprintf(out_path, sizeof out_path, "%s/%s", out_dir, arc_entry);
        normalize(out_path);
        make_parent_dirs(out_path);

        FILE *out = fopen(out_path, "wb");
        if (!out) {
            printf("FAIL (%s)\n", strerror(errno));
            skip_bytes(arc, comp_bytes);
            errors++;
            continue;
        }

        if (orig_size == 0 || comp_bytes == 0) {
            fclose(out);
            printf("OK (empty)\n");
            continue;
        }

        /* ── Rebuild Huffman tree and decompress ── */
        HNode *root = huff_build(freq);
        HNode *curr = root;

        uint64_t bytes_written   = 0;
        uint64_t bytes_consumed  = 0;
        uint8_t  in_byte         = 0;
        int      bits_avail      = 0;
        int      corrupt         = 0;

        while (bytes_written < orig_size) {
            /* Load next byte from compressed stream */
            if (bits_avail == 0) {
                if (bytes_consumed >= comp_bytes) break;
                in_byte = (uint8_t)fgetc(arc);
                bytes_consumed++;
                bits_avail = 8;
            }

            /* Stop before consuming padding bits in the last byte */
            if (bytes_consumed == comp_bytes && bits_avail <= (int)padding)
                break;

            /* Read one bit MSB-first */
            int bit = (in_byte >> (--bits_avail)) & 1;
            curr = bit ? curr->right : curr->left;

            if (!curr) {
                fprintf(stderr, "\n  Error: Corrupt data in '%s'.\n", arc_entry);
                corrupt = 1;
                errors++;
                break;
            }

            if (!curr->left && !curr->right) {
                fputc(curr->sym, out);
                bytes_written++;
                curr = root;
            }
        }

        /* Skip any remaining compressed bytes (shouldn't be any if not corrupt) */
        while (bytes_consumed < comp_bytes) {
            fgetc(arc);
            bytes_consumed++;
        }

        huff_free(root);
        fclose(out);

        if (!corrupt)
            printf("OK\n");
    }

    free(rbuf);
    fclose(arc);

    printf("\nDone. %u/%u file(s) extracted to '%s'",
           nfiles - (uint32_t)errors, nfiles, out_dir);
    if (errors) printf(", %d error(s)", errors);
    printf(".\n");
    return errors ? 1 : 0;
}

/* ─── archive_list ────────────────────────────────────────────────────────── */

int archive_list(const char *arc_path) {
    printf("=== mikuzip v1.0 ===\n\n");

    FILE *arc = fopen(arc_path, "rb");
    if (!arc) {
        fprintf(stderr, "Error: Cannot open '%s': %s\n",
                arc_path, strerror(errno));
        return -1;
    }

    char magic[MAGIC_LEN];
    if (fread(magic, 1, MAGIC_LEN, arc) != MAGIC_LEN ||
        memcmp(magic, MAGIC, MAGIC_LEN) != 0) {
        fprintf(stderr, "Error: Not a valid Huffman archive.\n");
        fclose(arc);
        return -1;
    }

    uint8_t  ver    = (uint8_t)fgetc(arc);
    uint32_t nfiles = r32(arc);

    printf("Archive : %s\n", arc_path);
    printf("Version : %u\n", ver);
    printf("Files   : %u\n\n", nfiles);

    const char *sep = "  +------+----------------------------------------"
                      "+------------+------------+-------+";
    printf("%s\n", sep);
    printf("  | %-4s | %-38s | %10s | %10s | %5s |\n",
           "#", "Path", "Original", "Compressed", "Ratio");
    printf("%s\n", sep);

    uint64_t total_orig = 0, total_comp = 0;

    for (uint32_t i = 0; i < nfiles; i++) {
        uint16_t plen = r16(arc);
        char path[MAX_PATH];
        if (fread(path, 1, plen, arc) != plen) break;
        path[plen] = '\0';

        uint64_t orig_size = r64(arc);
        skip_bytes(arc, (uint64_t)ALPHA_SIZE * 8);  /* skip freq table */
        uint64_t comp_bytes = r64(arc);
        fgetc(arc);                                  /* skip padding byte */
        skip_bytes(arc, comp_bytes);                 /* skip compressed data */

        total_orig += orig_size;
        total_comp += comp_bytes;

        char s1[24], s2[24];
        fmt_size(s1, orig_size);
        fmt_size(s2, comp_bytes);

        double ratio = orig_size ? 100.0 * (double)comp_bytes / (double)orig_size : 0.0;

        /* Truncate long paths for display */
        char disp[41];
        if (strlen(path) > 38) {
            snprintf(disp, sizeof disp, "...%s", path + strlen(path) - 35);
        } else {
            snprintf(disp, sizeof disp, "%s", path);
        }

        printf("  | %-4u | %-38s | %10s | %10s | %4.1f%% |\n",
               i + 1, disp, s1, s2, ratio);
    }

    printf("%s\n", sep);

    char s1[24], s2[24];
    fmt_size(s1, total_orig);
    fmt_size(s2, total_comp);
    double ratio = total_orig ? 100.0 * (double)total_comp / (double)total_orig : 0.0;
    printf("  | %-4s | %-38s | %10s | %10s | %4.1f%% |\n",
           "", "TOTAL", s1, s2, ratio);
    printf("%s\n", sep);

    fclose(arc);
    return 0;
}
