# TASK-012 – Stock Firmware Acquisition and Offline Bootloader Analysis

- **Task ID:** TASK-012
- **Role:** Hermes Agent (acquisition attempt, offline analysis, documentation)
- **Supervisor:** ChatGPT (architecture, review)
- **Date:** 2026-12-16 (CET)
- **Device (not touched):** Samsung YP-G70 international 8 GB, `GINGERBREAD.XXKPL`, CSC `SER`
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/firmware-analysis` (from `feature/bootloader-research`, **not merged**)
- **Report commit:** `b6617b8` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

**Constraints honoured:** no connection to the device, no partition read, no reboot,
no flashing, no package installation, no system or PLC interaction, no execution
of any downloaded binary. Firmware and all extracted proprietary material stayed
**outside the repository**, in `~/ypg70-firmware/`; nothing proprietary was
redistributed, and no bypass or exploit payload was developed.

## 1. Objective

Obtain the stock firmware for this exact build (XXKPL, SER preferred), record its
provenance and hashes, and do an offline static analysis of the bootloader
components for evidence of alternate SD/USB kernel loading and service modes.

## 2. Acquisition: what was attempted and what happened

| Source | URL | Result |
|---|---|---|
| SamMobile, XXKPL / XEF | `sammobile.com/samsung/galaxy-player-50/firmware/YP-G70/XEF/download/G70XXKPL/4360/` | **HTTP 403** (Akamai) to this host; SamMobile downloads require an account — **credentials/payment not used, per task** |
| SamMobile, SER index | `…/firmware/YP-G70/SER/` | **HTTP 403** |
| SamMobile listing (metadata only) | `…/samsung/galaxy-player-50/firmware/` | readable; confirms the SKU list but no SER+XXKPL entry surfaced in the public search index |
| SamMobile metadata via search index | XET `…/G70XXKPL/4485`, XEF `…/G70XXKPL/4360` | **metadata confirmed**: XXKPL = Android 2.3.6, built 26 Apr 2012, changelist 1105219 — matches this device's `ro.build.date`/incremental |
| `samsung-firmware.org` | `samsung-firmware.org/model/YP-G70/` | connection failed (HTTP 000) |
| `samfrew.com` | `samfrew.com/model/YP-G70/` | HTTP 200 but a JS shell (214 KB HTML, zero firmware records in the HTML) |
| `sfirmware.com` | `sfirmware.com/model/YP-G70/` | HTTP 404 |
| `samdownloads.com` | — | connection failed |
| Samsung FOTA version endpoint | `fota-cloud-dn.ospserver.net/firmware/{SER,XEF,XET}/YP-G70/version.xml` | **Access Denied** (Akamai) for all three CSC |
| archive.org | advancedsearch for `YP-G70` | only user manuals, no firmware |
| firmwareos.com | `firmwareos.com/samsung-yp-g70` | page lists download buttons; the only external artefacts are an AndroidFileHost `fid`, two Google Drive links and an Odin download site — no direct package |
| AndroidFileHost (the actual file behind that page) | `androidfilehost.com/?fid=746010030569948358` | page metadata: **`Samsung_YP-G70_(G70ZCKPA_G70ZCKPA_v2.3.6)_by_(FirmwareOS.com).zip`, 180.9 MB, uploader "Shohag Malik"**; the download itself returns an HTML interstitial, not the archive |

**Blocker, stated plainly:** the exact **XXKPL + SER** package is not obtainable
from this host without an account, and no anonymous mirror reachable today serves
any YP-G70 package directly. **No firmware was downloaded**, so there is nothing
to hash and no Samsung bootloader binary was analysed in this task.

What this does *not* mean: it is not evidence that the package does not exist.
XXKPL is documented for at least XET and XEF with this unit's exact build date and
changelist, so the build is real and archived commercially; only anonymous access
is absent.

## 3. Variants: what was *seen* versus what is *wanted*

| Item | Build / CSC | Variant | Status |
|---|---|---|---|
| Target | `G70XXKPL` / `SER` (also XET, XEF) | international | **not obtained** |
| Seen on AndroidFileHost | `G70ZCKPA` | **US (ZC)**, re-uploaded by an aggregator | **not downloaded**, and **not substitutable** |
| Seen in listings only | `G70XXKPE` (XEO/NEE/XEE), `G70XXKPF` (XAX/XBZ), `G70DXKP6` (XTC), `G70XEKP7` (XER) | mixed regions | metadata only |

`G70ZCKPA` is a US-variant build and cannot stand in for XXKPL/SER: different CSC,
different default locale/keyboard, and — decisively — a bootloader image from the
wrong variant is exactly what the TASK-008/011 research identifies as a reliable
route to a dead device. **No interchangeability is assumed anywhere in this
report.**

## 4. Authenticity and integrity: what could and could not be established

| Question | Answer |
|---|---|
| Samsung-published per-file hashes | **Do not exist publicly.** Samsung ships no manifest for a 2012 media player |
| What a `.tar.md5` proves | an MD5 of the tar — a **corruption** check that anyone can recompute; not authenticity |
| What proves Samsung origin | the `release-keys` signature inside the images, verified **by the device** at flash time — not by anything we can run offline without the vendor's key material |
| Aggregator re-uploads | provenance is the uploader only; `FirmwareOS.com` → AFH uploader "Shohag Malik" is not Samsung, not SamMobile |
| What we could have done if a package had arrived | hash it (SHA-256), verify the `.tar.md5` trailer against the tar, `unzip -t` for archive CRC, inventory components — all *structural*, never authenticity |

## 5. Offline analysis actually performed (public, non-proprietary artefacts)

With the firmware unavailable, the analysis switched to the **closest legitimate
public artefacts**: Samsung's own S5PC110 User Manual (the primary document this
project had been citing only through summaries) and a public dump/disassembly of
the on-chip iROM. All three live in `~/ypg70-firmware/`, outside the repo.

| Artefact | Source | Size | SHA-256 |
|---|---|---|---|
| `S5PC110_EVT1_UM10.pdf` (S5PC110 user manual) | `github.com/OSLL/boots/S5PC110` | 32 136 209 B | `9732686bbd280e73c4333afe59d9190c223d258430e6731614f94e7c587cdcf7` |
| `S5PC110 - irom.dump` (64 KB ROM image) | same | 65 536 B | `6f710c03312fc6563713eeb8aa416b16de23014fb26254e6b7f69cb71ece1b74` |
| `S5PC110 - irom.dis` (disassembly) | same | 765 973 B | `ed8f005a21f234e9249b546dcde17597b95f8973b575d8b57e523736e8cf46a1` |

Text extraction: `pdftotext -q S5PC110_EVT1_UM10.pdf um.txt` → 3 198 535 B
(sha256 prefix `c43525734ced97eb`).

### 5.1 Primary text: what the ROM does (UM §6.1–6.2.5)

Quoted from the extracted manual text:

> "The iROM loads the first boot loader image from a specific booting device to
> internal **96KB SRAM**. The booting device is selected by **Operating Mode (OM)
> pins**."

> "**NOTE: USB booting is provided for system debugging and flash reprogramming,
> not for normal booting.** Hence, it is selected by toggling **OM[5:4] pin to
> "2'b10"** without considering other OM pin values."

> "The first boot loader loads the second boot loader then may check the
> integrity of the second boot loader according the secure boot key values."
> "The second boot loader initializes system clock, UART, and DRAM controller …
> it loads OS image from the booting device to DRAM."

> §6.2.5: "…the iROM code … 1. Checks the integrity of RSA public key using
> E-fuse RSA key hash value. 2. Loads the first boot loader to iRAM. 3. Checks the
> integrity of first boot loader using trusted RSA public key." — then BL1
> verifies BL2, BL2 verifies the OS image.

Pin-mux capability (chapter 2, GPG0-3):

> "4xMMC channel (**Channel 0 and 2 support 4-bit and 8-bit modes, but channel 1
> and 3 support only 4-bit mode**)"

That last line independently corroborates this board's wiring: the microSD sits on
channel 2 (8-bit capable), the BCM4329 SDIO on channel 3 (4-bit only) — exactly
the 4-bit link an SDIO Wi-Fi part uses.

### 5.2 The ROM's own error strings (from the 64 KB dump)

`strings -n 5` over the iROM image yields 33 strings, among them:

```
Insert an OTG cable into the connector!
OM setting Error
NO Boot Image
SD Init Error
SD checksum Error
Secure Fail Error
Enumeration TimeOut Error
Non Device Mode Error
No input Clock Error
Nor Check Sum Error
Nand RnB Detect Error
Nand ECC Error
OND Check Sum Error
eSSD Init Error
eSSD Check Sum Error
Uart negotiation Error
Uart Check Sum Error
Uart Data Length Over
```

Read as evidence of capability:

- **SD boot code exists in silicon**: `SD Init Error`, `SD checksum Error`.
- **USB enumeration exists**: `Insert an OTG cable…`, `Enumeration TimeOut Error`,
  `Non Device Mode Error`.
- **The integrity step is real and fatal**: `Secure Fail Error`.
- **"NO Boot Image"** is the terminal state when the selected device yields nothing
  — the string behind the fallback behaviour described in the iROM application
  note.
- `OM setting Error` shows the ROM validates its own strap decode.

The disassembly (`irom.dis`) contains no MMC symbol names — the ROM is stripped,
so string-level and behavioural evidence is what is available; no decompilation
was attempted, and none is needed for this question.

### 5.3 What this changes versus TASK-010/011

| Claim | Before | Now |
|---|---|---|
| USB boot exists on S5PC110 | from secondary summaries | **primary manual quote + ROM strings** |
| USB boot is selected by OM5 high | summary said "OM[5]=1" | **manual: `OM[5:4] = 2'b10`** — more precise, and OM4 must be 0 |
| USB boot is not a normal boot path | inference | **explicit manual note**: debugging and flash reprogramming only |
| Secure-boot chain is iROM→BL1→BL2→OS | from community research | **primary manual §6.2.5** |
| Channel 0/2 are 8-bit capable, 1/3 are 4-bit | board inference from sysfs | **manual pin-mux statement** |
| MMC ch0-first / ch2-fallback ordering | iROM application note (secondary) | **still secondary** — the UM does not state it; no new primary source found |

## 6. Evidence of alternate SD/USB kernel loading and "service modes"

- **SD kernel loading:** the ROM can clearly read an SD card (`SD Init Error`,
  `SD checksum Error`, Table 6-3 lists `SD/MMC`). Whether it will read *this*
  board's card slot on a normal power-up is a different question: the ordering
  rule (ch0 first, ch2 as fallback) comes from the iROM application note, and the
  board's eMMC on ch0 boots successfully, so the fallback is not reached
  (TASK-010/011).
- **USB loading:** exists, is enumerable (`Insert an OTG cable…`), is *explicitly*
  a debug/reprogramming mode, and is strapped by `OM[5:4]=10`. This closes the
  question TASK-011 left as "documented but secondary": the vendor document itself
  says USB boot is not for normal booting.
- **Service modes:** the strings `OM setting Error`, `Non Device Mode Error`,
  `Enumeration TimeOut Error` describe the ROM's own bring-up diagnostics, not a
  user-accessible service menu. **No documented vendor service mode that loads an
  external OS was found** — and, as TASK-011 insisted, that is a statement about
  documentation, not a proof of absence.

## 7. What remains unexamined

The gap TASK-011 named as the biggest one is **still open**: the venturi
PBL/SBL (`boot.bin`/`Sbl.bin`) was not analysed, because no package could be
obtained. Everything in §5 is SoC-level (ROM + manual), not board-level
bootloader code. A board-level answer needs one of:

1. an owner-supplied stock package (SER/XXKPL preferred) placed outside the repo;
2. an approved read of the bootloader partitions from the device (excluded here by
   the task);
3. the 619 kΩ UART boot log (TASK-011 step 1), which would at least print the SBL
   banner, board revision and OM value.

## 8. Uncertainty register

| Item | Status |
|---|---|
| XXKPL is a real Samsung build with this unit's build date/changelist | **VERIFIED** (SamMobile metadata) |
| XXKPL+SER package exists commercially | **likely**, not verified — SER page 403 to this host, no mirror carries SER |
| Any YP-G70 package anonymously downloadable today | **no** (all routes above failed) |
| Content, size, hash of the SER package | **unknown** — nothing downloaded |
| G70ZCKPA (US) package is interchangeable with XXKPL/SER | **no** — different variant, never assumed |
| USB boot semantics on S5PC110 | **VERIFIED from the primary manual**: debug/reprogramming, `OM[5:4]=10` |
| MMC ch0/ch2 fallback ordering | **secondary source only** (iROM application note summary) |
| Venturi SBL/PBL behaviour | **UNEXAMINED** |

## 9. Ranked next steps

| # | Step | Needs | Value |
|---|---|---|---|
| 1 | Owner supplies the XXKPL/SER package (account download or a local copy), dropped into `~/ypg70-firmware/` | an account, no cost to the project | unblocks the actual question: board-level bootloader analysis |
| 2 | 619 kΩ UART boot log | a resistor + cable | prints SBL banner, board revision, `OM=` value, secure-boot state — three unknowns at once |
| 3 | If a package appears: verify `.tar.md5`, SHA-256 it, inventory components (`boot.bin`, `Sbl.bin`, `param.lfs`, `zImage`, `factoryfs.rfs` …), then string/header analysis of PBL and SBL for `SD`, `USB`, `OM`, service-mode handling | nothing further | the board-level answer |
| 4 | Compare ZC (US) vs XX bootloaders **if both ever become available** — as a difference study, never as a substitute | two packages | tells whether the SBL differs by variant at all |

## 10. Commands executed

```bash
git checkout -b feature/firmware-analysis
# availability probing (no credentials, no payment)
curl -sL -A "<UA>" -o /dev/null -w '%{http_code}' https://www.sammobile.com/samsung/galaxy-player-50/firmware/YP-G70/XEF/download/G70XXKPL/4360/   # 403
curl -sL https://fota-cloud-dn.ospserver.net/firmware/SER/YP-G70/version.xml                                                                     # Access Denied
curl -sL https://samfrew.com/model/YP-G70/                                                                                                        # JS shell
curl -sL https://androidfilehost.com/?fid=746010030569948358                                                                                      # HTML interstitial
# public artefacts (outside the repo)
curl -sL -o S5PC110_EVT1_UM10.pdf  https://raw.githubusercontent.com/OSLL/boots/master/S5PC110/S5PC110_EVT1_UM10.pdf
curl -sL -o irom.dump              …/S5PC110%20-%20irom.dump
curl -sL -o irom.dis               …/S5PC110%20-%20irom.dis
pdftotext -q S5PC110_EVT1_UM10.pdf um.txt
strings -n 5 irom.dump
sha256sum S5PC110_EVT1_UM10.pdf irom.dump irom.dis
```

Nothing from `~/ypg70-firmware/` is tracked by git (`git status` clean for the
repo apart from this report).

## 11. Conclusions

1. **The exact firmware could not be acquired.** The canonical archive answers 403
   to this host and wants an account; every anonymous mirror reachable today is
   either dead, JS-only, or an aggregator interstitial. No package was downloaded,
   so no board-level bootloader binary exists in this workspace to analyse.
2. The build itself is real and pinned: XXKPL = Android 2.3.6, built **26 April
   2012**, changelist **1105219**, matching this unit's `ro.build.date` and
   incremental version. Availability, not existence, is the problem.
3. The variant trap is avoided explicitly: the one package actually *seen*
   (`G70ZCKPA`, US, aggregator re-upload, 180.9 MB) is **not** this device's
   firmware and was not treated as a substitute.
4. The switch to SoC-level primary sources paid off: the S5PC110 manual states
   that **USB boot is for debugging and flash reprogramming, selected by
   `OM[5:4]=2'b10`, not for normal booting**, and the ROM's own strings confirm SD
   and USB paths plus a fatal `Secure Fail Error`. This upgrades TASK-011's
   conclusion from community inference to vendor documentation.
5. The board-level question — does *this* PBL/SBL have any alternate-boot path —
   remains open, and the cheapest next moves are an owner-supplied package or a
   619 kΩ UART log, neither of which modifies the device.

---

*Prepared by Hermes Agent. No device contact, no partition access, no reboot, no
flashing, no package installation, no system or PLC change, no execution of
downloaded binaries, no exploit or bypass developed. All proprietary or large
artefacts were kept outside the repository and were not redistributed.*
