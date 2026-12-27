# Release workflow

This workflow produces raw UF2 files and a separate archive of optional Lua programs. The archive contains no bootloader menu. For a Pico 1 or Pico 2 W using the storage-aware menu, follow the [build and packaging steps](../README.md#build) before copying firmware to the card.

`.github/workflows/release.yml` turns a tag into a staged release. When a
tag matching `v*` is pushed (or the workflow is started by hand for an
existing tag) a job builds `picolua-<board>-<tag>.uf2` for all four boards
with `build.sh`, packs the SD-card files with `make-sd-archive.sh`, writes
`SHA256SUMS.txt`, and creates a **draft** release with those assets and the
commit list since the previous tag as notes. The draft stays unpublished until review. The tag itself is visible as soon as it is pushed.

`.github/workflows/build.yml` runs the same four builds for every push to
`main` and every pull request and keeps the UF2s as the run's artifacts,
so a broken build shows up before a tag is cut.

Both jobs run on GitHub's `ubuntu-24.04` runners and share the composite
action in `.github/actions/pico-toolchain`: Ubuntu's `gcc-arm-none-eabi`
13.2, plus a Pico SDK clone
and a picotool build at the version the action's `sdk-version` input
names. The SDK and picotool are cached per version, so the first run
after an SDK bump spends a few minutes on them and later runs restore them
in seconds. Bumping the SDK means changing that default alongside
`sdkVersion` in `CMakeLists.txt`.

## Cutting a release

Check the remote for the repository you maintain and choose an unused `vX.Y.Z` tag. Push `main` first so the workflow is available. If your release remote is `origin`, the commands below stage an example version.

```sh
tag=v1.2.3
git push origin main
git tag -a "$tag" -m "Release $tag"
git push origin "$tag"
```

[version.cmake](../version.cmake) embeds `git describe` in the boot banner and `sys.version`. The release job passes the tag to [build.sh](../build.sh) for the UF2 filenames and to [make-sd-archive.sh](../make-sd-archive.sh) for the archive’s `lua/version.txt`. A filename suffix alone cannot change the embedded firmware version.

Under **Actions**, check the release job, then review the four UF2 files, archive, checksums and notes on the **Releases** page. To stage an existing tag without pushing again, select **Release → Run workflow** and enter the tag. The workflow refuses a second release for an existing tag.

The [optional updater](update-system.md) checks published releases from the repository in its configuration. By default this is upstream `sg/picocalc_lua`. Check `update config` before testing a release from another source.

Everything under `lua/conf`, `lua/var` and `lua/screenshots` (Wi-Fi
settings, per-device configs, history, logs) is excluded by
`make-sd-archive.sh`, exactly as for a locally built archive.

## Development builds

Use a dedicated output directory and set `PICO_SDK_PATH` to a Pico SDK checkout. The build script accepts `pico2w` for the SDK target `pico2_w`. It recreates the corresponding build directory.

```sh
export PICO_SDK_PATH="$PWD/../pico-sdk"
export DEPLOY="$PWD/build-dist"
./build.sh pico2w
./make-sd-archive.sh
```

Both scripts default to `git describe --tags --always --dirty=+` for local filenames. The shell’s `fetch-dev <version> <base_url>` command can download those files from a development server. It prints instructions for an older loader. Use the [packaged SD image](../README.md#install) for this menu.
