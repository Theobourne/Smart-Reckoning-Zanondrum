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
