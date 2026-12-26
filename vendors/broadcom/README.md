# bcht

Broadcom BCM4331 SoftMAC (D11 rev 29, HT-PHY, radio 2059).

Station, IBSS, 802.11s mesh and hostap; 2.4 and 5 GHz station, 20 MHz;
per-peer rate control; SECI Bluetooth coexistence; suspend/resume.

## Source layout

- `softmac/d11/` contains the Wi-Fi MAC and packet I/O.
- `softmac/phy/ht/` contains the HT PHY and firmware tables.
- `coexistence/` handles SECI Bluetooth coexistence. `bcht` does not provide a
  separate Bluetooth driver.

The FreeBSD bhnd and net80211 adapters live in
[`adapters/freebsd/bcht/`](../../adapters/freebsd/bcht/).

## FreeBSD

Build and install from the top of the tree (see the main
[README](../../README.md)).

The microcode is not redistributable.  As root, extract it from your own macOS
`AirPortBrcm4331.kext`.  `bcm4331fw` writes the four images to `/boot/firmware`,
where FreeBSD looks for them:

```sh
bcm4331fw /path/to/AirPortBrcm4331.kext/Contents/MacOS/AirPortBrcm4331
kldload bcht
```

If upgrading from a three-file installation, rerun the updated `bcm4331fw`
before loading the new driver or rebooting. It now requires `bcm4331_htphy`.

To load `bcht` at boot, add one line to `/boot/loader.conf`:

```
bcht_load="YES"
```

The driver requests the firmware when the first `wlan` interface is created.
No firmware preload entries are needed.
