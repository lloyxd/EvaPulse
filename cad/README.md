# EvaPulse 3D Enclosure (FreeCAD 1.1)

Parametric 3D-printable desktop enclosure for EvaPulse built with FreeCAD 1.1 Python (`Part`, `MeshPart`, `Import`).

![EvaPulse CAD Overview](output/renders/preview_sheet.png)

## Confirmed Hardware Targets

| Component | Target Part | Orientation / Placement |
| --- | --- | --- |
| **Display** | 2.0" `240×320` SPI TFT (`ST7789V`, Daraz.lk) | Landscape (`320×240`) on **15° reclined front bezel** |
| **MCU** | `ESP32-S3-DevKitC-1` (`N16R8`, Tronic.lk) | Lower removable base tray, **dual USB-C exiting rear wall** (`22×9 mm` window + cable relief) |
| **Speaker** | 1.55" (~40 mm) `8 Ω 0.5 W` round speaker (Tronic.lk) | **32° forward-canted acoustic deck** above display, aiming sound forward-up toward the user |
| **Buttons** | 3× `6×6 mm` tactile push buttons | Rear top plateau (`BTN_LEFT`, `BTN_MID`, `BTN_RIGHT`), captive printable caps |
| **Slider** | 1× `SS12D00G3` / `MSK-12D19` 2-position slide switch | Rear top plateau right side, snap-on grooved slider knob |
| **Reserved Bay** | `MAX98357A` I2S amp breakout | Lower base tray left side (`17.8 × 19.5 mm` corner locators) |

## Overall Dimensions & Print Summary

- **Outer envelope:** `90.00 × 95.77 × 80.78 mm` (`W × D × H`)
- **Walls / base plate:** `2.40 mm` walls / `2.80 mm` screw-on base plate
- **Print tolerance:** `0.28 mm` (tuned for 0.4 mm nozzle, 0.2 mm layer height, PLA/PETG)
- **Fasteners:** 4× M3 heat-set inserts in shell bosses + 4× M3 screws counterbored flush from underneath
- **Estimated PLA mass (@ 1.24 g/cm³):** ~`124.5 g` total (`main_shell` ~91.4 g, `base_tray` ~32.7 g, 3× button caps + slider knob ~0.5 g)

## Files & Outputs

| Path | Purpose |
| --- | --- |
| `params.py` | Single source of truth for all dimensions, planes, tolerances, and analytical fit validation |
| `DESIGN.md` | Coordinate frame, ergonomic/acoustic rationale, assembly order, and print guide |
| `cad_utils.py` | FreeCAD 1.1 plane-frame placements, boolean wrappers, interference checks, STEP/STL exporters |
| `components_mock.py` | Exact-size 3D hardware mockups and collision volumes |
| `enclosure_body.py` | Main shell (`15°` display bezel, `32°` hex speaker deck + cradle, plateau pockets, rear USB-C cutout, M3 bosses) |
| `back_base_tray.py` | Screw-on base tray (`ESP32-S3` cradle + USB-C backstop, alignment lip, M3 counterbores, foot recesses, vents) |
| `controls_parts.py` | Printable button caps (print 3×) and 2-position slider knob |
| `render_views.py` | Headless Coin3D (`pivy` + `PIL`) multi-angle and mid-plane cutaway renderer |
| `build_all.py` | End-to-end validator (`59/59 PASS`, `0.0000 mm³` interference), exporter, and render pipeline |
| `output/evapulse_enclosure.FCStd` | Native FreeCAD 1.1 assembly document |
| `output/evapulse_assembly.step` | Full STEP assembly |
| `output/stl/*.stl` | Print-ready STL meshes oriented on `Z = 0` (`main_shell`, `base_tray`, `button_cap` ×3, `slider_knob`) |
| `output/validation_report.json` | Machine-readable bounding boxes, volumes, estimated weights, and interference results |

## Regenerating the CAD

Run with FreeCAD 1.1's bundled Python:

```powershell
& "C:\Program Files\FreeCAD 1.1\bin\python.exe" cad\build_all.py
```

Open `cad/output/evapulse_enclosure.FCStd` directly in FreeCAD 1.1 to inspect, measure, or tweak parameters in `cad/params.py` and rebuild.

## 3D Printing Recommendations

- **Material:** PLA or PETG, `0.4 mm` nozzle, `0.20 mm` layer height, `4–6` perimeters (`2.4 mm` walls print solid).
- **`evapulse_main_shell.stl`:** Print bottom-opening down (`Z = 0`). Enable **tree supports (touching buildplate / acoustic ceiling only)** under the `32°` speaker deck ceiling; the `15°` front wall prints support-free.
- **`evapulse_base_tray.stl`:** Print flat outer face down, no supports needed.
- **`evapulse_button_cap.stl` (print 3×) & `evapulse_slider_knob.stl`:** Print flat on `Z = 0`, no supports needed, `0.12–0.16 mm` layer height for smooth tactile action.
