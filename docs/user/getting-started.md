# Getting started with Cryo Studio

This guide takes you from download to a solved liquid cold plate in about 15 minutes. Text in bold is the exact label you will see in the app.

## 1. Get and start the app

1. Download the newest `cryostudio-<version>-<commit>.zip` from the Cryo Studio GitHub Releases page.
2. Right-click the zip: *Properties*, tick *Unblock* if shown, *OK*.
3. Unzip to a writable folder. Keep `shaders`, `docs` and `RELEASE.json` beside `cryostudio.exe`.
4. Double-click `cryostudio.exe`. If *Windows protected your PC* appears, click *More info*, then *Run anyway*.
5. A console window opens beside the app. Leave it open.

The window needs a Vulkan graphics driver. If it never appears, run `cryostudio.exe` from Command Prompt and read the line starting `fatal:`.

The tabs: **Builder** (refrigeration cycle), **Workshop** (3-D layout), **Plate Lab** (cold plate), **Results** (cycle results). The top-bar **▶ Run** solves the cycle only.

## 2. Worked example: a liquid cold plate

Goal: a 200 W die on a 60 × 20 × 8 mm copper block with one straight water channel.

1. Click the **Plate Lab** tab. In the **Geometry** card, open **Load design preset** and choose **Waterblock**.
2. Click **Run plate sim**. **Cancel plate job** stops a run.
3. Read the **Results** card of **Plate Lab**:
   - **T max** is the hottest solid temperature.
   - **Total power** should read 200 W.
   - **Plate duty** is the heat the water removes: 200 W, within 0.4 W.
   - **Convergence** should read **converged**.
   - **Mixed exit T** is the outlet water temperature: about 29.2 °C.
   - "Total ΔP" is the channel pressure drop.
4. Set **Mass flow ṁ** to 40 g/s, press Enter and click **Run plate sim** again. **Mixed exit T** reads about 28.0 °C. Ctrl+Z, or Undo in the **Edit** menu, goes back to 20 g/s.
5. Save with **File** > **Save** (Ctrl+S).
6. **File** > **Export** writes the result you are looking at, for example **Plate summary (CSV)** or **Temperature field for ParaView (VTK)**. A greyed-out item has no result yet; hover it for the reason.

What the template set: a copper block, water at about 26.9 °C (300 K) and 20 g/s, and one 200 W load. The channel card is titled **Refrigerant channels**, but the coolant here is water.

Hand check: all 200 W leave in the water, so it warms by 200 W ÷ (0.020 kg/s × 4180 J/(kg·K)), about 2.4 K. At 40 g/s the rise halves to about 1.2 K. If **Mixed exit T** or **Plate duty** is far off, report it (section 5).

Accuracy: the template solves on **Uniform/manual** at a **Voxel size** of 0.25 mm. A Uniform run has no **Resolution check**, so it does not check its own accuracy. **T max** was measured about 0.2 K below a run at half the voxel size, and that finer run is not the limit either.

## 3. Your own plate

From CAD:

1. Export as in [Exporting from SolidWorks](solidworks-export.md).
2. In **Plate Lab**, set **STL units**, click **Import STL…**, then check **Load face** and **Bounding box**.
3. Edit the loads in the **Loads** card.
4. In **Refrigerant channels**, tick **enable**, choose **Single-phase (waterblock)** and set the coolant.
5. Click **Auto-propose ports**, which bands the two ends of the longest horizontal axis; check they cover your channel ends. Or choose **Place inlet** or **Place outlet** in the centre view toolbar and click a plate face over a channel.
6. Click **Run plate sim**.

From dimensions:

1. Click **New cold plate**, then **Parallel** or **Serpentine**, and set the dimensions in the **Cold plate parameters** card. **Regenerate** rebuilds the plate from the card.
2. Edit the loads, then click **Run plate sim**.

The generator sets the water and the ports, so **Auto-propose ports**, **Place inlet** and **Place outlet** stay disabled until you click **Detach**. Skip **Auto-propose ports** on an even-pass serpentine: both ports share one end.

## 4. Cycle plus cold plate

1. Top bar **Demos**: choose **R290 chiller, 1 kW cold plate**, then **▶ Run**.
2. In **Plate Lab**, click **Use sample plate**. In **Refrigerant channels**, tick **enable**, choose **Two-phase (boiling refrigerant)**, set **Inlet state source** to **From cycle**, click **Auto-propose ports**.
3. Click **Run plate sim**; compare **vs loop Q_evap** and **Mixed exit SH** with the cycle.
4. Click **Apply duty + ΔP to loop**, then **▶ Run** again. Do not tick **Link to Plate Lab** afterwards: it overwrites the applied duty.

## 5. Help and feedback

The **Help** menu opens this guide, the SolidWorks export guide and two feedback forms:

- **Report a usability problem…** for anything slow, confusing or blocking.
- **I went back to SolidWorks or ANSYS…** whenever you had to finish a job in another tool.

For the version field: **Help** > **About / Credits**, **Copy release line**, paste.
