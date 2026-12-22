# raye-wine

The layer that runs Windows programs on Raye Linux: a Wine release with
Raye's patches, built as the `raye-wine` package and installed in
`/opt/raye-wine`, out of the way of any other copy on the system.

- `UPSTREAM` the release it is built from
- `patches/` Raye's patches, applied in order
- `capture/`, `audio/` screen capture and audio helpers
- `release/` what the package installs next to it
- `docs/` which games and programs work, and how that was checked
- `tests/` the tests

The French texts come from the release's own catalog: `tools/po-rename.py
tools/names-fr.tsv po/fr.po` applies Raye's names to it when the release
moves.

## Build

    ./build.sh --check    # every patch applies to the release
    ./build.sh            # the .deb lands in out/

## Test

    python3 -m pytest tests

## Packages and help

Packages: `raye-wine`, `raye-wine-i386`, `raye-wine-mono`, `raye-wine-gecko`, `raye-wine-gecko-i386`, `raye-wine-extras`, `raye-wine-compat`. The tag `raye-wine/<version>` marks the commit a version was built from; older versions may have none.
Every published file is also in [package-files](https://github.com/Raye-Linux/package-files/releases).

- Where everything is: [the map of Raye's repositories](https://github.com/Raye-Linux)
- Send a change: [CONTRIBUTING.md](CONTRIBUTING.md)
- Ask a question: `#development` on [Discord](https://discord.gg/rayelinux)
- Report a bug: [an issue here](https://github.com/Raye-Linux/wine/issues)

## License

Raye's own code is GPL-3.0-or-later; the patches are LGPL-2.1-or-later,
like Wine. See `LICENSE`.

## Links

- Website: https://rayelinux.com
- Discord: https://discord.gg/rayelinux (questions, bug reports, news)
