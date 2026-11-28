# Host tests for the pure-C modules. Run inside the devkitARM image (needs gcc).
CC      ?= gcc
CFLAGS  := -std=c11 -Wall -Werror -g -fsanitize=address,undefined -I../source
SRCS    := $(wildcard test_*.c)
BINS    := $(SRCS:%.c=build/%)

# pure modules each test links (all tests so far need catalog + cJSON)
MODS    := ../source/catalog.c ../source/store.c ../source/cJSON.c ../source/feed.c ../source/appver.c ../source/sources.c

.PHONY: test clean
test: $(BINS)
	@set -e; for b in $(BINS); do \
	  if setarch $$(uname -m) -R true >/dev/null 2>&1; then setarch $$(uname -m) -R ./$$b; else ./$$b; fi; done

build/%: %.c t.h $(MODS) ../source/catalog.h ../source/store.h ../source/feed.h ../source/appver.h ../source/sources.h
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ $< $(MODS)

clean:
	rm -rf build
