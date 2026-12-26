# Contributing

Only drivers and changes that work on real hardware land here.

## Code

- Kernel C in FreeBSD `style(9)`, C99 or later.
- Shared chip and coexistence logic goes in `core/`, with its headers in
  `include/kwx/`. OS-specific code goes in `adapters/<os>/<module>/`.
- Group hardware code under `vendors/<vendor>/` by chip family or hardware
  block. Use `bluetooth/` for Bluetooth and `coexistence/` for vendor-specific
  coexistence code. Add only the directories the chip needs.
- New files carry an SPDX `BSD-2-Clause` header with your copyright.
- Code ported from a permissively licensed driver (BSD, ISC, MIT) keeps its
  original license header and copyright notices.
- A driver must not claim a device that a working in-tree driver already
  drives, unless it is loaded on purpose.
- Firmware is accepted only with a license that allows redistribution,
  committed next to it under `fw-corpus/`.

## Testing

Each pull request states the hardware it was tested on and the result:
attach, firmware load, scan, association, traffic, unload, and suspend and
resume where the change touches them.  Parsers and state machines that can
run in userland get a test under `tests/`.

Pull requests are tested again on the project's own hardware before they
are merged.  A change for hardware the project does not have waits until
it can be tested.

The whole tree must build without warnings:

```sh
make
make -C tests
```

## Commits

One logical change per commit, with a FreeBSD-style subject:

```
mthm: handle beacon loss during a rescan
```

The body says what changed and why.
