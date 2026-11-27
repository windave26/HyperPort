# HyperPort User Guide (English Version)

> Tested on: Windows 10 22H2 / Windows 11 25H2
>
> Programs: `HyperPort_all.exe`, `port.exe`, `bugfix.exe`
>
> Written for **end users** (except sections 18 and 19); no coding knowledge required.
>
> **Note:** the program's console output and prompts are in Chinese. UI strings quoted in this translated guide are kept verbatim in Chinese (with an English gloss where it helps), so you can match them against what you see on screen.

## Table of Contents

**Pick your entry point**

| Who you are                         | Suggested order                                                                                                  |
| ----------------------------------- | ---------------------------------------------------------------------------------------------------------------- |
| First time here                     | 0 Overview → 3 Requirements → 4 Directory layout → 5 First attempt → Appendix B checklist                        |
| Installed, about to flash           | 7 adb preflight → 8 Device identity (easiest to get wrong) → 9 Source ROM grading → 13 Four legacy architectures |
| Stuck at some step                  | 20 FAQ → 17 Resume → 18 Environment variables                                                                    |
| Legacy device (Android 10 or older) | 6 Five input routes → 9 Source ROM grading → 13 Four architectures & fastboot → 14 Step 16                       |
| Re-packaging for another phone      | 16 bugfix.exe (item 3, one package many devices) → Appendix A4                                                   |
| Building from source                | 19 Compiling → 18 Environment variables                                                                          |

**Sections**

- [0. Overview](#0-overview)
- [1. Disclaimer](#1-disclaimer)
- [2. What it can and cannot do](#2-what-it-can-and-cannot-do)
- [3. Requirements, preparation and cautions](#3-requirements-preparation-and-cautions)
- [4. Directory layout](#4-directory-layout)
- [5. Usage: first attempt](#5-usage-first-attempt)
- [6. The five input routes](#6-the-five-input-routes)
- [7. Device connection and adb preflight](#7-device-connection-and-adb-preflight)
- [8. Device identity: 14 lines + 5 lines](#8-device-identity-14-lines--5-lines)
- [9. Source ROM grading and first_api](#9-source-rom-grading-and-first_api)
- [10. Encoding support](#10-encoding-support)
- [11. The 18 steps of port.exe](#11-the-18-steps-of-portexe)
- [12. VNDK and LLNDK](#12-vndk-and-llndk)
- [13. Four legacy architectures and fastboot](#13-four-legacy-architectures-and-fastboot)
- [14. Step 16: packing and timeouts](#14-step-16-packing-and-timeouts)
- [15. Step 17: DSU push](#15-step-17-dsu-push)
- [16. bugfix.exe](#16-bugfixexe)
- [17. Resume and timeout tiers](#17-resume-and-timeout-tiers)
- [18. Environment variables and arguments](#18-environment-variables-and-arguments)
- [19. Compiling from source](#19-compiling-from-source)
- [20. FAQ](#20-faq)
- [21. Known limitations](#21-known-limitations)
- [22. Glossary](#22-glossary)
- [23. Credits and licensing](#23-credits-and-licensing)
- [24. AI usage statement](#24-ai-usage-statement)
- [Appendix A: Common device scenarios](#appendix-a-common-device-scenarios)
- [Appendix B: Pre-flight checklist](#appendix-b-pre-flight-checklist)

---

## 0. Overview

HyperPort turns an Xiaomi / Redmi MIUI or HyperOS recovery package or fastboot package into a ported package that can be test-flashed on OnePlus / OPPO / realme devices via **DSU** or **Fastboot**.

Three sentences to draw the boundary: it **mostly modifies files on your PC**, and only touches the phone when it reaches push / flash and you explicitly agree; it **does not unlock the bootloader for you, does not tick "Allow USB debugging" for you, and does not guarantee the device will boot**; it ships no system images — the source and legality of any package are your responsibility.

Fastest path (DSU route): drop the package into `source\` → double-click `HyperPort_all.exe` → follow the prompts → wait for DNA to pack → install DSU → do the manual steps in DSU Sideloader as prompted.

## 1. Disclaimer

**Using this tool means you have read, understood and accepted all of the following terms.**

1. **Use at your own risk.** Unlocking the bootloader, modifying system partitions and flashing unofficial images may brick the device, prevent boot, wipe all data, void the warranty, or permanently break camera / fingerprint / NFC / fast charging / baseband and other hardware. The user bears the consequences.
2. **Back up first.** Fully back up your data and verify it can be restored before starting; this tool does not back up, restore or store any user data.
3. **Study and research only.** Intended for personal technical experiments on your own device; not for commercial use, bulk flashing or refurbishing for resale, and not for other people's devices or any unauthorized device. If you use it illegally, you bear the legal risk.
4. **Unofficial, unaffiliated.** The author is not affiliated with, authorized by or endorsed by Xiaomi, Redmi, OPPO, OnePlus, realme, Google or any ROM publisher; brand and model names are used only to describe compatibility.
5. **No content provided.** No ROM or image is bundled, downloaded or distributed; input files are obtained by the user, who is solely responsible for their origin, copyright status, legality and integrity. Observe local law, copyright rules and the vendor's license agreement.
6. **No guaranteed result.** The tool is responsible only for file-level organization and verification, and gives no express or implied warranty that the device will boot, connect to networks, pass integrity checks or remain usable long term; no automation can save a mismatch between source package and hardware.
7. **No bypassing of security mechanisms.** It does not unlock the bootloader, bypass FRP / account lock / screen lock, or evade SafetyNet / Play Integrity / DRM / app detection, and provides no method to do so. A system with a modified build.prop may be unable to use banking, payment or streaming apps.
8. **No system damage, no data collection.** It uploads and sends back nothing and contains no code to read contacts, SMS, accounts or location, or to exfiltrate data; network activity is limited to your local adb / fastboot calls talking to the phone. Third-party packages you put into `source\` are outside this tool's control — obtain them from trusted sources and scan them yourself.
9. **Confirmation and irreversibility.** Every action that writes to the phone (push / flash / reboot) is announced and confirmed, and is not executed without confirmation; once confirmed, the tool cannot undo a written partition, so double-check slot, partition name and image path before confirming.
10. **Testing advice and no warranty.** For the first run use a spare device you can afford to wipe, not your daily driver; keep the battery above 50%, use a reliable cable, and do not unplug or force power off while flashing. The tool is provided "as is" with no warranty; to the maximum extent permitted by law, the author and contributors are not liable for any direct, indirect, incidental or consequential damages.
11. **Third-party components and changes to these terms.** Licenses, defects and liability for D.N.A3, Platform-Tools, payload_dumper, DSU Sideloader and 7-Zip belong to their respective authors; this statement may change with releases, and continued use means you accept the latest version.

If you do not accept any of the above, **stop using the tool and delete it**.

## 2. What it can and cannot do

**Can do:** recognize OTA zips, tgz, images zips, already-unpacked directories and super.img; read ZIP directories in pure C++, compatible with the Win10 22H2 `Restricted` policy; fully extract images and then clean up **by partition name**; call D.N.A3 to unpack / pack; infer the source ROM's Android version and compare it against the receiving device's `first_api_level`; fold `vendor / product / system_ext` into `/system/system` for devices that never had them; top up and verify VNDK / LLNDK; detect VAB, dynamic partitions and AB slots and decide DSU vs fastboot; monitor packing to avoid 0-byte false positives; resume after interruption; 10 bug fixes and one-package-many-devices.

**Cannot do:** does not provide / download / verify ROM packages; does not unlock the bootloader, bypass FRP / account lock / screen lock, or tick the USB debugging authorization for you; does not guarantee boot (driver and kernel matching depend on the package itself); **does not modify the phone's vendor / odm**, and fastboot flashes only system / product; does not back up or restore data, does not handle encrypted userdata; does not fix OTA, does not bypass Play Integrity / banking checks; does not support native macOS / Linux or Windows 8 and older; not compatible with the extreme super layouts of a few dynamic AB dual-system devices. Every phone-writing action asks for confirmation, waits for Enter before exit and never closes abruptly.

## 3. Requirements, preparation and cautions

**PC:** 64-bit Windows 10 1803 or newer; statically linked, so no runtime libraries are needed when moving to another machine; no Python, .NET or relaxed PowerShell policy required; reserve **64GB+** free space (common system packages are now 10–12G, and the tool must extract the archive, unpack images and pack images, taking roughly 4–5× the package size just for storage); **the path must not contain Chinese characters, spaces or special symbols** (D.N.A3 explicitly does not support them), `D:\HyperPort\` is recommended; do not place it in directories that need administrator rights such as `C:\Program Files\`.

**Phone:** battery above 50% and fully backed up; enable "Developer options → USB debugging" and tick the authorization dialog on the phone the first time it connects; the fastboot route requires an unlocked bootloader, the DSU route usually does not but the system must support dynamic system updates; connect only one target device at a time.

**Everything under `tools\` must be present:** the whole `platform-tools\` folder (`adb.exe`, `fastboot.exe`, `AdbWinApi.dll`, `AdbWinUsbApi.dll`, `libwinpthread-1.dll`) — **do not copy only adb.exe**, the DLLs must sit in the same directory; `payload_dumper-win64.exe`; `DNA\run.exe` together with its bundled `Insides` and `configs` (leave them untouched); `DSU Sideloader.apk`; `Provision.apk` and `Nfc_st.apk` (used by bugfix items 5 and 9, pre-bundled in the release); `7z.exe` (optional); put `bug修复.txt` next to the programs.

Note that `platform-tools\libwinpthread-1.dll` is a dependency of the 32-bit adb; do not pair it with the 64-bit main program.

## 4. Directory layout

```
D:\HyperPort\
├── HyperPort_all.exe / port.exe / bugfix.exe
├── README_CN.md / README_EN.md
├── build.cmd / fix_dll.cmd          for source builds, users can ignore
├── source\                          put the original packages here
├── tools\
│   ├── platform-tools\              adb / fastboot + 3 DLLs
│   ├── payload_dumper-win64.exe
│   ├── DSU Sideloader.apk / Provision.apk / Nfc_st.apk    used when fixing bugs
│   └── DNA\                        D.N.A3 (run.exe and friends)
├── extract\ or source_unpack\      unpacking intermediates, safe to delete anytime
├── input\ / output\                images before editing / packing results
├── <project name>\                 system\system\build.prop and so on
└── .hp_resume / .hp_identity / .hp_bugfix / .hp_arch / .hp_rom
                                    progress and caches (hidden files)
```

The `HyperGSI_*.zip` produced in step 16 is written by a built-in STORED + ZIP64 writer — purely "store only", **independent of** PowerShell or .NET, so DSU can read large images directly.

## 5. Usage: first attempt

1. Put the package into `source\` (OTA zip / tgz / images zip).
2. Double-click `HyperPort_all.exe`. Startup prints the working directory, package size, file-header probe and the `tar.exe` path it resolved — these lines are the most useful when something goes wrong, so screenshot them.
3. Pick the package: type the number and press Enter. If a previous run was interrupted, it first asks whether to resume.
4. Wait for unpacking: OTA goes through payload_dumper and is fully extracted to `tools\extract\`; tgz goes through `tar.exe` into `source_unpack\`. Progress lines are printed; it counts as complete only when nothing new has been written for 10 seconds and the required images are all present.
5. Cleanup: it prints every deleted file (`boot.img`, `vbmeta.img`, `firmware-update\`, etc.), keeping only the 6 partition images (`System, Vendor, Product, system_ext, mi_ext, odm`) plus `super.img`.
6. Enter DNA: the tool launches `tools\DNA\run.exe` and asks you to choose "1 进入之前创建的工程" (1 = open an existing project) in the DNA window, then the unpack / pack option. The DNA window is separate — do not close it.
7. Hand over to `port.exe`: press Enter to continue, and pay attention to the identity table in section 8.
8. Walk the 18 porting steps: step 16 waits for packing, step 17 pushes the zip or flashes via fastboot, and finally it prints "18 个步骤全部执行完毕" (all 18 steps completed) and waits for Enter.

Anything the program is unsure about (device codename, system version, first_api, slot, packing mode) stops and asks — it never guesses. So "just keep pressing Enter" is not always right; watch for lines containing "请输入" (please enter).

## 6. The five input routes

**OTA recovery zip (payload.bin):** pure C++ reads the ZIP central directory to find entries, then hands over to `payload_dumper-win64.exe` for a **full** extraction (no more `-p` partial extraction, which misbehaves on some packages). Images are kept by name: `system` is required; `vendor / product / odm / system_ext / mi_ext` are kept if present and do not raise an error when missing; `HP_PART_REQUIRED` can restore a stricter set.

**tgz / fastboot package:** the magic bytes are read first to determine the real format, then either `tar.exe -xf` or `7z.exe x` is chosen; **exit code 0 does not count as success** — real output must exist, otherwise the next tool is tried. This entire route makes zero PowerShell calls. It unpacks into `source_unpack\` (not `extract\`), and the program recognizes it there.

**images zip / already-unpacked directory:** the `images\` folder may contain six loose images, only a single `super.img`, or already be a partition directory — all three are recognized. Note that **`super.img` and loose `system_ext.img` are mutually exclusive only at this level**; unpacking super may well produce `system_ext`, and devices shipped with Android 10 legitimately lack it, so this is not a failure.

**super.img:** keep only `super.img` and delete the rest (useless for porting). Then it asks DNA whether to "unpack only to img" (reuse input 4 to unpack the directory again) or "unpack all the way to a directory" (go straight into `port.exe`). Both are supported and the DNA window is **launched only once**. Extracted partitions are verified by name, and extra folders such as `my_product` or `odm_dlkm` are deleted (the images are not) — **the decision is not made by counting folders**.

**Legacy package (system only):** Android 7.1 and older unpack to **only `system.img`** — vendor was introduced with Android 8.0 (API 26). Demanding six images used to make legacy devices time out forever; the required set is now just `system`. vendor without product means 8.x; product plus static means 9/10. If the layout disagrees with the detected MIUI / HyperOS generation, a warning is printed.

## 7. Device connection and adb preflight

On startup `port.exe` performs one **read-only** preflight: it locates adb (preferring `tools\platform-tools\adb.exe`, invoking it by absolute path with the working directory set to that folder so the sibling DLLs load, and naming whichever piece is missing); prints `adb version`; and parses `adb devices -l`:

| State                   | What to do                                                          |
| ----------------------- | ------------------------------------------------------------------- |
| `device`                | Authorized, continue                                                |
| `unauthorized`          | Check the phone dialog, tick "always allow", confirm and rerun      |
| `offline`               | Re-plug the cable, try another USB port, reboot the phone if needed |
| `recovery` / `sideload` | Reboot back into the system, or handle it via the fastboot route    |
| `no permissions`        | Use the original cable, install drivers, try a USB 2.0 port         |
| Empty list              | Make sure USB debugging is on and the cable supports data transfer  |

It then uses the `echo __HP_OK__` sentinel to prove the shell really works (not just exit codes), and collects factory / current SDK, VNDK, vendor API, LLNDK, ABI and other properties for later reuse.

The preflight **does not modify the phone and does not run `adb kill-server`**, and never blocks the flow: without adb or without authorization, local editing continues as usual and steps that need the phone fall back to manual input. With several devices attached it lists them by number and lets you choose. The codename is taken preferentially from `mod_device` / `model` / `name`, falling back to the fingerprint, and **board-level codenames such as `OP6xxxLx` are rejected** — you should get `PLQ110`; if it cannot be obtained, you are asked to type it.

## 8. Device identity: 14 lines + 5 lines

### Which device do these values belong to?

**All values come from the target device — the OnePlus / OPPO / realme (for example ColorOS) that receives the port — not from the source HyperOS / MIUI package.**

`ro.build.version.incremental` is "the incremental identifier of the build currently on this device" (if it cannot be obtained, the line is long — check it carefully before pressing Enter). It is used for exact OTA version matching and must match `ro.build.id`, `ro.build.display.id`, `ro.build.description` and `ro.build.fingerprint` as a set. Porting modifies the **flash-time** `system/system/build.prop`; if the fingerprint says `PLQ110` while the incremental is `17OS4.0.261030...QCPECN.S` (an Xiaomi string), system apps and OTA verification will notice the contradiction. The source package's own incremental is left untouched and **is not part of the overwrite**.

### When to read them

**Read the original device before flashing / installing via DSU.** Once the phone has been flashed with a ported package, `ro.build.*` becomes the source package's values and the only option is to type the original ColorOS values manually:

```
adb shell getprop ro.build.version.incremental
adb shell getprop ro.build.id
adb shell getprop ro.build.display.id
adb shell getprop ro.build.description
adb shell getprop ro.build.fingerprint
```

The program reads them itself first (environment variables → adb → cache) and only asks when that fails; **leaving a line empty means "do not write"**, it will never invent a HyperOS string and stuff it in.

### What you see on screen

Steps 8–10 (plus the pre-packing review and `--resume`) print a **14-line device parameter table** (codename, marketname, model, brand, manufacturer and the matching `odm.*`, `*_for_attestation` and plain keys) and a **5-line build identity block** (the incremental / id / display.id / description / fingerprint above), each line marked "(未提供，不写入)" (not provided, will not be written) or with the actual value. Values read automatically only need confirmation; unclear ones (empty values, `OP6xxxLx` board-level codenames, short lowercase internal codenames such as `ossi` / `missi`) are asked one by one. The result is cached in `.\.hp_identity`, so a resume does not ask again; `HP_IDENTITY_ASSUME=1` skips the questions, `HP_IDENTITY_RECONFIRM=1` forces a re-check, and `--fresh` clears the cache.

### Why the vendor partition on your phone need not be modified

`vendor/build.prop` commonly contains `ro.product.vendor.model=ossi` while the system prop says `missi`, and both declare `ro.product.property_source_order=odm,vendor,product,system_ext,system` — for `ro.*` properties **the first setter wins**, the stock vendor sits second, so `ossi` overrides everything after it.

DSU / GSI replaces only system / system_ext / product; vendor and odm stay on the phone. The tool therefore solves it in two moves: rewrite the order in the packaged `system/build.prop` to `system,system_ext,product,vendor,odm`, then write the system's own identity keys correctly. Whether AOSP reads the plain keys first or maps by order, the first hit is `PLQ110` and vendor's `ossi` never gets a turn. **Not one byte of vendor / odm is changed**, and you do not need to supply the original odm.img. When reusing one package for another device, leftover old codenames / source-internal codenames in the 5 lines are replaced with the new ones, while build number, Android version and date are preserved byte for byte.

---

## 9. Source ROM grading and first_api

**Hard rule: the ported package's Android API must be ≥ the receiving device's `first_api_level`**, decided **before any editing or packing**.

Below is the relation between the original package and API version **under normal circumstances**:

| Layout after unpacking         | Source version | API   |
| ------------------------------ | -------------- | ----- |
| `system` only                  | 7.1 and older  | ≤ 25  |
| `vendor` present, no `product` | 8.x            | 26–27 |
| `product` present and static   | 9 / 10         | 28–29 |
| `super` / dynamic partitions   | 10+            | ≥ 29  |

The program also reads the build.prop of `system / vendor / odm` one by one and cross-checks sdk, first_api and the product flag: if only system+vendor are present and it looks like Android 8, but vendor says `first_api=31`, it grades by 31. A detected MIUI / HyperOS version that disagrees with the layout generation produces a warning. **The original MIUI package API must not be below 8**; below 8 it errors out and stops.

The receiving device's `first_api_level` comes from `HP_DEVICE_FIRST_API` / `HP_FIRST_API` first, then adb; **if it cannot be read, type a plain integer 1..40** (old APIs like 13 are allowed, and 38/39/40 anticipate future systems); `13.5` / `v13` / `0` / `41` are all rejected. This rule **refers to the target device only**: earlier versions used the source MIUI tier to decide fastboot vs DSU (which misjudged a MIUI 12.5 package flashed onto an Android 9 device); the two are now separated and the source tier is used only in the later fastboot chapter.

With the value known, folding is decided (if it cannot be read, nothing is merged):

| Partition    | Introduced in | Folded into `/system/system` when |
| ------------ | ------------- | --------------------------------- |
| `vendor`     | API 26        | first_api < 26                    |
| `product`    | API 28        | first_api < 28                    |
| `system_ext` | API 29        | first_api < 29                    |

Also: if the source package is super / dynamic but the receiving device uses static partitions, the tool **refuses** (it cannot be forced in); if first_api cannot be read, nothing is merged and you are prompted to rerun.

**HyperOS and mi_ext:** `mi_ext` exists both in MIUI 14 transitional packages and in HyperOS, so the name alone tells nothing. The tool therefore **extracts and reads the contents** — `mi_ext/` after PD, or `DNA_*/mi_ext/` — and reads the build.prop to decide. If it is identified as HyperOS but the content is MIUI (a transitional package), or cannot be read, or mi_ext is missing, porting **stops** with troubleshooting guidance: a missing mi_ext leaves the device stuck on the HyperOS boot animation. For MIUI or an unrecognized source it is treated as optional. `HP_MIEXT_REQUIRED=0` is for diagnostics only and does not guarantee boot.

---

## 10. Encoding support

The program has been verified on **Win10 22H2** and **Win11 25H2** and fully supports GBK and UTF-8. The reason multi-encoding works is that the code **encodes Chinese entirely with ASCII-escaped wide characters**: every Chinese string is stored in the source as `L"\uXXXX"`.

---

## 11. The 18 steps of port.exe

| Step | What happens                                                                                                           |
| ---- | ---------------------------------------------------------------------------------------------------------------------- |
| 1–3  | Merge `mi_ext/product`, `mi_ext/system`, `mi_ext/system_ext` into the corresponding partitions                         |
| 4–7  | Organize the project, detect ROM and major version, read the device codename, verify the 14+5 identity lines           |
| 8–10 | Write the system-first property order, plain keys, `*_for_attestation`, and the 5 build identity lines                 |
| 11   | Move the whole `mi_ext` into `system/` (so DNA actually packs 5 images, not 6)                                         |
| 12   | Clean identity leftovers plus fingerprint / description / flavor from build.prop                                       |
| 13   | VNDK / LLNDK check and APEX top-up                                                                                     |
| 14   | Property and library consistency review                                                                                |
| 15   | Architecture detection (VAB, dynamic partitions, slots); for SDK<30 complete the `system_ext` merge and the flash plan |
| 16   | Choose the packing mode, launch DNA, monitor image integrity                                                           |
| 17   | SDK≥30 produces a zip for DSU; SDK<30 goes fastboot / fastbootd                                                        |
| 18   | Final self-check, clear the checkpoint                                                                                 |

Steps 1–8, 10–12, 14, 16 and 18 touch only files on the PC; only 9, 13, 15 and 17 need adb. Step 16 is the only place where you have to act inside the DNA window.

---

## 12. VNDK and LLNDK

Port Step 13 automatically verifies **LLNDK supplied version ≥ required version**, and on failure errors out and writes a checkpoint instead of just printing two lines for you to eyeball; missing properties first ask you to fill them in, and if that is impossible a prominent manual-check prompt appears — **"missing information" is never treated as "pass"**.

Entering `30`–`34` tops up the matching VNDK APEX; **anything >34 goes straight to LLNDK**, with no repeated questioning and no APEX listing. Letters are accepted too: `v35` / `V35` / `vndk35` / `OS35` / `v202404` yield 35 / 202404 from the leading digits, while pure letters or an empty input stay "skip". `ro.vndk.version` was removed starting with Android 15, so a factory API ≥ 35 with an unreadable property is treated as equivalent to >34 and v34 is not wrongly added. The same applies to HyperOS major versions: `OS2.0.1.0.VNAMIXM` directly yields `OS2`, without relying on `ro.mi.os.version.code` as a fallback.

**Note:** for devices with API 26–29 this tool does not supply the corresponding VNDK files; find the VNDK yourself to solve the problem.

---

## 13. Four legacy architectures and fastboot

For SDK < 30, architecture detection and partition organization happen **before step 16**:

| Type                    | Example             | Partition names                       | Mode                 |
| ----------------------- | ------------------- | ------------------------------------- | -------------------- |
| onlyA static            | first-gen OnePlus 3 | `system` / `product`                  | bootloader fastboot  |
| AB static (non-dynamic) | OnePlus 7 series    | `system_a` / `product_a`              | bootloader fastboot  |
| onlyA dynamic           | first-gen Xiaomi 10 | `system` / `product` inside super     | **fastbootd**        |
| AB dynamic              | OnePlus 8 series    | `system_a` / `product_a` inside super | **fastbootd** + slot |

VAB (Xiaomi 11 and similar) starts at API 30; the program detects `ro.virtual_ab.*`, `vendor_boot_a/b` and similar traits and explicitly prints "第 5 型 VAB / 走 zip-DSU" (type 5 VAB, use zip-DSU). For devices with an unknown partition layout it always relies on the slot, dynamic-partition flag and `/dev/block/mapper/` logical partition layout read via adb; `HP_LEGACY_ARCH=1..4` and `HP_LEGACY_SLOT=a|b` override.

None of the four types has `system_ext`, so the program merges it recursively into `system/system/` and moves the original folder outside the project as a backup. **Only 4 images remain after packing** (`system / vendor / product / odm`): strict mode waits for 4, lenient mode for 2.

Flash safeguards: first `fastboot getvar` re-checks `slot-count` / `current-slot` / `is-logical:system[_a]` / `super-partition-name`, with `_a` / `_b` suffixes for AB; `first_api=29` or dynamic partitions **force fastbootd**, and after `reboot fastboot` it polls `fastboot devices` every 2 seconds for up to 30 seconds with progress output, verifying logical partitions only after the device is up; then it pre-checks each `getvar partition-size:<partition>` — early static onlyA devices may have no `product` partition, in which case it **skips it and flashes only system**, prompting you to merge product into `/system/system` like `system_ext` and repack, while a missing `system` aborts with zero flashes; **only system / product are flashed**, vendor / odm are packed but not flashed; each flash verifies exit code 0 + `OKAY` + `finished`, and the first failure aborts without rebooting and prints the remaining manual commands. Answer `n` to refuse and the phone is not touched at all.

---

## 14. Step 16: packing and timeouts

Step 16 begins by asking for the mode:

| Mode    | Input             | Waits for                                                         |
| ------- | ----------------- | ----------------------------------------------------------------- |
| Strict  | Enter / `1` / `5` | 5 images (4 on legacy devices)                                    |
| Lenient | `3` / `2`         | `system / system_ext / product` (legacy: `system / product` only) |

DNA packs in alphabetical order `odm → product → system → system_ext → vendor`; the core images all precede vendor, so **once 3 are ready the tool can interrupt DNA's vendor packing and start**. The stability sampling only counts the required set, so a `vendor.img` that is still growing or is 0 bytes in the background no longer keeps resetting the verdict. By default the process is not killed afterwards; only `--kill-dna` ends this project's `run.exe` by its full path. Non-interactive overrides: `--lenient3` / `--strict5`, `HP_PACK_MODE=3` or `5`.

DNA works by "create an empty img first, then write data into it", and the anti-false-positive measures are: required images **all non-empty and newly written in this run**; size + mtime unchanged over 5 consecutive samples; a re-check at the instant of the verdict; a final check before compression; and a per-second full scan of `DNA_output / DNA_out / output / out`, resolving conflicts by "newer" rather than "larger". If `run.exe` fails to start there are four fallback levels (direct PE → `cmd /k` → ShellExecute → runas), and the process table matches by full path so a same-named `run.exe` elsewhere cannot impersonate it.

**Timeouts are unified at 1 hour**: the dumper's silent-extraction verdict, DNA waiting for the project, the first-part unpack, and step 16 packing. A stuck helper subprocess is also `TerminateProcess`-ed at the 1-hour mark and falls back to resume, so nothing waits forever. But `port.exe` itself is a long interactive flow (manual input at step 13, inner packing, step 17 waiting for you to install the apk and press Enter), so the outer layer gets an **independent 8 hours** with a reminder every full hour; `HP_PORT_TIMEOUT_MS` changes it and `HP_PORT_NO_TIMEOUT=1` removes any hard cap. Monitoring prints one line every 5 seconds for the first 30 minutes and one every 15 seconds with an annotation from 30–60 minutes; only printing changes — sampling and verdicts stay at one second. On a Ryzen 5 5600 with a 512G PCIe 3.0 SSD and 16G DDR4, a measured run unpacked 6 images in 17 minutes.

---

## 15. Step 17: DSU push

For SDK ≥ 30 it generates `output\HyperGSI_*.zip`, pushes `DSU Sideloader.apk` and the zip to `/sdcard/HyperGSI/`, and gives install / reboot guidance including manual commands.

A pitfall earlier versions hit: `adb.exe` lives in `tools\platform-tools\`, so the subprocess working directory is that folder, and the local path given to `push` **is resolved by the adb client relative to its own working directory** — `./output\HyperGSI_1.zip` was looked up as `platform-tools\output\...` (two levels off) and reported `adb: error: cannot stat`. Now every local path handed to adb / fastboot is converted to **absolute + normalized + forward slashes + quoted**, with an explanatory print, and legacy `fastboot flash` and the manual command lists are treated the same way; Chinese directories, apks with spaces and changed drive letters are all stable. Without adb it does not pretend to succeed and instead gives manual copy instructions.

---

## 16. bugfix.exe

Looping menu: `1`–`10` for a single item, `a` to fix all, `0` to exit; it keeps looping until everything is fixed, then ends automatically and clears progress. When a file cannot be found it always tells you to put it into `input\`, rescans on Enter, retries automatically for new files, and `y` records a manual completion; progress is written to `.\.hp_bugfix` so it can resume. Items 3 / 8 / 10 accept the original odm / vendor (a directory or an `.img` unpacked via DNA); the DNA session is a single global in-process session, so before launching it records the existing `DNA_*` project names and only accepts newly appeared ones, retries do not relaunch `run.exe` repeatedly, and an old project is never mistaken for this run's result (default polling 30 seconds, adjustable via `HP_BUGFIX_DNA_POLL_SEC`).

**Item 3 "one package, many devices":** no original odm.img is needed; it asks for codename / marketname / model / brand / manufacturer plus the 5 lines from section 8, prints the 14+5 table, writes them into the flash-time build.prop and sets the system-first order. To switch phones in the same directory just choose item 3 again; cached in `.\.hp_bugfix_identity`.

**Packing question on exit** (asked when you choose `0` or finish all fixes): choose `y` → choose the mode → delete old `.img` files at the project top level and in each output (`input\` is untouched, every deletion printed) → launch DNA → monitor by the same rules as section 14 → branch on `first_api_level` (type 1..40 if unreadable, default 30): SDK≥30 generates `output\HyperGSI_bugfix.zip` and pushes it to DSU; SDK<30 goes fastboot (slot re-check, automatic fastbootd for API 29 / dynamic partitions, partition-size pre-check, flash system / product only, `OKAY`+`finished` verification, abort on failure). Choose `n` to exit directly.

---

## 17. Resume and timeout tiers

`.\.hp_resume` records `phase / stage / step / project / zip / code / status`; each stage writes `RUNNING` on entry, `FAILED` on failure, and the file is deleted on completion. On startup `HyperPort_all.exe` detects an unfinished record and asks "是否从中断处继续（回车=继续 / n=重来）" (resume from where it stopped? Enter = continue / n = restart); if `phase=PORT` it additionally warns **"上次移植步骤（port.exe）没有跑完"** (the previous porting step did not finish). `port.exe` also reads the same file on startup and asks, and can skip completed step groups and start from step N with a printed hint; when the main program passes `--resume` it does not ask again.

Timeout tiers: helper subprocesses (dumper / tar / 7z / PS / DNA internal waits) 1 hour; the interactive `port.exe` 8 hours independent; step 16 inner packing 1 hour.

---

## 18. Environment variables and arguments (for developers rebuilding from source)

**Arguments:** `--resume N` (resume from step N), `--no-pause` (when invoked by the main program), `--fresh` (clear the identity cache), `--lenient3` / `--strict5` (packing mode), `--kill-dna` (end this project's run.exe by full path), `--new-dna` (force a new DNA window), `--auto-identity`.

| Group          | Variables                                                                                                          | Purpose                                                                       |
| -------------- | ------------------------------------------------------------------------------------------------------------------ | ----------------------------------------------------------------------------- |
| Device         | `HP_DEVICE_CODE` / `HP_DEVICE_MODEL` / `HP_DEVICE_MARKETNAME`                                                      | Force specific identity values                                                |
| Build identity | `HP_DEVICE_INC` / `HP_DEVICE_BUILD_ID` / `HP_DEVICE_BUILD_DISPLAY` / `HP_DEVICE_BUILD_DESC` / `HP_DEVICE_BUILD_FP` | Prefill the 5 lines of section 8                                              |
| Identity flow  | `HP_IDENTITY_ASSUME=1` / `HP_IDENTITY_RECONFIRM=1` / `HP_IDENTITY_BRAND` / `HP_IDENTITY_MANUFACTURER`              | No questions / force re-check / brand and manufacturer                        |
| Version gates  | `HP_DEVICE_FIRST_API` / `HP_FIRST_API` / `HP_TARGET_SDK` / `HP_LEGACY_ARCH` / `HP_LEGACY_SLOT`                     | first_api, target SDK, architecture and slot                                  |
| Partitions     | `HP_PART_REQUIRED`                                                                                                 | Shrink the required set, e.g. `system,vendor`                                 |
| mi_ext         | `HP_MIEXT_REQUIRED=0`                                                                                              | Downgrade a missing mi_ext to a warning (diagnostics only)                    |
| Packing        | `HP_PACK_MODE=3` or `5` / `HP_DNA_LAUNCH=n` / `HP_PD_QUIET=<seconds>` / `HP_MONITOR_FAKE_SEC=<seconds>`            | Packing mode, DNA launch method, silent-verdict threshold, debug fast-forward |
| Timeouts       | `HP_PORT_TIMEOUT_MS` / `HP_PORT_NO_TIMEOUT=1` / `HP_BUGFIX_DNA_POLL_SEC`                                           | Interactive cap and polling                                                   |

---

## 19. Compiling from source (for developers rebuilding from source)

Install MinGW-w64 (x86_64-posix-seh), version 13 or newer. Double-click `build.cmd`; the default flags are `-std=c++20 -static -static-libgcc -static-libstdc++`. Single-file build: `g++ -std=c++20 -static -static-libgcc -static-libstdc++ HyperPort_all.cpp -o HyperPort_all.exe`.

**Why `-static` matters:** MinGW links `libgcc_s_seh-1.dll`, `libstdc++-6.dll` and `libwinpthread-1.dll` dynamically by default, and the Windows loader must resolve them before `main()`, so on a machine without MinGW the program pops "libgcc_s_seh-1.dll not found" without running a single line. Statically linked, it depends only on DLLs shipped with Windows, and an exe a few MB larger is normal. Verify with `objdump -p HyperPort_all.exe | findstr "DLL Name"` — no `lib*.dll` should appear. If the toolchain cannot do full static linking, run `build.cmd dll`, which copies the 3 DLLs next to the exe; they must travel together when distributing. You can also double-click `fix_dll.cmd` to copy them. If you use Dev-C++, put `-static -static-libgcc -static-libstdc++ -std=c++20` under "Compile options → add these commands to the linker command line".

---

## 20. FAQ

**Double-click and it vanishes:** all exit paths in the new version wait for Enter. It is usually because the exe is not in the same folder as `tools\`, or you double-clicked straight inside the archive; extract to `D:\HyperPort\` first.

**libgcc_s_seh-1.dll not found:** an old dynamically linked build. Rebuild with `build.cmd` (default `-static`) or run `fix_dll.cmd`; the DLLs must sit next to the exe.

**The window closes right after typing a number:** the old payload_dumper with `-p` misbehaves. It now extracts fully, catches exceptions throughout and pauses for Enter — just rebuild.

**`adb: error: cannot stat './output\HyperGSI_1.zip'`:** see section 15; the new version uses absolute paths. If it still happens you are running an old exe.

**The model shows up as `ossi` / `missi`:** see section 8 — vendor precedes system in the property source order. The new version makes system first and fills in the system identity keys, so no vendor image is needed; **you must reinstall this run's package via DSU** for it to take effect.

**It reads `OP6xxxLx` instead of `PLQ110`:** a board-level codename. The new version parses in tiers and rejects it, and asks you to type the right one.

**It keeps waiting for 6 images / `system_ext.img`:** the required set is now just `system` and everything else is optional, consistently across the payload_dumper / DNA / tgz routes. If you set `HP_PART_REQUIRED=system,vendor,product,odm`, that is you explicitly asking for strict validation.

**A HyperOS package was rejected, saying mi_ext is wrong:** see section 9. MIUI 14 transitional packages also carry mi_ext, and the tool decides by reading its contents; confirm the source is a complete HyperOS package and that mi_ext is fully unpacked to a directory, then rerun — do not work around it with `HP_MIEXT_REQUIRED=0`.

**The DNA window does not appear in step 16 / it reports an error:** the screen prints the four fallback levels' error codes plus "common causes: another run.exe still open / setup.json missing / administrator rights required". Close the old window, add `--new-dna` or `HP_DNA_LAUNCH=n`; do not rerun the whole program.

**Packing is still writing but it declares completion early:** DNA creates the img as 0 bytes first. The new version requires all non-empty + newly written in this run + 5 stable samples + an instant re-check; if you set `HP_MONITOR_FAKE_SEC`, that is a debug fast-forward variable — remove it.

**Will tgz get stuck on PowerShell?** No — the whole tgz route makes zero PowerShell calls. If that happens, you are running an old build.

---

## 21. Known limitations

Windows x86_64 only; lenient-mode zips are suitable only for DSU experiments, do not flash them for real use; after build.prop is modified, OTA, Play Integrity and banking apps may stop working; when adapting a new model for the first time, if adb cannot read first_api / slot you must type them; DSU installation and the post-flash reboot still have to be done on the phone by you; ROM packages are not verified by MD5 / SHA.

---

## 22. Glossary

| Term                                | Meaning                                                                         |
| ----------------------------------- | ------------------------------------------------------------------------------- |
| DSU / GSI                           | Dynamic System Update / Generic System Image                                    |
| payload.bin                         | The container carrying partition images inside an OTA package                   |
| super.img                           | The dynamic-partition container holding several logical partitions              |
| VAB                                 | Virtual A/B, virtualized A/B partitions                                         |
| first_api_level                     | Factory Android API level                                                       |
| VNDK / LLNDK / APEX                 | Native library interface between system and vendor / modular component packages |
| fastbootd                           | Userspace fastboot, required for flashing dynamic partitions                    |
| Lenient mode / board-level codename | Pack as soon as the core images are ready / project names such as `OP6xxxLx`    |

---

## 23. Credits and licensing

**D.N.A3 (Android general firmware unpack/pack assistant / Droid Normal Assistant)**

- Project: **https://github.com/zhlhlf/D.N.A3/tree/master**
- License: **AGPL-3.0**
- Authors / contributors: ColdWindScholar, zhlhlf (Zhou Houlin); the upstream README also lists `ColdWindScholar/D.N.A3` as the historical clone address.
- Role here: this tool calls `tools\DNA\run.exe` to unpack and pack images. D.N.A3's parsing of `*.zip / *.br / *.dat / *.dat.1~20 / ext4 img / payload.bin / *.win000-004`, plus `make_ext4fs`, `mke2fs + e2fsdroid`, dynamic-partition `dynamic_partitions_op_list` and Windows / Linux / Termux support, all belong to the original author.
- **Distribution note:** AGPL-3.0 is strongly copyleft. If you distribute a bundle **that includes D.N.A3**, keep its license and copyright notices, provide a way to obtain the corresponding source, and comply with AGPL-3.0's same-license and network-use source obligations. If you distribute only this tool's three exes without DNA, please still keep this section in the documentation.

**Other components:** Android SDK Platform-Tools (Google, Apache-2.0); payload_dumper ([github.com/daxiaamu/payload_dumper_c/releases](https://github.com/daxiaamu/payload_dumper_c/releases)), DSU Sideloader ([VegaBobo/DSU-Sideloader](https://github.com/VegaBobo/DSU-Sideloader)); 7-Zip / bsdtar (LGPL / BSD-family licenses); the `tar.exe` shipped with Windows (an operating-system component).

**This tool itself:** `HyperPort_all.exe` / `port.exe` / `bugfix.exe` and the source are not under any declared license, are for study and research only, and grant no trademark, patent or redistribution rights; the source contains no copied code from the third-party components above and cooperates with them only through process invocation and file paths. If you hold rights in any of these components and object to how it is referenced or distributed, please contact the user to stop distribution and handle it under the relevant license.

---

## 24. AI usage statement

This tool has had bugs fixed and some features added with AI assistance, and a human has confirmed VAB-device testing on this machine for both recovery zips and fastboot tgz files. If you hit a case not covered here, screenshot the console lines for "working directory / package size / file header / engine diagnostics" together, so the bug can be fixed with AI assistance.

---

## Appendix A: Common device scenarios

**A1 Android 11+, OTA zip → DSU:** drop the package → select it → full extraction → DNA unpacks to a directory → `port.exe` → verify the 14+5 lines (**fill in the target device's ColorOS values**) → LLNDK → step 16 strict mode → push → install DSU Sideloader on the phone.

**A2 Android 9/10 static → fastboot:** merge `system_ext` → 4 images remain → re-check the slot → flash system / product only; API 29 or dynamic partitions enter fastbootd first.

**A3 Android 7.1-and-older package with only `system.img`:** the required set is just `system`; type first_api values such as 13 / 24 / 25.

**A4 One package, many devices:** `bugfix.exe` item 3, enter the new codename and the 5 new-device build identity lines → choose `y` on exit to repack → follow the new device's first_api to zip or fastboot.

**Android 10 (API 29) and older do not produce a zip; the tool asks whether to try fastboot instead. Only Android 11 (API 30) and newer produce a zip for DSU.**

## Appendix B: Pre-flight checklist

- [ ] Fully backed up and verified restorable; phone battery > 50%, cable supports data
- [ ] USB debugging enabled and this PC authorized on the phone
- [ ] Path free of Chinese characters / spaces / special symbols and writable by the current user
- [ ] `tools\platform-tools\` has adb / fastboot and all 3 DLLs
- [ ] `tools\DNA\run.exe` starts and `configs` has not been deleted
- [ ] At least 64GB free disk space
- [ ] The original device's 5 build identity lines are recorded (**read before flashing**)
- [ ] The receiving device's `first_api_level` is known (be ready to type it if not)
- [ ] Section 1 has been read and accepted; a spare device is used, not the daily driver
- [ ] The PC meets the requirements
