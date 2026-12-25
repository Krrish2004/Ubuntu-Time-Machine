# Changelog

## 2.1.0

The first version that really backs up. Earlier versions showed an interface without a working engine behind it.

- New backup engine: complete snapshots with hard links for unchanged files, continuing after an interruption, cleaning up by age and free space
- Checks new files after each backup, and any backup on request
- Optional compression and AES-256-GCM encryption
- New app: a live overview, and a browser that moves through backups along a timeline and shows what changed
- Command line for everything the app does
- Scheduled backups run as a systemd service of the user

Backups made by version 2.0 are left alone but not listed. Read [how to upgrade](INSTALLATION.md#upgrading-from-version-20-do-this-first) first.
