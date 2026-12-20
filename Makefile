# MacBridge compatibility layer — build the Mach-O loader.
# Usage: make            build build/mb-loader
#        make test       run regression tests (fixtures generated on demand)
#        make install    install mb-loader to $(PREFIX)/bin (default ~/.local)
#        make clean
CC      ?= gcc
CFLAGS  ?= -std=gnu11 -O2 -g -Wall -Wextra -Wno-unused-parameter
LDFLAGS ?=
LDLIBS  ?= -lm
PREFIX  ?= $(HOME)/.local

SRCS := src/macho.c src/dyld.c src/shims.c src/darwin_syscall.c src/arm64.c src/main.c \
        $(wildcard src/objc_*.c) $(wildcard src/foundation/*.c)
HDRS := src/macho.h src/dyld.h src/shims.h src/darwin_syscall.h src/arm64.h \
        $(wildcard src/mb_*.h) $(wildcard src/objc_*.h) \
        $(wildcard src/foundation/*.h)
OBJS := $(SRCS:src/%.c=build/obj/%.o)

all: build/mb-loader

build/obj/%.o: src/%.c $(HDRS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

build/mb-loader: $(OBJS)
	@mkdir -p build
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJS) $(LDLIBS)

fixtures:
	python3 scripts/gen-fixtures.py tests/fixtures

test: build/mb-loader
	bash tests/run.sh

install: build/mb-loader
	install -Dm755 build/mb-loader $(DESTDIR)$(PREFIX)/bin/mb-loader

clean:
	rm -rf build tests/fixtures tests/__pycache__ src/__pycache__

.PHONY: all fixtures test install clean
