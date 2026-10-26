# Decisions and plan

What was decided along the way, and why. Results are in [findings.md](findings.md), progress in [STATUS.md](STATUS.md), the official brief in [BRIEF.md](BRIEF.md).

## Framing of the thesis (26 Oct 2026)

- **The neural network stays the predictor,** as in the semester 2 presentation ("behaviour-aware neural prediction", dual model, ΔW updates). Doom's hand-written turning rule is a *baseline* the network has to match, not the method.
- **Prediction target changed:** from a monster's next position (dead-reckoning style) to its next walking direction when it turns, because Zandronum sends a message per direction change, not per position drift (findings §1). Comparisons are against the stock engine and simple rules, not against linear dead reckoning.
- **Model type:** an MLP so far. The planned GRU will be compared against it; if it is not better, that is reported.
- **Player behaviour:** handled by the relevance tolerance T_dyn = T_base · (1 + α(1 − I_player)). I_player is the hand-weighted interest factor from semester 2; a learned relevance network (chance a monster affects the player soon) is proposed as an extension, because the brief asks for neural networks that analyse player behaviour.
- **Continuous learning (Note 1 of the brief):** applies to the movement model, via versioned weight updates (ΔW) from server to clients.
- **Not now:** custom monsters from mods.

## How the scheme works (questions answered)

- **The server knows the client's guess** without asking: the client's guess is a fixed function of information the server sent, so the server computes the same guess and compares it with the real game. Silence means "your guess is right".
- **No randomness at inference:** a trained network with frozen weights always gives the same output for the same input; the answer is the highest-scoring direction (no sampling). Determinism across machines needs fixed-point or quantised inference and versioned weights (semester 2 risk).
- **Randomness in Doom:** the dice inside a monster's decision cannot be predicted with stock random numbers. They do not need a special rule: the server sends whenever the guess is wrong, which covers them. Shared random numbers (findings §6) make them computable for the client.
- **Combat stays authoritative:** attacks, damage, deaths and sounds are always sent (about 15% of monster bytes on NUTS); only walking is predicted. A monster in combat is fully relevant, so wrong guesses about it are corrected at once.

## Where the method matters

- On classic maps (MAP01) monsters cause about 10% of the traffic, so the possible saving is small (measured 2–3%). On crowded maps (NUTS) monsters cause about 93% (measured 54%, 74% with shared random numbers).
- Plan: present savings as a function of monster density, with maps from the Cacowards list between MAP01 and NUTS.

## Evaluation stages

1. Offline, on recorded decisions (done, findings §4).
2. Shadow mode: the model runs live in the server, nothing sent changes (done, §5–6).
3. Real model-equipped client and server that really skips messages, with a safety net (periodic full updates), measuring the position error of monsters on the client and visible corrections. A Linux client in WSL lets a human watch and play.
