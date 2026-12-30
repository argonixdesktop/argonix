# Working on Argonix

Bug reports, ideas and code are welcome.

## Changing the desktop

1. Build once, see [the build guide](docs/BUILD.md).
2. Change the code: `src/` has the desktop, its frameworks and the compositor, `linux/` what Linux needs beside them, `linux/rust` the programs in Rust.
3. Run `scripts/build.sh` and `scripts/stage.sh`.
4. Try it: `scripts/nested.sh` runs the desktop in a window, `tests/vm/run.py` in a virtual machine, neither touches your system.
5. Send your commits in a pull request.

## House rules

- Apps are Objective-C, the compositor and small helpers are C. Things stay light: old computers count.
- What runs as root or reads what strangers send is Rust, in `linux/rust`: `scripts/rust.sh test` tests it, `tests/vm/rust/run.sh OUTDIR` tries it as root in virtual machines. Each new crate needs a good reason. Python is on its way out, please add none.
- Code for Linux goes under `linux/` or inside `#ifdef __linux__`.
- No code or artwork that belongs to Apple. Licence headers stay.
- Say what you tried and saw working. Do not present anything unfinished as a feature.
- Inside, files and programs are still called `argon`. The product is Argonix.
