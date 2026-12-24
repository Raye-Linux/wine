# Small Windows programs used to check raye-wine by hand or in the test VM.
#   make            build the .exe files (needs the mingw-w64 compilers)
CC = x86_64-w64-mingw32-gcc
CC32 = i686-w64-mingw32-gcc
CFLAGS = -O2 -Wall
PROGRAMS = d3d11-triangle.exe d3d12-clear.exe sound-check.exe crash.exe d2d1-effect.exe \
           runtimes-check.exe runtimes-check32.exe midi-in.exe midi-out.exe child-focus.exe \
           fontprobe.exe laa-check32.exe hw-check.exe hw-check32.exe deps-check.exe deps-check32.exe dialog-probe.exe dialog-probe32.exe \
           cam-check.exe cam-check32.exe start-probe.exe start-probe32.exe sync-bench.exe \
           exit-lock.exe exit-lock32.exe game-focus.exe known-list.exe known-list32.exe

all: $(PROGRAMS)

d3d11-triangle.exe: d3d11-triangle.c
	$(CC) $(CFLAGS) -o $@ $< -ld3d11 -ldxgi -ld3dcompiler -ldxguid -luuid

d3d12-clear.exe: d3d12-clear.c
	$(CC) $(CFLAGS) -o $@ $< -ld3d12 -ldxgi -ldxguid -luuid

sound-check.exe: sound-check.c
	$(CC) $(CFLAGS) -o $@ $< -lole32 -lwinmm -luuid

d2d1-effect.exe: d2d1-effect.c
	$(CC) $(CFLAGS) -o $@ $< -ld2d1 -ld3d11 -ldxguid -luuid

runtimes-check.exe: runtimes-check.c
	$(CC) $(CFLAGS) -o $@ $<

runtimes-check32.exe: runtimes-check.c
	$(CC32) $(CFLAGS) -o $@ $<

midi-in.exe: midi-in.c
	$(CC) $(CFLAGS) -o $@ $< -lwinmm

midi-out.exe: midi-out.c
	$(CC) $(CFLAGS) -o $@ $< -lwinmm

child-focus.exe: child-focus.c
	$(CC) $(CFLAGS) -o $@ $< -lgdi32

fontprobe.exe: fontprobe.c
	$(CC) $(CFLAGS) -o $@ $< -lgdi32 -luser32

laa-check32.exe: laa-check.c
	$(CC32) $(CFLAGS) -Wl,--disable-large-address-aware -o $@ $<

dialog-probe.exe: dialog-probe.c
	$(CC) $(CFLAGS) -o $@ $< -lcomdlg32 -lole32 -luuid

dialog-probe32.exe: dialog-probe.c
	$(CC32) $(CFLAGS) -o $@ $< -lcomdlg32 -lole32 -luuid

HW_LIBS = -lole32 -loleaut32 -lwinmm -luuid -ldxgi -ld3d9 -ldinput8 -ldxguid -lxinput \
          -lmfplat -lmf -lmfuuid -lstrmiids -lsetupapi -liphlpapi -lws2_32 -lwinspool

hw-check.exe: hw-check.c
	$(CC) $(CFLAGS) -o $@ $< $(HW_LIBS)

hw-check32.exe: hw-check.c
	$(CC32) $(CFLAGS) -o $@ $< $(HW_LIBS)

deps-check.exe: deps-check.c
	$(CC) $(CFLAGS) -o $@ $< -lole32 -luuid

deps-check32.exe: deps-check.c
	$(CC32) $(CFLAGS) -o $@ $< -lole32 -luuid

CAM_LIBS = -lole32 -loleaut32 -luuid -lmfplat -lmf -lmfreadwrite -lmfuuid -lstrmiids

cam-check.exe: cam-check.c
	$(CC) $(CFLAGS) -o $@ $< $(CAM_LIBS)

cam-check32.exe: cam-check.c
	$(CC32) $(CFLAGS) -o $@ $< $(CAM_LIBS)

start-probe.exe: start-probe.c
	$(CC) $(CFLAGS) -o $@ $< -lgdi32 -luser32 -lole32

start-probe32.exe: start-probe.c
	$(CC32) $(CFLAGS) -o $@ $< -lgdi32 -luser32 -lole32

sync-bench.exe: sync-bench.c
	$(CC) $(CFLAGS) -o $@ $<

exit-lock.exe: exit-lock.c
	$(CC) $(CFLAGS) -o $@ $<

exit-lock32.exe: exit-lock.c
	$(CC32) $(CFLAGS) -o $@ $<

game-focus.exe: game-focus.c
	$(CC) $(CFLAGS) -o $@ $< -ld3d11 -ldxgi -ldxguid -luuid -lcomdlg32

known-list.exe: known-list.c
	$(CC) $(CFLAGS) -o $@ $< -lntdll

known-list32.exe: known-list.c
	$(CC32) $(CFLAGS) -o $@ $< -lntdll

crash.exe: crash.c
	$(CC) $(CFLAGS) -mwindows -o $@ $<

clean:
	rm -f $(PROGRAMS)

.PHONY: all clean
