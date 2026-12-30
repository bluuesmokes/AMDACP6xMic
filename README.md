# AMDACP6xMic

macOS kext for the internal digital microphone (DMIC) on AMD ACP6x laptops.
The mic is connected to the Audio Co-Processor (`1022:15e2`), not to the HDA
codec, so nothing in stock macOS drives it.

**Working** — exposes **AMD ACP6x Digital Microphone** (2 channels, 48 kHz) to
CoreAudio. Tested on HP 15-fc0018nq (Ryzen 5 7520U, ACP rev `0x6f`), macOS
15.8.5 Sequoia x86_64, OpenCore, SIP enabled.

## Features

- Ported from the Linux `sound/soc/amd/yc/` PDM path: direct register
  programming, no DSP/SOF firmware.
- 32 KB DMA ring (8 × 4K pages via the ACP AXI2AXI ATU), 2 ch / 48 kHz / S32.
- Per-channel DC blocker and input volume control (0–100, max = 3× software gain).
- Self-contained: embeds IOAudioFamily 740.1 (renamed + grafted), so it is
  injected from OpenCore with SIP enabled and needs no Lilu or AppleALC.
- Position/wrap timestamps from a 5 ms timer polling the ACP linear byte counter.

## Requirements

- x86_64 hackintosh with ACP6x audio co-processor (`1022:15e2`), tested on
  ACP revision `0x6f`.
- OpenCore.
- Xcode Command Line Tools to build.

## Build

```sh
git clone --recursive https://github.com/bluuesmokes/AMDACP6xMic.git
cd AMDACP6xMic
./build.tool
```

Output: `build/AMDACP6xMic.kext` and `build/capture_test`.
If you cloned without `--recursive`: `git submodule update --init --recursive`.
Build/test artifacts (`build/`, `*.wav`) are git-ignored.

## Install (OpenCore)

Download the latest `AMDACP6xMic-*.zip` from
[Releases](https://github.com/bluuesmokes/AMDACP6xMic/releases), or build it
from source. Back up your EFI first.

1. Unzip and copy `AMDACP6xMic.kext` to `EFI/OC/Kexts/`.
2. Add the entry in `tools/oc-snippet.plist` to `config.plist` → `Kernel` → `Add`.
3. Reboot. No `csr-active-config` change is needed.

To uninstall, remove the `Kernel > Add` entry and the kext, then reboot.

## Verify

```sh
kmutil showloaded | grep -i AMDACP6x

# device state and diagnostics
ioreg -r -c AMDACP6xAudioDevice -l -w0 | grep -E 'AMDACP6xState|AMDACP6xFamily|ACP|PDM'

# list input devices / record 5 s by name substring
./build/capture_test
./build/capture_test "AMD ACP6x" 5 mic.wav
```

`system_profiler SPAudioDataType` should list **AMD ACP6x Digital Microphone**
with 2 input channels and 48000 Hz. Key IORegistry diagnostics:

| Key | Expected / meaning |
| --- | --- |
| `AMDACP6xState` | `ready` (`waiting-for-ioaudiofamily` while booting) |
| `AMDACP6xFamily` | `macOS IOAudioFamily (grafted)` |
| `ACPPciRevision` | `111` = `0x6f` on the tested laptop |
| `ACPPinConfig` | `10` on the tested laptop |
| `ACPFinalPgfsmStatus` | `0` (ACP powered on) |
| `PDMRingVaAligned` | `1` |
| `PDMEngineState` | `running` while capturing |
| `PDMLastWrap` / `PDMLastFrame` / `PDMLastByteCount` | advance during capture |
| `IOAudioLevelControlValue` | input volume, 0–100 |

`IOLog` messages use the prefix `AMDACP6xMic:`; on the tested machine they did
not appear in `log show`, so use the IORegistry keys above.

## How it works

- Linux ACP6x legacy PDM sequence: PGFSM power-on, reset, CLKMUX, ATU PTE table
  for the 8 ring pages, WOV ring/window setup, PDM clock/gain, PDM enable + DMA
  enable.
- Since macOS 11 `IOAudioFamily` lives only in `SystemKernelExtensions.kc`, so a
  boot-injected kext cannot link it. This kext builds Apple's open-source
  IOAudioFamily 740.1 inside itself with every class renamed, waits for Apple's
  IOAudioFamily to load, reparents its classes onto Apple's (`graft`), then
  publishes the device — same technique as IOAudioHDA.
- The ring is the stream's sample buffer. `getCurrentSampleFrame()` reads the
  linear byte counter relative to the start counter; the timer calls
  `takeTimeStamp` on each 4096-frame wrap; `convertInputSamples()` applies the
  DC blocker and software gain.

## Known limitations

- Fixed 2 ch / 48 kHz / S32 input format (CoreAudio resamples as needed).
- Polled timing (5 ms timer), not interrupt-driven.
- Sleep/wake re-init is implemented but untested (test laptop's S3 is broken).
- PDM hardware gain is fixed at Linux's default (3); volume control is software.
- Only tested on ACP revision `0x6f` (accepts `0x60`, `0x62`, `0x6f`).

## Troubleshooting

- `waiting-for-ioaudiofamily`: Apple's IOAudioFamily is not loaded (check
  `kmutil showloaded | grep IOAudioFamily`).
- `graft refused`: IOAudio* class layout changed.
- `hardware-failed`: ACP power-on/reset failed; inspect the `ACP*` properties.
- No signal: confirm `PDMLastWrap`/`PDMLastFrame` advance and
  `PDMRingVaAligned = 1`. The PTE table holds host physical addresses, so IOMMU
  must be off.

## Credits and license

- ACP6x PDM register sequence/offsets: Linux `sound/soc/amd/yc/`, AMD,
  GPL-2.0-or-later.
- IOAudioFamily 740.1: Apple, APSL 2.0 (git submodule). Embed-and-graft approach:
  [IOAudioHDA](https://github.com/huhucnbiu/IOAudioHDA), chris1111, GPL-3.0.
- Driver sources: GPL-3.0-or-later (see `LICENSE`). An additional permission
  under GPLv3 §7 allows linking with Apple's IOAudioFamily under APSL 2.0, as in
  IOAudioHDA.
