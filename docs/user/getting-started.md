# Getting started with Cryo Studio

This guide takes you from download to a solved liquid cold plate in about 15 minutes. Text in bold is the exact label you will see in the app.

## 1. Get and start the app

1. Download the newest `cryostudio-<version>-<commit>.zip` from the Releases page of the Cryo Studio GitHub repository.
2. Right-click the zip, choose *Properties*, tick *Unblock* if shown, click *OK*.
3. Unzip it to a folder you can write to. Keep the `shaders` and `docs` folders and `RELEASE.json` next to `cryostudio.exe`.
4. Double-click `cryostudio.exe`. If SmartScreen says *Windows protected your PC*, click *More info*, then *Run anyway*.
5. A console window opens beside the app. Leave it open.

The window needs a Vulkan graphics driver. If it never appears, run `cryostudio.exe` from Command Prompt and read the line starting `fatal:`.

The tabs are **Builder** (refrigeration cycle), **Workshop** (3-D layout), **Plate Lab** (cold plate) and **Results** (cycle results). The top-bar **▶ Run** solves the cycle only.

## 2. Worked example: liquid cold plate from a template

Goal: a 200 W die on a 60 × 20 × 8 mm copper block with one straight water channel.

### Load the template

Click the **Plate Lab** tab. In the **Geometry** card, left column, open **Load design preset** and choose **Waterblock**.

### Check what the template set

- **Plate sim** card: **Material** shows **Copper — k = 390 W/(m·K)**. **Discretization** shows **Adaptive**, with **Minimum cell size** 0.5 mm.
- **Refrigerant channels** card (the title says refrigerant, but this template uses water): **enable** is ticked, **Coolant phase** is **Single-phase (waterblock)** and **Coolant fluid** is **Water (R718)**.
- **Inlet temperature** about 26.9 °C (300 K), **Mass flow ṁ** 20 g/s, **Inlet pressure** 2 bar.
- **Port regions** lists an inlet and an outlet box.
- The **Loads** card in the right column lists one 12 × 10 mm surface load carrying 200 W.

### Solve

Click **Run plate sim**, the full-width button at the end of the **Plate sim** card. **Cancel plate job** above the centre view stops the run.

### Read the result

The **Results** card is in the right column, under the **Loads** card.

- **T max** is the hottest solid temperature. **Total power** should read 200 W.
- Under the **Refrigerant channels** sub-heading: **Plate duty** is the heat the water removes, **Convergence** should read **converged**, "Total ΔP" is the channel pressure drop and **Mixed exit T** is the outlet water temperature.
- **Resolution check** reads **budget exhausted** for this template, not **target met**. Treat the temperature field as an estimate.

Hand check: all 200 W leave in the water. Its temperature rise is the power divided by the mass flow times the specific heat of water: 200 W ÷ (0.020 kg/s × 4180 J/(kg·K)), which is about 2.4 K.

**Mixed exit T** should therefore read about 29.2 °C, and **Plate duty** should read 200 W, within 0.4 W. If either is far off, report it (section 5).

### Change one input

1. Set **Mass flow ṁ** to 40 g/s, press Enter and click **Run plate sim** again.
2. The temperature rise halves to about 1.2 K, so **Mixed exit T** reads about 28.0 °C. "Total ΔP" rises and **T max** falls.
3. Press Ctrl+Z, or choose Undo in the **Edit** menu, to go back to 20 g/s.

### Save and export

Use **File** > **Save** (Ctrl+S) or **Save** in the top bar, which reads `Save*` while changes are unsaved. **Save As...**, **Open...** and **Open Recent** are in the same menu.

**File** > **Export** writes the result you are looking at, for example **Plate summary (CSV)** or **Temperature field for ParaView (VTK)**. A greyed-out item has no result yet; hover it for the reason.

## 3. Your own plate

- From CAD: export as in [Exporting from SolidWorks](solidworks-export.md). In **Plate Lab**, set **STL units**, click **Import STL…**, then check **Load face** and **Bounding box**. Then:
  1. Edit the loads in the **Loads** card.
  2. In **Refrigerant channels**, tick **enable**, choose **Single-phase (waterblock)** and set the coolant.
  3. Click **Auto-propose ports**, which bands the two ends of the longest horizontal axis; check they cover your channel ends. Or choose **Place inlet** or **Place outlet** in the centre view toolbar and click a plate face over a channel.
  4. Click **Run plate sim**.
- From dimensions: click **New cold plate**, then **Parallel** or **Serpentine**. A **Cold plate parameters** card holds the dimensions, such as **Channel count**. The generator sets the water and ports, so **Auto-propose ports**, **Place inlet** and **Place outlet** stay disabled until **Detach**. Edit the loads, then click **Run plate sim**. **Regenerate** rebuilds the plate from the card. To move a port by hand, click **Detach** first, then follow steps 3 and 4 above. Skip **Auto-propose ports** on an even-pass serpentine: both ports share one end.

## 4. Cycle plus cold plate (outline)

1. Top bar **Demos**: choose **R290 chiller, 1 kW cold plate**, then **▶ Run**.
2. In **Plate Lab**, click **Use sample plate**. In **Refrigerant channels**: tick **enable**, choose **Two-phase (boiling refrigerant)**, set **Inlet state source** to **From cycle**, click **Auto-propose ports**.
3. **Run plate sim**; compare **vs loop Q_evap** and **Mixed exit SH** with the cycle.
4. Click **Apply duty + ΔP to loop**, then **▶ Run** again. Do not tick **Link to Plate Lab** afterwards: it overwrites the applied duty.

## 5. Help and feedback

The **Help** menu opens this guide, the SolidWorks export guide and two feedback forms:

- **Report a usability problem…** for anything slow, confusing or blocking.
- **I went back to SolidWorks or ANSYS…** whenever you had to finish a job in another tool.

For the version field, open **Help** > **About / Credits**, click **Copy release line** and paste the result.
