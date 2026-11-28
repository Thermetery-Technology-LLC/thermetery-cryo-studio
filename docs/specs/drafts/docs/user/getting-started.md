# Getting started with Cryo Studio

This guide takes you from download to a solved liquid cold plate in about 15 minutes. Text in bold is the exact label you will see in the app.

## 1. Get and start the app

1. Download the newest `cryostudio-<version>-<commit>.zip` from the Releases page of the Cryo Studio GitHub repository. If it does not open, ask the maintainer for access or for the zip.
2. Right-click the zip, choose *Properties*, tick *Unblock* if shown, and click *OK*.
3. Unzip it to a folder you can write to, for example `C:\Tools\CryoStudio`. Keep the `shaders` and `docs` folders and `RELEASE.json` next to `cryostudio.exe`.
4. Double-click `cryostudio.exe`. There is no installer. If SmartScreen says *Windows protected your PC*, click *More info*, then *Run anyway*.
5. A console window opens beside the app. Leave it open; closing it closes the app.

The window needs a graphics driver with Vulkan support. If it never appears, run `cryostudio.exe` from Command Prompt and read the line starting `fatal:`.

The tabs are **Builder** (refrigeration cycle), **Workshop** (3-D layout), **Plate Lab** (cold-plate model) and **Results** (cycle results). The top-bar **▶ Run** solves the cycle only.

## 2. Worked example: liquid cold plate from a template

Goal: a 200 W die on a 60 × 20 × 8 mm copper block with one straight water channel.

### Load the template

1. Click the **Plate Lab** tab.
2. In the left column, under **Load design preset**, open the list and choose **Waterblock**. The block appears in the centre view.

### Check what the template set

- **Plate sim** card: **Material** shows **Copper — k = 390 W/(m·K)**.
- **Discretization** shows **Adaptive**, with **Minimum cell size** 0.5 mm.
- **Refrigerant channels** card (the title says refrigerant, but this template uses water): **enable** is ticked, **Coolant phase** is **Single-phase (waterblock)** and **Coolant fluid** is **Water (R718)**.
- **Inlet temperature** about 26.9 °C (300 K), **Mass flow ṁ** 20 g/s, **Inlet pressure** 2 bar.
- **Port regions** lists an inlet and an outlet box over the two closed ends of the channel.
- Right column, heat-load map: one 12 × 10 mm source labelled "die" carrying 200 W.

### Solve

1. Click **Run plate sim**, the full-width button at the end of the **Plate sim** card, just above the **Refrigerant channels** card. While it runs it reads **Solving…** and shows a progress bar.
2. Expect under a minute on a fast workstation, longer on a laptop. **Cancel plate job** above the centre view stops the run.

### Read the result

The **Results** card is in the right column, under the heat-load map.

- **T max**: hottest solid temperature. **T base avg**: mean base-face temperature. "R j–c": source-to-coolant resistance in K/W.
- **Total power** should read 200 W. **Energy balance** should be well under 1 %.
- Under the **Refrigerant channels** sub-heading of **Results**: **Plate duty** is the heat the water removes, **Convergence** should read **converged**, "Total ΔP" is the channel pressure drop and **Mixed exit T** is the outlet water temperature.
- **Resolution check** may not read **target met** for this template. Treat the field as an estimate.

Hand check: all 200 W leave in the water, which warms by

`\Delta T = \frac{Q}{\dot{m}\,c_p} = \frac{200\ \mathrm{W}}{0.020\ \mathrm{kg/s} \times 4180\ \mathrm{J/(kg\,K)}} \approx 2.4\ \mathrm{K}`

**Mixed exit T** should therefore read about 29.2 °C. **Plate duty** should match **Total power** within a few tenths of a watt. If either is far off, report it (section 5).

### Change one input

1. Set **Mass flow ṁ** to 40 g/s and press Enter.
2. Click **Run plate sim** again.
3. The water temperature rise halves to about 1.2 K, so **Mixed exit T** reads about 28.1 °C. "Total ΔP" rises and **T max** falls a little.

Press Ctrl+Z, or use the **Edit** menu, to go back to 20 g/s.

### Save

Use **File** > **Save** (Ctrl+S) or **Save** in the top bar. The `.cryostudio.json` design file embeds the geometry.

## 3. Your own plate

1. Export the plate from CAD as described in [Exporting from SolidWorks](solidworks-export.md).
2. In **Plate Lab**, set **STL units**, click **Import STL…**, then check **Load face** and **Bounding box**.
3. Draw or edit heat sources on the heat-load map.
4. In **Refrigerant channels**, tick **enable**, choose **Single-phase (waterblock)**, set the coolant, then click **Auto-propose ports**. It places ports at the two ends of the plate's longest horizontal axis; check that they cover your channel ends.
5. Click **Run plate sim** and read the result as above.

## 4. Second example (outline, full text to follow): cycle plus cold plate

1. Top bar **Demos**: choose **R290 chiller, 1 kW cold plate**, then **▶ Run**.
2. In **Plate Lab**, click **Use sample plate**.
3. In **Refrigerant channels**: tick **enable**, choose **Two-phase (boiling refrigerant)**, set **Inlet state source** to **From cycle**, click **Auto-propose ports**.
4. **Run plate sim**; compare **vs loop Q_evap** and **Mixed exit SH** with the cycle.
5. Click **Apply duty + ΔP to loop**, then **▶ Run** again.
6. In **Builder**, select the cold plate and tick **Link to Plate Lab**.

## 5. Help and feedback

The **Help** menu opens this guide, the SolidWorks export guide and two feedback forms:

- **Report a usability problem…** for anything slow, confusing or blocking.
- **I went back to SolidWorks or ANSYS…** whenever you had to finish a job in another tool.

For the version field, open **Help** > **About / Credits**, click **Copy release line** and paste the result. Short reports are fine. Leave out customer-confidential geometry.
