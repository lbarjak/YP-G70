# Boot chain, firmware provenance, compiled-out facilities

S5PC110 / Samsung 2012-era specifics. Loaded from `SKILL.md` when a task asks about
native boot, bootloaders, firmware provenance, or whether an optional kernel facility
exists on the running device.

Tags: `[V]` measured or read from a primary document, `[H]` hypothesis, `[N]` not
tested.

## 1. Deciding a firmware patch question without executing anything `[V]`

When the question is "does this ROM still contain vulnerability X?", you do not need
to run the exploit — compare the shipped library against the upstream fix:

1. Get the vulnerable and fixed source for the same file from googlesource:
   `curl .../+/refs/tags/android-<ver>_r1/<path>?format=TEXT | base64 -d`, then
   `diff -u` the two tags. The fix shows up as new guards plus a message string.
2. `adb pull` the device's own library (`libsysutils.so`, `libc.so`, …) into a
   gitignored dir — reading a system file is not "running an untrusted binary".
3. `arm-linux-gnueabi-readelf -d` the consumer binary to prove it links that library
   (e.g. `vold` NEEDED `libsysutils.so`).
4. `arm-linux-gnueabi-objdump -d` the function and look for the *shape* of the fix:
   constant address arithmetic (`add r3, r5, #254` = `tmp + sizeof-1`), `cmp`/`bcs`
   before each store, `cmp rX, #15` for a 16-entry array, `mov r1, #500; bl sendMsg`.
5. `grep -a` the new message string (`Command too long`). Its presence, with the
   guards, is a vendor backport.

Record it as VERIFIED (static) and keep "would the exploit fail" as a labelled
inference — different claims, and the engineering decision only needs the first plus
the exploit's own mechanism.

## 2. MMC/SD boot questions

- **Never map `/dev/mmcblkN` to a controller channel by index.** Host numbering is
  registration order. Resolve it from sysfs:
  `ls -l /sys/class/mmc_host/` gives `mmc1 -> .../s3c-sdhci.2/mmc_host/mmc1`, and
  `ls -l /sys/block/mmcblk1` shows which host it hangs off. `s3c-sdhci.N` **is**
  HSMMC channel N — the number the SoC boot ROM cares about `[V]`.
- On S5PC110/S5PV210 the iROM MMC boot tries **channel 0 first** and **channel 2 only
  as a fallback after the first boot fails**; `OM[5]=1` selects UART→USB and is the
  only path exempt from the secure-boot check; BL1 must fit in 96 KB SRAM. Source:
  the vendor user manual and the boot ROM's own strings `[V]` — not a logic-analyser
  trace. So "the board has an SD slot" says nothing about whether the ROM can boot it.
- Distinguish SoC capability from board support: OM strapping is a resistor network,
  `OM_STAT`/`SECKEY` live behind `/dev/mem`, and without a schematic plus root both
  the strap values and the secure-boot state are simply unknown. Say that instead of
  assuming.

## 3. Samsung S5PC110 boot chain (Galaxy S / Player family) `[V]`

- Chain: iROM (BL0, on-chip, immutable) → **BL1** in 96 KB iRAM (header carries
  checksum + signature) → **PBL** in DRAM → **SBL** in DRAM → OS. Entrypoints:
  `0xD0000000` (iROM), `0xD0020800` (stage-2 onNAND), `0xD0022010` (stage-2 from
  USB/UART), `0x40204000`/`0x40244000` (PBL/SBL on i9000).
- **Primary boot source is latched from soldered OM[5:0] resistors before any
  loadable code runs.** No key combination changes it; only hardware does. That is a
  mechanism statement from the manual, not an argument from missing documentation.
- **Download mode ≠ RAM boot.** Download mode is the *SBL* speaking Odin/Heimdall
  over USB and writing eMMC (persistent). The *iROM* USB path takes a ≤96 KB payload
  at `0xD0022010` and loses it on power cycle — reachable with OM5 high or a failed
  BL1, i.e. hardware access or an already-broken unit.
- The SBL reads the **PARAM/misc** bootloader control block and logs
  `message.command/status/recovery`; it does not verify the OS image signature, which
  is why unsigned Odin kernels boot.
- **Observability first:** on Galaxy S a **619 kΩ resistor between USB ID and GND**
  puts the FSA9280A switch into UART mode (D- = TX, D+ = RX) and gives the PBL/SBL
  banner — the real `OM=` value, the secure-boot state and the board revision. The
  cheapest way to replace inference with measurement; check the board actually has
  that USB switch before promising it.

## 4. Getting firmware and primary docs for 2012-era Samsung devices

- **SamMobile is the archive but not an anonymous source**: pages/metadata often
  surface through search while direct downloads answer 403 (Akamai) and want an
  account. Record the 403 and move on instead of auditing mirrors.
- Dead ends that recur `[V]`: `samsung-firmware.org` (no connect), `sfirmware.com`
  (404), `samfrew.com` (JS shell, no data in HTML),
  `fota-cloud-dn.ospserver.net` (Access Denied for every CSC), archive.org (manuals
  only), AndroidFileHost links from aggregators (the `?fid=` URL returns an HTML
  interstitial, not the archive).
- **When the package is unavailable, the SoC documentation and boot ROM are still
  obtainable and often answer more**: `github.com/OSLL/boots` carries
  `S5PC110_EVT1_UM10.pdf`, a 64 KB `irom.dump` and `irom.dis`. `pdftotext` + `strings`
  on those produced the vendor statement that USB boot is debug/reprogramming only
  (`OM[5:4]=2'b10`) and the ROM's own error strings (`SD Init Error`, `NO Boot Image`,
  `Secure Fail Error`).
- **Keep such artefacts outside the repo** (`~/<project>-firmware/`), hash them, and
  never treat a differently-branded variant package (`G70ZCKPA` vs `G70XXKPL/SER`) as
  a substitute.

## 5. Proving a kernel facility is compiled out `[V]`

Before designing around `kexec`, `kexec_load`, `reboot(LINUX_REBOOT_CMD_*)` or any
optional syscall, check whether the **running** kernel has it — source tree and
shipped config can disagree:

```bash
adb shell cat /proc/kallsyms > kallsyms.txt        # often readable on 2.6.x, real addresses
adb shell cat /proc/kallsyms | grep -E ' sys_ni_syscall$| sys_kexec_load$'
awk '$1=="<address>"' kallsyms.txt | wc -l         # dozens of aliases = ni stub = ENOSYS
```

- A **weak** (`W`) syscall symbol at the *same address as* `sys_ni_syscall` means the
  facility was configured out and the call returns `-ENOSYS`; on this kernel 68
  unimplemented syscalls shared that address.
- Corroborate with the absence of the machinery symbols (`machine_kexec`,
  `kernel_kexec`, `relocate_kernel`) and with the board defconfig
  (`# CONFIG_KEXEC is not set`). `/proc/config.gz` is usually absent when
  `CONFIG_IKCONFIG` is off, and Android 2.3 kernels ship no module directory, so there
  is no later way to add it.
- Privilege is a separate gate: `kexec_load` needs `CAP_SYS_BOOT` (uid 0). If the only
  identity is `shell` and the exploit class is statically closed, the route is dead
  regardless of kernel support — say so instead of leaving it open.

## 6. Reproducible pins

Pin a **release tag**, or a commit SHA when the tag is not what you need `[P]`. A
commit pin is reproducible as long as the object still exists on the remote — fetch it
by SHA (`git clone --filter=blob:none --no-checkout` then `git fetch --depth 1 origin
<sha>`) and assert `HEAD == pin` in the fetch script. A branch head is not a pin.
