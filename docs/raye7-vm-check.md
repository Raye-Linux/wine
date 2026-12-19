# Raye 3.0.1 hotfix: verify raye-wine 11.22-1~raye7 on the VM, label it, then ship it

A prompt for Claude (Claude Code) on the Raye test VM. Paste everything below this
paragraph as the task.

You work in the Raye repos (`wine/`, `iso/`, `store/`, `update/`). Repo rules apply:
clean-room, stability first, tests first, never republish a version, commits are one
short English sentence by `techoraye <techoraye@users.noreply.github.com>`, no AI
attribution. Don't go live publicly on TikTok. Never type passwords: the TikTok
sign-in is the user's to do. Keep TikTok account names and tokens out of every report.

## What is already done (proven on a real PC: Raye 3.0 Stable, kernel 7.3.8-r1-raye, Intel Iris Xe, KDE Plasma 6.6.7 Wayland, two screens)

In `wine/` (on branch `dev`):
- `patches/base/0030-empty-tool-windows-stay-unmapped.patch`: FL Studio's stray second window is gone.
- `patches/base/0031-audio-endpoints-name-their-adapter.patch`: TikTok lists the mic and speakers.
- `patches/base/0032-cameras-get-a-windows-device-path.patch`: the webcam reads as a physical USB camera.
- `patches/base/0033-camera-native-modes-and-frame-rate.patch`: the camera's native MJPG/YUY2 modes and frame rate.
- `patches/base/dxvk/0001-shared-resources-fail-softly.patch`: TikTok's shared camera textures no longer crash DXVK.
- `patches/capture/0004-…screen-to-screen-copy-stays-on-the-screen.patch`: no "tunnel of desktops" after sharing the screen.
- `patches/capture/0005-the-desktop-s-own-windows-for-a-capture-list.patch`: the user's Linux windows and games appear directly in TikTok's Window capture and Game capture lists. A read copies only new frames, about 2% of a core at 30 fps.
- `capture/`: `rcap_window_list`, window sessions that close about 3 s after the last read, and the native helper `tools/raye-window-share.c`. The helper is installed at `/usr/lib/raye/raye-window-share` with `tools/raye-window-share.desktop`, which grants KWin's window list and window streams to that binary only. It answers only processes started with `RAYE_WINDOW_SHARE=1`, and never lists exclude-from-capture or skip-taskbar windows.
- `release/windows/profiles/tiktok-live-studio.profile`: `env="RAYE_WINDOW_SHARE=1"` and `companion="rayewinshare.exe"`.
- `debian/control`: adds libwayland-bin and plasma-wayland-protocols. `debian/rules` installs the helper and its desktop file.
- Tests: `tests/test_tiktok_studio.py` (23 tests), `tests/test_audio_topology.py`, `tests/test_empty_tool_window.py`; `tests/test_profiles.py` knows `companion=`. The full suite passes: 292 tests, 6 skipped.

In `iso/` (branch `dev`), `packages/raye-base/release/windows/raye-run-windows`: a profile's `companion="x.exe"` is started next to the program. The bridge exits 30 s after the prefix's last program.

User-confirmed on that PC:
- FL Studio: no second window; ASIO at 44.1 kHz.
- TikTok LIVE Studio:
  - signs in; mic and speaker work; the audio meter moves; camera at 720p;
  - screen share works;
  - window capture and game capture of native Linux apps and games, listed inside TikTok;
  - TEST preview;
  - CPU back to normal (TikTok about 18% of the PC while capturing a window).

## Steps on the VM

1. `git pull` on `dev` in every repo. Run `cd wine && python3 -I -B -m unittest discover -s tests`, `make -C capture check` and `./build.sh --check`; all must pass. Run the `iso/` tests too.
2. Add a new top entry `raye-wine (11.22-1~raye7)` in `wine/debian/changelog` listing the changes above (~raye7 is unused; never reuse ~raye6). Build the packages and install them on the VM.
3. Uninstall FL Studio and TikTok LIVE Studio, then **reinstall both from the Raye Store** (not from a copied prefix). Check:
   - FL Studio:
     - one main window, no stray second window;
     - maximize, restore, drag, snap, minimize, on two screens;
     - plugins scan and play;
     - Raye ASIO opens at 44.1 kHz, then 48 kHz.
   - TikTok LIVE Studio:
     - it starts with `rayewinshare.exe` running beside it (`pgrep -af rayewinshare`);
     - the user signs in;
     - mic meter moves, speaker plays, camera shows;
     - screen share works;
     - Window capture lists Linux windows by their real titles and shows them sharp;
     - Game capture works;
     - TEST preview (never go live);
     - switch landscape → portrait → landscape three times, and the preview must keep moving each time;
     - close TikTok: `rayewinshare.exe` is gone within a minute and `raye-window-share` within two.
   - No other Windows program sees Linux windows: install any other Store app and check its window list.
4. Labels in `wine/release/windows/titles/50-raye.titles`, only for what passed:
   - `[fl-studio]`: `state = works` (the Store shows "Works on Raye", like the other apps). Update `tested_on` (this VM, plus the real PC above), `tested_at`, `why_en`, `why_fr` and `source` with what you measured.
   - `[tiktok-live-studio]`: `state = works` if every TikTok check passed; otherwise `state = partial`, with the limits in why_en/why_fr. Fill tested_on, tested_at and source the same way.
   - Bump the package version as the titles file requires, rebuild, open the Store and check that both labels show.
5. Commit each repo's change as one short sentence and push to `dev`.
6. **Only after every check above passed, and after the other Claude sessions working on this release have finished theirs with no failure**, put raye-wine 11.22-1~raye7 and the raye-base change on every update channel defined in `update/`. Follow update/'s own release procedure. Never republish an existing version. If anything failed, stop at `dev` and report.

## Known limits to put in the report (and in TikTok's why_en/why_fr if they still hold)
- In portrait mode, TikTok's effects send a 720x1280 camera texture between its processes. DXVK can't open it ("Failed to open shared NT handle", then "Failed to allocate image memory"). TikTok then once froze in `D3D11DXGIKeyedMutex::ReleaseSync`, and landscape loaded forever afterwards. That happened twice, but did not happen a third time. Watch for it in step 3.
- Switching the camera to MJPEG in TikTok crashes it (not fixed).
- The webcam tops out at 15 fps in MJPG (hardware limit; ffmpeg shows the same).
- Camera names are cut at 32 characters.
- TikTok's game hook doesn't work with DXVK; game capture falls back to window capture.
- The direct window list needs KWin. Other desktops fall back to the picker.
- FL Studio: restore can land partly off-screen; there is a stale kwinrulesrc FL rule.

## Report (short)
Cause, fix, proof (what you saw on the VM), versions, and what's left. No account details and no full-desktop screenshots: crop to app windows.
