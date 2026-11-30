# asteroid-gw4-aod-offload

The always-on display of a Samsung Galaxy Watch 4 under [AsteroidOS](https://asteroidos.org), drawn by the
sensor hub while the processor sleeps.

- the time in the watch's low power display mode, changed every minute
- no processor wake for it; one wake every ten minutes for the burn-in shift and the time zone
- 12 and 24 hours, sleep and wake like the stock display
- without the hardware or after two failed starts, the usual way is used

## Requirements

- A Samsung Galaxy Watch 4 (SM-R870) with the vendor partition of One UI 6, which has the firmware of the
  display block.
- The kernel from [gw4-kernel-4.19](https://github.com/NoszonyLab/gw4-kernel-4.19), branch `r870-asteroid-bl2`.
- AsteroidOS with a compositor that uses the library, see below.

## Install

Build the package as described below and install it on the watch:

```sh
opkg install aod-offload_*.ipk
```

Set `AOD_OFFLOAD=1` in `/var/lib/environment/compositor/20-device.conf` and restart the launcher.

## Try it

```sh
aod-offload status        # the firmware and what it does
aod-offload start         # arm it: the display shows the time the next time it goes off
aod-offload stop          # take it back
```

## How it works

The display block has its own processor, which blits the digits of the clock from a buffer. The library fills
the buffer and arms the block through `/dev/exynos_lpd` before the display goes into its low power mode; the
kernel starts it there and stops it at the next wake. The launcher loads the library when it is there.

A firmware that reports a fault makes the kernel panic, so only the compositor may use the device. After two
starts without a clean wake the library refuses until it is reset with `aod-offload stop`.

## Build

Add `layer/` to `bblayers.conf` of an AsteroidOS build and run:

```sh
bitbake aod-offload
```

The recipe builds the last commit on `main`. The package is in `tmp/deploy/ipk/`.

`make check` runs the tests on the computer. `tests/vendor-hal.sh` and `tests/firmware.py` compare with
Samsung's HAL and firmware from a firmware image, which are not part of this repository.

## License

GPL-2.0-only, see [`LICENSE.md`](LICENSE.md). Outfit is under the
[SIL Open Font License 1.1](third_party/outfit/OFL.txt).
