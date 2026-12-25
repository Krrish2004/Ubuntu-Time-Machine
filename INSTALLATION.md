# Installing Ubuntu Time Machine

Needs Ubuntu 22.04 or newer.

## Upgrading from version 2.0: do this first

The removal script of version 2.0 ends every process with "ubuntu-time-machine" in its command, including the `apt` that is upgrading it. Take that line out before upgrading or removing it:

```bash
sudo sed -i '/pkill/d' /var/lib/dpkg/info/ubuntu-time-machine.prerm
```

If an upgrade was already cut off, run the command above, then install the package again.

## Install

Build the package as described in [PACKAGING.md](PACKAGING.md), then:

```bash
sudo apt install ./out/ubuntu-time-machine_2.1.0_amd64.deb
```

Scheduled backups start at your next login. To start them now, save a profile with a schedule in the app, or run `utm-core service enable`.

## Remove

```bash
sudo apt remove ubuntu-time-machine
```

Your backups, and your settings in `~/.config/ubuntu-time-machine`, are kept.

## If something is wrong

| Problem | Try |
|---|---|
| Scheduled backups do not run | `utm-core status` tells why; `utm-core service status` shows whether the service runs |
| Some files were not backed up | `~/.config/ubuntu-time-machine/logs/utm.log` lists them |
| "A different backup disk is connected" after you replaced the disk | In the profile, choose **I replaced the disk** |
| The app does not open | Run `ubuntu-time-machine` in a terminal to see the message |
