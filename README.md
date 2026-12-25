![Ubuntu Time Machine: automatic backups, and an easy way back](docs/images/banner.png)

# Ubuntu Time Machine

Automatic, versioned backups for Ubuntu, with an app for going back to earlier versions of your files. Inspired by Apple's Time Machine.

[Download](https://github.com/Krrish2004/Ubuntu-Time-Machine/releases) · [Install](INSTALLATION.md) · [Build](PACKAGING.md) · [First backup](#first-backup) · [Command line](#command-line)

![The overview: time of the latest and next backup, and free space on the backup disk](docs/images/overview.webp)

## What it does

- **Backs up by itself**: hourly, daily, weekly or monthly, in the background, when the backup disk is connected.
- **Stores only what changed.** Every backup is a complete folder tree; unchanged files are hard links to the previous backup and take no extra space.
- **Goes back in time**: fly through your backups along a timeline, jump to the last time a folder changed, see what is different from now, and restore files or whole folders to the original place or elsewhere.
- **Cleans up**: keeps everything from the last 24 hours, then daily, weekly, monthly and yearly backups. When the disk fills up, the oldest go first. The latest backup is never deleted.
- **Continues interrupted backups** instead of starting again.
- **Checks its work**: new files are read back after a backup, and any backup can be verified later.
- **Optional compression and encryption** (AES-256-GCM).
- **A command line** that can do everything the app does.

It runs on Ubuntu. See [INSTALLATION.md](INSTALLATION.md) to install and [PACKAGING.md](PACKAGING.md) to build.

## Going back in time

![Going back through the backups of a folder and restoring a deleted file](docs/images/demo.gif)

[Watch the whole demo](docs/launch/demo.mp4) (40 seconds, no sound)

## First backup

1. Open Ubuntu Time Machine and choose **Create a profile**.
2. Add the folders to protect, and choose a folder on an external or network disk.
3. Save, then choose **Back up now**, or wait for the schedule.

To restore, choose **Go back in time**. Pick a time in the timeline, or use the arrows to jump to the previous change in the folder. Select files and choose **Restore**, or restore the whole folder. In the timeline, the arrow keys move one backup at a time, and Escape closes the browser.

## Command line

`ubuntu-time-machine COMMAND` and `utm-core COMMAND` are the same. `utm-core --help` lists everything.

```bash
utm-core list-profiles
utm-core start-backup -p Home
utm-core status
utm-core list-backups -p Home
utm-core browse-backup -b PROFILE_ID@latest --path /home/me/Documents
utm-core file-history -p Home --path /home/me/Documents/report.txt
utm-core start-restore -b PROFILE_ID@latest --path /home/me/Documents --target-path /tmp/restored
utm-core verify -b PROFILE_ID@latest
utm-core exclude /home/me/Downloads      # never back this up, even if it is moved
```

Add `--json` for output that scripts can read. Exit codes: 0 success, 1 failure, 2 wrong usage, 3 finished but some files had problems, 130 stopped.

## Good to know

- **Encryption covers file contents only.** File names, sizes and dates stay readable on the backup disk. The passphrase cannot be changed later, and without it the backups are lost.
- The passphrase is kept in `~/.config/ubuntu-time-machine/keys`, readable only by you, so that scheduled backups can run.
- Backups run as you. Files you cannot read are skipped and reported.
- Disks without hard links (FAT, exFAT, some network shares) should work but store every file in full each time. Prefer ext4 or btrfs.
- Exclusions are names (`node_modules`, `*.iso`) or full paths. Version 2.0 matched any part of a path.
- Backups made by version 2.0 are left alone, but this version does not list them. Its profiles are imported.

## Not available

AppImage and Snap packages, backing up directly to cloud storage or over SSH (mount the storage first), translations, encrypted file names, changing a passphrase, and reading version 2.0 backups.

## Where things are

| | |
|---|---|
| Settings, profiles, logs | `~/.config/ubuntu-time-machine/` |
| Backups | `DESTINATION/ubuntu-time-machine/PROFILE_ID/DATE-TIMEZ/data/` |
| Background service | `systemctl --user status ubuntu-time-machine` |

Without compression and encryption, the files in `data/` are ordinary files you can copy without this app.

## Source code

- `src/core`: the backup engine and command line (C++20)
- `src/gui`: the app (Electron, React). It only calls `utm-core --json`.
- `src/gui/assets/models`: the 3D parts of the app, as a [Sculta](https://www.npmjs.com/package/sculta-3d) script and the model made from it. `npm run icons` in `src/gui` draws the icons and the banner above from the same model.
- `src/system_integration`: launcher, service and package scripts
- `utm_research_paper`: [a report](utm_research_paper/utm_paper.pdf) on the design, with measurements against rsync and restic, and the benchmark to repeat them

`./run-dev.sh` builds and starts everything from the source tree. See [PACKAGING.md](PACKAGING.md#working-on-the-app) if the app does not start.

## Contributing

Bug reports and ideas are welcome in [Issues](https://github.com/Krrish2004/Ubuntu-Time-Machine/issues). See [CONTRIBUTING.md](CONTRIBUTING.md) before sending code, [SECURITY.md](SECURITY.md) to report a security problem, and [CHANGELOG.md](CHANGELOG.md) for what is new.

## License

GNU General Public License v3.0, see [LICENSE](LICENSE).

*Not affiliated with or endorsed by Apple Inc. or Canonical Ltd.*
