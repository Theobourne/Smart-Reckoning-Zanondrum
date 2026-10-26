# Findings

## 1. How Zandronum 3.2.1 sends monster movement (source reading, 20 Oct 2026)

**Short version:** monster updates are event-driven, not threshold-driven.

- The client simulates monster walking itself. In client mode `A_Chase` still moves the monster along its current `movedir`, but it never picks a new direction: `p_enemy.cpp` says "Don't decide a new chase dir in client mode".
- Picking a direction happens only on the server, in `P_NewChaseDir` (and `P_RandomChaseDir`, `P_TryWalk` failures). At every exit of `P_NewChaseDir` the server calls `SERVERCOMMANDS_MoveThing(actor, CM_X|CM_Y|CM_Z|CM_MOVEDIR)`. This message resynchronises the position and announces the new direction.
- A monster picks a new direction when `movecount` runs out, which is a random 0–15 steps after the last pick, or when it is blocked.
- `RemoveUnnecessaryPositionUpdateFlags` and `CheckPositionReuse` (`sv_commands.cpp`) drop fields that were already sent this tic or that haven't changed. This is the "only changed fields" behaviour noted in the semester 2 report.
- There is no error threshold: the server never compares a client-side prediction against the real position.

**The direction choice itself.** `P_NewChaseDir` first tries the direct route: diagonally towards the target if both axis offsets exceed 10 map units, otherwise along the dominant axis. Only if that is blocked does it try other directions, using the random number generator `pr_newchasedir`. So a large part of each decision is a deterministic function of state the client already has (monster position, target position), and the random part is confined to obstacles.

**What this means for the method.** The "residual correction traffic" the thesis targets is mainly these direction-change messages. One natural formulation:

- Client and server run the same predictor of the next `movedir` (a 9-class classification over 8 directions plus "no direction") at the moments a monster would choose.
- The server sends a MoveThing only when the prediction is wrong, or when the accumulated position error exceeds the relevance-scaled threshold `T_dyn = T_base · (1 + α(1 − I_player))`.

This is close to the classification idea of Duarte Jr. et al. (2020), and it is measurable: Step 2 counts direction-change messages and `analysis/summarize_run.py` checks how often two trivial predictors ("same direction", "direct route") would already be right.

Open questions to settle with data:

1. What share of monster bytes are MoveThing messages, compared with state changes, attacks, sounds and deaths?
2. How does that share grow from MAP01 to NUTS?
3. How often does the direct-route rule predict the direction correctly, i.e. how much is left for a learned model?

## 2. First baseline measurements (20 Oct 2026, bot runs)

**Runs:** `20261020-195410_bots_map01_map01` and `20261020-195555_bots_nuts_map01` (copied to `Thesis Project/data/runs`; the NUTS monster file, 400 MB, was not kept). **Setup:** `scripts/bot_run.sh` (instrumented server and 2 bots, with one headless spectator client receiving the traffic), co-op, skill 3, 90 s each, run in Claude's cloud workspace. These are single runs, so treat them as indicative until repeated.

| | MAP01 | NUTS |
|---|---|---|
| Monsters alive / awake (mean) | 23 / 5 | 10,594 / 1,137 |
| Traffic to the client (wire, after Huffman) | 1.9 KB/s | **75.5 KB/s** |
| Share of command bytes caused by monsters | 10% | **92%** |
| Monster MoveThing messages | 11 /s | 7,310 /s |
| … of which direction changes | 84% | **97%** |
| MoveThing share of monster bytes | 62% | 85% |
| Direction changes per awake monster | ~1.9 /s | ~6.3 /s |
| Direction-change messages where the monster did not move that tic | 2.6% | **26%** |
| "Same direction" predictor correct | 21% | 20% |
| "Direct route" predictor correct | 33% | 16% |

**Reading:**

1. At high monster density, monster traffic dominates and is almost entirely direction-change MoveThing messages. This confirms the target from section 1 with data.
2. In crowds, monsters re-pick a direction much more often, and a quarter of those messages describe a monster that did not move at all (blocked by other monsters). Suppressing or batching these is a cheap first saving, independent of any learned model. It could serve as a strong non-ML baseline for the thesis.
3. The trivial predictors are weak, especially in crowds where the direct route is usually blocked and the random fallback in `P_NewChaseDir` decides. A learned model needs features about blocking (neighbouring monsters, walls), not only the target direction.

**Caveats:** bots are not humans, the numbers are for one client (traffic scales with the number of clients), and the runs are not yet seeded for exact repetition.

## 3. Repeated baseline (21 Oct 2026, batch1)

**Setup:** 5 runs per map with `scripts/bot_run.sh <map> 90 2` (2 bots, 1 headless spectator client, co-op, skill 3), run in Claude's cloud workspace. "Did not move" is now counted by the server itself (`monster_stuck_dirchange_msgs`), so it no longer depends on `sr_log_every`. Logs are in `Thesis Project/data/runs/batch1/`; the NUTS monster files were not kept. Produced with:

```bash
python3 analysis/aggregate_runs.py "<Thesis Project>/data/runs/batch1" batch1 --csv batch1_per_run.csv
```

Mean ± standard deviation over 5 runs:

| | MAP01 | NUTS |
|---|---|---|
| Traffic to the client (wire) | 1.87 ± 0.08 KB/s | **101 ± 23 KB/s** |
| Packets per second | 45.6 ± 3.2 | 153 ± 23 |
| Share of command bytes caused by monsters | 8.5 ± 2.5% | **92.9 ± 0.6%** |
| Monster MoveThing messages per second | 10 ± 6 | **9,017 ± 1,228** |
| … of which direction changes | 74.6 ± 3.7% | **94.3 ± 2.0%** |
| Direction changes for monsters that did not move that tic | 0.3 ± 0.4% | **17.9 ± 4.2%** |
| Awake monsters (mean) | 4.1 ± 1.5 | 1,655 ± 317 |
| Direction changes per awake monster per second | 1.7 ± 0.4 | 5.2 ± 0.5 |

**Reading:**

- The single-run results in section 2 hold up. On a crowded map, monsters cause about 93% of the traffic with very little spread between runs, and about 94% of their movement messages are direction changes.
- The share of direction changes for stuck monsters is about 18% (range over runs 13–24%). The single run in section 2 (26%) was on the high side, so 18% is the figure to quote.
- Total NUTS traffic varies a lot between runs (± 23%), because it depends on how many monsters the bots wake up. Per-monster rates are much more stable. When comparing methods later, compare against the same runs (paired), or normalise by awake monsters.

## 4. First direction-prediction experiment (26 Oct 2026, dataset1)

**Data:** `scripts/bot_run.sh <map> 120 3` with the decision log on (`*_decisions.csv`, one row per `P_NewChaseDir` call), Doom II MAP01–MAP06 and NUTS, 2 runs each: about 2.5 million decisions, 99% from NUTS. Run with `analysis/train_direction_model.py`; results in `Thesis Project/data/runs/dataset1/train_full.json`.

**Question:** when a monster picks a new direction (each pick costs one MoveThing message today), how often can a predictor that uses only client-knowable information guess the choice? Every correct guess is a message that would not need sending, if the client knew when the decision happens.

**Predictors:** keep the same direction; head straight for the target; Doom's own `P_NewChaseDir` rule given the free directions, with its two random choices set to their likely outcome ("doomrule"); an MLP neural network (64-32); gradient-boosted trees; and a hybrid MLP that also gets the rule's guess.

Train on run 1, test on run 2 (share of direction decisions predicted exactly):

| Map | same | direct | doomrule | MLP | GBT | hybrid | test decisions |
|---|---|---|---|---|---|---|---|
| MAP01 | 20.7% | 42.7% | 74.4% | 67.8% | 72.8% | 73.4% | 864 |
| MAP02 | 14.3% | 37.8% | 82.2% | 72.4% | 79.1% | 80.9% | 460 |
| MAP03 | 23.6% | 36.6% | 75.0% | 70.3% | 74.3% | 74.1% | 1,244 |
| MAP04 | 24.8% | 30.5% | 89.2% | 83.7% | 88.7% | 88.9% | 1,090 |
| MAP05 | 25.5% | 44.2% | 84.0% | 80.6% | 82.9% | 83.7% | 1,540 |
| MAP06 | 13.1% | 26.7% | 76.1% | 69.9% | 75.3% | 76.0% | 2,272 |
| NUTS | 16.2% | 16.5% | **93.9%** | **93.7%** | 90.1% | 93.9% | 1,285,703 |

Leaving one map out (training on the others) gives similar numbers for MAP01–06. For NUTS it drops the MLP to 83.5%, because the other maps supply only ~10,000 training decisions. The rule stays at 93.7%.

Rule accuracy by why the monster turned:

| Reason | NUTS: share / rule correct | MAP01–06: share / rule correct |
|---|---|---|
| Blocked while walking | 65% / 91% | 66% / 76% |
| Boxed in on all 8 sides | 18% / 100% | 0.3% / 97% |
| Step timer ran out | 17% / 97% | 34% / 91% |

**Reading:**

1. Monster direction decisions are mostly a deterministic function of information the client could have: 94% on NUTS, 74–89% on normal maps. The remaining errors are Doom's random choices (a 22% chance to swap axes, a coin flip for the search order) and movement details the free-direction test does not model (doors, drop-offs, other moving monsters).
2. A small neural network learns this rule from data alone, without access to the engine code: 93.7% vs 93.9% on NUTS when it has enough training data. With little data (normal maps) it stays 4–10 points below the rule.
3. On this data the network adds nothing over the hand-copied rule; the hybrid only matches it. The value of the learned model is therefore not higher accuracy on stock Doom monsters, but that it needs no hand-written rule. Mods with custom monsters (DECORATE/ZScript AI) have rules nobody has written down, and the brief recommends many different maps.
4. The 18% "boxed in" decisions on NUTS are the stuck monsters from section 3, and they are 100% predictable.
5. Since the leftover is mostly random, the brief's "send only the residual" idea fits: instead of a full MoveThing (position plus direction), the server could send only the outcome of the random choices, a few bits, when the prediction would be wrong.

**Rough upper bound for NUTS, offline:** direction changes are about 94% of monster MoveThing messages, MoveThing is about 85% of monster bytes, and monsters are about 93% of all traffic. Suppressing 94% of direction changes would save very roughly 70% of the server's traffic on NUTS. This is an optimistic ceiling: it assumes the client computes the same free directions and knows when each decision happens.

**Open problems this exposes:**

- *Timing:* the client sees blocked decisions itself (it runs the same walking code), but cannot know when the random step counter runs out (17% of NUTS decisions, 34% on normal maps). The server could send the counter, one byte, with the last correction.
- *Divergence:* the free-direction test here uses the server's exact world. On a client, every wrong guess moves a monster to a slightly wrong place, which can change other monsters' free directions. This compounding has to be measured in a live, closed-loop test, which is where the player-relevance tolerance comes in.
- *Bots:* all decisions come from bot-played runs.

## 5. Shadow mode: the direction model running live (26 Oct 2026, shadow_batch1)

**What shadow mode is:** the server runs the MLP from section 4 on every monster direction decision, live, and decides whether a client that had the same model would still need the MoveThing message. Nothing that is sent changes: stock clients get everything as before. The server only counts which messages would be avoidable. Enabled with `+sr_shadow 1 +sr_model models/direction_mlp_v1.txt`.

**When is a message still needed?**

- The monster's step is **blocked** (`A_Chase`, step fails): the client's own copy of the monster is blocked at the same moment, so the client applies the model's guess. The message is needed only if the guess is wrong.
- Anything else (the **step timer ran out**, the turn right **after an attack**, ...): the client cannot know the moment and keeps walking in the old direction. The message is needed only if the direction actually changes.

**Checks:** the C++ network in the server gives the same prediction as the Python model on 100% of the decisions of a test run. The model was trained on dataset1 (section 4); these runs are new.

**Setup:** `scripts/bot_run.sh <map> 90 3 +sr_shadow 1 ...`, 3 runs per map, one headless spectator client. Mean ± standard deviation:

| | MAP01 | NUTS |
|---|---|---|
| Traffic to the client (wire) | 2.69 ± 0.03 KB/s | 129 ± 24 KB/s |
| Monster share of command bytes | 10.4 ± 1.1% | 92.6 ± 0.8% |
| Decisions the client sees coming (blocked step) | 61 ± 2% | 78 ± 2% |
| Decisions that would still need a message | 48 ± 7% | **18 ± 2%** |
| Decision MoveThing bytes avoidable | 47 ± 8% | 81 ± 2% |
| Monster command bytes avoidable | 28 ± 3% | **58.5 ± 3.0%** |
| **All command bytes avoidable** | 2.9 ± 0.1% | **54.2 ± 3.3%** |
| Model CPU time on the server | 0.16 ms per s | 36 ± 10 ms per s (~1 ms per tic, 3.6% of one core) |

Where the remaining needed messages come from:

| Kind of decision | NUTS: share of decisions / needed / share of all needed messages | MAP01: same |
|---|---|---|
| Blocked step (client sees it coming) | 79% / 7.6% / 34% | 61% / 43% / 55% |
| Step timer ran out | 19% / 52% / 56% | 29% / 51% / 31% |
| After an attack | 2.5% / 67% / 10% | 10% / 71% / 15% |

**Reading:**

1. On a crowded map, a client running the 4,681-parameter network would make **about 54% of the server's traffic unnecessary**, live and in closed loop with the real game. The offline ceiling in section 4 was about 70%; the gap is the decisions whose moment the client cannot see.
2. On blocked steps, the model is wrong only 7.6% of the time on NUTS. The largest remaining source is the **step timer** (56% of the remaining messages): after every turn, Doom draws a new random step count (`movecount = pr_trywalk() & 15`), which the client cannot know.
3. On MAP01 the saving on monster traffic is 28%, but only 2.9% of all traffic, because with a handful of monsters the players' own updates dominate. The method matters where monsters dominate the traffic.
4. CPU cost is acceptable: about 1 ms per tic on NUTS, in double precision, against a 28.6 ms tic budget.

**Ideas this suggests (not yet done):**

- *Shared randomness for the step timer:* draw `movecount` from a hash of (monster ID, tic) that client and server can both compute, instead of the global random generator. Monsters would behave statistically the same (uniform 0–15), but the client would know when they turn. This is a small change to game mechanics, which the brief allows ("minimal impact"); the same could cover the two random choices inside `P_NewChaseDir`.
- *After an attack:* the client sees the attack state, so it could also know these moments.
- *Player relevance:* tolerate wrong guesses for monsters that do not matter to the player yet.

**Not yet tested:** a real model-equipped client (the "virtual client" assumes the client's world equals the server's), packet loss, human players, more than one client.

## 6. Shared random numbers (26 Oct 2026, rng_batch1 and rng_batch2)

**Idea:** the two largest sources of messages left in section 5 are Doom's dice: the random step counter (the client cannot know when a monster will turn) and the two coin flips inside `P_NewChaseDir` (the client cannot know which way). With `+sr_shared_rng 1`, a monster's decisions draw these numbers from its own stream instead of the global generator: a hash (splitmix64) of the seed, the monster's ID, its decision counter and a fixed slot per kind of draw. The numbers are still uniform, so monsters behave statistically the same, but a client could compute them. Because every kind of draw has its own slot, the dice of a decision are known before it runs.

This changes the game (unlike shadow mode, which only observes), so two questions: does the game still play the same, and how much more could be saved?

**Per-draw check (by construction and measured):** in a test run with shared numbers, the axis swap came up 21.6% of the time (stock rule: 55/256 = 21.5%), the search order 48% / 52%, and the new step counter was spread evenly over 0–15.

**Game impact (rng_batch1):** 3 runs per map with stock and 3 with shared numbers, otherwise identical (3 bots, 90 s, one spectator client). Mean ± standard deviation, Welch t-test (`analysis/compare_rng.py`):

| Measure | MAP01 stock / shared (p) | MAP03 stock / shared (p) | NUTS stock / shared (p) |
|---|---|---|---|
| Turns per awake monster per second | 1.74 / 1.73 (0.98) | 1.63 / 1.53 (0.44) | 5.12 / 5.97 (0.21) |
| Turns caused by the step counter | 32.6% / 29.7% (0.33) | 32.3% / 31.0% (0.44) | 18.4% / 18.3% (0.92) |
| Monster attacks per awake monster per second | 0.113 / 0.127 (0.64) | 0.191 / 0.255 (0.18) | 0.130 / 0.119 (0.35) |
| Monsters killed per minute | 4.8 / 4.5 (0.74) | 9.5 / 7.6 (0.54) | 1,621 / 1,077 (0.08) |
| Player damage per minute | 343 / 431 (0.27) | 775 / 717 (0.28) | 1,413 / 709 (0.48) |
| Stuck share of direction changes | 0.04% / 0% (0.42) | 0.5% / 0.1% (0.28) | 16.0% / 23.5% (0.06) |

No difference is statistically significant at n = 3. Bot runs vary a lot from run to run, so these tests are weak. Two NUTS measures are borderline (stuck share p = 0.06, kills p = 0.08); this needs more runs (about 10 per setting) before claiming "no impact".

**Savings (rng_batch2):** new model v2 (`models/direction_mlp_v2_dice.txt`, 4,873 parameters), the same MLP with three more inputs: whether shared numbers are in use, and the outcome of the two coin flips. Trained on the shared runs of rng_batch1 (3.3 M decisions), tested live in shadow mode on 3 new runs per map (seeds 4–6):

| | MAP01 | MAP03 | NUTS |
|---|---|---|---|
| Turns the client sees coming | 85 ± 1% | 81 ± 8% | 98 ± 0.4% |
| Model correct (live) | 61–78% | 61–90% | **99.9%** |
| Turns still needing a message | 38 ± 8% | 33 ± 12% | **1.6 ± 0.2%** |
| Monster command bytes avoidable | 29 ± 6% | 24 ± 4% | **80 ± 3%** |
| **All command bytes avoidable** | 2.1 ± 0.4% | 2.7 ± 0.8% | **73.8 ± 4.2%** |
| Model CPU time | 0.1 ms/s | 0.1 ms/s | 31 ms/s |

For comparison, on NUTS in the same conditions: stock numbers with model v1, 53.7 ± 5.6%; shared numbers with model v1 (no dice inputs), 68.5 ± 3.0%.

**Reading:**

1. With shared random numbers, monster movement on a crowded map becomes almost fully predictable for a client: 99.9% of turns. About 98% of the direction-change bytes, 80% of monster traffic and **74% of all server traffic** would be avoidable. The rest of the monster traffic is attacks, sounds and state changes, which stay authoritative by design.
2. On normal Doom II maps the model is much weaker (61–90% depending on the run), because it had only a few thousand training decisions from those maps (99% of the data is NUTS). More normal-map data is the obvious fix. Even perfect prediction would save only about 10% of total traffic there, since monsters are a small part of it.
3. Whether shared numbers change how the game plays: see the 10-run test below (no measurable change).

**Game impact, 10 runs per setting (rng_batch1 seeds 1–3 + rng_batch3 seeds 7–13):** MAP01 and NUTS, 10 runs with stock and 10 with shared numbers each, same conditions as above (shadow mode was on in seeds 1–3; it does not change gameplay). All 28 new runs ended cleanly.

| Measure | MAP01 stock / shared (p) | NUTS stock / shared (p) |
|---|---|---|
| Turns per awake monster per second | 1.73 / 1.59 (0.14) | 5.29 / 5.20 (0.78) |
| Turns caused by the step counter | 30.5% / 32.9% (0.17) | 18.5% / 19.6% (0.05) |
| Spread of new directions (bits) | 2.98 / 2.97 (0.52) | 3.07 / 3.06 (0.53) |
| Stuck share of direction changes | 0.01% / 0.02% (0.84) | 18.5% / 19.6% (0.55) |
| Monster attacks per awake monster per second | 0.117 / 0.121 (0.83) | 0.130 / 0.129 (0.76) |
| Monsters killed per minute | 4.3 / 4.5 (0.55) | 1,025 / 784 (0.42) |
| Player damage per minute | 384 / 376 (0.80) | 1,022 / 1,116 (0.83) |
| Player deaths per minute | 3.1 / 3.0 (0.74) | 10.5 / 11.8 (0.81) |

**Reading:** the two borderline results at n = 3 disappeared (NUTS stuck share p = 0.55, kills p = 0.42); they were noise. Of 16 tests, one is at p = 0.05 (NUTS step-counter share, 18.5% vs 19.6%), which is what chance alone gives in 16 tests (corrected threshold 0.05/16 ≈ 0.003). Measured differences are small next to the run-to-run variation. Conclusion: **no measurable effect of shared random numbers on monster behaviour or on game difficulty** at this sample size. Caveat: bots play, not humans; kills and player damage vary a lot between runs (NUTS kills ± 60–70%), so only large effects on those could be detected. Per-run values: `data/runs/rng_combined/compare_rng_per_run.csv`.
