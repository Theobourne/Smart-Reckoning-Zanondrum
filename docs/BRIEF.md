# Official project description

**Title:** Research on network traffic reduction for NPC in the first-person shooter Zandronum using AI methods taking account player behavior

**Author:** Teoman Dogan · **Supervisor:** Dr. Tautvydas Fyleris · Kaunas University of Technology, Faculty of Informatics

## Description (as given)

The aim of this work is to research real-time (or partially real-time) neural networks that analyze the behavior of the player (or players, since it is a multiplayer game) with game actors (NPCs, mobs, etc.), and then use this information to reduce network traffic with minimal impact on game mechanics. Reduction can be achieved by, for example:

- not sending information about actors (position, state, ...) when there is little chance they influence the player;
- not sending it when the AI model's prediction error is small enough;
- the model predicting the state of a group of actors, so that only the residual error is sent.

**Note 1:** the experimental project needs to contain a mechanism to continuously update model weights.

**Note 2:** the same map/level can be played multiple times.

**Article to study:** "Smart Reckoning: Reducing the traffic of online multiplayer games using machine learning" (Duarte Jr. et al.).

**Platform:** Zandronum Doom (https://zandronum.com/) is recommended for the experiments because of its huge number of maps (https://doomwiki.org/wiki/Cacowards).

## How the current plan covers it

| Brief | Plan (see [findings.md](findings.md), [STATUS.md](STATUS.md)) |
|---|---|
| Neural network analysing player behaviour with actors | Interest factor I_player from distance, gaze and combat; model inputs include the target player |
| Don't send when there is little chance to influence the player | Relevance-scaled tolerance T_dyn = T_base · (1 + α(1 − I_player)) |
| Don't send when the prediction error is small enough | Client and server predict a monster's next direction; the server sends only when the prediction is wrong or the error exceeds T_dyn |
| Predict an actor group, send only the residual | Open: crowds (NUTS) are where most traffic is, so a group model is a natural extension |
| Note 1: continuous weight updates | Planned for semester 4: server monitors prediction error and sends weight updates to clients |
| Note 2: same map played repeatedly | Repeated bot runs for statistics and training data (`scripts/bot_run.sh`) |
| Zandronum, many maps | Zandronum 3.2.1 built from source; MAP01 and NUTS now, more Cacowards maps later |
