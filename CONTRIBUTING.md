# Contributing

1. For anything larger than a small fix, open an issue first.
2. Install the tools listed in [PACKAGING.md](PACKAGING.md), and start the app from the source tree with `./run-dev.sh`.
3. Add a test for a change in the engine: `unit_tests.cpp` for the parts, `test_cli.py` for whole backups and restores, both in `src/core/tests`.
4. Run `./build-package.sh`. It builds everything and runs the tests, as GitHub Actions does for every pull request.

This is a backup program, so never losing files comes before every feature. Say in the pull request what happens when your change is interrupted halfway.

Contributions are published under the [GNU General Public License v3.0](LICENSE).
