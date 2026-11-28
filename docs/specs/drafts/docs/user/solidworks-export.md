# Exporting from SolidWorks for Cryo Studio

Cryo Studio reads geometry only as STL, through **Import STL…** in **Plate Lab**. Text in bold is the exact Cryo Studio label; text in italics is SolidWorks.

## What to export

For a first model, export the cold-plate body alone. Enter dies as heat sources on the heat-load map, not as bodies.

Model each coolant passage as a cavity cut into the plate. End each channel inside the plate, behind a solid wall about 2 mm thick, as the **Waterblock** template does. Port regions then go over the channel ends.

Export a solid, not surfaces. Every edge must join exactly two triangles. Adaptive refuses open meshes (**An open edge has no paired triangle.**); Uniform only warns **mesh may not be watertight**.

## Export settings

Use *File > Save As*, type *STL (\*.stl)*, then *Options*.

| SolidWorks option | Set to | Why |
|---|---|---|
| *Output as* | Binary | Both formats load; binary files are smaller. |
| *Unit* | Millimeters | STL carries no unit. Cryo Studio applies **STL units**, default **mm (typical CAD export)**. Pick **inch** before importing an inch export. |
| *Resolution* | *Custom*, deviation 0.05 mm or less | Keep facets finer than the smallest Adaptive cell, 0.25 mm by default. |
| *Save all components of an assembly in a single file* | On | One import reads one file. |
| *Do not translate STL output data to positive space* | Either | Positions are measured from the bounding-box corner. |

Stay under 2,000,000 triangles and 512 MiB.

## Orientation and axes

Cryo Studio rotates the part so the face chosen under **Load face** becomes the base at z = 0, where heat sources sit. A new import uses **-y**. SolidWorks has +Y up, so point the die-contact face down (towards -Y), or change **Load face** after import.

With **-y**, heat-load map x is SolidWorks X, measured from the part's smallest X. Heat-load map y runs along SolidWorks -Z, measured from the part's largest Z.

After import, check **Bounding box** in the Geometry card. A size 25.4 times off means the wrong unit.

## Bodies

- Each connected set of triangles becomes one row under **Imported CAD bodies**, named "Body 1", "Body 2" and so on. STL solid names are not read; rename bodies in that list.
- Parts that touch at an exact shared corner or edge merge into one body.
- Every ticked body is part of the solve and sets the base plane. If you exported a die or a board, untick it.
- Saving embeds the geometry in the design file. When the CAD changes, re-export under the same file name and read the note under the import buttons. If a body was hidden or assigned, you may see **Geometry revision needs review before solving.**
