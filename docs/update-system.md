# Updating the optional PicoLua shell

The [`update` command](../sd_files/lua/apps/update/command.lua) checks published releases, can replace files on the SD card and can download a raw firmware UF2. The default source is the upstream `sg/picocalc_lua` repository.

**To keep this build’s internal files, use the [packaged SD installation](../README.md#install) for firmware.** The updater’s backup covers shell files only. Decline the firmware download with `n`. The Up Arrow instruction printed by the updater applies to a different loader. This menu opens with **F1** at power-on and needs a packaged image to protect storage.

## Quick Start

Use the [optional shell](Getting%20Started.md#files-on-the-sd-card) on a Wi-Fi board. Connect with `wifi on` and check the source and versions first.

```
update config
update check
```

- `update config` shows settings from `/lua/conf/update.conf` and the built-in defaults.
- `update check` reports available updates without changing the card.
- `update` offers SD files and firmware separately. Check the source before accepting replacements. To keep the exact shell and examples from this checkout, [copy the bundled files](Getting%20Started.md#files-on-the-sd-card) instead.

## Configuration

To use another release source, copy the [example configuration](../sd_files/lua/apps/update/update.conf.example) to a new file and edit it. If you already have a configuration, edit it directly.

```
cp /lua/apps/update/update.conf.example /lua/conf/update.conf
edit /lua/conf/update.conf
```

The file returns a Lua table. Every key is optional. When changing repositories, update both the repository fields and the download URL.

```lua
return {
  platform = "github",
  host = "https://api.github.com",
  owner = "your-username",
  repo = "picocalc_lua",
  download_base = "https://github.com/your-username/picocalc_lua/releases/download",
  sd_asset = "sd_files-{tag}.tar.gz",
  uf2_asset = "picolua-{board}-{tag}.uf2",
}
```

For Forgejo or Gitea, use `"forgejo"` or `"gitea"` and the instance URL for `host`. The updater adds `/api/v1` to API requests. The download base should end in `/owner/repo/releases/download`.

## Version check

The updater reads the latest published release from `/repos/{owner}/{repo}/releases/latest`. Drafts and pre-releases are excluded. It compares the numeric `X.Y.Z` prefix of the tag, with an optional leading `v`, against two values.

| Source | What happens |
|---|---|
| `/lua/version.txt` | A missing or unrecognised version counts as older. The archive supplies this file. |
| `sys.version` | An unrecognised firmware version is offered only alongside an SD update. A download alone leaves the running version unchanged. |

If a matching UF2 is already in the loader folder, the updater asks whether to download it again. The [release workflow](release-workflow.md) uses the following names. The board in the filename can differ from `sys.board`.

| `sys.board` | `{board}` in raw asset names | Download folder |
|---|---|---|
| `pico` | `pico` | `/pico1-apps/` |
| `pico2` | `pico2` | `/pico2-apps/` |
| `pico2_w` | `pico2w` | `/pico2-apps/` |
| `pimoroni_pico_plus2_w_rp2350` | `pim2w` | `/pico2-apps/` |

The presence of a board in this table does not imply it has Wi-Fi or supports the storage-aware menu.

## Backup and SD file update

Before updating shell files, save your own changes separately. The updater checks available memory, then creates `/lua/var/backup/backup-<version>.tar` on the same card. If the check or backup fails, answer `n` to stop. A firmware-only download skips both steps.

The archive contains any existing `main.lua`, `lua/main.lua`, `lua/shell.lua`, `lua/version.txt`, and the `commands`, `apps`, `modules`, `fonts`, `examples`, `docs` and `conf` folders under `lua`. Keep it private because it includes settings. It excludes A:, `lua/var/` and `lua/screenshots/`.

The updater downloads `sd_files-{tag}.tar.gz` to `/lua/var/tmp_update.tar.gz`, extracts it at the card root and removes the temporary archive. Review the overwrite prompts. Typing `a` accepts all replacements. After successful extraction it writes the version and suggests `reload` to refresh external commands.

## Restoring from Backup

Save a copy of the current card first. Use `ls /lua/var/backup` to find the backup. Substitute its name below and check the listing before extracting.

```
tar t /lua/var/backup/backup-v0.1.0.tar
tar x /lua/var/backup/backup-v0.1.0.tar /
reload
```

Extraction overwrites files you approve and leaves extra files in place. To change the installed firmware, use a matching [packaged UF2](../README.md#install).

## Troubleshooting

| Message | What to check |
|---|---|
| `Cannot load /lua/conf/update.conf` | Check the Lua syntax and make sure the file returns a table. |
| `Wi-Fi not connected` | Run `wifi on`, then `wifi status`. |
| `No published release` or `HTTP 404` | Check the repository, published release, asset names and `download_base`. |
| `Already up to date!` | Compare the numeric version prefixes. A commit suffix does not make a release newer. |
| `memory is low or fragmented` | Restart and run the updater before other programs. |
| `SD card files were not fully updated.` | The card may contain a mix of old and new files. Check the backup and free space before retrying or restoring. |
| `Update incomplete: no firmware was downloaded.` | An SD update may already have succeeded. Check the versions separately. |
