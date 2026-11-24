// ============================================================================================
// export_field_vtk.hpp — the File > Export temperature-field writer (E17 1C.4). Pure: result +
// ExportStamp in, the file's bytes out. No clock, no environment, no file I/O, no locale call;
// the same result, stamp.inputHash and build give the same bytes. Legacy binary VTK (version
// 3.0): STRUCTURED_POINTS for a uniform result, an UNSTRUCTURED_GRID of VTK_VOXEL cells for an
// adaptive one. docs/specs/drafts/docs/export-formats.md, "Temperature field: legacy VTK,
// binary", is the byte contract.
//
// Units ([F] ruling 2, D-E17-6): coordinates are METRES, as the result stores them (no
// conversion), temperature is degrees C (T_C), heat flux W/cm2. The title says so with the token
// "units=m,C", because gate 2's ANSYS twin is the main reader of this file. Binary payloads are
// big-endian, written by shifts from each value's bit pattern, so the bytes do not depend on the
// host. The mesh descriptor of the CSV stamp (dx_mm, screen units, D-E17-4) is a different thing
// and is not used here.
//
// The file carries no exported_utc. The writer reads TWO stamp fields, inputHash and
// inputsCurrent, and releaseLine() for the title (fieldVtkTitle), so two exports of one result
// from one build are byte-identical whatever the export time. A result whose inputs changed since
// the run ends its title with " inputs_current=false" (D-E17-8, [F] ruling 33); a current result's
// title is unchanged, so every headless export (always current) is byte-for-byte what 1C.4 wrote.
//
// A writer does not look at result.ok: the caller gates on ok (D-E17-8), like the CSV builders.
// The only refusal is "there is no field to write" (nullopt).
//
// Legacy CELLS ids are int32, so 9N must fit in an int32 for an adaptive result. The default
// adaptive budget (AdaptiveDiscretizationPolicy::maxCells, 600000) is far below that; there is no
// path for more. The adaptive algorithmVersion is not written (the CSV stamp's engine_version
// carries it).
//
// Callers: the headless --export-dir path (plate_e2e_cli.cpp, exportPlateTables) and, from step
// 1C.5, File > Export > Temperature field for ParaView (VTK).
// ============================================================================================
#pragma once

#include <optional>
#include <string>

#include "cryo/types.hpp"
#include "export_stamp.hpp"

namespace cryostudio {

/// Headless file name of the field, beside the plate tables.
inline constexpr const char* kFieldVtkFileName = "temperature_field.vtk";

/// Line 2 of the file, at most 255 bytes: <releaseLine> <input hash> units=m,C, then
/// " inputs_current=false" when !stamp.inputsCurrent. When it would pass 255 bytes only the
/// release line is shortened (from its end), so the hash and the tokens are always whole; a hash
/// so long that an empty release line cannot make room keeps the plain cut at 255 bytes. Pure: the
/// writer passes releaseLine(), a test passes its own.
std::string fieldVtkTitle(const std::string& releaseLine, const ExportStamp& stamp);

/// The entry point: adaptiveFieldVtk when result.adaptive is set, uniformFieldVtk otherwise.
std::optional<std::string> temperatureFieldVtk(const cryo::PlateSimResult& result,
                                               const ExportStamp& stamp);

/// STRUCTURED_POINTS: DIMENSIONS nx+1 ny+1 nz+1, ORIGIN grid.origin and SPACING grid.dx x3 (m,
/// %.17g), CELL_DATA nx*ny*nz; T_C float32 per cell (NaN for a void cell), then the solid mask,
/// one byte per cell. nullopt when nx, ny or nz is not positive, or T or solid does not have
/// exactly nx*ny*nz entries.
std::optional<std::string> uniformFieldVtk(const cryo::PlateSimResult& result,
                                           const ExportStamp& stamp);

/// UNSTRUCTURED_GRID of VTK_VOXEL cells, one per non-excluded adaptive cell in `cells` order
/// (points not shared), T_C float64, is_body, and heat_flux_W_per_cm2 when every written cell has
/// a heat flux. nullopt when result.adaptive is null.
std::optional<std::string> adaptiveFieldVtk(const cryo::PlateSimResult& result,
                                            const ExportStamp& stamp);

}  // namespace cryostudio
