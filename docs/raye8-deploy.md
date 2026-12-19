# Raye 3.0.2: publish raye-wine 11.22-1~raye8 and raye-base 1.0.48 on main and every update channel

A prompt for the Claude that runs the Raye build and Proxmox VMs. Paste everything below
this paragraph as the task.

---

Publish what `Raye-Linux/wine` and `Raye-Linux/iso` have on `dev` and not yet on `main` as
a new Raye update. The user asked for no tests this time: run no unit tests, no
`make -C capture check`, no `./build.sh --check` and no VM. Build, merge and publish.

Repo rules:
- never republish a version;
- commits are one short English sentence by `techoraye <techoraye@users.noreply.github.com>`, with no AI attribution.

Keep account names and tokens out of reports and screenshots.

## What ships

### `Raye-Linux/wine` (`origin/main..origin/dev`) → `raye-wine (11.22-1~raye8)`
(`11.22-1~raye7` is already published on `dl.rayelinux.com/apt/dists/resolute`.)

- `5fb7e7a` The window list companion no longer waits forever on Wine's on-demand services (capture/0005).
- `b091f60`, `2d8fc58` TikTok LIVE Studio is labelled partly working (`state = partial`), since going live crashes it in its security module `metasecml.dll`.
- `c7a7481` the deploy note says so.

FL Studio's "works" label is already on `main`.

### `Raye-Linux/iso` (`origin/main..origin/dev`) → `raye-base (1.0.48)`
(`1.0.47` is already published on `dl.rayelinux.com/apt/dists/resolute`.)

- `raye-windows-plugin-kind` recognizes plugin makers and plugin formats in enclosing folders inside a downloaded archive (so a generic `Setup.exe` or companion runtime/licence installer inside an unzipped plugin folder such as A.O.M. or Soundtoys lands in FL Studio's space instead of an isolated space), and adds missing plugin makers and licence managers (`eLicenser`, `Xfer`, `Antares`, `Dada Life`, `Celemony`/`Melodyne`, `Neural DSP`, `Output`, `Reaktor`, `XLN`, `ZENOLOGY`, etc.).

## Do not ship

- `Raye-Linux/update`'s `dev` holds an unreleased Rust update engine (`feat(update-rs)…`, `rust-updater-v3`). Do **not** merge `update/dev` into `main` and do not build or publish raye-update. Use `update/` / `iso/tools/publish-*` only for the publish procedure.

## Steps

1. Pull `dev` and `main` in `wine/` and `iso/`.
2. Versions:
   - `wine/debian/changelog`: add top entry `raye-wine (11.22-1~raye8)` listing the window-list companion fix and TikTok LIVE Studio's "partly works" label (going live crashes it). Apply the version bump the titles/Store data needs, so the Store picks up TikTok's new label.
   - `iso/packages/raye-base/debian/changelog`: add top entry `raye-base (1.0.48)` listing the audio plugin folder and vendor detection fix in `raye-windows-plugin-kind`.
3. Build `raye-wine` and `raye-base`.
4. Commit each repo as one short sentence and push to `dev`. Open the PRs `dev` → `main` in `Raye-Linux/wine` and `Raye-Linux/iso` and merge them.
5. Publish `raye-wine 11.22-1~raye8` and `raye-base 1.0.48` on **stable** (`resolute`) and every other channel (`resolute-dev`, `resolute-beta`, `resolute-public-beta`), following the release procedure. Never republish an existing version.

## Report (short)

The versions published, the PR links, the channels that got them, and what's left.
