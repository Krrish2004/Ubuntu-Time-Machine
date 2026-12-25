# Building the package

```bash
sudo apt install build-essential cmake dpkg-dev file python3 libssl-dev libsqlite3-dev zlib1g-dev nlohmann-json3-dev nodejs npm \
    libgtk-3-0 libnss3 libasound2-dev libgbm1
./build-package.sh
```

The GUI build needs Node.js 18 or newer. Ubuntu 22.04 ships an older one, so install a newer Node.js there.

The script builds the engine and the app, runs the tests, and writes `out/ubuntu-time-machine_VERSION_ARCH.deb`. Options:

- `--core-only`: command line and background service, without the app
- `--no-tests`: skip the tests

Dependencies are worked out from the libraries of the computer that builds the package. Build on the oldest Ubuntu release the package should run on, and on the same type of processor.

## Releasing

1. Set the version in `CMakeLists.txt` and `src/gui/package.json`.
2. Run `./build-package.sh` in a clean checkout.
3. Install the result on a clean system, make a backup and restore a file.

## Tests

```bash
ctest --test-dir out --output-on-failure
```

`src/core/tests/unit_tests.cpp` covers the parts; `test_cli.py` runs real backups and restores in temporary folders. Configure with `-DUTM_SANITIZE=ON` to find memory errors.
