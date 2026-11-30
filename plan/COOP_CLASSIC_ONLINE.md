# Classic online co-op (SA:COOP adapted to OpenSmash-Ultimate)

Goal: two players on two PCs play **Classic Mode as a 2-player co-op** (and later the other modes that accept 2 local
players), the way SA:COOP lets two people play GTA SA's story together.

Starting point: SA:COOP 0.3.3 (github.com/Karimov-Akbar/sa-coop, MIT), studied from its code and its
`docs/ARCHITECTURE.md`. Only ideas are taken from it, no code.

## 1. What carries over from SA:COOP and what doesn't

| SA:COOP (GTA SA) | Here | Why |
|---|---|---|
| ENet server that relays packets without reading them (ids >= 64) | **Already exists**: `net_relay.c` + `tools/net/ssbu_lobby.py` | Same idea, already tested |
| UPnP, STUN, NAT punch, TURN fallback, invite code | **Already exists**: `net_upnp.c`, STUN, punch, relay through the lobby, `ROOM CODE` | — |
| Protocol version checked first | **Already exists**: build id (game version + hash of the mods), `RBH_PROTO` | — |
| Reliable events / unreliable states on separate channels | Pads with redundancy and acks (`rb_wire.c`) | Inputs are the only state that travels |
| **Host authority**: the host's save is the shared world; the host owns the story | **Applies**: the host owns the Classic run (fighters, intensity, route, score). The partner follows | Core idea of SA:COOP |
| The partner only joins in; story missions start only at the host | **Applies**: only the host's P1 drives the Classic menus | Same |
| Remote player = a real `CPlayerPed` driven by its received pad ("context swap") | **Applies, simpler**: the partner is port 2 on both games; `nnhid.c fill_pad` gives port 2 the received pad | The game already supports a local P2 |
| Each car/ped has an owner, mirrors everywhere else, damage sent to the owner | **Does not apply** | GTA isn't deterministic, so each machine needs an owner per entity. This recomp is deterministic: with the same inputs and seed both games compute exactly the same result (rollback proves it frame by frame). No owners, no mirrors |
| Syncing HUD texts, blips, cutscenes (`G_TEXT`, `G_BLIP`, ...) | **Does not apply** | Both games run the same simulation, so the HUD comes out identical |
| `G_RESYNC` / re-sending the world when something diverges | **Applies as a barrier**: every fight set-up waits for the host's set-up and copies it | Covers divergences outside the fights (menus, loads) |
| Chat, voice | Optional, later (chat: F1 menu; voice: out of scope) | — |

## 2. Design

### 2.1 Session
- The same modes as `docs/ONLINE.md`: `online_mode = host` (room code) / `join:<code>`, or the lobby.
- Roles as in rollback: **host = player 1, partner = player 2**.

### 2.2 Classic fight = a rollback match with CPUs
The existing rollback (`rb_net.c` + `rb_rollback.c`) already does "both games set up the same match, only the pads of
ports 1 and 2 travel". A Classic co-op fight is exactly that, except that:
- it has more entries: P1 and P2 human, 1..N CPU enemies (and in some routes a giant, metal or team fighter, a boss);
- its rules come from Classic (stamina, time, items, the route's stage), not from the versus screens.

So the handshake is generalised (`RbhMatch` v6):
1. At the set-up (hook `FN_PLAYER_RECORD`, Classic's caller, see C0) the partner sends `CHOICE` (its fighter/colour/controls).
2. The host sends `PROPOSE` with **its whole match block** (`MELEE_INFO`: rule + 0x260 per entry, all entries) and the seed.
   This is the per-fight equivalent of SA:COOP's "the host's save is the world": the partner doesn't compute its own fight,
   it copies the host's.
3. The partner writes it in before the game's own set-up runs (as `hs_apply` does today with 2 entries).
4. The existing `BLOCK` check compares the resulting blocks: it already detects any difference.
5. The fight runs with rollback (or lockstep when there isn't enough memory for the snapshot ring, `g_rbg_noring`).

### 2.3 Between fights (route, bonus stage, results)
- Pads of ports 1 and 2 in **lockstep** (delay-based, no rollback) for the whole Classic run, so that both games make the
  same choices on the route screen.
- If a load lasts longer on one side and the screens drift apart, the barrier of 2.2 corrects it at the next fight
  (the host wins). The bonus stage, if it is built as a match, goes through the same barrier.
- Final results/score: computed by the host; the partner gets them as the host's (like `G_MISSION_REWARD`).

### 2.4 Entering the mode
- Host: Classic -> 2 players. Its port 2 is "the network player" (the partner's pad).
- Partner: its game opens Classic 2P on its own; its own controller goes to port 2 and port 1 gets the host's pad.
- Entry in F1 -> Experimental: "Classic co-op online".

## 3. Phases

| Phase | What | Needs the game running |
|---|---|---|
| **C0** | Research: which function and caller build a Classic fight's records, how many entries, human/CPU types (`SSBU_COOP_RESEARCH`, already in `debug_mode.c`) | Yes (one 2P Classic fight) |
| C1 | `RbhMatch` v6: N entries + the whole host rule; `hs_apply` for Classic's caller; `RBH_PROTO` 6 | Yes, two instances on one PC |
| C2 | Partner = port 2 on both games; port 1 from the host; lockstep outside the fight | Yes |
| C3 | Barrier between fights; bonus stage; boss | Yes |
| C4 | Results from the host; leaving / disconnects (as in SA:COOP: the session continues locally) | Yes |
| C5 | F1 menu, messages ("Waiting for the host", "<host> started a fight") | Yes |
| C6 | Other modes with 2 local players (check which ones the game allows) | Yes |

## 4. C0: how to run the research

```bash
SSBU_COOP_RESEARCH=1 ./jugar-fedora.sh          # 2 = also hex dumps of the state and the rule
```
1. Connect a second controller (or keyboard).
2. Classic Mode -> 2 players, any two fighters, play the first fight for a few seconds.
3. For comparison: a normal 2-player Smash (versus) fight.
4. The log goes to `~/.local/state/ssbu-recomp/<date>.log`. The lines that matter start with `coop research:`.

What we want to learn: Classic's `caller` (versus: `0x710178f498`), how many records per set-up, which ones are type 1 (CPU),
and whether the bonus stage / boss go through the same function. If Classic does **not** go through `FN_PLAYER_RECORD` (no
`coop research` lines during the Classic fight), the next step is `SSBU_DEBUG_RESEARCH=1` (hook on `FN_ENTRY_SETUP`, which
prints its caller and the whole match block).

## 5. Risks
- Outside the fights, the game isn't proven to be deterministic (`tests/seq_*` wait for "marks" and draw counts, not fixed frames):
  that's why there's a barrier at each set-up instead of trusting the lockstep across the whole run.
- Classic decides its CPUs/route partly at random: the agreed seed (`host_fixed_random_reseed`) has to be applied before
  Classic decides the next opponent, not only at the fight. C1 must check where that happens.
- Rollback is "TEST ONLY, default OFF" in `rb_rollback.c` and Windows-first: lockstep (`g_rbg_noring`) is the plan B.
