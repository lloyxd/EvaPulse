# TotoroBuddy Animation Catalog

Complete map of all **25** `AnimSlot` values for Big Totoro, Chu-Totoro, and Chibi-Totoro. Slot numbers, LinkClick strip names, and packed playback fields come from [`tools/export_linkclick_sprites.py`](../tools/export_linkclick_sprites.py), [`app_types.h`](../app_types.h), and the generated tables in [`sprites_meta.h`](../sprites_meta.h). Motion and scene triggers come from [`sim/interaction_director.h`](../sim/interaction_director.h).

Packed blob: **521 frames**, **604,627 bytes**. Canonical canvases are downsampled from LinkClick 256×256 cels.

| Character | `CharId` | Canvas | Unique packed frames | Global frame range | Palette entries |
| --- | --- | --- | --- | --- | --- |
| Big Totoro | `CHAR_BIG` (0) | **116×116** | **173** | 0–172 | 97 |
| Chu-Totoro | `CHAR_CHU` (1) | **88×88** | **173** | 173–345 | 106 |
| Chibi-Totoro | `CHAR_CHIBI` (2) | **68×68** | **175** | 346–520 | 120 |

CLI preview: `char <big|chu|chibi> <0..24>`.

---

## 1. Playback contract

Each packed descriptor is `{start_frame, frame_count, fps_x2, loop, directional, chain_next}`.

| Field | Meaning |
| --- | --- |
| `fps_x2` | Playback rate × 2, so 2.5 fps stores as `5` |
| `loop=1` | Restart at frame 0 after the last frame |
| `loop=0` | One-shot. On the last frame, enter `chain_next` |
| `directional=1` | Flip horizontally when `facing_left` |
| `chain_next` | Destination `AnimSlot`. Missing LinkClick `chain_next` defaults to `ANIM_IDLE` (0) |

[`sim/character_actor.h`](../sim/character_actor.h) applies `chain_next` only for one-shots. Looping strips stay in the same slot until the director changes state. When a one-shot finishes with `chain_next` equal to the current slot, the actor holds the last frame.

Big Totoro reuses the **`spin_hover`** strip for both slot 20 (`ANIM_LEAF_CHASE`) and slot 24 (`ANIM_SPIN_DIZZY`). The exporter packs each unique strip once, so both slots share `start_frame=141`.

---

## 2. Logical slot names

| Slot | `AnimSlot` | Role |
| --- | --- | --- |
| 0 | `ANIM_IDLE` | Rest / breathe |
| 1 | `ANIM_WALK` | Directional walk |
| 2 | `ANIM_SIT` | Sit loop |
| 3 | `ANIM_GRAB` | Grab / hold loop |
| 4 | `ANIM_FALL` | Airborne fall loop |
| 5 | `ANIM_LAND` | Landing squash |
| 6 | `ANIM_PEEK` | Edge peek |
| 7 | `ANIM_REACT` | Startle / react |
| 8 | `ANIM_SLEEP` | Sleep loop |
| 9 | `ANIM_CURIOUS_INSPECT` | Inspect |
| 10 | `ANIM_CURIOUS_SCAN` | Scan, then walk |
| 11 | `ANIM_JUMP_PRIMARY` | Character jump |
| 12 | `ANIM_JUMP_LEAF_DELAY` | Delayed leaf jump |
| 13 | `ANIM_JUMP_LEAF_GRAB` | Leaf grab |
| 14 | `ANIM_PLAY_A` | Play beat A |
| 15 | `ANIM_PLAY_B` | Play beat B |
| 16 | `ANIM_PLAY_C` | Play beat C |
| 17 | `ANIM_PLAY_D` | Play beat D |
| 18 | `ANIM_WIND_FLOAT` | Wind / float |
| 19 | `ANIM_PEEKABOO` | Peek-a-boo |
| 20 | `ANIM_LEAF_CHASE` | Chase / hover |
| 21 | `ANIM_SPECIAL_A` | Signature A |
| 22 | `ANIM_SPECIAL_B` | Signature B |
| 23 | `ANIM_SEED_DANCE` | Seed dance |
| 24 | `ANIM_SPIN_DIZZY` | Spin / pop |

---

## 3. Big Totoro — 116×116, 173 unique frames

Source pack: `LinkClick/characters/totoro_cel`. Unique strips: 24 (`spin_hover` is shared).

| Slot | `AnimSlot` | LinkClick strip | Frames | FPS | Loop | Dir | Chain next |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 0 | `ANIM_IDLE` | `idle` | 8 | 4.0 | yes | no | 0 `ANIM_IDLE` |
| 1 | `ANIM_WALK` | `walk` | 8 | 8.0 | yes | yes | 0 `ANIM_IDLE` |
| 2 | `ANIM_SIT` | `sit` | 6 | 4.0 | yes | no | 0 `ANIM_IDLE` |
| 3 | `ANIM_GRAB` | `grab` | 4 | 7.0 | yes | no | 0 `ANIM_IDLE` |
| 4 | `ANIM_FALL` | `fall` | 4 | 6.0 | yes | no | 0 `ANIM_IDLE` |
| 5 | `ANIM_LAND` | `land` | 3 | 8.0 | no | no | 0 `ANIM_IDLE` |
| 6 | `ANIM_PEEK` | `peek` | 6 | 4.0 | yes | yes | 0 `ANIM_IDLE` |
| 7 | `ANIM_REACT` | `react` | 8 | 6.0 | no | no | 0 `ANIM_IDLE` |
| 8 | `ANIM_SLEEP` | `sleep` | 6 | 2.5 | yes | no | 0 `ANIM_IDLE` |
| 9 | `ANIM_CURIOUS_INSPECT` | `curious_inspect` | 8 | 5.0 | no | no | 0 `ANIM_IDLE` |
| 10 | `ANIM_CURIOUS_SCAN` | `curious_scan` | 8 | 4.5 | no | no | 1 `ANIM_WALK` |
| 11 | `ANIM_JUMP_PRIMARY` | `bus_stop_jump` | 8 | 7.0 | no | no | 21 `ANIM_SPECIAL_A` (`roar_laugh`) |
| 12 | `ANIM_JUMP_LEAF_DELAY` | `jump_leaf_delay` | 8 | 7.0 | no | yes | 0 `ANIM_IDLE` |
| 13 | `ANIM_JUMP_LEAF_GRAB` | `jump_leaf_grab` | 8 | 5.5 | no | no | 1 `ANIM_WALK` |
| 14 | `ANIM_PLAY_A` | `umbrella_wonder` | 8 | 4.5 | no | no | 15 `ANIM_PLAY_B` (`umbrella_giggle`) |
| 15 | `ANIM_PLAY_B` | `umbrella_giggle` | 8 | 6.5 | no | no | 0 `ANIM_IDLE` |
| 16 | `ANIM_PLAY_C` | `umbrella_spin` | 8 | 7.5 | yes | no | 0 `ANIM_IDLE` |
| 17 | `ANIM_PLAY_D` | `umbrella_balance` | 8 | 5.5 | no | no | 0 `ANIM_IDLE` |
| 18 | `ANIM_WIND_FLOAT` | `umbrella_wind` | 8 | 5.5 | no | yes | 21 `ANIM_SPECIAL_A` (`roar_laugh`) |
| 19 | `ANIM_PEEKABOO` | `umbrella_peekaboo` | 8 | 5.0 | no | no | 0 `ANIM_IDLE` |
| 20 | `ANIM_LEAF_CHASE` | `spin_hover` | 8 | 7.5 | no | no | 0 `ANIM_IDLE` |
| 21 | `ANIM_SPECIAL_A` | `roar_laugh` | 8 | 6.0 | no | no | 0 `ANIM_IDLE` |
| 22 | `ANIM_SPECIAL_B` | `belly_yawn` | 8 | 4.5 | no | no | 0 `ANIM_IDLE` |
| 23 | `ANIM_SEED_DANCE` | `seed_dance` | 8 | 6.5 | yes | no | 0 `ANIM_IDLE` |
| 24 | `ANIM_SPIN_DIZZY` | `spin_hover` | 8 | 7.5 | no | no | 0 `ANIM_IDLE` |

Packed start frames: 0, 8, 16, 22, 26, 30, 33, 39, 47, 53, 61, 69, 77, 85, 93, 101, 109, 117, 125, 133, 141, 149, 157, 165, and slot 24 reuses 141.

---

## 4. Chu-Totoro — 88×88, 173 unique frames

Source pack: `LinkClick/characters/chu_totoro_cel`. Unique strips: 25 (one per slot).

| Slot | `AnimSlot` | LinkClick strip | Frames | FPS | Loop | Dir | Chain next |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 0 | `ANIM_IDLE` | `idle` | 6 | 4.5 | yes | no | 0 `ANIM_IDLE` |
| 1 | `ANIM_WALK` | `walk` | 8 | 9.0 | yes | yes | 0 `ANIM_IDLE` |
| 2 | `ANIM_SIT` | `sit` | 6 | 5.0 | yes | no | 0 `ANIM_IDLE` |
| 3 | `ANIM_GRAB` | `grab` | 4 | 7.0 | yes | no | 0 `ANIM_IDLE` |
| 4 | `ANIM_FALL` | `fall` | 4 | 6.5 | yes | no | 0 `ANIM_IDLE` |
| 5 | `ANIM_LAND` | `land` | 3 | 9.0 | no | no | 0 `ANIM_IDLE` |
| 6 | `ANIM_PEEK` | `peek` | 6 | 4.5 | yes | yes | 0 `ANIM_IDLE` |
| 7 | `ANIM_REACT` | `react` | 4 | 7.0 | no | no | 0 `ANIM_IDLE` |
| 8 | `ANIM_SLEEP` | `sleep` | 4 | 2.5 | yes | no | 0 `ANIM_IDLE` |
| 9 | `ANIM_CURIOUS_INSPECT` | `curious_inspect` | 8 | 5.5 | no | no | 0 `ANIM_IDLE` |
| 10 | `ANIM_CURIOUS_SCAN` | `curious_scan` | 8 | 5.5 | no | no | 1 `ANIM_WALK` |
| 11 | `ANIM_JUMP_PRIMARY` | `kid_jump` | 8 | 8.0 | no | yes | 0 `ANIM_IDLE` |
| 12 | `ANIM_JUMP_LEAF_DELAY` | `jump_leaf_delay` | 8 | 7.5 | no | yes | 0 `ANIM_IDLE` |
| 13 | `ANIM_JUMP_LEAF_GRAB` | `jump_leaf_grab` | 8 | 6.0 | no | no | 1 `ANIM_WALK` |
| 14 | `ANIM_PLAY_A` | `ball_dribble` | 8 | 8.0 | yes | yes | 17 `ANIM_PLAY_D` (`ball_kick`) |
| 15 | `ANIM_PLAY_B` | `ball_toss` | 8 | 7.0 | no | no | 16 `ANIM_PLAY_C` (`ball_balance`) |
| 16 | `ANIM_PLAY_C` | `ball_balance` | 8 | 6.0 | no | yes | 0 `ANIM_IDLE` |
| 17 | `ANIM_PLAY_D` | `ball_kick` | 8 | 7.5 | no | yes | 1 `ANIM_WALK` |
| 18 | `ANIM_WIND_FLOAT` | `leaf_parachute` | 8 | 6.5 | no | yes | 0 `ANIM_IDLE` |
| 19 | `ANIM_PEEKABOO` | `leaf_hat` | 8 | 5.5 | no | no | 0 `ANIM_IDLE` |
| 20 | `ANIM_LEAF_CHASE` | `leaf_chase` | 8 | 7.0 | no | no | 22 `ANIM_SPECIAL_B` (`leaf_fan`) |
| 21 | `ANIM_SPECIAL_A` | `ocarina_jig` | 8 | 7.0 | yes | no | 0 `ANIM_IDLE` |
| 22 | `ANIM_SPECIAL_B` | `leaf_fan` | 8 | 7.0 | yes | yes | 0 `ANIM_IDLE` |
| 23 | `ANIM_SEED_DANCE` | `seed_dance` | 8 | 7.0 | yes | no | 0 `ANIM_IDLE` |
| 24 | `ANIM_SPIN_DIZZY` | `dizzy_spin` | 8 | 7.5 | no | no | 0 `ANIM_IDLE` |

Packed start frames: 173, 179, 187, 193, 197, 201, 204, 210, 214, 218, 226, 234, 242, 250, 258, 266, 274, 282, 290, 298, 306, 314, 322, 330, 338.

Chu `ball_dribble` is a looping strip. The stored `chain_next=17` is unused while `loop=1`; the director leaves the loop when the scene ends.

---

## 5. Chibi-Totoro — 68×68, 175 unique frames

Source pack: `LinkClick/characters/chibi_totoro_cel`. Unique strips: 25 (one per slot). Extra frames versus Big/Chu come from 6-frame `react` (Big 8, Chu 4).

| Slot | `AnimSlot` | LinkClick strip | Frames | FPS | Loop | Dir | Chain next |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 0 | `ANIM_IDLE` | `idle` | 6 | 5.0 | yes | no | 0 `ANIM_IDLE` |
| 1 | `ANIM_WALK` | `walk` | 8 | 11.0 | yes | yes | 0 `ANIM_IDLE` |
| 2 | `ANIM_SIT` | `sit` | 6 | 5.0 | yes | no | 0 `ANIM_IDLE` |
| 3 | `ANIM_GRAB` | `grab` | 4 | 9.0 | yes | no | 0 `ANIM_IDLE` |
| 4 | `ANIM_FALL` | `fall` | 4 | 9.0 | yes | no | 0 `ANIM_IDLE` |
| 5 | `ANIM_LAND` | `land` | 3 | 10.0 | no | no | 0 `ANIM_IDLE` |
| 6 | `ANIM_PEEK` | `peek` | 6 | 5.0 | yes | yes | 0 `ANIM_IDLE` |
| 7 | `ANIM_REACT` | `react` | 6 | 6.0 | no | no | 0 `ANIM_IDLE` |
| 8 | `ANIM_SLEEP` | `sleep` | 4 | 2.5 | yes | no | 0 `ANIM_IDLE` |
| 9 | `ANIM_CURIOUS_INSPECT` | `curious_inspect` | 8 | 5.5 | no | no | 0 `ANIM_IDLE` |
| 10 | `ANIM_CURIOUS_SCAN` | `curious_scan` | 8 | 6.0 | no | no | 1 `ANIM_WALK` |
| 11 | `ANIM_JUMP_PRIMARY` | `boing_hop` | 8 | 8.5 | no | yes | 0 `ANIM_IDLE` |
| 12 | `ANIM_JUMP_LEAF_DELAY` | `jump_leaf_delay` | 8 | 7.5 | no | yes | 0 `ANIM_IDLE` |
| 13 | `ANIM_JUMP_LEAF_GRAB` | `jump_leaf_grab` | 8 | 6.5 | no | no | 1 `ANIM_WALK` |
| 14 | `ANIM_PLAY_A` | `ball_push` | 8 | 7.0 | no | yes | 15 `ANIM_PLAY_B` (`ball_balance`) |
| 15 | `ANIM_PLAY_B` | `ball_balance` | 8 | 6.5 | no | no | 0 `ANIM_IDLE` |
| 16 | `ANIM_PLAY_C` | `ball_boop` | 8 | 6.0 | no | no | 0 `ANIM_IDLE` |
| 17 | `ANIM_PLAY_D` | `ball_kick` | 8 | 7.5 | no | yes | 1 `ANIM_WALK` |
| 18 | `ANIM_WIND_FLOAT` | `leaf_helicopter` | 8 | 8.5 | no | no | 0 `ANIM_IDLE` |
| 19 | `ANIM_PEEKABOO` | `leaf_peekaboo` | 8 | 5.5 | no | no | 0 `ANIM_IDLE` |
| 20 | `ANIM_LEAF_CHASE` | `leaf_chase` | 8 | 7.0 | no | no | 0 `ANIM_IDLE` |
| 21 | `ANIM_SPECIAL_A` | `acorn_juggle` | 8 | 6.5 | no | yes | 0 `ANIM_IDLE` |
| 22 | `ANIM_SPECIAL_B` | `leaf_cushion` | 8 | 6.5 | no | yes | 0 `ANIM_IDLE` |
| 23 | `ANIM_SEED_DANCE` | `seed_dance` | 8 | 7.5 | yes | no | 0 `ANIM_IDLE` |
| 24 | `ANIM_SPIN_DIZZY` | `invisible_pop` | 8 | 5.0 | no | no | 11 `ANIM_JUMP_PRIMARY` (`boing_hop`) |

Packed start frames: 346, 352, 360, 366, 370, 374, 377, 383, 389, 393, 401, 409, 417, 425, 433, 441, 449, 457, 465, 473, 481, 489, 497, 505, 513.

During `invisible_pop`, the compositor sets `alpha_mode=1` (dithered 50% translucent).

---

## 6. Motion and scene triggers

Director entry animations. Mid-scene follow-ups are listed after the table.

| Trigger | Big | Chu | Chibi |
| --- | --- | --- | --- |
| Idle desk / `SCENE_FREE_ROAM` | `ANIM_IDLE` | `ANIM_IDLE` | `ANIM_IDLE` |
| Autonomous idle pick after 1.8 s | pool: walk, inspect, scan, play A/B, peek, sit, leaf chase, jump, react | same pool | same pool |
| Continuous tilt (`\|tilt_x\| > 0.18`) in roam/parade | `ANIM_WALK` | `ANIM_WALK` | `ANIM_WALK` |
| `GESTURE_TILT_LEFT` / `RIGHT` | `ANIM_WALK` | `ANIM_WALK` | `ANIM_WALK` |
| `GESTURE_TAP` | `ANIM_JUMP_PRIMARY` (`bus_stop_jump`) | `ANIM_PLAY_B` (`ball_toss`) | `ANIM_JUMP_PRIMARY` (`boing_hop`) |
| `GESTURE_SHAKE_MILD` | `ANIM_REACT` | `ANIM_JUMP_PRIMARY` (`kid_jump`) | `ANIM_JUMP_LEAF_DELAY` |
| `GESTURE_SHAKE_HARD` / `SCENE_EARTHQUAKE` | `ANIM_WIND_FLOAT` (`umbrella_wind`) | `ANIM_SPIN_DIZZY` (`dizzy_spin`) | `ANIM_WIND_FLOAT` (`leaf_helicopter`) |
| `GESTURE_DOUBLE_TAP` / `SCENE_PEEKABOO_CHAIN` | `ANIM_PEEKABOO` | `ANIM_PEEKABOO` (`leaf_hat`) | `ANIM_SPIN_DIZZY` (`invisible_pop`) |
| `GESTURE_TILT_FORWARD` / `SCENE_UMBRELLA_RAIN` | `ANIM_PLAY_A` (`umbrella_wonder`) | `ANIM_CURIOUS_INSPECT` | `ANIM_PEEKABOO` |
| `GESTURE_TILT_BACK` / `SCENE_BALL_PASS` | `ANIM_CURIOUS_INSPECT` | `ANIM_PLAY_D` (`ball_kick`) | `ANIM_PLAY_C` (`ball_boop`) |
| `GESTURE_FLIP_UPSIDE_DOWN` / `SCENE_UPSIDE_DOWN_FLOAT` | `ANIM_PLAY_C` (`umbrella_spin`) | `ANIM_WIND_FLOAT` (`leaf_parachute`) | `ANIM_WIND_FLOAT` (`leaf_helicopter`) |
| `GESTURE_SPIN_CW` / `CCW` / `SCENE_SPIN_VORTEX` | `ANIM_SPIN_DIZZY` (`spin_hover`) | `ANIM_SPIN_DIZZY` (`dizzy_spin`) | `ANIM_WIND_FLOAT` (`leaf_helicopter`) |
| `GESTURE_FREEFALL` / `SCENE_FREEFALL_ZERO_G` | `ANIM_FALL` | `ANIM_WIND_FLOAT` | `ANIM_WIND_FLOAT` |
| `GESTURE_GENTLE_ROCK` | `ANIM_SPECIAL_B` (`belly_yawn`) | `ANIM_SPECIAL_A` (`ocarina_jig`) | `ANIM_SIT` |
| `GESTURE_STILL_SLEEP` / `SCENE_COZY_NAP` | walk to pile, then `ANIM_SLEEP` | walk, then `ANIM_SLEEP` | walk, then `ANIM_SLEEP` |
| `SCENE_PARADE` | `ANIM_WALK` | `ANIM_WALK` | `ANIM_WALK` |
| `SCENE_SEED_DANCE` | `ANIM_SEED_DANCE` | `ANIM_SPECIAL_A` (`ocarina_jig`) | `ANIM_SEED_DANCE` |
| `SCENE_BELLY_BOUNCE` | `ANIM_SPECIAL_A` (`roar_laugh`) | jumper: `ANIM_JUMP_PRIMARY` | jumper: `ANIM_JUMP_PRIMARY` |
| Chu ↔ Chibi bump | — | `ANIM_PLAY_A` (`ball_dribble`) | `ANIM_SPECIAL_A` (`acorn_juggle`) |
| Airborne (`vy > 40`) | `ANIM_FALL` | `ANIM_FALL` | `ANIM_FALL` |
| Floor land from fall / jump / wind-float | `ANIM_LAND` | `ANIM_LAND` | `ANIM_LAND` |

### Mid-scene follow-ups

| Scene / event | Follow-up |
| --- | --- |
| Earthquake after 0.55 s | Big leaves `ANIM_WIND_FLOAT` and enters `ANIM_SPECIAL_A` (`roar_laugh`) |
| Umbrella rain after 1.1 s | Big chains `ANIM_PLAY_A` → `ANIM_PLAY_B` (`umbrella_giggle`) |
| Umbrella rain huddle | Chu walks, then inspects; Chibi walks, then peekaboo |
| Ball pass after 0.9 s | Chibi leaves `ANIM_PLAY_C` and enters `ANIM_SPECIAL_A` (`acorn_juggle`) |
| Spin vortex after 2.0 s | Scene becomes `SCENE_SEED_DANCE` |
| Tap hop wave | Chu jumps at +140 ms; Chibi hops at +280 ms |
| Finished one-shot | Director recovers to sleep (nap), seed dance, walk (parade), or idle |
| Mild shake combo ≥ 3 | Escalates to spin vortex or earthquake |

Walk cycles return to idle after 1.6 s + 0.4 s × character index during free-roam.

---

## 7. Export notes

1. Premultiplied-alpha Lanczos downsample to the canonical canvas.
2. Opaque threshold alpha ≥ 96.
3. Median-cut quantize to ≤ 200 colors; palette index 0 is transparent RGB565.
4. Tight opaque bbox + row-indexed RLE.
5. Map every slot, including reused Big `spin_hover`.

Re-export from the EvaBox repo root:

```powershell
python "C:\Users\const\Documents\Arduino\Project EvaBox\TotoroBuddy\tools\export_linkclick_sprites.py" `
  --source "C:\Users\const\Documents\GitProjects\LinkClick\characters"
```

Hard blob cap: **1.6 MB**. Current size stays under that cap so `PartitionScheme=huge_app` (3 MB) still has headroom.
