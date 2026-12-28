# EvaPulse desk-buddy enclosure — mechanical and acoustic design

Parametric source of truth: [`cad/params.py`](C:\Users\const\Documents\Arduino\Project EvaBox\cad\params.py).  
Import `PARAMS` / `CFG` from FreeCAD Python or CPython. Running `python cad/params.py` must print `PASS`.

This document is the layout contract for every later FreeCAD agent. Use the numbers in `params.py` if a rounded value here disagrees.

## 1. Coordinate system (mandatory)

```
        +Z  up, desk surface is Z = 0
        |
        |
        +-------- +Y  rear
       /
      /
    +X  right; left is -X; mid-plane is X = 0

    Front-bottom edge of the enclosure sits on Y = 0, Z = 0.
```

| Axis | Meaning |
| --- | --- |
| `X` | Width, left `-` to right `+`, centered at `X = 0` |
| `Y` | Depth, front bottom edge `Y = 0`, increasing toward the rear |
| `Z` | Height, desk `Z = 0`, increasing upward |

Placement fields used by every component:

- `pos = (x, y, z)` — world origin of the local frame
- `rot_deg = (rx, ry, rz)` — intrinsic Tait-Bryan XYZ, degrees; `R = Rz * Ry * Rx`
- `plane` — `origin`, outward `normal`, `u_axis`, `v_axis` with `u × v = normal`

Unrotated local frames:

- Display and speaker baffles: local XY on the baffle, local `+Z` outward
- ESP32, amp bay, base plate: local XY on the PCB/base, local `+Z` up
- Buttons and slider: local `+Z` along the actuation / slot normal

Prefer `plane` vectors when building sketches. Use `rot_deg` only as a matching Placement check.

## 2. Why this layout

The 2.0" landscape panel is reclined **15°** so a seated user looks into the IPS face instead of down onto a vertical chest-height screen.

The 0.5 W / 40 mm speaker is too weak to fire into the desk, into a rear wall, or straight at the ceiling. It sits on a **32° acoustic deck** whose outward normal is `(-Y, +Z)`: sound leaves forward and upward toward the user's ears. The cone is covered by a grille, so dust does not fall straight onto the diaphragm.

The ESP32-S3-DevKitC-1 lies on the lower tray with its long axis along `+Y`. Dual USB-C ports exit the **rear wall**, so the cable stays behind the desk buddy. Depth is set by that board plus display-wire keep-out, which also gives an anti-tip footprint.

Controls sit on the rear top plateau, behind the speaker deck, where a thumb can reach them without covering the grille.

```
Side view, looking from +X  (Y right, Z up)

  Z
  ^     speaker deck 32° from horizontal
  |            _______________  rear plateau, buttons + slider
  |           /               |
  |          /  40 mm speaker |
  |   P4    /                 |
  |    \   /                  |
  |     \ /  15° front        |  rear wall, USB-C window
  |      |  display           |
  |      |                    |
  +------+--------------------+----> Y
        Y=0                 Y=95.77
```

Outer profile vertices, YZ, CCW from `+X`:

| Point | Y (mm) | Z (mm) | Role |
| --- | --- | --- | --- |
| P0 | 0.000 | 0.000 | front-bottom origin |
| P1 | 95.771 | 0.000 | rear-bottom |
| P2 | 95.771 | 80.776 | rear-top |
| P3 | 59.771 | 80.776 | plateau / deck break |
| P4 | 13.976 | 52.160 | front-face / deck break |

`OUTER_D` and `OUTER_H` are derived from the three slope lengths. Do not round them in CAD.

## 3. Overall dimensions and print rules

| Item | Value |
| --- | --- |
| Outer W × D × H | **90.00 × 95.77 × 80.78 mm** |
| Front face length / tilt | 54.00 mm / **15.0° from vertical** |
| Speaker deck length / tilt | 54.00 mm / **32.0° from horizontal** |
| Rear plateau length | 36.00 mm |
| Wall / base plate | **2.40 / 2.80 mm** |
| Print tolerance | 0.28 mm |
| Nozzle / layer | 0.40 mm / 0.20 mm, PLA or PETG |
| Outer corner fillet | 2.50 mm |
| Split | upper shell + screw-on base plate |
| Fasteners | 4× M3 heat-set inserts in shell bosses |

FDM notes:

- Print the **base plate flat**, outer face on the bed.
- Print the **shell with the bottom opening on the bed**, `+Z` up. The 15° front wall is 75° from the bed and needs no support.
- The 32° acoustic-deck ceiling is the only overhang that needs **tree supports**.
- Keep wall loops at 2.40 mm (six 0.40 mm perimeters) so bosses and the USB-C window stay solid.

## 4. Display — 2.0" ST7789V, landscape

Confirmed module sizes, landscape 320 × 240:

| Feature | Size |
| --- | --- |
| Active area | 40.80 × 30.60 mm |
| Glass outline | 47.80 × 34.60 × 2.10 mm |
| Breakout PCB | 61.50 × 37.20 × 1.60 mm |
| Header | 8-pin, 2.54 mm, on the `+X` short edge |

Active area and glass stay centered on `X = 0`. The PCB is shifted toward `+X` because the header overhang is 8.50 mm and the opposite overhang is 5.20 mm. PCB `X` therefore runs from **-29.10 to +32.40 mm**. Leave **8.00 mm** inward keep-out for right-angle or straight pins plus DuPont / soldered wires.

Front bezel cuts:

| Cut | Size |
| --- | --- |
| Viewing window | 41.40 × 31.20 mm, centered on the active area |
| Glass pocket | 48.36 × 35.16 × 2.25 mm |
| PCB pocket | 62.06 × 37.76 × 1.90 mm |

Display plane, outer face:

- origin / outer center: `(0.000, 6.988, 26.080)`
- normal: `(0.000, -0.9659, 0.2588)`
- `u_axis`: `(1, 0, 0)`  `v_axis`: `(0, 0.2588, 0.9659)`
- `rot_deg`: `(75.0, 0.0, 0.0)`  — `Rx(75°)` maps local `+Z` onto the display normal

The PCB origin is `PARAMS["display"]["pos"]`. Clip the module from inside with four small snap ribs; do not put screws through the glass.

## 5. MCU — ESP32-S3-DevKitC-1 N16R8

| Feature | Value |
| --- | --- |
| PCB | 62.74 × 25.40 × 1.60 mm |
| USB-C overhang | 2.26 mm (overall length 65.00 mm) |
| Longitudinal bay allowance | 69.60 mm |
| Mount | 4.00 mm standoffs on the base plate, headers **up** |
| Header / DuPont keep-out | 11.00 mm above the PCB |
| PCB `Y` | 30.231 → 92.971 mm |
| PCB bottom `Z` | 6.80 mm |
| Board origin | `(0.000, 61.601, 7.600)` |
| `rot_deg` | `(0, 0, 0)`, long axis `+Y`, USB end `+Y` |

Rear USB-C window, outer face:

- center `(0.000, 95.771, 10.050)`
- through window **22.00 × 9.00 mm**
- outer cable-overmold relief **26.00 × 12.00 × 1.20 mm**
- USB-C faces sit at `Y = 95.231`, 0.54 mm inside the outer rear skin, fully reachable from outside

The two ports are 11.00 mm apart on the 25.40 mm short edge. The 22 mm window covers both.

A reserved **MAX98357A** bay sits to the left of the DevKit at `(-23.50, 61.601, 4.80)`, size 17.80 × 19.50 × 4.00 mm. Keep 1.50 mm to the ESP32.

## 6. Speaker and acoustic deck

| Feature | Value |
| --- | --- |
| Driver | 8 Ω, 0.5 W, 1.55", OD 40.00 mm, depth 6.50 mm |
| Cradle ID | **40.60 mm** (0.30 mm radial clearance) |
| Magnet boss | 18.00 mm dia |
| Rear clearance behind grille | 8.50 mm |
| Outer center | `(0.000, 36.874, 66.468)` |
| Cradle center | `(0.000, 40.397, 60.828)` |
| Acoustic axis / normal | `(0.000, -0.5299, 0.8480)` |
| `rot_deg` | `(32.0, 0.0, 0.0)` |

Grille: 36.00 mm field, 2.20 mm holes on a 3.60 mm hex pitch, three rings, centered on the deck. Leave a 2.40 mm solid rim so the cradle cannot break through the side walls.

The deck is a single planar chamfer between the 15° front face and the rear plateau. That keeps the outer solid a convex extrusion of the YZ profile: watertight, CSG-clean, and free of colliding fillets if the 2.50 mm corner radius is applied after the extrusion.

Do not add a downward-firing port. The rear cavity behind the magnet is the acoustic back volume; keep the ESP32 headers below that volume.

## 7. Buttons and slider

Three 6.0 × 6.0 mm tactiles, 12.00 mm pitch, on the rear plateau. Axis is `+Z`.

| ID | Name | Center (mm) |
| --- | --- | --- |
| 1 | `BTN_LEFT` | `(-22.00, 77.771, 80.776)` |
| 2 | `BTN_MID` | `(-10.00, 77.771, 80.776)` |
| 3 | `BTN_RIGHT` | `(2.00, 77.771, 80.776)` |

Printable captive caps:

- shaft Ø 3.40 × 4.20 mm
- head Ø 9.00 × 2.20 mm
- protrusion 1.80 mm above the plateau
- stem hole Ø 4.06 mm (`3.50 + 2 × 0.28`)
- body pocket 6.56 mm square

Slider: SS12D00G3 / MSK-12D19 at `(20.00, 77.771, 80.776)`, travel along `+X`.

- body 8.60 × 4.30 × 3.80 mm
- slot 5.50 × 2.60 mm
- knob 8.00 × 4.40 × 2.40 mm
- internal cradle / flange under the plateau

## 8. Bosses, feet, assembly

M3 heat-set bosses, XY:

| Boss | X | Y |
| --- | --- | --- |
| front-left | -38.50 | 9.007 |
| front-right | 38.50 | 9.007 |
| rear-left | -38.50 | 89.271 |
| rear-right | 38.50 | 89.271 |

Boss OD 7.00 mm, height 8.00 mm, insert hole 4.00 mm. Base plate: 3.20 mm clearance holes with 6.20 × 1.60 mm head counterbores from below.

Four Ø 8.00 × 1.20 mm feet sit under the base plate so the USB-C plug and desk texture do not rock the box.

Assembly order:

1. Heat-set the four M3 inserts in the shell.
2. Drop the display into the front pockets and clip it.
3. Seat the speaker in the 40.60 mm cradle, magnet inward, and retain with two printed ears.
4. Fit button switches and the slider into their underside pockets; drop the caps / knob in from outside.
5. Screw the ESP32 and amp to the base-plate standoffs, plug the rear USB-C window, then close the shell with four M3 screws from below.

## 9. `PARAMS` key index

| Key | Contents |
| --- | --- |
| `coord` | axis, rotation, and plane conventions |
| `print` | nozzle, layer, wall, tolerance, orientation |
| `screws` | M3 insert, boss, and base-plate hole sizes |
| `enclosure` | outer size, tilts, profiles, planes, bosses, feet |
| `display` | panel sizes, pockets, window, pose, plane |
| `esp32` | PCB, bay, USB-C window / relief, pose |
| `speaker` | OD, cradle, grille, acoustic axis, pose |
| `buttons` | three placements, pockets, cap sizes |
| `slider` | body, slot, knob, pose |
| `amp_bay` | reserved MAX98357A volume |

Helpers: `CFG`, `validate_params()`, `summary_lines()`, `PROFILE_OUTER_YZ`, `PROFILE_INNER_YZ`.

## 10. Analytical self-check

`validate_params()` confirms:

- walls ≥ 2.40 mm and ≥ 2.00 mm
- print tolerance in 0.25–0.30 mm
- right-handed planes and matching `rot_deg`
- ≥ 1.50 mm between neighboring component OBBs
- tray parts inside the inner cavity
- mounted parts inside the outer solid with 2.00 mm skin
- ESP32 bay length, USB-C window, display window, speaker cradle
- bosses clear of the ESP32 and display PCB
- buttons / slider on the plateau with legal pitch
- 15° viewing tilt and 30–35° forward-up speaker axis

Run:

```text
python cad/params.py
```

Expected last line: `PASS`.
