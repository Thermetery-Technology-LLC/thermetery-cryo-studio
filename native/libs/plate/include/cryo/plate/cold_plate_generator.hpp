// ============================================================================================
// cryo/plate/cold_plate_generator.hpp — E18 / spec 2A: the parametric cold-plate generator core.
//
// A ColdPlateSpec (typed dimensions, metres) becomes a closed TriangleMesh plus the inlet and
// outlet PortBox the solver needs. Nothing here touches the app: the file block, lowering, undo
// and the UI call these names in later steps (2A.2 to 2A.4), and spec 2B's port tools and 2C's
// two-cell hint read GeneratedColdPlate.
//
// GEOMETRY. The plate is the box (0,0,0)-(L,W,H), so its bbox minimum is the origin and Uniform
// world coordinates equal Adaptive plate-local ones. N channels of width w and depth d run along
// x from endWall to L - endWall at z in [floor, floor + d], floor = H - d - cover, centred in y
// at pitch w + fin (side wall = (W - N w - (N - 1) fin) / 2).
//   Parallel:   N separate enclosed straight bores (one closed shell each).
//   Serpentine: one multi-pass void. Pass p runs in channel k(p) (ascending y from firstPass
//               YMin, descending from YMax). A turn rectangle w long in x joins passes p and p+1,
//               at the end opposite the inlet for even p and at the inlet end for odd p, so an
//               odd pass count puts the outlet at the far end and an even one at the inlet end.
// The cavity is the union of these rectangles extruded over [floor, floor + d]. Every rectangle
// coordinate is narrowed to float32 FIRST; the sorted, de-duplicated float breakpoints form a
// grid, and the cavity is emitted on that grid: a floor and a roof quad per inside cell and a
// wall quad per grid edge between an inside and an outside cell. Walls are thereby split at every
// grid line and no T-junction exists. The outer box comes first (makeBoxMesh's six quads), then
// floors, roofs, x-walls and y-walls in ascending grid order. Every quad (a,b,c,d) is emitted as
// the triangles (a,b,c),(a,c,d) with each coordinate narrowed to float, the quad() order of
// sample.cpp, and wound so (b - a) x (c - a) points OUT of the solid (into the cavity for the
// cavity faces): the orientation the voxelizer's signed crossings and the thin-feature probes read.
// The result is watertight: each directed edge is used once and its reverse once.
//
// PORTS are derived from roles, never stored, and cover the mouth section of the cavity and
// nothing more (E18 [F] ruling 27, which amends spec 2A's design). In x a band runs from the mouth
// at x = e 2 mm into the channel ([e, e + 2 mm] on the xMin end, [e - 2 mm, e] on the xMax end).
// In y it spans the channels it feeds: every channel for Parallel and for a one-pass serpentine
// (a straight channel), the end pass for a serpentine with more passes. In z it spans the channel
// depth, [floor, floor + d]. Each bound is then moved outward by kPortBandPad. Both engines select
// port cells by cell centre (pointInRegion), so a band still selects every void cell of its mouths,
// and a band cell is beside an outside cell only when a wall is thinner than one cell and the grid
// misses it, which is a true leak in the voxel model. The first form of 2A.1 followed the spec
// (Parallel over the full y and z, a serpentine over its end pass plus or minus fin/2, both 0.5 mm
// into the end wall) and chose the full z for a serpentine; those bands reached the layer of
// outside cells Uniform voxelize adds past a face whose extent is not a whole number of cells, and
// resolvePorts then reported CHANNEL_PORT_LEAK on a sealed plate. Ports are plate-local (relative
// to the bbox minimum, which is the origin here), as spec 2B's resolveChannelPorts reads them.
// They follow every resize by construction.
//
// VALIDATION never repairs. validateColdPlateSpec returns the first failing rule in a fixed order
// (version, choices, finiteness, size, count, channel section, fin, cover, end wall, floor, side
// wall, channel length, serpentine turn clearance, port diameter), naming the field, the value
// and what to change. kMinGeneratedWall (0.5 mm, the Adaptive minimum cell) is a hard floor on
// every wall (the fin only when N > 1) and on the channel width and depth. Too narrow a side wall
// is reported as too many channels with the largest count that fits,
// floor((W - 1 mm + fin) / (w + fin)), checked against the side-wall expression itself. Limits
// are inclusive to within one picometre of arithmetic slack. Whether a
// feature spans kMinCellsAcross cells of the active grid is spec 2C's soft rule (thin_features.hpp),
// not an error here.
//
// JSON. writeColdPlateSpec emits the design-file block
//   {kind:"coldPlate", version, pattern, lengthX, widthY, heightZ, channelCount, channelWidth,
//    channelDepth, finThickness, coverThickness, endWall, portDiameter, inletEnd, firstPass}
// in that key order, firstPass for a serpentine only. parseColdPlateSpec reads it; a block it
// cannot read as version 1 (another version, a missing or mistyped key) yields no spec and keeps
// the block's text verbatim so the app can write it back unchanged. Lengths in error messages are
// mm in fixed notation, never with an exponent. A value that breaks a limit and that limit (or the
// field value a derived rule suggests, such as "Widen the plate to at least ...") are printed at
// one shared count of significant figures, four or more: the fewest at which the value reads
// strictly on the failing side of the limit and the limit as printed still passes the rule. In
// such a pair (the value and its limit) a length within one picometre of zero prints as 0: a floor
// of height less depth less cover that is zero in decimal is binary noise in double. Other lengths
// a message names (the field values that enter the floor or channel-length sum, the port
// diameter) print as given, without that snap. A channel width that enters a derived limit prints
// at that limit's figure count.
//
// Determinism: double arithmetic only (no long double, D-E17-12), fixed loops and orders, no
// clocks, no threads. The same spec gives the same bytes on every platform.
// ============================================================================================
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "cryo/types.hpp"  // TriangleMesh, PortBox

namespace cryo::plate {

/// The hard floor on every generated wall and on the channel width and depth, m. Equal to the
/// Adaptive minimum cell the parallel template uses.
inline constexpr double kMinGeneratedWall = 0.5e-3;

/// Largest outer dimension (length, width or height) the generator accepts, m.
inline constexpr double kMaxGeneratedExtent = 1.0;

/// Shortest channel length (L - 2 endWall) accepted, m: below it the two port bands overlap.
inline constexpr double kMinGeneratedChannelLength = 6e-3;

/// Outward pad on every port-band bound, m (1 micrometre): well above the float32 rounding of the
/// mesh (about 0.03 micrometre at 1 m) and far below any cell. E18 [F] ruling 27.
inline constexpr double kPortBandPad = 1e-6;

/// The ColdPlateSpec version this build reads and writes.
inline constexpr int kColdPlateSpecVersion = 1;

enum class ColdPlatePattern : std::uint8_t { Parallel = 0, Serpentine = 1 };
enum class ColdPlateInletEnd : std::uint8_t { XMin = 0, XMax = 1 };
enum class ColdPlateFirstPass : std::uint8_t { YMin = 0, YMax = 1 };

/// The editable parameters, metres. firstPass is read for a serpentine only, and only a
/// serpentine writes it, so a Parallel spec always reads back with the default YMin.
struct ColdPlateSpec {
  int version{kColdPlateSpecVersion};
  ColdPlatePattern pattern{ColdPlatePattern::Parallel};
  double lengthX{0};
  double widthY{0};
  double heightZ{0};
  int channelCount{0};
  double channelWidth{0};
  double channelDepth{0};
  double finThickness{0};
  double coverThickness{0};
  double endWall{0};
  double portDiameter{0};  ///< Metadata for 2D and 2F; it shapes no geometry.
  ColdPlateInletEnd inletEnd{ColdPlateInletEnd::XMin};
  ColdPlateFirstPass firstPass{ColdPlateFirstPass::YMin};
  friend bool operator==(const ColdPlateSpec&, const ColdPlateSpec&) = default;
};

/// The field an error belongs under.
enum class ColdPlateField : std::uint8_t {
  Version, Pattern, LengthX, WidthY, HeightZ, ChannelCount, ChannelWidth, ChannelDepth,
  FinThickness, CoverThickness, EndWall, PortDiameter, InletEnd, FirstPass
};

/// The named validation errors.
enum class ColdPlateSpecErrorKind : std::uint8_t {
  UnsupportedVersion,  ///< version is not kColdPlateSpecVersion.
  InvalidChoice,       ///< pattern, inletEnd or firstPass outside its enum.
  NotFinite,           ///< a length is NaN or infinite.
  TooLarge,            ///< an outer dimension exceeds kMaxGeneratedExtent.
  NoChannels,          ///< channelCount < 1.
  ChannelTooSmall,     ///< channel width or depth under kMinGeneratedWall.
  WallTooThin,         ///< fin, cover, end wall or floor under kMinGeneratedWall.
  TooManyChannels,     ///< side wall under kMinGeneratedWall; the message gives the largest N.
  PlateTooNarrow,      ///< not even one channel fits across the width.
  ChannelTooShort,     ///< L - 2 endWall under kMinGeneratedChannelLength.
  /// Serpentine with N > 1: the channel length is under channelWidth + 2 mm + kMinGeneratedWall,
  /// so a turn (channelWidth long) would come within kMinGeneratedWall of the 2 mm port band at
  /// the other end of the same pass.
  TurnTooClose,
  BadPortDiameter      ///< portDiameter is not positive.
};

struct ColdPlateSpecError {
  ColdPlateSpecErrorKind kind{ColdPlateSpecErrorKind::NotFinite};
  ColdPlateField field{ColdPlateField::LengthX};
  std::string message;  ///< Says what is wrong and what to change, lengths in mm.
};

/// Derived dimensions, m. Meaningful only for a spec that validates.
struct ColdPlateDerived {
  /// channelWidth + finThickness. It has no meaning for one channel (there is no fin, and the fin
  /// is not validated then), so a readout should hide it when channelCount is 1 (step 2A.4).
  double pitch{0};
  double floor{0};          ///< heightZ - channelDepth - coverThickness.
  double sideWall{0};       ///< (widthY - N channelWidth - (N - 1) finThickness) / 2.
  double channelLength{0};  ///< lengthX - 2 endWall.
  /// The thinnest wall (floor, cover, side wall, end wall, fin when N > 1) or coolant gap
  /// (channel width, channel depth): what spec 2C's two-cell rule must resolve.
  double minFeature{0};
};

ColdPlateDerived deriveColdPlate(const ColdPlateSpec& spec);

/// The first rule the spec breaks, or nullopt when it can be generated.
std::optional<ColdPlateSpecError> validateColdPlateSpec(const ColdPlateSpec& spec);

/// The generated plate, or the named error with an empty mesh and zero ports.
struct GeneratedColdPlate {
  cryo::TriangleMesh mesh;
  cryo::PortBox inlet;
  cryo::PortBox outlet;
  double minFeature{0};  ///< deriveColdPlate(spec).minFeature.
  std::optional<ColdPlateSpecError> error;
  bool ok() const { return !error.has_value(); }
};

GeneratedColdPlate generateColdPlate(const ColdPlateSpec& spec);

/// The default plate of each pattern: 80 x 60 x 10 mm, 8 channels 4 mm wide and 4 mm deep, 2 mm
/// fins (6 mm pitch, 7 mm side walls), 3 mm cover and floor, 5 mm end walls, 4 mm port diameter,
/// inlet at xMin, first pass at yMin.
ColdPlateSpec defaultColdPlateSpec(ColdPlatePattern pattern);

/// Result of reading a plate.generator block.
struct ColdPlateSpecParse {
  std::optional<ColdPlateSpec> spec;  ///< Set only for a readable version-1 block.
  std::string verbatim;               ///< The block's dump(), set whenever spec is not.
  std::string error;                  ///< Why spec is absent; empty when it is set.
};

/// Reads the block structurally (kind, version, key types and enum strings); values are checked
/// by validateColdPlateSpec, not here. Unknown keys are ignored.
ColdPlateSpecParse parseColdPlateSpec(const nlohmann::ordered_json& block);

/// The block for `spec`, keys in the design-file order above. A Parallel spec does not keep
/// firstPass through write and parse: the block has no firstPass key and parse gives YMin, so a
/// Parallel spec with YMax reads back unequal. Dirty and key comparisons (step 2A.2) compare
/// written blocks, not ColdPlateSpec values.
nlohmann::ordered_json writeColdPlateSpec(const ColdPlateSpec& spec);

}  // namespace cryo::plate
