# TotoroBuddy Motion & Sound Playbook

Hold the ESP32 DevKit so the **2.0" screen faces you**, USB cable toward the desk. Keep volume near **42%**. Watch Serial at **115200** baud: a real gesture prints

```text
MOTION gesture=<NAME> intensity=<0..1> scene=<SCENE> sfx=<name>
```

Bench inject (same director path): `gesture <shake|hard|tap|dtap|left|right|fwd|back|flip|spin|fall|rock|sleep>`.

Listen on the MAX98357A speaker. Each cue below is the sound the firmware actually synthesizes.

**Hold still for ~1 s after boot** so `cal` can finish. If left/right feel mirrored, run `axis` / `cal` from the Serial CLI.

---

## How to hold the board

| Axis | Physical meaning |
| --- | --- |
| Tilt **left** | Left edge of the screen dips toward the desk |
| Tilt **right** | Right edge dips toward the desk |
| Tilt **forward** | Top of the screen tips away from you |
| Tilt **back** | Top of the screen tips toward you |
| Flip | Rotate until the screen faces the desk (`upside=1` on `imu`) |
| Spin CW / CCW | Twist the board in the screen plane (yaw) |

A tilt gesture latches near **|tilt| > 0.38**. Continuous `tilt_x_norm` still slides the trio while you hold the lean.

---

## Gesture playbook

### 1. Tilt left

**Do this:** Tip the left edge down about 25–40°. Hold a beat, then level.

**See:** All three face downhill (left) and walk/slide left. HUD tilt bubble leans left. Serial: `TILT_LEFT`.

| Character | Visual |
| --- | --- |
| Big | Walk cycle, facing left, small leftward hop |
| Chu | Walk cycle, faster left slide |
| Chibi | Walk cycle, fastest left slide |

**Hear:** `tilt_l` — a falling whoosh (filter sweeps ~1800 Hz → 520 Hz) with a downward glide. CLI: `sfx tilt_l`.

---

### 2. Tilt right

**Do this:** Tip the right edge down the same amount.

**See:** Trio faces right and walks/slides right. Serial: `TILT_RIGHT`.

| Character | Visual |
| --- | --- |
| Big | Walk, facing right |
| Chu | Walk, faster right slide |
| Chibi | Walk, fastest right slide |

**Hear:** `tilt_r` — a rising whoosh (~700 Hz → 2400 Hz). CLI: `sfx tilt_r`.

---

### 3. Tilt forward

**Do this:** Tip the top of the screen away from you until the rain scene starts. Hold.

**See:** Banner `UMBRELLA`. Weather turns rainy. Serial: `TILT_FWD` / `UMBRELLA_RAIN`.

| Character | Visual |
| --- | --- |
| Big | Opens the umbrella (`umbrella_wonder` → `umbrella_giggle`) and walks toward center |
| Chu | Walks under the umbrella, then curious inspect |
| Chibi | Walks under the umbrella, then peekaboo |

Rain streaks fall. After ~6 s the sky clears and free-roam returns.

**Hear:** `rain` — a short rising water-drop plink (~900 → 1650 Hz). CLI: `sfx rain`.

---

### 4. Tilt back

**Do this:** Tip the top of the screen toward you.

**See:** Banner `BALL PASS`. Serial: `TILT_BACK` / `BALL_PASS`. Sparkles pop.

| Character | Visual |
| --- | --- |
| Big | Curious inspect, facing center |
| Chu | Ball kick, walks toward Chibi |
| Chibi | Ball boop, then acorn juggle |

**Hear:** `chu` — two rising ocarina chirps (~640 → 840 Hz). CLI: `sfx chu`.

---

### 5. Mild shake

**Do this:** Give the board a short, friendly left-right jiggle (not a slam). One shake is enough.

**See:** Startled bounce. Leaves burst. Serial: `SHAKE_MILD`. Second shake within 2.5 s adds sparkles.

| Character | Visual |
| --- | --- |
| Big | `react` plus a small hop |
| Chu | Primary jump (`kid_jump`) |
| Chibi | Delayed leaf jump, then leaves |

**Hear:** `shake` (band-passed rattle + rising chirp) plus a Chu `chu` chirp. CLI: `sfx shake`.

---

### 6. Rapid 3× shake combo

**Do this:** Three mild shakes inside **2.5 seconds**. Keep each jiggle in the mild range so the detector does not jump straight to hard shake.

**See:** Combo escalates. Banner `SPIN!` or `QUAKE!` (50/50). Leaves, acorns, sparkles, and a strong screen shake. Serial still reports `SHAKE_MILD` on each hit; the third hit changes the scene.

| Outcome | Big | Chu | Chibi |
| --- | --- | --- | --- |
| Spin vortex | `spin_hover` | `dizzy_spin` | leaf helicopter |
| Earthquake | umbrella wind → roar-laugh | dizzy spin | leaf helicopter |

After ~2 s the spin path continues into **seed dance**.

**Hear:** On the vortex path: `spin` (six rising harp notes) plus `shake`. On the quake path: `quake` + Big `roar` + `shake`. After vortex: `ocarina` + `dance`.

---

### 7. Hard earthquake shake

**Do this:** One sharp, vigorous shake — the kind that would rattle a mug. Or type `gesture hard`.

**See:** Banner `QUAKE!`. All three go airborne. Screen shakes hard. Leaves and acorns fly. Serial: `SHAKE_HARD` / `EARTHQUAKE` / `quake`.

| Character | Visual |
| --- | --- |
| Big | Umbrella wind-float, then `roar_laugh` |
| Chu | Dizzy spin |
| Chibi | Leaf helicopter (`leaf_helicopter`) |

Scene lasts about 1.4–3.6 s, then free-roam.

**Hear:** `quake` — low rumble (70 → 45 Hz) with bouncing spring boings and wind, then Big `roar` (growl + three chuckles). CLI: `sfx quake` then `sfx roar`.

---

### 8. Single tap

**Do this:** One crisp knock on the breadboard or the DevKit edge. Wait for the trio to land before tapping again.

**See:** Staggered hop wave if everyone is grounded. Dust puff at Chibi’s feet. Serial: `TAP`.

| Character | Visual | Timing |
| --- | --- | --- |
| Big | Bus-stop jump | Immediate |
| Chu | Ball toss, then jump | ~140 ms later |
| Chibi | Boing hop | ~280 ms later |

**Hear:** `tap` — wooden knock + spring boing (240 → 620 → 360 Hz). Then Chu `chu` and Chibi `chibi` on the delayed hops. CLI: `sfx tap`.

A second knock **80–360 ms** after the first becomes a double-tap.

---

### 9. Double-tap

**Do this:** Two knocks about a fifth of a second apart (stay inside 80–360 ms).

**See:** Banner `PEEK-A-BOO!`. Sparkles. Serial: `DOUBLE_TAP` / `PEEKABOO`.

| Character | Visual |
| --- | --- |
| Big | Umbrella peekaboo |
| Chu | Leaf hat |
| Chibi | `invisible_pop` (dithered 50% hide) then dizzy/pop |

Scene holds ~2.8 s.

**Hear:** `dtap` — two quick pops plus a bright three-note bell triad, then Chibi `chibi` squeak (high giggle ~1100 → 1580 Hz). CLI: `sfx dtap` then `sfx chibi`.

---

### 10. Upside-down flip

**Do this:** Rotate the board until the screen faces the desk. Hold inverted.

**See:** Banner `FLOAT!`. Gravity flips; the trio drifts upward. Leaves burst. Serial: `FLIP` / `FLOAT`. Level the board to return to free-roam.

| Character | Visual |
| --- | --- |
| Big | Umbrella spin |
| Chu | Leaf parachute |
| Chibi | Leaf helicopter |

**Hear:** `flip` — fluttering ocarina whistle falling ~880 → 520 Hz. CLI: `sfx flip`.

---

### 11. Spin clockwise

**Do this:** Twist the board clockwise in the screen plane, faster than a casual turn. Hold the twist ~0.1 s (gyro |Z| above ~145 °/s for 70 ms).

**See:** Banner `SPIN!`. Trio is flung clockwise and goes airborne. Sparkles. Serial: `SPIN_CW` / `SPIN_VORTEX`. After ~2 s: banner `SEED DANCE`.

| Character | Visual (vortex → dance) |
| --- | --- |
| Big | `spin_hover`, then seed dance at center |
| Chu | Dizzy spin, then ocarina jig left of center; musical notes |
| Chibi | Leaf helicopter, then seed dance right of center |

**Hear:** `spin` — six rising harp notes (C6 up to C7). Then `ocarina` (six-note ocarina phrase) and `dance` (marimba + ocarina). CLI: `sfx spin`.

---

### 12. Spin counter-clockwise

**Do this:** Same twist, opposite direction.

**See:** Same vortex → seed-dance chain. Impulses fling the trio the other way. Serial: `SPIN_CCW`.

**Hear:** Same `spin` harp, then `ocarina` + `dance`.

---

### 13. Toss / freefall

**Do this:** A short, safe toss a few centimetres above a pillow or your other hand — enough for weightlessness, **not** a drop onto the floor. Catch it. Or type `gesture fall`.

**See:** Banner `ZERO-G`. Sparkles. Serial: `FREEFALL` / `ZERO_G`. Catching the board (accel back near 1 g) returns to free-roam.

| Character | Visual |
| --- | --- |
| Big | Fall pose, floating |
| Chu | Leaf parachute |
| Chibi | Leaf helicopter |

**Hear:** `freefall` — a rising-then-easing “whee” ocarina (420 → 960 → 680 Hz). Landing later adds `land` thuds. CLI: `sfx freefall`.

---

### 14. Gentle soothing rock

**Do this:** Sway the board slowly left-right (or forward-back) like rocking a cradle. Keep the motion soft: two tilt reversals within ~1.4 s, amplitude modest, **no** sharp jerks.

**See:** Twilight sky. Serial: `ROCK`.

| Character | Visual |
| --- | --- |
| Big | Belly yawn, then sit |
| Chu | Ocarina jig |
| Chibi | Sit |

**Hear:** `purr` — warm 160 Hz purr with a slow 48 Hz amplitude wobble and a soft bell. CLI: `sfx purr`.

A violent shake resets rock tracking, so keep the sway gentle.

---

### 15. Desk stillness (sleep)

**Do this:** Set the board down and leave it untouched for about **22 seconds**.

**See:** Banner `NAP`. Twilight, then starry night. The trio walks to center, curls up, and Zzz particles rise. Serial: `SLEEP` / `COZY_NAP`.

| Character | Visual |
| --- | --- |
| Big | Sleep, center |
| Chu | Sleep, left of Big |
| Chibi | Sleep, right of Big |

Any tap or shake wakes them back to free-roam.

**Hear:** `purr` as they settle. CLI: `sfx purr`.

---

## Extra sounds you will hear while playing

These fire from physics and idle life, even without a named gesture.

| Event | What you see | What you hear |
| --- | --- | --- |
| Boot | Banner `TOTORO!` | Four-note bell chime (`boot`) |
| Chu or Chibi hits Big | Belly bounce; Big laughs; small one launches | Low bounce drum (`bounce`) + squeak/chirp |
| Chu bumps Chibi | They face each other and play ball/acorn | Chu `chu` chirp |
| Anyone lands from a jump | Land squash | Soft `land` thud |
| Idle on the desk | Parade / rain / ball / dance / peekaboo cycle | Scene-matched cues |

---

## Speaker cheat-sheet

Use these CLI names with `sfx <name>` if you want to hear a cue without moving the board:

| CLI | Gesture / event | Listen for |
| --- | --- | --- |
| `boot` | Power-on | Four rising bells |
| `shake` | Mild shake | Rattle + chirp |
| `quake` | Hard shake | Low rumble + spring boings |
| `tap` | Single tap | Knock + boing |
| `dtap` | Double-tap | Two pops + bell triad |
| `tilt_l` | Tilt left | Falling whoosh |
| `tilt_r` | Tilt right | Rising whoosh |
| `flip` | Upside-down | Flutter whistle |
| `spin` | Spin CW/CCW | Rising harp run |
| `freefall` | Toss | “Whee” ocarina |
| `bounce` | Belly bounce | Low drum + chirp |
| `ocarina` | Seed dance / Chu jig | Six-note ocarina |
| `dance` | Seed dance | Marimba + ocarina |
| `roar` | Earthquake / belly laugh | Growl + three chuckles |
| `chu` | Chu voice | Two ocarina chirps |
| `chibi` | Chibi voice | High giggle squeak |
| `purr` | Rock / sleep | Warm purr + bell |
| `rain` | Umbrella rain | Water-drop plink |
| `land` | Landing | Soft thud |

`sfx all` sweeps the verification list. `vol 42` is the USB-safe desk level. `mute 1` silences I2S.

---

## If a move does nothing

1. Run `imu` — `online=1`, `|a|` near `1.00g`, `who=0x70` or `0x68`.
2. Run `cal` and hold still.
3. Watch `imu stream 1` while you tilt: `tilt=(x,y)` should swing past ±0.38.
4. For ultra-snappy shake/tap response, run `sens hyper` (and `save` to persist to NVS).
5. If your breadboard/enclosure is rotated, run `mount rot90` / `mount rot180` / `mount vfront` (or `axis 1 1 1 swap`) then `save`.
6. Run `python TotoroBuddy\tools\sound_test_cli.py --port COM5 --sweep` to verify all loudspeaker voices independently.
7. Inject any gesture from Serial (`gesture hard`, `scene dance`) to confirm the visual/SFX path independently of the IMU.
