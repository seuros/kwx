# mthm

MediaTek MT7925 Wi-Fi (`mthm`, PCIe `14c3:7925`, `14c3:0717`) and
Bluetooth (`mthm_bt`, USB `0e8d:7925`, `0e8d:8c37`).

Station mode on 2.4 and 5 GHz (HT20), firmware scan offload, WPA2 with
software or hardware (`hw.mthm.hwcrypto=1`) CCMP.  `mthm_bt` downloads the
Bluetooth firmware and hands the controller to `ng_ubt(4)`.  Both report
to the shared coexistence machine; `sysctl dev.mthm.0.coex_state` shows
its view.

## Source layout

- `mt792x/` handles the Wi-Fi MAC, firmware, MCU commands, and packet I/O.
- `bluetooth/` handles the Bluetooth firmware format and download protocol.
- `coexistence/` connects both functions to the [shared chip object](../../core/chip/).

The FreeBSD adapters live in [`mthm/`](../../adapters/freebsd/mthm/) (PCI and
net80211) and [`mthm_bt/`](../../adapters/freebsd/mthm_bt/) (USB).

## FreeBSD

Build and install from the top of the tree (see the main
[README](../../README.md)).

In `/boot/loader.conf`, enable the functions you use:

```
mthm_load="YES"
mthm_bt_load="YES"
```

Either driver loads the firmware module (`mtfm7925fw`) and `kwx_chip`
as dependencies.

Stock `ng_ubt(4)` matches the MT7925 Bluetooth function as a generic
Bluetooth device, but cannot download its firmware.  `mthm_bt` outranks
it when both are loaded, so load `mthm_bt` from `loader.conf` and keep
devmatch from loading `ng_ubt` on its own, in `/etc/rc.conf`:

```
devmatch_blocklist="ng_ubt"
```

If `ng_ubt` already holds the device:

```sh
devctl detach ubt0
usbconfig -d ugenX.Y reset
```

See `mthm(4)`.
