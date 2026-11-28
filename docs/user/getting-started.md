# Getting started with Cryo Studio

This guide takes you from download to a solved liquid cold plate in about 15 minutes. Text in bold is the exact label you will see in the app.

## 1. Get and start the app

1. Download the newest `cryostudio-<version>-<commit>.zip` from the Cryo Studio GitHub Releases page.
2. Right-click the zip: *Properties*, tick *Unblock* if shown, *OK*.
3. Unzip to a writable folder. Keep `shaders`, `docs` and `RELEASE.json` beside `cryostudio.exe`.
4. Double-click `cryostudio.exe`. If *Windows protected your PC* appears, click *More info*, then *Run anyway*.
5. A console window opens beside the app. Leave it open.

The window needs a Vulkan graphics driver. If it never appears, run `cryostudio.exe` from Command Prompt and read the line starting `fatal:`.

Choose a workspace in the header. **Builder** edits the refrigeration cycle, **Workshop** shows its 3-D layout, **Plate Lab** edits the cold plate, and **Cycle results** shows the solved cycle. In a narrow window, click the current workspace name to switch. An asterisk beside the document name marks unsaved edits.

## 2. Worked example: a liquid cold plate

Goal: a 200 W die on a 60 × 20 × 8 mm copper block with one straight water channel.

1. Open **Plate Lab** and choose **Geometry** in the model tree. Open **Load design preset** and choose **Waterblock**. In a narrow window, **Model** opens the tree. At the smallest widths, choosing a model item opens **Inspector**. Choose **Canvas** to return to the plate, then **Inspector** to revisit its settings.
2. Choose **Run plate** in the header. Watch the status bar for progress or choose **Cancel plate** to stop the job.
3. Open **Plate results** in the model tree and check the following values.
   - **T max** is the hottest solid temperature.
   - **Total power** should read 200 W.
   - **Plate duty** is the heat the water removes: 200 W, within 0.4 W.
   - **Convergence** should read **converged**.
   - **Mixed exit T** is the outlet water temperature: about 29.2 °C.
   - "Total ΔP" is the channel pressure drop.
4. Open **Channels**, set **Mass flow ṁ** to 40 g/s, press Enter and click **Run plate** again. Return to **Plate results**. **Mixed exit T** reads about 28.0 °C. Ctrl+Z, or Undo in the **Edit** menu, goes back to 20 g/s.
5. Save with **File** > **Save** (Ctrl+S).
6. **File** > **Export** writes the result you are looking at, for example **Plate summary (CSV)** or **Temperature field for ParaView (VTK)**. A greyed-out item has no result yet; hover it for the reason.

What the template set: a copper block, water at about 26.9 °C (300 K) and 20 g/s, and one 200 W load. The channel card is titled **Refrigerant channels**, but the coolant here is water.

Hand check: all 200 W leave in the water, so it warms by 200 W ÷ (0.020 kg/s × 4180 J/(kg·K)), about 2.4 K. At 40 g/s the rise halves to about 1.2 K. If **Mixed exit T** or **Plate duty** is far off, report it (section 5).

Accuracy: the template solves on **Uniform/manual** at a **Voxel size** of 0.25 mm. A Uniform run has no **Resolution check**, so it does not check its own accuracy. **T max** was measured about 0.2 K below a run at half the voxel size, and that finer run is not the limit either.

## 3. Your own plate

From CAD:

1. Export as in [Exporting from SolidWorks](solidworks-export.md).
2. In **Plate Lab**, choose **Geometry**, set **STL units**, click **Import STL…**, then check **Load face** and **Bounding box**.
3. Choose **Loads** to edit the heat sources.
4. Choose **Channels**, tick **enable** in **Refrigerant channels**, choose **Single-phase (waterblock)** and set the coolant.
5. Click **Auto-propose ports**, which bands the two ends of the longest horizontal axis. Check that they cover the channel ends. To place them individually, open the canvas tool selector, choose **Place inlet** or **Place outlet**, then click a plate face over a channel. To inspect an existing port, select it under **Channels** in the tree or click its outline with **Select**. **View options** > **Select through surfaces** also lets you pick a port behind the plate.
6. Click **Run plate**.

From dimensions:

1. In **Geometry**, click **New cold plate**, then **Parallel** or **Serpentine**, and set the dimensions in the **Cold plate parameters** card. **Regenerate** rebuilds the plate from the card.
2. Edit the loads, then click **Run plate**.

The generator sets the water and the ports, so **Auto-propose ports**, **Place inlet** and **Place outlet** stay disabled until you click **Detach**. Skip **Auto-propose ports** on an even-pass serpentine: both ports share one end.

To add a heat source in the canvas, choose **Place load** for a surface or **Place region** for a source body. Set the power and dimensions in the inspector, then click the face. Drag across a face to size the footprint directly. Choose **Select** and click an object to inspect its dimensions. Drag a load or region to move it, or edit its values and choose **Apply**. Right-drag orbits the view, middle-drag pans, and the wheel zooms. Choose **Measure** and click two surface points to read their separation.

## 4. Cycle plus cold plate

1. Choose **File** > **Examples** > **R290 chiller, 1 kW cold plate**. Open **Builder** and choose **Run cycle**.
2. Open **Plate Lab**, choose **Geometry** and click **Use sample plate**. Open **Channels**, tick **enable**, choose **Two-phase (boiling refrigerant)**, set **Inlet state source** to **From cycle** and click **Auto-propose ports**.
3. Click **Run plate**, open **Plate results**, and compare **vs loop Q_evap** and **Mixed exit SH** with the cycle.
4. Click **Apply duty + ΔP to loop**. From **Plate Lab**, choose **Simulate** > **Run cycle** to solve the cycle with the updated plate duty. The plate stays open. Open **Cycle results** to inspect the cycle when ready. Leave **Link to Plate Lab** unchecked to keep the applied duty.

## 5. Help and feedback

The **Help** menu opens this guide, the SolidWorks export guide and two feedback forms:

- **Report a usability problem…** for anything slow, confusing or blocking.
- **I went back to SolidWorks or ANSYS…** whenever you had to finish a job in another tool.

For the version field: **Help** > **About / Credits**, **Copy release line**, paste.
