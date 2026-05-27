#ifndef ARCHIVE_H
#define ARCHIVE_H

/*
 * archive.h — Huffman multi-file archive operations
 *
 * Archive format (.huf):
 *   [8 B] magic  = "HUFARCH"
 *   [1 B] version = 1
 *   [4 B] num_entries  (uint32, little-endian)
 *
 *   Per entry:
 *     [2 B] path_len  (uint16, little-endian)
 *     [path_len] path (UTF-8, forward slashes)
 *     [8 B] original_size (uint64, little-endian)
 *     [256 × 8 B] frequency table (uint64 × 256)
 *     [8 B] compressed_bytes (uint64)
 *     [1 B] padding_bits (0-7 unused bits in last compressed byte)
 *     [compressed_bytes] Huffman-compressed data
 */

/* Compress one or more files/directories into an archive. */
int archive_compress  (const char *arc_path,
                       const char **inputs, int n_inputs);

/* Decompress all entries from an archive into out_dir. */
int archive_decompress(const char *arc_path, const char *out_dir);

/* List archive contents without extracting. */
int archive_list      (const char *arc_path);

#endif /* ARCHIVE_H */