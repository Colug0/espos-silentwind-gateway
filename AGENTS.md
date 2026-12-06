# espos-silentwind-gateway

ESP-IDF 6 firmware for a **classic ESP32** (WROOM-32 DevKit, ESP32-D0WD-V3,
chip revision 3.0, 4 MB flash, **no PSRAM**). It holds a BLE connection to a
**Silentwind hybrid wind/solar charge controller** (Microchip BM77 radio,
advertises as `WIN-POWER`), asks it for live data once a second and sends the
values to Signal K as deltas over **UDP**, to a server data connection of type
Signal K / UDP.

Built on **espOS** (`espos/` submodule, pinned to a release tag): WiFi,
provisioning portal, config store and web UI, REST, mDNS, health watchdog,
logs, core dump and signed OTA are espOS. **espOS's Signal K client is not
built:** without PSRAM its 51 KB and a TLS handshake do not fit next to WiFi
and NimBLE (see "Board facts"). This repo is the BLE link, the decoding and
the UDP sender.

## Layout

| Path | What |
|---|---|
| `main/` | `app_main.c` (espOS start; the gateway starts in its `before_network` hook), `ble_link.c` (NimBLE central), `gateway.c` (task: scan, connect, poll, timeouts, backoff), `sk_udp.c` (UDP sender), `config/silentwind.json` (settings) |
| `components/silentwind_proto` | Frame codec: live-data request, checksum, decoding, reassembly of split notifications. Signal K delta JSON (`silentwind_delta.c`). Plain C, no ESP-IDF |
| `test/host` | Host tests with real controller replies: `bash test/host/run.sh` (gcc, no ESP-IDF). CI job `host-test` |

## The controller (BM77) and its protocol

* **Discover only the transparent UART service**
  `49535343-fe7d-4ae5-8fa9-9fafd205e455`, then the characteristics inside its
  handle range. A characteristic discovery over the whole handle range gets a
  Read By Type answer that mixes 16-bit and 128-bit entries, which BlueZ
  rejects (bluez/bluez#2975); inside the service there are only 128-bit
  entries.
* Notify: `49535343-1e4d-4bd9-ba61-23c647249616`. Write:
  `49535343-8841-43f4-a8d4-ecbe34729bb3`, **write without response** only;
  the BM77 rejects a write request. The controller offers an MTU of 130.
* Frame: 42 bytes, `EB 90 EB 90 | addr | cmd | 00 20 | 32 data bytes |
  sum16 BE` (sum over bytes 4..39). Live-data request: `EB90EB9000000020`,
  32 zero bytes, `0020`. Answer: cmd `0x06` from addr `0x29`, one
  notification.
* Data, big-endian: byte 0 bit `0x40` wind turbine braked; 2-3 battery V/2560;
  4-5 wind V/2560; 6-7 solar V/2560; 8-10 wind W/12800 (24 bit); 11-13 solar
  W/12800; 14-15 wind A/1280; 16-17 solar A/1280. Battery current is
  (Pwind + Psolar) / Vbattery.
* **Never send cmd `0x04`.** It writes the controller's settings.
* The controller takes one connection. While the phone app is connected the
  gateway cannot connect, and the other way round.

## Invariants

1. **Bluetooth callbacks copy and return.** They run on the NimBLE host task;
   anything that waits (sending, NVS) runs on the gateway's own task.
2. **A stale value never looks fresh.** When the controller stops answering,
   stop sending its values rather than repeating the last ones.
3. **Only the live-data request goes to the controller.** No other command,
   no settings write.

## Board facts that bite

* **No PSRAM.** Internal RAM is the only heap (187 KB free at `app_main`).
  Measured per stage on the WROOM-32: httpd 29 KB, WiFi 45 KB, NimBLE 37 KB,
  OTA 10 KB, mDNS 6 KB, espOS's Signal K client 51 KB. With that client
  NimBLE failed to start, and after one TLS handshake the largest free block
  was 16 KB, too small for the next (24 KB). So: no `espos_sk`, deltas over
  UDP, NimBLE started before the network (it then leaves the rest in one
  block), smaller WiFi and NimBLE buffers (`sdkconfig.defaults`). About 95 KB
  stay free. The gateway logs heap and stack reserve once a minute; check
  them after every change.
* **4 MB flash:** each app slot is 1728 KB. Check the image size after every
  change that adds a component. Measured on espOS 0.37.0 with the same GATT
  calls: NimBLE 1476 KB, Bluedroid 1604 KB. That is why this firmware uses
  NimBLE and not espos_ble's Bluedroid GATT client; it follows espos_ble's
  flow (service-filtered discovery, write without response), not its code.
* The DevKit's auto-reset into download mode does not work on the bench
  board: hold BOOT, press EN, release BOOT.
* `espos_start_opts_t.board` is `"ESP32-WROOM-32 DevKit"` and the CMake
  project name is `silentwind_gw`. Never change either: OTA and the registry
  match on them.

## Build

ESP-IDF v6.1.1 in WSL2 (Ubuntu), the version in `.idf-version`. Always build
through the wrapper, never bare `idf.py build`:

```bash
. ~/esp/esp-idf-v6.1.1/export.sh
git submodule update --init --recursive
scripts/build.sh -B build build
```

ESP-IDF refuses a project path that contains spaces, and building on `/mnt/c`
is slow: mirror a Windows checkout into WSL with `rsync -a --delete`
(excluding `build*/`, `managed_components/`, `sdkconfig*`,
`dependencies.lock`, `secure_boot_signing_key.pem`) and build there.

**Windows checkouts:** espOS has no `.gitattributes`, so with
`core.autocrlf=true` its shell scripts arrive with CRLF and fail in WSL
("bash\r"). Set `git -C espos config core.autocrlf false` and check the
submodule out again.

Flash from Windows with esptool, always with `@flash_args` (it also resets
`otadata`):

```powershell
cd \\wsl$\Ubuntu\home\thomas\dev\espos-silentwind-gateway\build
py -m esptool --chip esp32 -p COMx -b 460800 --before default-reset --after hard-reset write-flash "@flash_args"
```

Zero warnings is the gate; CI fails on compiler, linker and CMake warnings.
sdkconfig: espOS's defaults first, this repo's `sdkconfig.defaults` holds only
what differs, a git-ignored `sdkconfig.local` takes bench overrides. Defaults
reach a fresh `sdkconfig` only, so delete it after changing any of them.

Verify on the device: `curl http://<device>/api/v1/logs?limit=200`,
`/api/v1/system/info`. On the server: the paths under
`/signalk/v1/api/vessels/self/electrical`, their timestamps one second apart.
The history API fills gaps with the last value, so it cannot show outages.

## The test server is the boat

The only Signal K server is the owner's boat server, and the only controller
is the one on board. **Every contact with either needs the owner's approval
first**: connecting, sending a request, flashing, and above all any PUT or
delta that changes state there. Say what will be sent and what it changes,
then wait. Never sign in on the owner's behalf.

## Never commit

WiFi SSIDs or passwords, server IPs or hostnames, Bluetooth addresses, API
keys, tokens, `*.pem`, or any other boat configuration: not in source,
`sdkconfig.defaults` or Kconfig defaults. Site config lives in NVS.

## Licensing

Apache-2.0. Every file carries the two SPDX lines. Code taken from espOS keeps
its copyright line and names its origin. Runtime and bundled dependencies stay
permissive.

## Commits and pull requests

* Conventional Commits, `<type>(<scope>): <subject>`, imperative, lower case,
  no trailing period, subject at most 50 characters. PR titles become the
  release notes.
* Types: `feat`, `fix`, `perf`, `refactor`, `revert`, `docs`, `test`, `build`,
  `ci`, `chore`. Scopes: `ble`, `proto`, `sk`, `ci`, `deps`.
* Commits end with `Co-Authored-By: Claude …`, PR descriptions with
  "🤖 Generated with Claude Code".
* Every change goes through a pull request from its own branch; nothing is
  pushed to `main` directly. One logical change per PR. Squash-merge every
  PR with the PR title as the subject:
  `gh pr merge N --squash --subject "<PR title> (#N)" --match-head-commit <sha>`.
* CodeRabbit reviews each PR (`.coderabbit.yaml`, profile "assertive"). Check
  every comment against the code: fix what holds, answer what does not with
  the reason. A reply on a review thread ends with
  `_🤖 Addressed by [Claude Code](https://claude.com/claude-code)_`; resolve
  the thread after answering. If no review starts, comment
  `@coderabbitai review`.
* No version bumps in feature or fix PRs; release-please owns `version.txt`.
  Its release PR gets no checks (opened with the workflow token): close and
  reopen it once by hand.
* Never commit, push or merge unless the owner asks.

## Pull requests to other repos

Read the target repo's own `AGENTS.md`, `CONTRIBUTING` and pull request
template first; their rules win. AI attribution stays unless the target repo
asks for none. Land espOS changes first, then bump the submodule here in a
separate PR.

## Comments and docs

Comments say why, not what. No development narrative in comments or docs;
that is git history. Docs follow espOS's style: lead with what the reader does
or gets, short sentences, a number or file name rather than an adjective.
Write **Signal K** with a space and **espOS** with a small e.
