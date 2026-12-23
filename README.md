<p align="center">
  <img src="docs/banner.svg" alt="RedrixSOFAudio — macOS SOF audio driver for the HP Elite Dragonfly Chromebook (Redrix)" width="760">
</p>

# RedrixSOFAudio

> **⬇️ Download (prebuilt):** [**Releases → latest**](https://github.com/Bantryred/RedrixSOFAudio/releases/latest)
> — `RedrixSOFAudio-1.1.5.zip` with `RedrixSOFAudio.kext`, `RedrixSOFAudioPlugin.driver` and `install.sh`.
> Building from source below works too.

A macOS audio driver for the **HP Elite Dragonfly Chromebook** (codename
*Redrix*, Intel Alder Lake) running as a Hackintosh. It is a port of
[CmlSOFAudio](https://github.com/DexterSLamb/CmlSOFAudio) (HP C1030, Comet Lake)
to Alder Lake: it drives the machine's Intel **SOF** (Sound Open Firmware)
audio DSP and its codecs directly — there is no vendor macOS driver for this
hardware, so the register and SOF IPC sequences are ported from the open-source
Linux SOF stack.

> ⚠️ **Experimental / community project.** This is an unofficial driver for
> unofficial (Hackintosh) macOS installs. It is not affiliated with Apple, Intel,
> HP, or the SOF project. Use at your own risk.

## Port status (Alder Lake / Redrix)

Code complete for the first bring-up, pending the first boot on the Redrix
(see the workspace `PORT-PLAN.md`, phases 1-5):

- [x] Alder Lake PCI ids (`8086:51c8` audio, LPSS I2C0 `8086:51e8`)
- [x] `sof-adl.ri` firmware embedded (community build, ABI 3.22.1, version 2:2:0-57864)
- [x] IPC3 topology + DAI-config rebuilt from the kernel wire structs
      (`SofIpc.hpp`, 216-byte `sof_ipc_dai_config`, union at offset 52)
- [x] **RT5682S** codec init + jack detect (the C1030 used the older RT5682)
- [x] **4x MAX98390** smart speaker amps over I2C (SSP1, 4-slot TDM, 32 bit)
- [x] speaker / headphone pipeline selection + jack hot-swap + soft-mute
- [x] DMIC capture (4ch S32)
- [x] host-side tests: `make -C tests/host` (struct layout + codec tables + kext syntax)

## Target hardware

| Path | Codec / device | Interface | SOF pipeline |
|------|----------------|-----------|--------------|
| Speaker | 4x MAX98390 smart amps (`0x3A/0x3B/0x38/0x39`) | SSP1, 4-slot TDM 32-bit | 1 |
| Headphone | Realtek RT5682S (`0x1A`) | SSP0 (I2S, 24-bit) | 2 |
| Microphone | DMIC array | PDM | 3 |
| DSP | Intel SOF (Alder Lake), IPC3 | HDA BAR0 / BAR4 | — |

## Architecture

Two components, mirroring how CoreAudio expects a driver to be layered:

- **`kext/`** — `RedrixSOFAudio.kext`, a kernel driver (IOKit/IOService). Boots the
  SOF DSP, loads the firmware, sets up the HDA DMA + SOF IPC pipelines, and does
  the I²C codec initialization (RT5682S + 4x MAX98390). The SOF firmware is
  embedded into the kext binary at build time. Shared, host-testable headers:
  `SofIpc.hpp` (IPC3 wire structs) and `RedrixCodecs.hpp` (register tables).
- **`plugin/`** — `RedrixSOFAudioPlugin.driver`, a CoreAudio **AudioServerPlugIn**
  (HAL plugin, user space) derived from Apple's *NullAudio* sample. It exposes the
  device to CoreAudio and talks to the kext over an `IOUserClient` + shared memory.

## Requirements

- A working OpenCore Hackintosh on an HP Elite Dragonfly Chromebook (Redrix).
- macOS 14 or newer (deployment target 14.0; developed against macOS 26.7.3).
- Xcode Command Line Tools (to build). The Makefiles cross-compile from Apple
  Silicon to `x86_64` out of the box.

## Build

```sh
make -C kext        # -> kext/RedrixSOFAudio.kext
make -C plugin      # -> plugin/RedrixSOFAudioPlugin.driver
```

## Tests (no macOS SDK needed)

```sh
make -C tests/host       # IPC struct/offset checks + codec tables + kext syntax check
sh tests/host/syntax-check.sh
```
`tests/host` compiles `kext/RedrixSOFAudio/SofIpc.hpp` / `RedrixCodecs.hpp` on the
host, asserts the SOF IPC3 struct sizes and field offsets (216-byte
`sof_ipc_dai_config`, union @ 52, `mclk_rate` @ union+8, ...) and syntax-checks
the kext `.cpp` against a minimal IOKit stub.

Prebuilt binaries are attached to each GitHub **Release**.

## Install

**Easy path — `install.sh`** (from a release zip, or after `make`):

```sh
sudo ./install.sh
```

It installs the HAL plugin, mounts your EFI partition and copies `RedrixSOFAudio.kext`
into `EFI/OC/Kexts/`, and restarts `coreaudiod`. It does **not** edit `config.plist`
— add the kext under `Kernel → Add` yourself, then reboot.

**Manual:**

1. **Kext** — copy `RedrixSOFAudio.kext` to `EFI/OC/Kexts/`, add it under
   `Kernel → Add` in `config.plist`, reboot.
2. **HAL plugin** — `sudo cp -R plugin/RedrixSOFAudioPlugin.driver /Library/Audio/Plug-Ins/HAL/`
   then `sudo launchctl kickstart -kp system/com.apple.audio.coreaudiod`
   (or `make -C plugin install`).

> **Signing note.** The binaries are **not code-signed**. Loading an unsigned kext
> requires the usual Hackintosh kernel-integrity settings (OpenCore already relaxes
> these); the HAL plugin loads under a normal macOS with no extra steps once
> `coreaudiod` is restarted. If macOS refuses to load either binary, verify your
> SIP / `csrutil` configuration.

## Uninstall

```sh
sudo rm -rf /Library/Audio/Plug-Ins/HAL/RedrixSOFAudioPlugin.driver
sudo launchctl kickstart -kp system/com.apple.audio.coreaudiod
# remove RedrixSOFAudio.kext from EFI/OC/Kexts and your config.plist
```

## How it was built

There was no reference macOS driver, so the approach was: get audio fully working
on Linux first (SOF + ALSA UCM) as ground truth, capture the codec register state
and the SOF IPC/topology traffic while audio was actually playing, then port that
register-for-register into an IOKit kext + CoreAudio HAL plugin. Comments in the
source cite the exact upstream Linux register values and sequences they came from.

## Credits

- **Sound Open Firmware (SOF)** — the DSP firmware (`sof-adl.ri`), © Intel, BSD-3-Clause.
- **Apple** — the HAL plugin derives from Apple's *NullAudio* AudioServerPlugIn sample.
- The Linux kernel SOF and codec drivers, used as the authoritative reference for
  register values and the SOF IPC wire format.

## License

- Original project code: **BSD-3-Clause** (see [`LICENSE`](LICENSE)).
- `plugin/RedrixSOFAudioPlugin.c`: Apple sample-code license (header in the file).
- `kext/RedrixSOFAudio/Firmware/sof-adl.ri`: BSD-3-Clause (see [`docs/sof-firmware-licence.txt`](docs/sof-firmware-licence.txt)).

See [`NOTICE`](NOTICE) for full attributions.
