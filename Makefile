# MacBridge compatibility layer — build the Mach-O loader.
# Usage: make            build build/mb-loader
#        make test       run regression tests (fixtures generated on demand)
#        make install    install mb-loader to $(PREFIX)/bin (default ~/.local)
#        make clean
CC      ?= gcc
CFLAGS  ?= -std=gnu11 -O2 -g -Wall -Wextra -Wno-unused-parameter
LDFLAGS ?=
LDLIBS  ?= -lm -lX11
PREFIX  ?= $(HOME)/.local

SRCS := src/macho.c src/dyld.c src/shims.c src/darwin_syscall.c src/arm64.c src/thread.c src/tls.c src/mach_ipc.c src/cf/cf_string.c src/cf/cf_array.c src/cf/cf_dictionary.c src/cf/cf_runloop.c src/cf/cf_bundle.c src/cf/cf_bplist.c src/appkit/ns_application.c src/appkit/ns_window.c src/appkit/ns_view.c src/appkit/ns_responder.c src/appkit/ns_event.c src/appkit/ns_object_stub.c src/appkit/x11_backend.c src/appkit/ns_objc_bridge.c src/app_bundle.c src/appkit/ns_appkit_classes.c src/appkit/ns_objc_bridge_returns.c src/cg/cg_context.c src/cg/cg_path.c src/cg/cg_color.c src/cg/cg_image.c src/ct/ct_font.c src/ct/ct_line.c src/ct/ct_glyphs.c src/xpc/xpc_transport.c src/xpc/xpc_message.c src/xpc/xpc_connection.c src/xpc/cf_message_port.c src/cg/cg_path_obj.c src/cg/cg_gradient.c src/ct/ct_truetype.c src/ct/ct_attributed.c src/ct/ct_framesetter.c src/main.c \
        $(wildcard src/objc_*.c) $(wildcard src/foundation/*.c) $(wildcard src/libdispatch/*.c) \
        src/unwind.c
HDRS := src/macho.h src/dyld.h src/shims.h src/darwin_syscall.h src/arm64.h src/mb_thread.h src/mb_tls.h src/mb_mach_ipc.h src/mb_cf.h src/mb_appkit.h src/mb_app_bundle.h src/appkit/ns_appkit_internal.h src/appkit/x11_backend.h src/mb_objc_class_bridge.h src/appkit/ns_objc_bridge_returns.h src/mb_cg.h src/mb_ct.h \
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
	rm -rf build tests/__pycache__ src/__pycache__
	@if [ -d tests/fixtures ]; then \
		find tests/fixtures -mindepth 1 -maxdepth 1 ! -name apple -exec rm -rf {} +; \
	fi

.PHONY: all fixtures test install clean
