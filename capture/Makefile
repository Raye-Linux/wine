# libraye-capture: screen capture for Windows programs, portal + PipeWire.

PREFIX ?= /usr
LIBDIR ?= $(PREFIX)/lib/$(shell $(CC) -print-multiarch)
CFLAGS ?= -O2 -g
CFLAGS += -Wall -Wextra -Wno-unused-parameter -fPIC -Iinclude -Isrc
DEPS = gio-unix-2.0 libpipewire-0.3
DEP_CFLAGS := $(shell pkg-config --cflags $(DEPS))
DEP_LIBS := $(shell pkg-config --libs $(DEPS))

SONAME = libraye-capture.so.1
LOGIC = src/match.c src/pixels.c src/tokens.c src/asking.c src/winlist.c src/appinfo.c
SRCS = $(LOGIC) src/capture.c src/portal.c src/pipewire.c src/windows.c

# raye-window-share lists the desktop's windows and streams one, for the
# programs allowed to ask (see src/windows.c); KWin gives these two
# interfaces only to the binary its desktop file names
PROTOCOLS ?= /usr/share/plasma-wayland-protocols
WL_PROTOCOLS = plasma-window-management zkde-screencast-unstable-v1
WL_GEN = $(foreach p,$(WL_PROTOCOLS),gen/$(p).c gen/$(p)-client.h)

all: $(SONAME) raye-capture-probe raye-window-share

gen/%.c: $(PROTOCOLS)/%.xml
	@mkdir -p gen
	wayland-scanner private-code $< $@

gen/%-client.h: $(PROTOCOLS)/%.xml
	@mkdir -p gen
	wayland-scanner client-header $< $@

raye-window-share: tools/raye-window-share.c $(WL_GEN)
	$(CC) $(CFLAGS) -Igen -o $@ $< $(foreach p,$(WL_PROTOCOLS),gen/$(p).c) -lwayland-client

$(SONAME): $(SRCS) include/raye-capture.h src/private.h src/session.h
	$(CC) $(CFLAGS) $(DEP_CFLAGS) -shared -Wl,-soname,$(SONAME) -Wl,--version-script,src/exports.map \
		-o $@ $(SRCS) $(DEP_LIBS) -lpthread

raye-capture-probe: tools/raye-capture-probe.c $(SONAME)
	$(CC) $(CFLAGS) -o $@ $< -L. -l:$(SONAME) -Wl,-rpath,'$$ORIGIN'

test-logic: tests/test-logic.c $(LOGIC) src/private.h
	$(CC) $(CFLAGS) -o $@ tests/test-logic.c $(LOGIC)

check: test-logic
	./test-logic

# a Windows program that asks for the screen like OBS or a screenshot tool
capture-test.exe: tests/windows/capture-test.c
	x86_64-w64-mingw32-gcc -O2 -Wall -o $@ $< -ld3d11 -ldxgi -luser32 -lgdi32 -luuid -ldxguid

# a Windows program that lists windows and shares textures like a streaming app
share-test.exe: tests/windows/share-test.c
	x86_64-w64-mingw32-gcc -O2 -Wall -D__USE_MINGW_ANSI_STDIO=1 -o $@ $< -ld3d11 -ldxgi -luser32 -lgdi32 -luuid -ldxguid

install: all
	install -D -m 644 $(SONAME) $(DESTDIR)$(LIBDIR)/$(SONAME)
	install -D -m 755 raye-capture-probe $(DESTDIR)$(PREFIX)/libexec/raye/raye-capture-probe
	install -D -m 644 include/raye-capture.h $(DESTDIR)$(PREFIX)/include/raye-capture.h
	install -D -m 755 raye-window-share $(DESTDIR)$(PREFIX)/lib/raye/raye-window-share
	install -D -m 644 tools/raye-window-share.desktop $(DESTDIR)$(PREFIX)/share/applications/raye-window-share.desktop

clean:
	rm -rf $(SONAME) raye-capture-probe raye-window-share test-logic capture-test.exe share-test.exe gen

.PHONY: all check install clean
