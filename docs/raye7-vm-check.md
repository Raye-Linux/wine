# Raye 3.0.1 hotfix: ship raye-wine 11.22-1~raye7 and raye-base 1.0.47 as an update

A prompt for the Claude that runs the Raye build and Proxmox VMs. Paste everything below
this paragraph as the task.

---

Ship the FL Studio and TikTok LIVE Studio hotfix as a new Raye update. It is already
written, tested and pushed to `dev`:
- `Raye-Linux/wine` dev, commit e244dc6: "TikTok LIVE Studio works: camera, sound, screen, and the desktop's own windows and games in its capture lists."
- `Raye-Linux/iso` dev, commit 98677dc: "A Windows program's profile can start a companion program beside it, as TikTok LIVE Studio's window list."

Repo rules:
- clean-room, stability first, tests first;
- never republish a version;
- commits are one short English sentence by `techoraye <techoraye@users.noreply.github.com>`, with no AI attribution.

Never type passwords: the TikTok sign-in belongs to the user. Never go live publicly on TikTok. Keep account names and tokens out of reports and screenshots.

## What it fixes (already proven by the user on a real PC)

The PC: Raye 3.0, Intel Iris Xe, KDE Plasma 6.6.7 on Wayland, two screens.
- FL Studio: no stray second window (base/0030). Raye ASIO opens at 44.1 kHz.
- TikTok LIVE Studio:
  - mic and speakers listed (base/0031);
  - webcam seen as a real USB camera with its native modes (base/0032, 0033);
  - DXVK no longer crashes on its shared textures (base/dxvk/0001);
  - no desktop "tunnel" after a screen share (capture/0004);
  - the user's Linux windows and games are listed directly in its Window and Game capture (capture/0005). This adds libraye-capture's window list and the helper `/usr/lib/raye/raye-window-share` with its KWin desktop file, `rayewinshare.exe`, and the profile's `env="RAYE_WINDOW_SHARE=1"` and `companion="rayewinshare.exe"`;
  - raye-base's runner starts the companion.
- wine/ tests: 292 pass, 6 skipped. `capture` check passes. `./build.sh --check`: every patch applies. iso/'s two new companion tests pass.

## Steps

1. Pull `dev` in `wine/` and `iso/`. Run quick checks only:
   - `cd wine && python3 -I -B -m unittest discover -s tests`;
   - `make -C capture check`;
   - `./build.sh --check`;
   - in `iso/packages/raye-base/release/windows/tests`: `python3 -B -m unittest test_run_windows.RunWindows.test_a_profile_companion_starts_beside_the_program test_run_windows.RunWindows.test_a_companion_that_is_not_a_plain_exe_name_is_ignored`.

   Do not run the whole test_run_windows suite: it is slow and the change does not touch the rest.
2. Versions:
   - `wine/debian/changelog`: new top entry `raye-wine (11.22-1~raye7)`, listing the fixes above. ~raye7 is unused.
   - `iso/packages/raye-base/debian/changelog`: `raye-base (1.0.47)`, for the companion support. Use the next unused number if 1.0.47 is taken.
3. Labels in `wine/release/windows/titles/50-raye.titles`:
   - `[fl-studio]`: `state = works`, so the Store shows "Works on Raye", like the other apps. Update `tested_on` (the real PC above, plus your VM), `tested_at`, `why_en`, `why_fr` and `source`.
   - `[tiktok-live-studio]`: `state = works` if step 5 passes; otherwise `partial`, with the failing part in why_en/why_fr. Fill in tested_on, tested_at and source.
   - Apply the version bump the titles/Store data needs, so the Store picks up the labels.
4. Build raye-wine and raye-base, then install both on a fresh Raye 3.0 test VM.
5. Small checks on the VM, nothing more:
   - **FL Studio** from the Store: it opens with one main window, no stray second window. The Store shows "Works on Raye".
   - **TikTok LIVE Studio, full fresh install** from the Store, into a new space (remove any old one first):
     1. The downloader finishes and TikTok opens to its sign-in page without errors.
     2. `pgrep -af rayewinshare` shows the bridge running beside it.
     3. Ask the user to sign in, if they are there. Then check that the Window capture list shows a Linux window by its real title, and that the mic meter moves.
     4. Close TikTok. `rayewinshare.exe` is gone within about a minute.
     5. The Store shows TikTok's label.
6. Commit each repo as one short sentence and push to `dev`. Open the PRs `dev` → `main` (wine, iso), plus whatever `update/` needs, following each repo's own release procedure.
7. Once every check above has passed, and the other Claude sessions working on this release have finished theirs with no failure, merge the PRs and publish raye-wine 11.22-1~raye7 and raye-base 1.0.47 as a new update on every update channel `update/` defines. Never republish an existing version. If anything fails, stop at `dev`, leave the PRs open, and report.

## Known limits (put them in the report, and in TikTok's why_en/why_fr if they show up)

- **Portrait freeze:** in portrait mode, TikTok's effects can't open a 720x1280 camera texture shared between its processes under DXVK ("Failed to open shared NT handle"). Twice TikTok froze in `ReleaseSync`, and landscape then loaded forever. A third try did not freeze. Restarting TikTok clears it.
- **MJPEG camera:** setting the camera to MJPEG in TikTok crashes it.
- **15 fps webcam:** the webcam tops out at 15 fps in MJPG; ffmpeg shows the same.
- **Camera names:** they are cut at 32 characters.
- **Game hook:** TikTok's game hook doesn't work with DXVK, so Game capture falls back to window capture.
- **KWin only:** the direct window list needs KWin; other desktops fall back to the picker.
- **FL Studio:**
  - restore can land partly off-screen;
  - an old kwinrulesrc FL rule may remain.

## Report (short)

Cause, fix, proof (what you saw on the VM), versions, PR links, which channels got the update, and what's left. Crop screenshots to the app windows.
