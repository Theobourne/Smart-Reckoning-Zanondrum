# Master's Thesis — Where I Am

**Title:** Network Traffic Reduction for NPC in the First-Person Shooter Zandronum Using AI Methods Taking Account Player Behavior

**Working name:** Smart Reckoning
**Author:** Teoman Dogan · **Supervisor:** Dr. Tautvydas Fyleris
**Kaunas University of Technology, Faculty of Informatics** · Updated 26 Oct 2026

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
  - Server-only build in WSL 2 (Ubuntu 24.04), stamped `3.2.1-r250804-2140` like the official exe, so the stock Windows client connects
  - Tested: the stock Windows client played MAP01 co-op on it; monsters behave normally
- [ ] **Step 2: Instrumentation and baseline.** In progress.
  - [x] Repository `smart-reckoning` in the Thesis Project folder: stock 3.2.1 as the first commit, every thesis change as its own commit (21 Oct 2026)
  - [x] Server instrumentation (`engine/src/smartreckoning/`, `+sr_log 1`): counts every message by cause (monster, missile, player, other actor, world), packets and bytes on the wire, and writes per-tic CSV logs of monsters and players
  - [x] Unattended bot runs (`scripts/bot_run.sh`): first MAP01 vs NUTS baseline, see [findings.md](findings.md). Logs are in `Thesis Project/data/runs/`.
  - [ ] Build the instrumented server in WSL from this folder (`scripts/build_server.sh`)
  - [x] Repeated bot runs, 5 per map (`data/runs/batch1`, [findings.md](findings.md) section 3), 21 Oct 2026
  - [ ] Human-played baseline runs on MAP01 and NUTS (to check that bots are a fair stand-in)
  - [ ] Agree the method change with Dr. Fyleris: predict a monster's next direction instead of its next position
  - [ ] Optional: push to a private GitHub repo as a backup
- [ ] **Step 3: Offline direction model.** In progress.
  - [x] Decision log in the server (`*_decisions.csv`: what each monster knew when it turned, and what it chose), 26 Oct 2026
  - [x] Dataset 1: MAP01–06 and NUTS, 2 bot runs each, ~2.5 M decisions
  - [x] First experiment (findings.md section 4): Doom's own rule predicts 94% of NUTS decisions, and a small neural network learns it from data alone (93.7%)
  - [x] Shadow mode (findings.md section 5): the model runs live in the server; on NUTS a model-equipped client would make ~54% of all traffic unnecessary, 26 Oct 2026
  - [x] Shared random numbers (findings.md section 6): with model v2, 99.9% of NUTS turns predicted, ~74% of all traffic avoidable; 26 Oct 2026
  - [x] Game-impact test, 10 runs per setting on MAP01 and NUTS: no measurable change in monster behaviour or difficulty (findings.md section 6), 26 Oct 2026
  - [ ] More normal-map training data (models are 99% NUTS-trained)
  - [ ] Real model-equipped client instead of the shadow client, with error measurements and a WSL build to watch
  - [ ] GRU version of the direction model, to compare with the MLP
  - [ ] Learned player-relevance model (chance a monster affects the player soon), to set the tolerance
  - [ ] More maps (Cacowards) and custom-monster mods, where no hand-written rule exists
- [ ] Step 4: Export to ONNX, run it inside the engine, and check that server and client predict identically
- [ ] Step 5: Add the relevance factor and adaptive threshold, then run live A/B tests

**Semester 4:** continuous learning (weight updates), full experiments, writing the thesis and the defence.

## Finding from the 3.2.1 source (20 Oct 2026) — important for the method

The engine does **not** use dead reckoning with an error threshold for monsters. It is event-driven:

- The client walks each monster forward along its current direction (`movedir`) on its own.
- The client never chooses a new direction ("Don't decide a new chase dir in client mode", `p_enemy.cpp`).
- Each time the server's `P_NewChaseDir` picks a new direction, it sends `SERVERCOMMANDS_MoveThing(actor, CM_X|CM_Y|CM_Z|CM_MOVEDIR)`.

So most routine monster traffic is **direction-change messages**. The "direct route" choice in `P_NewChaseDir` is deterministic given the target's position; only the fallback directions use the random number generator. Possible reframing: client and server both predict the next direction (an 8-way classification, close to Duarte Jr. et al.), and the server only sends when the prediction is wrong, or when the position error exceeds the relevance-scaled threshold. Step 2 will measure how many messages this could save.

## Baseline (bot runs, 5 per map, one client, 90 s each; 21 Oct 2026)

| | MAP01 | NUTS |
|---|---|---|
| Traffic to the client | 1.87 ± 0.08 KB/s | **101 ± 23 KB/s** |
| Share caused by monsters | 8.5 ± 2.5% | **92.9 ± 0.6%** |
| Monster movement messages | 10 ± 6 /s | 9,017 ± 1,228 /s |
| … of which direction changes | 75 ± 4% | **94 ± 2%** |
| … for monsters that did not move | 0.3 ± 0.4% | **18 ± 4%** |

So in crowded maps, monster direction-change messages are almost all the traffic. About a fifth of them describe monsters that are stuck, which is a cheap saving and a good non-ML baseline. Simple rules predict the direction poorly (see findings.md section 2), which leaves room for a learned model that knows about blocking.

## Things to check early

- ~~How the stock engine decides when to send a monster update.~~ Answered above; Step 2 measures the volume.
- Doom monsters move in steps in 8 directions, with randomness. Compare the GRU against a simple "keep the same direction" baseline as well as linear dead reckoning.
- The GitHub mirror cited in the semester 2 report (`doomtech/zandronum`) stops at version 2.0. Cite the official repository instead: `foss.heptapod.net/zandronum/zandronum-stable`.

---

*This file is the progress log of the thesis. Paths like `FirstSemester/...`, `ClaudeSubFolder/...` and `data/runs/` refer to the `Thesis Project` folder on Windows (one level above this repository).*
