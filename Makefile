# ──────────────────────────────────────────────────────────────────────────────
# Makefile for mikuzip — Huffman compression tool (Linux)
# ──────────────────────────────────────────────────────────────────────────────

CC      ?= gcc
CFLAGS  := -Wall -Wextra -O2 -std=c99 -D_FILE_OFFSET_BITS=64
TARGET  ?= mikuzip
SRCS    := main.c huffman.c archive.c
OBJS    := $(SRCS:.c=.o)
LDFLAGS :=

.PHONY: all clean install

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)
	@echo "Build successful: $(TARGET)"

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

# Header dependencies
main.o:    main.c archive.h
huffman.o: huffman.c huffman.h
archive.o: archive.c archive.h huffman.h

install: $(TARGET)
	install -m 755 $(TARGET) /usr/local/bin/$(TARGET)

clean:
	rm -f $(TARGET) $(OBJS)