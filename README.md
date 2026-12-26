# KWX: Kernel Wireless eXtension

Wireless drivers for FreeBSD on native net80211, built on a shared chip
and coexistence framework.

## Why a framework

A combo chip carries Wi-Fi and Bluetooth on one die and one antenna.  The
usual answer is two unrelated drivers, one per function, that know nothing
of each other and fight over the radio.  In KWX the chip is one object: its
Wi-Fi and Bluetooth functions register with it, and one coexistence state
machine in `kwx_chip` decides who is on the air.

Everything that is not specific to a chip (its lifetime, the state
machines, coexistence) is written once in the framework.  A driver carries
only its hardware.  The framework is designed to host every FreeBSD
wireless driver that way.

The framework is OS agnostic: it reaches the operating system only through
a small port interface, so the same chip and coexistence code is built for
FreeBSD, DragonFly BSD and Meridian (UEFI).  FreeBSD is the supported
target today.  A driver lands here once it has passed on hardware and
every fix it needs in the operating system is upstream; no driver patches
or replaces any part of the operating system.

New to Wi-Fi?  [The Air Is a Bus](docs/wifi.md) explains the medium, the
frames, the join, and why one chip needs one coexistence machine.

## Results

Measured against [ananas](https://github.com/seuros/ananas), the project's
reference access point, and against commercial access points.

| Driver | Test | Result |
|---|---|---|
| bcht | 600 pings with Bluetooth busy | 0.0-0.2 % loss with coexistence, 5.0 % without |
| mthm | WPA2, 600 pings, 2.4 and 5 GHz | 0.0 % loss |
| mthm | WPA2, 1000 pings, 5 GHz, commercial AP | 0.0 % loss |
| mthm | Wi-Fi and Bluetooth both on 2.4 GHz, 10 minutes | Wi-Fi 600/600, Bluetooth `l2ping` 600/600 |

## Drivers

| Driver | Hardware | Bus | Install |
|---|---|---|---|
| bcht | Broadcom BCM4331 (D11 rev 29, HT-PHY, radio 2059) | bhnd(4) | [Broadcom](vendors/broadcom/README.md) |
| mthm, mthm_bt | MediaTek MT7925 Wi-Fi and Bluetooth | pci(4), usb(4) | [MediaTek](vendors/mediatek/README.md) |

`kwx_chip.ko` holds the chip object and the coexistence state machine.
Drivers that use it load it as a dependency.

## Source layout

- [include/kwx/](include/kwx/) holds the shared headers; [core/](core/) implements chip lifetime and coexistence.
- [vendors/](vendors/) groups hardware code by vendor and chip family.
- [adapters/freebsd/](adapters/freebsd/) contains bus and net80211 glue, driver module builds, and manual pages.
- [fw-corpus/](fw-corpus/) holds the redistributable firmware and its license. [kwx/fw/](kwx/fw/) builds the firmware module.

## Status

The framework published here is not complete.  Where a driver needs a fix
in the base system (net80211, bhnd, the bus code), that fix is sent
upstream to FreeBSD instead of shipping a patched kernel as a requirement.
Parts of the framework that depend on such fixes land here once the fix is
in the base system.

## Building

Clone with `--recurse-submodules`, or run `git submodule update --init`.
Building on FreeBSD needs a 16-CURRENT source tree in `/usr/src`, or
`SYSDIR=`.

```sh
make
make install
```

## Tests

```sh
make -C tests
tests/bcht/test_tables
tests/kwx/test_chip
tests/mthm/test_rxd
tests/mthm/test_txd
tests/mthm/test_bt fw-corpus/wifi/mediatek/mt76/mt7925/BT_RAM_CODE_MT7925_1_1_hdr.bin
```

To run the Broadcom table parser and the MediaTek RX, TX, and Bluetooth
tests with [Fil-C](https://fil-c.org/), put its Linux `filcc` on your
`PATH` (or set `FILCC` to its absolute path) and run:

```sh
sh tests/filc/run.sh
```

These are userspace tests; they need no radio, kernel build, or loader
configuration. The normal FreeBSD build does not depend on Fil-C.

## License

BSD-2-Clause, except where a file states otherwise.  See `LICENSE`.
