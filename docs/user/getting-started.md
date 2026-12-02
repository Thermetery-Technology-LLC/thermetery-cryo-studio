# Getting started with Cryo Studio

Solve a liquid cold plate in about 15 minutes. Bold text matches app labels.

## 1. Start Cryo Studio

Download the Windows ZIP from GitHub Releases. In its Properties, tick *Unblock* if shown. Extract the entire ZIP to a writable folder, keeping `shaders`, `docs` and `RELEASE.json` beside `cryostudio.exe`. Double-click the EXE and leave its console open. If Windows displays *Windows protected your PC*, choose *More info*, then *Run anyway*. If the window never opens, check your Vulkan driver and read the console's `fatal:` line.

Choose a workspace in the header. **Builder** edits the cycle, **Workshop** shows its 3-D layout, **Plate Lab** edits the cold plate and **Cycle results** shows the solved cycle. In narrow windows, click the current workspace name to switch. An asterisk marks unsaved edits.

## 2. Solve the Waterblock example

1. In **Plate Lab**, open **Geometry** → **Load design preset** → **Waterblock**. The 60 × 20 × 8 mm copper block has one straight channel, a 200 W die and water entering at 300 K and 20 g/s.
2. Choose **Run plate** in the header. Watch the status bar or choose **Cancel plate**. In narrow windows, **Model** opens the tree. Switch between **Canvas** and **Inspector** at the smallest widths.
3. Open **Plate results**. **Total power** should read 200 W, **Plate duty** should be within 0.4 W of 200 W, and **Convergence** should read **converged**. **Mixed exit T** should be about 29.2 °C. **T max** is the hottest solid temperature. “Total ΔP” is the channel pressure drop.
4. Under **Channels**, set **Mass flow ṁ** to 40 g/s, press Enter and rerun. The water's temperature rise halves from about 2.4 K to 1.2 K. Check **Mixed exit T** for about 28.0 °C. Ctrl+Z restores 20 g/s.
5. Save with Ctrl+S. Under **File** → **Export**, choose **Plate summary (CSV)** or **Temperature field for ParaView (VTK)**.

This **Uniform/manual** preset uses a 0.25 mm **Voxel size**. Halving it raised **T max** by about 0.2 K. Check accuracy at finer resolution. **Field display** controls sections, shading and 3-D views. See [Water-cooled TECs](water-cooled-tec.md) for active modules.

## 3. Build your own plate

In **Simulation setup**, enable **GPU (Vulkan f64)** and select a **Compute GPU** or **Automatic**. Cryo Studio remembers this choice for subsequent solves on this machine.

For an STL, follow [Exporting from SolidWorks](solidworks-export.md). In **Geometry**, set **STL units**, choose **Import STL…** and check **Load face** and **Bounding box**. Under **Channels**, tick **enable** in **Refrigerant channels**, choose **Single-phase (waterblock)** and set the coolant.

Choose **Auto-propose ports** and check that both bands cover the channel ends. For manual placement, choose **Place inlet** or **Place outlet** and click the plate face over a channel. Select an existing port under **Channels** or click its outline with **Select**. For buried ports, use **View options** → **Select through surfaces**.

For a dimensioned plate, choose **Geometry** → **New cold plate** → **Parallel** or **Serpentine**. Edit **Cold plate parameters** and choose **Regenerate**. The generator sets the water and ports. **Detach** enables manual port editing. On an even-pass serpentine, both ports share one end, so skip **Auto-propose ports**.

Choose **Place load** or **Place region**, set power, then drag a footprint. With **Select**, drag the die’s center to move it or an edge or corner to resize. **Snap to grid** aligns offsets and dragged edges to **Spacing (mm)**. Clear it for free dragging. Esc cancels. **Measure** gives point-to-point distance.

In 3D, click an axis or **Bottom (-Z)** for a face view. Choose **Pan** to left-drag, or use the arrows. Zoom with the slider or wheel. Select a die or port, choose **Frame selection**, then right-drag to orbit it. **Fit plate** restores the full view.

## 4. Couple the plate to a cycle

For a uniform coolant heat-transfer coefficient, select **from cycle result** and enable **Solve for power**. Cryo Studio solves the cycle at each trial load. **Binding constraint** shows whether refrigeration capacity or junction temperature limited the die. A cycle-fed flooded pool also checks boiling limits. With manual cooling, **Plate-only power** applies to the specified conditions. For a fixed-load run with uniform cooling, **from cycle result** holds the temperature from the previous cycle run.

1. Choose **File** → **Examples** → **R290 chiller, 1 kW cold plate**. In **Builder**, choose **Run cycle**.
2. In **Plate Lab** → **Geometry**, choose **Use sample plate**. In **Channels**, tick **enable**, select **Two-phase (boiling refrigerant)** and set **Inlet state source** to **From cycle**. Choose **Auto-propose ports**.
3. Choose **Run plate**. In **Plate results**, compare **vs loop Q_evap** and **Mixed exit SH** with the cycle.
4. Choose **Apply duty + ΔP to loop**, then **Simulate** → **Run cycle**. Inspect **Cycle results**. Leave **Link to Plate Lab** unchecked to keep the applied duty.

## 5. Send feedback

Under **Help**, choose **Report a usability problem…** or **I went back to SolidWorks or ANSYS…**. For the version field, choose **About / Credits** → **Copy release line** and paste.
