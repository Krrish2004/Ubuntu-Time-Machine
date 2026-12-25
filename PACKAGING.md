# Building the package

```bash
sudo apt install build-essential cmake dpkg-dev file python3 libssl-dev libsqlite3-dev zlib1g-dev nlohmann-json3-dev nodejs npm \
    libgtk-3-0 libnss3 libasound2-dev libgbm1
./build-package.sh
```

The GUI build needs Node.js 18 or newer. If your Ubuntu release ships an older one, install a newer Node.js.

The script builds the engine and the app, runs the tests, and writes `out/ubuntu-time-machine_VERSION_ARCH.deb`. Options:

- `--core-only`: command line and background service, without the app
- `--no-tests`: skip the tests

Dependencies are worked out from the libraries of the computer that builds the package. Build on the oldest Ubuntu release the package should run on, and on the same type of processor.

`npm ci` downloads the app's dependencies and Electron, so the first build needs an internet connection. `node_modules` and everything else that is generated stay out of git.

## Working on the app

`./run-dev.sh` builds the engine and starts the app from the source tree. `./run-dev.sh --core-only` builds the engine only.

If Electron stops with "The SUID sandbox helper binary was found, but is not configured correctly", your system restricts the sandbox that Chromium uses, as recent Ubuntu releases do. Set up the helper once after each `npm ci`. The installed package does this by itself.

```bash
sudo chown root:root src/gui/node_modules/electron/dist/chrome-sandbox
sudo chmod 4755 src/gui/node_modules/electron/dist/chrome-sandbox
```

`npm run icons` in `src/gui` draws the icons and the README banner again after a change to the 3D model.

## Releasing

1. Set the version in `CMakeLists.txt` and `src/gui/package.json`.
2. Run `./build-package.sh` in a clean checkout, in a clean container of an older Ubuntu, not on your own computer: a package built with newer libraries does not install for people who have older ones.
3. Install the result on current Ubuntu releases, make a backup and restore a file.
4. Attach the package to a new GitHub release.

## Tests

```bash
ctest --test-dir out --output-on-failure
```

`src/core/tests/unit_tests.cpp` covers the parts; `test_cli.py` runs real backups and restores in temporary folders. Configure with `-DUTM_SANITIZE=ON` to find memory errors.
