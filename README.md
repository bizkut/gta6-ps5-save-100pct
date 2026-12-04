# GTA VI (PS5) 100% Save Companion

A small payload that installs a prepared **100% completion** save slot for
GTA VI (`PPSA38500`) on a jailbroken PS5. It does **not** bundle or fork a save
manager: it talks to an already-running **garlic-savemgr** on port `8082`.

- Adds the save to the **first free manual slot** (`SARC0000`…`SARC0014`).
- **Never overwrites** an existing save; if the slot is taken it aborts.
- If all 15 slots are full it notifies and changes nothing.

## Requirements

- Jailbroken PS5 with elfldr (`9021`).
- [garlic-savemgr](https://github.com/earthonion/garlic-savemgr) injected and
  serving on `8082` (download it from its own author; it is not included here).
- GTA VI `PPSA38500` installed.

## Steps

1. Inject `garlic-savemgr` and open its page once to confirm `8082` responds.
2. **Create a manual save of your current game and back it up** (export it with
   the manager) before injecting. `Continue` can select the newest/last-added
   manual save instead of your autosave; playing that save may overwrite the
   autosave at the game's next autosave.
3. **Close GTA VI completely** (do not leave it suspended).
4. Send this payload to elfldr:

   ```sh
   nc <ps5-ip> 9021 < gta6-save-100pct.elf
   # or
   curl --data-binary @gta6-save-100pct.elf http://<ps5-ip>:9021/
   ```

5. Wait for `auto100: installed 100% save into slot NNNN`.
6. Launch GTA VI and load the new save.

> An empty save profile works; no manual save is required beforehand. Keep at
> least one of the 15 manual slots free.

> **Autosave:** the installer leaves the autosave (`sdimg_sce_sdmemory`)
> untouched and only adds a free manual slot; existing manual save files are
> not modified. If you load/play the installed save, the game may later
> overwrite the autosave with that progress on its next autosave. In testing,
> autosave bytes were still unchanged after Continue selected the manual save.
> That is why you should keep a manual save and a backup of it before
> installing.
>
> In testing, `Continue` selected the newest manual save even when its ASAV
> header time was older than the autosave. To resume your own game, use
> **Load Game** and pick your save/autosave explicitly.

Progress log: `/data/garlic/auto100.log`.

## What it does

1. `GET /api/saves` on `8082`; finds used `SARC` slots for `PPSA38500`.
2. Picks the first free slot and builds the ASAV for it (new header time,
   slot name/index, trailer from the embedded key states).
3. `create_pfs`, uploads the save + `sce_sys`, then `import_check`
   (`exists:false` required) and `import_finish`.

Verified on two consoles: installs with and without existing saves; second run
selects the next slot (`0000` then `0001`). Empty-profile installs were launched
in-game and the saves worked.

## Troubleshooting

| Log | Meaning |
|---|---|
| `no manager on 8082` | inject garlic-savemgr first |
| `all slots full` | free one manual save and resend |
| `slot busy; refusing` | target directory appeared mid-install; resend |
| `create_pfs failed` | manager version rejected the size GET (check its log) |

## Build

```sh
python3 tools/mkblob.py
make PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
```

`src/blob.h` is generated from `assets/` and is not committed.

## License

Original payload code: MIT (see `LICENSE`). Assets under `assets/` are save
data prepared for this installer; garlic-savemgr is a separate project by
earthonion and is **not** included or relicensed here.

Not affiliated with Rockstar Games or Take-Two Interactive. Use on consoles you
own.
