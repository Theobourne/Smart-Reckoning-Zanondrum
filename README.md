# Smart Reckoning

Code for the Master's thesis **"Network Traffic Reduction for NPC in the First-Person Shooter Zandronum Using AI Methods Taking Account Player Behavior"**, by Teoman Dogan, Kaunas University of Technology, Faculty of Informatics. Supervisor: Dr. Tautvydas Fyleris.

The aim is to reduce the network traffic a Zandronum server sends about monsters ("NPCs"). Server and client run the same learned predictor of monster movement, and the server only sends an update when the client's prediction would be wrong by more than a threshold. The threshold is relaxed for monsters the player is not paying attention to.

## Repository layout

| Path | What it is |
|---|---|
| `engine/` | Zandronum 3.2.1 source. The first commit is the unmodified official release; every later change is a separate commit, so `git log -p -- engine` shows exactly what the thesis changed. |
| `engine/src/smartreckoning/` | Thesis code inside the engine (instrumentation now, prediction later). Every hook into stock code is marked `[SR]`. |
| `scripts/` | Build and run scripts (WSL / Ubuntu 24.04). |
| `analysis/` | Python scripts that read the CSV logs. |
| `docs/` | [STATUS.md](docs/STATUS.md) (progress log), [findings.md](docs/findings.md) (results), [DECISIONS.md](docs/DECISIONS.md) (decisions and plan), [BRIEF.md](docs/BRIEF.md) (official brief). |
| `data/` | Local only, ignored by git. |

Game data (`doom2.wad`, `NUTS.WAD`) is not in the repository. `doom2.wad` is commercial. NUTS is from the [idgames archive](https://www.doomworld.com/idgames/levels/doom2/Ports/m-o/nuts).

## Build and run (WSL)

The working copy lives in the Windows folder `C:\KaunasTechnicalUniversity\Thesis Project\smart-reckoning`, which WSL sees as `/mnt/c/KaunasTechnicalUniversity/Thesis Project/smart-reckoning`. Build output goes to `~/.cache/smart-reckoning/` in WSL, because compiling on the Windows drive is slow (see `scripts/common.sh`).

```bash
cd "/mnt/c/KaunasTechnicalUniversity/Thesis Project/smart-reckoning"
bash scripts/build_server.sh      # once, and after every code change
bash scripts/run_server.sh        # MAP01, measurement on
bash scripts/run_server.sh nuts   # NUTS.WAD
```

The run script prints the command to join from the stock Windows Zandronum 3.2.1 client. The build is stamped with the official 3.2.1 revision (`engine/src/gitinfo.h`), so the stock client is accepted.

## Unattended bot runs

`scripts/bot_run.sh <map01|nuts> [seconds] [bots]` runs the server with bots and a headless spectator client, so measurements can be repeated without a human player. Build the client once with `scripts/build_headless_client.sh`.

## Measurement (Step 2)

With `+sr_log 1` (on by default in `run_server.sh`) the server writes four CSV files per map to `sr_logdir`:

| File | Rows | Content |
|---|---|---|
| `*_stats.csv` | one per second | packets, raw and wire bytes, messages and bytes per cause (monster, missile, player, other actor, world), monster MoveThing and direction-change messages |
| `*_commands.csv` | one per command type and cause | totals for the whole map, written when the map ends or the server stops |
| `*_monsters.csv` | one per awake monster per tic | position, velocity, angle, `movedir`, `movecount`, target, sprite/frame, and the messages sent about it that tic |
| `*_players.csv` | one per player per tic | position, velocity, view angles, health, buttons |

Bytes are attributed to the actor whose code caused the command (the actor being ticked), and MoveThing messages to the actor they describe. Console command `sr_stats` prints the totals so far. Other settings: `sr_log_monsters`, `sr_log_players`, `sr_log_every N`.

The instrumentation only observes. With `sr_log 0` the server behaves exactly like stock 3.2.1.

Summarise a run:

```bash
python3 analysis/summarize_run.py "/mnt/c/KaunasTechnicalUniversity/Thesis Project/data/runs"
```

## Key findings so far

- Zandronum does not use threshold-based dead reckoning for monsters. The client walks each monster along its current `movedir`, and the server sends `MoveThing(x, y, z, movedir)` every time `P_NewChaseDir` picks a new direction.
- A small MLP predicts these direction choices from client-knowable information. Running live in the server (shadow mode, `+sr_shadow 1`), it would make about 54% of all traffic unnecessary on the crowded NUTS map, and about 74% with shared random numbers (`+sr_shared_rng 1`). On classic maps the saving is 2–3%, because monsters cause little of the traffic there.

Details in [docs/findings.md](docs/findings.md).
