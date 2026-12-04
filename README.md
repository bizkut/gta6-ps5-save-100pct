# GTA VI PS5 — 100% Save Install Payload (standalone)

A single ELF you send to a jailbroken PS5. It creates a **new** save slot for
GTA VI (`PPSA38500`) containing a prepared 100% completion save. No PC-side
manager and no external save manager are required: the payload is a forked
GarlicMgr that runs its own server on `8092` only for its install steps.

- Never overwrites an existing manual save.
- Picks the first free manual slot (`SAVEDATASARC0000` … `SARC0014`).
- If all 15 slots are full, it aborts and notifies instead of replacing anything.

## Before you inject

1. **Create a manual save of your current game and back it up** (export it with
   a manager) before injecting.
2. **Close GTA VI completely** (do not leave it suspended).

> An empty save profile also works; playing first is not required, but keeping a
> manual save and a backup is recommended.

> **Autosave:** the installer leaves the autosave (`sdimg_sce_sdmemory`)
> untouched and only adds a free manual slot. If you load/play the installed
> save, the game may overwrite the autosave with that progress on its next
> autosave. To resume your own game, use **Load Game** and pick your save
> explicitly.

## Inject

```sh
nc <ps5-ip> 9021 < gta6-save-100pct.elf
# or
curl --data-binary @gta6-save-100pct.elf http://<ps5-ip>:9021/
```

Wait for `auto100: installed 100% save into slot NNNN`, then launch GTA VI and
load the new save.

## What it does

1. Starts its own manager (fork of garlic-savemgr) on `8092`.
2. Enumerates saves itself, chooses the first free `SAVEDATASARCxxxx` slot.
3. Creates a PPR PFS image, uploads the prepared ASAV + `sce_sys`, and finalizes
   it through the native remount with an exact SFO read-back.
4. Runs `import_check` before installing; if the target directory exists it
   aborts.
5. Registers the save and notifies.

Progress log: `/data/garlic/auto100.log` on the console.

## Compatibility

- GTA VI `PPSA38500` on PS5; confirmed installs on two consoles.
- Jailbroken console with elfldr (`9021`).
- In-game load confirmed on a console, including an empty-profile install.
- Not affiliated with, or endorsed by, Rockstar Games or Take-Two.

## Build (macOS)

```sh
export LLVM_CONFIG=/tmp/llvm22/bin/llvm-config   # SDK clang wrapper needs a bindir
python3 tools/mkui.py                            # generates src/ui.h
python3 tools/mkblob.py                          # generates src/auto100_blob.h from assets/
make PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
```

CI builds the same way in `ps5freebsd/ps5-payload-sdk:clang18`.

## Troubleshooting

| Log | Meaning |
|---|---|
| `all save slots full` | free one manual save and resend |
| `slot busy; refusing` | target appeared mid-install; resend |
| `create_pfs failed` | this console/firmware path rejected the size GET |
| `no uid` | foreground user not resolvable; close the game and retry |

## Licence / credits

This tree derives from garlic-savemgr
(https://github.com/earthonion/garlic-savemgr), which as of 2026-12-04 has no
LICENSE file. It is published by the owner of this repository, who considers
the upstream permissive for this use; no license is asserted for
upstream-derived portions. Keep attribution in redistributions.

Not affiliated with Rockstar Games or Take-Two. Use on consoles you own.
