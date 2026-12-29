# To-do

The next steps for this project, in order. The bigger picture is in [ROADMAP.md](ROADMAP.md).

**Picking up work (people and AI sessions)**

1. Take the first open item that needs nothing and whose issue has the label `agent-ready`. Only Jon adds that label.
2. Check the item against the current code first. If it's wrong or already done, correct this file instead.
3. One item, one branch, one draft pull request. Put `Closes #<issue>` in it, and move the item to Done here in the same pull request.
4. If an earlier automated pull request is still waiting in this repository, stop. Don't start another.
5. Never merge, release, change secrets or settings, or call something tested that wasn't run. Say what was not tested.
6. Items that need Jon, hardware, Windows, a server, a live deploy or a decision wait for him. Prepare what you can and say so in the issue.

New ideas go in as proposals, at the end, marked "proposal" under From.

## Open

### VAULT-01: The changelog lists every firmware change since 1.2.1

- **Milestone:** M1
- **Needs:** nothing
- **From:** review of Dec 29
- **Why:** Pull requests 29, 32 and 34 changed `firmware/main` on Dec 15, 2026, after release 1.2.1. The Unreleased section of the changelog mentions none of them, although CONTRIBUTING.md asks for an entry. One change is visible to users: damaged saved settings now stop the device from starting its services instead of being erased.
- **Where:** `Logs/CHANGELOG.md`
- **Done when:** Unreleased has an entry for each of pull requests 29 to 36, says which ones change the firmware, and says that no board test of them is recorded.
- **Issue:** none yet

### VAULT-02: Status pages agree with the firmware

- **Milestone:** M1
- **Needs:** nothing
- **From:** review of Dec 29
- **Why:** The recovery key and the saved retry limit shipped in 1.2.0, but these pages still call one or both missing: `FAQ.md` (lines 19 and 22), `docs/NO_GUESSING_CHECKLIST.md`, `docs/IMPLEMENTATION_PLAN.md` and the last list in `docs/VALIDATION.md`. `docs/ROADMAP_BOARDS_AND_ANDROID.md` says the T-Dongle-S3 still waits for its first hardware test and that only the PIN wraps the data key. `.github/CONTRIBUTING.md` sends security reports to a GitHub button that `.github/SECURITY.md` doesn't offer.
- **Where:** the six files above
- **Done when:** each page matches `docs/RECOVERY_KEY.md`, `docs/T_DONGLE_S3.md` and `.github/SECURITY.md`, dated evidence is left as it was written, and the link and spelling checks pass.
- **Issue:** none yet

### VAULT-03: The protocol page lists every diagnostics field, and a test keeps it that way

- **Milestone:** M1
- **Needs:** nothing
- **From:** review of Dec 29
- **Why:** Command `02 GET_USB_DIAGNOSTICS` sends `ahead_kib`, `ahead_decrypted`, `ahead_hits`, `heap_int`, `heap_int_max` and `heap_psram`. `docs/PROTOCOL.md` lists none of them. A test already compares the firmware with `tools/usb_diagnostics.py`, so the page can be checked the same way.
- **Where:** `docs/PROTOCOL.md`, `tests/test_usb_diagnostics.py`, `firmware/main/vault_msc.c` (read only)
- **Done when:** `python tests/run_checks.py --python-only` fails if a field in the firmware's format string is missing from the page, and passes with all of them listed.
- **Issue:** none yet

### VAULT-04: The release package states the right firmware version

- **Milestone:** M2
- **Needs:** nothing
- **From:** review of Dec 29
- **Why:** The flashing guide written by `tools/package_firmware.py` always says "CDC status reports 1.1". Firmware 1.2.x reports 1.2. The number is typed by hand in two places (`cdc_protocol.c` and `PROJECT_VER`), and no test runs the packager.
- **Where:** `tools/package_firmware.py`, a new `tests/test_package_firmware.py`, `tests/run_checks.py`
- **Done when:** a test packages a made-up build folder, finds the version from `PROJECT_VER` in the guide, checks the `SHA256SUMS`, and fails if `cdc_protocol.c` reports another major or minor version.
- **Issue:** none yet

### VAULT-05: The packager makes a full package for the T-Dongle-S3 too

- **Milestone:** M2
- **Needs:** nothing
- **From:** README roadmap
- **Why:** Releases since 1.2.1 carry one merged T-Dongle-S3 image that is attached by hand. The packager accepts only a build with octal PSRAM, which the T-Dongle-S3 doesn't have. Do VAULT-04 first.
- **Where:** `tools/package_firmware.py`, `tests/test_package_firmware.py`, `docs/T_DONGLE_S3.md`, `README.md`
- **Done when:** the packager takes a board name, refuses a build made for the other board, writes that board's name into the guide and `build-info.json`, and the test covers both boards and the refusal.
- **Issue:** none yet

### VAULT-06: A PIN that is too short gets the right message

- **Milestone:** M1
- **Needs:** nothing
- **From:** review of Dec 29
- **Why:** Changing the PIN to 1 to 5 characters, or to more than 63, answers "New PIN cannot be empty" (`api_change_pin_handler` in `vault_web.c`). First setup already says 6 to 63 bytes.
- **Where:** `firmware/main/vault_web.c`, `tests/host/test_web_storage.c`
- **Done when:** the host test sends a 5-character new PIN, gets the 6 to 63 bytes message, and confirms the old PIN still works.
- **Issue:** none yet

### VAULT-07: CI builds the Android app

- **Milestone:** M1
- **Needs:** nothing
- **From:** review of Dec 29
- **Why:** CI compiles only `PqUnlock.java`. A compile error in `MainActivity.java`, the manifest or `build.gradle` would go unseen. The app has no Gradle wrapper; its README names JDK 17, Gradle 8.13 and SDK Platform 36.1.
- **Where:** `.github/workflows/ci.yml` or a new workflow, `android/`
- **Done when:** a job runs `gradle :app:assembleDebug` with those versions on changes under `android/` and turns red on a compile error. It is not a phone test, and it leaves the required checks `build`, `test` and `lint` as they are.
- **Issue:** none yet

### VAULT-08: A desktop tool lists and extracts phone files from a removed card

- **Milestone:** M5
- **Needs:** nothing
- **From:** docs/ROADMAP_SECURITY_DEVELOPMENT.md, section 4
- **Why:** If the board breaks, only another board with this firmware can read the card. No tool on a computer can, even with the right PIN. This first part covers the phone and desktop file area only. The USB drive volume and its journal are a later item.
- **Where:** a new file in `tools/`, `tests/`, formats in `firmware/main/vault_storage.h` and `docs/RECOVERY_KEY.md`
- **Done when:** a host test writes files with the real `vault_storage.c`, the tool extracts them with the PIN and with the recovery key, and the hashes match. A wrong PIN, a changed byte and a cut-off file are refused. The tool never writes to the card and asks for the PIN instead of taking it on the command line.
- **Issue:** none yet

### VAULT-09: Large copies are measured on both boards

- **Milestone:** M3
- **Needs:** Jon, hardware, Windows
- **From:** docs/PERFORMANCE.md and docs/T_DONGLE_S3.md
- **Why:** The copy speed seen by the computer and the mount time of a volume with 32 KiB clusters are not measured on current firmware, and nothing over a few files has been copied to the T-Dongle-S3.
- **Where:** `docs/PERFORMANCE.md`, `docs/T_DONGLE_S3.md`, with `tools/usb_diagnostics.py` running
- **Done when:** each board has a dated row with firmware commit, card, a copy of at least 100 MB both ways, times, matching SHA-256 hashes and `errors=0`, or the failure that was seen.
- **Issue:** none yet

### VAULT-10: The rest of the hardware checklist has results

- **Milestone:** M3
- **Needs:** Jon, hardware, Windows
- **From:** docs/HARDWARE_VALIDATION.md
- **Why:** Steps 1 and 2 and parts of 3 and 5 have passed on a Waveshare board. Retry delays, settings after a restart, unplugging mid-transfer, damaged test cards and power loss are open, and the firmware merged on Dec 15 has no recorded board test.
- **Where:** `docs/HARDWARE_VALIDATION.md`
- **Done when:** steps 3 to 10 each have a dated result for the exact firmware commit, using a test card with nothing important on it.
- **Issue:** none yet

### VAULT-11: The vault builds in a two-slot layout next to the normal build

- **Milestone:** M4
- **Needs:** nothing
- **From:** docs/ROADMAP_SECURITY_DEVELOPMENT.md, section 1
- **Why:** Updates with a way back need two firmware slots. Only the lab app uses that layout today. The normal release, its flash addresses and its defaults must stay the same.
- **Where:** a new sdkconfig overlay in `firmware/`, `firmware/partitions.production.proposed.csv`, `.github/workflows/ci.yml`
- **Done when:** CI builds both boards in the two-slot layout, checks that each app fits its slot, doesn't publish those images, and shows that the normal builds still use the same partition table and addresses.
- **Issue:** none yet

### VAULT-12: Who signs updates, and what a signed update contains, is decided

- **Milestone:** M4
- **Needs:** Jon, decision
- **From:** docs/ROADMAP_SECURITY_DEVELOPMENT.md, section 1
- **Why:** The update code can't be written until it is settled who holds the signing key, where it is kept, whether older versions may be installed, and what happens if the key is lost. An AI session can draft the options.
- **Where:** `docs/PRODUCTION_SECURITY.md`
- **Done when:** the page states Jon's choice for each of those four questions, with the date.
- **Issue:** none yet

## Done

- VAULT-00: Roadmap and to-do list in one place, a link check that can fail, and a labeler that can start (Dec 29, 2026)
