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
