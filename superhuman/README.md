# Superhuman

Riptide's powers as a mod of their own: flight, super strength with its own punches, kicks and abilities, laser eyes,
super jump, fast running and invincibility, with their own menu (Home, or RB + d-pad down) and settings.

**Riptide has all of this built in** (Player > Superhuman). This is for people who want only the powers. With both
installed, Riptide's own runs and this mod waits.

- `main.cpp`: the entry point, the menu, and the wait for Riptide.
- `standins.cpp`: empty answers for the parts of Riptide this mod doesn't have.
- Everything else is Riptide's own source in `../src`, built with `SUPERHUMAN_MOD` defined, so both get every fix.

Build with `build.bat` (Visual Studio 2022, C++ workload); `release.bat` makes the zips. The version is in
`../src/superhuman_version.h`. Credits and licences: `release/THIRD-PARTY.txt`.
