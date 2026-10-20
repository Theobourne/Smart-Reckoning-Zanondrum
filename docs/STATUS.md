# Master's Thesis — Where I Am

**Title:** Network Traffic Reduction for NPC in the First-Person Shooter Zandronum Using AI Methods Taking Account Player Behavior

**Working name:** Smart Reckoning
**Author:** Teoman Dogan · **Supervisor:** Dr. Tautvydas Fyleris
**Kaunas University of Technology, Faculty of Informatics** · Updated 20 Oct 2026 (evening)

## The idea in one paragraph

Zandronum (multiplayer Doom) sends network updates for monsters ("NPCs"). Server and client both run the same small neural network (a GRU) that predicts where each monster moves next. The server sends a correction only when the real position differs from the prediction by more than a threshold. That threshold is relaxed for monsters the player isn't paying attention to (far away, behind the player, not in combat):

`T_dynamic = T_base × (1 + α × (1 − I_player))`

## Done

- **Semester 1:** problem definition, literature review, proposed architecture → `FirstSemester/FinalProjectReport.pdf`
- **Semester 2:** tools analysis, quality criteria, six-phase plan, review of the networking source code → `ClaudeSubFolder/Semester2ReportThesisProject.pdf`
  - Key finding: the engine already sends only the fields that changed, so the target is the leftover correction traffic.
  - Monsters only exist in co-op, survival and invasion modes, so all experiments run in co-op.
- The prebuilt Zandronum 3.2.1 is installed (`ZandronumSetup/`).

## Not done yet

No code, no data, no measurements, no trained model.

## Semester 3 — now (practical work)

- [x] **Step 1: Build Zandronum 3.2.1 from source.** Done 20 Oct 2026.
  - Server-only build in WSL 2 (Ubuntu 24.04) with `SmartReckoning/build_server_wsl.sh` → `~/zandronum/build/zandronum-server` (reports `3.2.1-r250804-2140`, same as the installed exe)
  - Start it with `SmartReckoning/run_server_wsl.sh [map]`; it prints the address to join
  - Join from PowerShell in `ZandronumSetup`: `.\zandronum.exe -iwad doom2.wad -connect <WSL IP>:10666`
  - Tested: the stock Windows client connected and played MAP01 co-op; monsters behave normally
- [ ] **Step 2: Instrumentation and baseline.** In progress (20 Oct 2026).
  - [x] Code repository `smart-reckoning` set up: stock 3.2.1 as the first commit, every thesis change as its own commit. Delivered as `SmartReckoning/smart-reckoning.bundle`.
  - [x] Server instrumentation (`engine/src/smartreckoning/`, `+sr_log 1`): counts every message by cause (monster, missile, player, other actor, world), packets and bytes on the wire, and writes per-tic CSV logs of monsters and players
  - [x] Unattended bot runs (`scripts/bot_run.sh`): first MAP01 vs NUTS baseline, see `docs/findings.md` in the repo. Logs are in `data/runs/`.
  - [ ] Clone the repo in WSL, push it to a private GitHub repo, build (see README)
  - [ ] Human-played baseline runs on MAP01 and NUTS (and repeat the bot runs several times for statistics)
- [ ] Step 3: Collect monster trajectories, train the GRU, and compare it offline against linear dead reckoning (first real result)
- [ ] Step 4: Export to ONNX, run it inside the engine, and check that server and client predict identically
- [ ] Step 5: Add the relevance factor and adaptive threshold, then run live A/B tests

**Semester 4:** continuous learning (weight updates), full experiments, writing the thesis and the defence.

## Finding from the 3.2.1 source (20 Oct 2026) — important for the method

The engine does **not** use dead reckoning with an error threshold for monsters. It is event-driven:

- The client walks each monster forward along its current direction (`movedir`) on its own.
- The client never chooses a new direction ("Don't decide a new chase dir in client mode", `p_enemy.cpp`).
- Each time the server's `P_NewChaseDir` picks a new direction, it sends `SERVERCOMMANDS_MoveThing(actor, CM_X|CM_Y|CM_Z|CM_MOVEDIR)`.

So most routine monster traffic is **direction-change messages**. The "direct route" choice in `P_NewChaseDir` is deterministic given the target's position; only the fallback directions use the random number generator. Possible reframing: client and server both predict the next direction (an 8-way classification, close to Duarte Jr. et al.), and the server only sends when the prediction is wrong, or when the position error exceeds the relevance-scaled threshold. Step 2 will measure how many messages this could save.

## First baseline (bot runs, 20 Oct 2026, one client, 90 s each)

| | MAP01 | NUTS |
|---|---|---|
| Traffic to the client | 1.9 KB/s | **75.5 KB/s** |
| Share caused by monsters | 10% | **92%** |
| Monster movement messages | 11 /s | 7,310 /s |
| … of which direction changes | 84% | **97%** |
| Direction changes where the monster did not move | 2.6% | **26%** |
| "Direct route" rule guesses the new direction | 33% | 16% |

So in crowded maps, monster direction-change messages are almost all the traffic. A quarter of them describe monsters that are stuck, which is a cheap saving and a good non-ML baseline. Simple rules predict the direction poorly, which leaves room for a learned model that knows about blocking.

## Things to check early

- ~~How the stock engine decides when to send a monster update.~~ Answered above; Step 2 measures the volume.
- Doom monsters move in steps in 8 directions, with randomness. Compare the GRU against a simple "keep the same direction" baseline as well as linear dead reckoning.
- The GitHub mirror cited in the semester 2 report (`doomtech/zandronum`) stops at version 2.0. Cite the official repository instead: `foss.heptapod.net/zandronum/zandronum-stable`.

---

*This file is the progress log of the thesis. Paths like `FirstSemester/...`, `ClaudeSubFolder/...` and `data/runs/` refer to the `Thesis Project` folder on Windows, not to this repository. A copy is kept there as `THESIS_STATUS.md`.*
