# Compression Benchmark Report

## 1. Environment

| Item | Value |
|---|---|
| OS | Arch linux 6.6.114 |
| Kernel | 6.6.114.1-microsoft-standard-WSL2 |
| CPU | Intel(R) Core(TM) Ultra 5 225H |
| RAM | 16 GB |
| Compiler | GCC 16.1.1 |
| Compiler Flags | -O3 -march=native |
| Benchmark Date | 2026-05-26 |

---

# 2. Compression Software

| Compressor | Version | Parameters |
|---|---|---|
| gzip | 1.14 | `-9` |
| xz | 5.8.3 | `-9` |
| zstd | 1.5.7-3 | `-19 --single-thread` |
| mikuzip | 1.0 | `NONE` |

---

# 3. Dataset source:

## - Canterbury Corpus (`cantrbry/`)
[Download page](https://corpus.canterbury.ac.nz/)

本次基准测试将 `cantrbry/` 目录打包为 tar 后作为统一输入（与 `bench_10x.sh` 一致）：

```bash
tar -cf bench_pure_input.tar -C cantrbry .
# Original tar size: 2,826,240 bytes (2.70 MB)
```

## - Silesia Corpus (`silesia/`)
[Download page](https://sun.aei.polsl.pl//~sdeor/index.php?page=silesia)

```bash
tar -cf bench_pure_input.tar -C silesia .
# Original tar size: 211,957,760 bytes (202.1 MB)
```

---

# 4. Commands

## gzip

```bash
gzip -9 -c input > output.gz
gzip -d -c input.gz > output
```

## xz

```bash
xz -9 -c input > output.xz
xz -d -c input.xz > output
```

## zstd

```bash
zstd -19 --single-thread -c input > output.zst
zstd -d -c input.zst > output
```

## mikuzip

```bash
./mikuzip c output.huf input
./mikuzip d output.huf ./restored
./mikuzip l output.huf
```

---

# 5. Canterbury Corpus Results (`cantrbry/`)

_输入：`bench_pure_input.tar`（2,826,240 B）。各工具压缩/解压 10 次，取中位数（`bench_10x.sh`）。_

| Compressor | Level | Original Size | Compressed Size | Ratio | Compress Time (ms) | Decompress Time (ms) |
|---|---|---|---|---|---|---|
| gzip | -9 | 2.70 MB | 0.70 MB | 26.04% | 448 | 46 |
| xz | -9 | 2.70 MB | 0.46 MB | 17.18% | 802 | 90 |
| zstd | -19 | 2.70 MB | 0.49 MB | 18.09% | 717 | 43 |
| mikuzip | default | 2.70 MB | 1.60 MB | 59.34% | 151 | 263 |

---

# 6. Silesia Corpus Results (`silesia/`)

_输入：`bench_pure_input.tar`（211,957,760 B，202.1 MB）。各工具压缩/解压 10 次，取中位数（`bench_10x.sh`）。_

| Compressor | Level | Original Size | Compressed Size | Ratio | Compress Time (ms) | Decompress Time (ms) |
|---|---|---|---|---|---|---|
| gzip | -9 | 202.1 MB | 64.5 MB | 31.92% | 14914 | 2377 |
| xz | -9 | 202.1 MB | 46.5 MB | 23.01% | 93273 | 4697 |
| zstd | -19 | 202.1 MB | 50.4 MB | 24.94% | 80562 | 1548 |
| mikuzip | default | 202.1 MB | 161.4 MB | 79.84% | 10132 | 14723 |

---
