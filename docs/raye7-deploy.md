# Raye 3.0.1 hotfix: deploy raye-wine 11.22-1~raye7 and raye-base 1.0.47 to stable and every channel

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

No VM checks: the fixes were proven on a real PC. Do only this:

1. Pull `dev` in `wine/` and `iso/`. Run the quick checks:
   - `cd wine && python3 -I -B -m unittest discover -s tests`;
   - `make -C capture check`;
   - `./build.sh --check`.

   Stop and report if any of them fails.
2. Versions:
   - `wine/debian/changelog`: new top entry `raye-wine (11.22-1~raye7)`, listing the fixes above. ~raye7 is unused.
   - `iso/packages/raye-base/debian/changelog`: `raye-base (1.0.47)`, for the companion support. Use the next unused number if 1.0.47 is taken.
3. Labels in `wine/release/windows/titles/50-raye.titles`:
   - `[fl-studio]` gets `state = works`, so the Store shows "Works on Raye", like the other apps.
   - `[tiktok-live-studio]` gets `state = partial` ("Partly works on Raye"). Going live crashes it: the main process dies in `metasecml.dll+4aecd9` (ByteDance's security SDK, access violation), right after StartPushStream. Everything up to TEST preview works. why_en/why_fr must say that going live does not work yet.
   - Set `tested_on` to the real PC above and `tested_at = 2026-12-19`.
   - Write `why_en`/`why_fr`/`source` from the fixes above. For TikTok, name the portrait and MJPEG limits below in why_en/why_fr.
   - Apply the version bump the titles/Store data needs, so the Store picks up the labels.
4. Build raye-wine and raye-base.
5. Commit each repo as one short sentence and push to `dev`. Open the PRs `dev` → `main` (wine, iso), plus whatever `update/` needs, following each repo's own release procedure. Merge them.
6. Publish raye-wine 11.22-1~raye7 and raye-base 1.0.47 as a new update on **stable** and every other update channel `update/` defines. Never republish an existing version.

## Known limits (release notes; the first two also go in TikTok's why_en/why_fr)

- **Going live crashes:** TikTok's main process dies in its security module `metasecml.dll` (c0000005 at +4aecd9) about 3 s after StartPushStream. The same crash also happened once outside a live. It is not fixed, and Raye does not patch or work around that module.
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

Versions, PR links, which channels got the update, and what's left.
