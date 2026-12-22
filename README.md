# VitaWarm

**VitaWarm** is a lightweight, hook-free **`*KERNEL`** taiHEN plugin for the PS Vita. It applies an f.lux-style warm color filter (about **2700 K**) by writing the green and blue gain registers of the hardware **IFTU** display controller's color matrix on both display planes. It uses **no taiHEN hooks**, does no per-frame work (so there is no frame-rate cost while it runs), and does not hook the LCD brightness path.

> [!WARNING]
> **Hardware and firmware compatibility**
>
> VitaWarm has **only been tested on a PS Vita 2000 (Slim, LCD) running firmware 3.65 HENkaku/Ensō (version-spoofed to 3.74)**.
>
> It has **not** been tested on the PS Vita 1000 (OLED), the PlayStation TV, or any other firmware version. This is a kernel plugin that writes display-controller registers directly. **Use it at your own risk.**

---

## Features

- Warm preset of about **2700 K** when enabled; the screen goes back to neutral when disabled.
- **Starts OFF** after every boot. Nothing changes on screen until you press the hotkey.
- Toggle with **Select + L + R** (Select and both shoulder triggers).
- No taiHEN hooks and no function patching.
- Writes only two registers per plane: the green gain and the blue gain. The red gain is never written.
- Checks the display state before every write and waits for vblank.
- While enabled, it checks the registers once a second and re-applies the tint if the system has reset them.

## Controls

| Action | Buttons |
| --- | --- |
| Turn the warm filter **ON** / **OFF** | Hold **Select**, then press **L** and **R** together (the two shoulder triggers) |

The hotkey is read with `ksceCtrlPeekBufferPositive` and matches the mask `SCE_CTRL_SELECT | SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER`. It means the **L and R shoulder triggers**, not the D-pad. The plugin checks the buttons every **100 ms** and toggles once per press, so holding the combo does not toggle it again and again.

- **ON:** green gain = `0x190`, blue gain = `0x0E6` on Plane A and Plane B (about 2700 K).
- **OFF:** green and blue gains go back to `0x200` (neutral). A register is restored only if it still holds VitaWarm's value, so a value the system set itself is left alone.
- If the plugin is stopped or unloaded while it is on, it restores neutral first.

## How it works: IFTU Plane A and Plane B registers

The IFTU is the Vita's display/image controller. It has a color-conversion (color matrix) stage for each display plane. VitaWarm maps these physical pages as kernel I/O memory:

| Page | Physical address | Used for |
| --- | --- | --- |
| Display reset/clock block | `0xE3101000` | Read-only check (`+0x80` bits 0–2 must be 0) |
| Display gate block | `0xE3102000` | Read-only check (`+0x80` low 4 bits must be non-zero) |
| **IFTU Plane A** | **`0xE5020000`** | Color matrix for plane A |
| **IFTU Plane B** | **`0xE5021000`** | Color matrix for plane B |
| IFTU control | `0xE5022000` | Read-only check (`+0x00` bit 0 must be set) |

Each plane holds a 3×3 color matrix. The three **diagonal** entries are the red, green and blue gains. The six **off-diagonal** entries mix channels and are normally 0.

```text
                 IFTU color matrix, one plane (offsets from the plane base)
        ┌────────────────────────────────────────────────────────────────────┐
        │  +0x100  plane/CSC enable flag  (must read 1 before any write)     │
        ├───────────────────┬───────────────────┬────────────────────────────┤
        │                   │  from R in        │  from G in   │  from B in   │
        ├───────────────────┼───────────────────┼──────────────┼──────────────┤
        │  to R out         │  +0x138  R gain   │  +0x13C      │  +0x140      │
        │  to G out         │  +0x144           │  +0x148  G   │  +0x14C      │
        │  to B out         │  +0x150           │  +0x154      │  +0x158  B   │
        └───────────────────┴───────────────────┴──────────────┴──────────────┘

  Plane A base 0xE5020000                      Plane B base 0xE5021000
  +-------------------------------+            +-------------------------------+
  | +0x138  R gain   0x200  [keep]|            | +0x138  R gain   0x200  [keep]|
  | +0x148  G gain   0x190  [WRT] |            | +0x148  G gain   0x190  [WRT] |
  | +0x158  B gain   0x0E6  [WRT] |            | +0x158  B gain   0x0E6  [WRT] |
  | +0x13C +0x140 +0x144          |            | +0x13C +0x140 +0x144          |
  | +0x14C +0x150 +0x154  (off-   |            | +0x14C +0x150 +0x154  (off-   |
  |   diagonal, read-only check)  |            |   diagonal, read-only check)  |
  +-------------------------------+            +-------------------------------+
        [WRT]  = written by VitaWarm when toggled ON (warm) and OFF (restore 0x200)
        [keep] = never written by VitaWarm (red stays at 100%)
```

### Register table

| Plane | Address | Offset | Entry | Neutral (identity) | VitaWarm ON (~2700 K) | Written by VitaWarm? |
| --- | --- | --- | --- | --- | --- | --- |
| A | `0xE5020138` | `+0x138` | Red gain (diagonal) | `0x200` | `0x200` (unchanged) | No, never written |
| A | `0xE5020148` | `+0x148` | **Green gain (diagonal)** | `0x200` | **`0x190`** | **Yes** |
| A | `0xE5020158` | `+0x158` | **Blue gain (diagonal)** | `0x200` | **`0x0E6`** | **Yes** |
| A | `0xE5020000` + `0x13C, 0x140, 0x144, 0x14C, 0x150, 0x154` | off-diagonal | Channel mixing | `0x000` | unchanged | No, read only (must be 0) |
| A | `0xE5020100` | `+0x100` | Plane enable flag | `1` | unchanged | No, read only (must be 1) |
| B | `0xE5021138` | `+0x138` | Red gain (diagonal) | `0x200` | `0x200` (unchanged) | No, never written |
| B | `0xE5021148` | `+0x148` | **Green gain (diagonal)** | `0x200` | **`0x190`** | **Yes** |
| B | `0xE5021158` | `+0x158` | **Blue gain (diagonal)** | `0x200` | **`0x0E6`** | **Yes** |
| B | `0xE5021000` + `0x13C, 0x140, 0x144, 0x14C, 0x150, 0x154` | off-diagonal | Channel mixing | `0x000` | unchanged | No, read only (must be 0) |
| B | `0xE5021100` | `+0x100` | Plane enable flag | `1` | unchanged | No, read only (must be 1) |

### Gain math

The gains are fixed-point numbers with 9 fractional bits, so **`0x200` (512) = 1.00 = 100%** (neutral).

| Channel | Register value | Fraction of 0x200 | Approx. output |
| --- | --- | --- | --- |
| Red | `0x200` | 512 / 512 | 100% (not written) |
| Green | `0x190` | 400 / 512 | about 78% |
| Blue | `0x0E6` | 230 / 512 | about 45% |

Cutting green a little and blue a lot, while leaving red at full strength, gives the warm amber look of a ~2700 K white point.

### Safety checks before writing

Before it writes a plane, VitaWarm checks all of the following. If any check fails, it skips the write:

1. `ksceDisplayGetPrimaryHead() == 0` (the handheld display is the active one).
2. `0xE3101000 + 0x80` bits 0–2 are clear, and `0xE3102000 + 0x80` bits 0–3 are not all clear (the display block is powered and not in reset).
3. `0xE5022000 + 0x00` bit 0 is set.
4. The plane's `+0x100` equals 1, and its six off-diagonal entries are 0 (low 12 bits).
5. It waits for vblank (`ksceDisplayWaitVblankStart`) before the store.

The write helpers accept only the values `0x190`, `0x0E6` and `0x200`, and write only offsets `+0x148` and `+0x158`. The mapping helper accepts only the five pages listed above. Reads refuse the offsets `0x40`, `0x54`, `0x58` and `0x90`.

## Log file

VitaWarm appends short text lines to `ux0:data/VitaWarm/vitawarm_v1_beta.txt`: `ON` / `OFF` on each toggle, `ERR <code>` when a mapping or write fails, and `REAPPLY ...` when it re-applies the tint after the registers were reset. If the folder `ux0:data/VitaWarm/` does not exist, logging is silently skipped and the plugin still works. This log is the plugin's only disk write.

## Installation

1. Copy `VitaWarm.skprx` to `ur0:tai/VitaWarm.skprx` with VitaShell.
2. Open `ur0:tai/config.txt` and add this line under the `*KERNEL` section:

   ```text
   *KERNEL
   ur0:tai/VitaWarm.skprx
   ```

3. Save the file and reboot.

The filter starts **OFF**. Press **Select + L + R** to turn it on, and press it again to turn it off.

## Safe removal and recovery

- **If the console does not boot normally:** hold **L** while powering on. taiHEN then skips all plugins for that boot. After that, open VitaShell and remove the VitaWarm line from `ur0:tai/config.txt`.
- **To uninstall:** delete the `ur0:tai/VitaWarm.skprx` line from `ur0:tai/config.txt`, delete the file, and reboot.
- The tint lives only in display registers. A reboot always returns the screen to neutral.

## Building from source

You need [VitaSDK](https://vitasdk.org/) with `VITASDK` set and on `PATH`.

```sh
mkdir build && cd build
cmake ..
make
```

This produces `build/VitaWarm.skprx`.

| File | Purpose |
| --- | --- |
| `src/vitawarm_v1_beta.c` | Kernel plugin source (Stage 4) |
| `iftu/exports.yml` | Module exports (module name `VitaWarm`) |
| `CMakeLists.txt` | VitaSDK build |

## License

MIT. See [LICENSE](LICENSE).

## How VitaWarm was built (reverse engineering the display)

VitaWarm was built from scratch with a strict rule: **change only one variable per test build**, prove it safely in a normal test app first, and never ship guesswork to the kernel.

### Prior art and why we chose the IFTU color matrix

Before writing any code, we studied existing PS Vita display plugins and ruled out riskier or heavier paths:

- **CPU framebuffer overlays** were too slow for real-time gameplay.
- **User-mode GPU frame tinting** glitched under heavy GPU load.
- **`sceLcdSetDisplayColorSpaceMode`** crashed the console.
- **`devnoname120/vitabright`** adjusts the LCD backlight PWM table (`SceLcd` I2C brightness) and never touches the IFTU display controller, meaning it solves brightness rather than color temperature — and won't conflict with VitaWarm's register writes.
- **`VitaBrightEX`** does touch the IFTU, and **`originalflava/vitaflux`** is another community project tackling warm tinting on Vita. Rather than forking an existing plugin or layering taiHEN hooks, we chose to build a minimal, hook-free plugin from the ground up so every register write could be verified directly on hardware.

### Step-by-step hardware reverse engineering

All probing and verification were done on a **PS Vita 2000 (Slim, LCD)** running **3.65 HENkaku/Ensō (spoofing 3.74)** across four incremental stages:

1. **Stage 0 — Read-only IFTU probes (no writes):** Mapped the IFTU physical pages read-only first to observe what the system already does. This confirmed the hardware color-conversion matrix was already enabled (`+0x100 == 1`), configured to neutral identity (`0x200` on the three diagonals, `0x000` on all six off-diagonals) with full-range limits, and not overwritten by firmware during normal polling.
2. **Stage 1 — Single-register write proof (`+0x158`):** Changed only one register (`+0x158`) from `0x200` to `0x1B3` (about 85% gain), verified it held across 0, +1, and +60 vblanks, and restored it cleanly to `0x200`. Seeing a warm orange tint on Plane A proved two things at once: the diagonal channel order is **Red (`+0x138`), Green (`+0x148`), Blue (`+0x158`)**, and **Plane A (`0xE5020000`)** carries the foreground app framebuffer.
3. **Stage 2 — 30-second persistence and discovering Plane B:** Held Plane A `+0x158 = 0x1B3` for 30 seconds while switching through the PS/Home screen, Control Panel, brightness slider, and lock screen. It held with zero OS resets and zero crashes — and revealed that the Home screen, Control Panel, and lock screen stayed untinted when only Plane A was written. That proved **Plane A is the app/game layer** and **Plane B (`0xE5021000`) is the system UI layer**, so both planes must be written for a system-wide filter.
4. **Stage 3 — Isolating every channel, then tuning about 2700 K:** Tested each diagonal gain (`+0x138` Red, `+0x148` Green, `+0x158` Blue) one at a time on both Plane A and Plane B for 30 seconds each with clean restores to `0x200`. Once every channel was proven on both planes, we combined Green (`0x190`, about 78%) and Blue (`0x0E6`, about 45%) while leaving Red untouched at `0x200` to produce a clean **about 2700 K** warm tint across both games and system UI.
5. **Stage 4 — Standalone hook-free `*KERNEL` plugin:** Moved only the proven writes into `VitaWarm.skprx` with zero taiHEN hooks, a 100 ms `ksceCtrlPeekBufferPositive` polling thread for **Select + L + R**, vblank-synchronized writes, pre-write hardware state checks, and a 1-second reapply check if the system ever resets the registers.
