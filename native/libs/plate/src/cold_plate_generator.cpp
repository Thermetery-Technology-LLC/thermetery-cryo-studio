// ============================================================================================
// cold_plate_generator.cpp — E18 / spec 2A step 1: the parametric cold-plate generator core.
// See cryo/plate/cold_plate_generator.hpp for the geometry, port and validation rules.
// ============================================================================================
#include "cryo/plate/cold_plate_generator.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace cryo::plate {

namespace {

using ojson = nlohmann::ordered_json;

/// Arithmetic slack on the wall and length comparisons, m (one picometre): a value typed as
/// exactly the limit is accepted although the derived subtraction rounds a few ulps below it.
constexpr double kLengthTolerance = 1e-12;

/// Port band depth into the channel from the mouth, m (E18 [F] ruling 27: the band does not reach
/// into the end wall).
constexpr double kBandIntoChannel = 2e-3;

/// Most decimal places a length in a message carries: below 5e-16 mm a value reads as 0.
constexpr int kMaxMmDecimals = 15;

/// Drops trailing fractional zeros and a bare point, and reads "-0" as "0".
std::string stripZeros(std::string t) {
  if (t.find('.') != std::string::npos) {
    while (t.back() == '0') t.pop_back();
    if (t.back() == '.') t.pop_back();
  }
  if (t == "-0") t = "0";
  return t;
}

/// `v` in fixed notation with `sig` significant figures and at most kMaxMmDecimals decimals,
/// never with an exponent. Built from std::to_chars, so the text depends neither on the C locale
/// nor on the C runtime's printf.
std::string fixedText(double v, int sig) {
  if (!std::isfinite(v)) return std::isnan(v) ? "nan" : (v > 0 ? "inf" : "-inf");
  if (v == 0) return "0";
  char buf[64];
  const auto res = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::scientific, sig - 1);
  const std::string s(buf, res.ptr);  // "[-]D[.DDD]e[+-]XX"
  const bool neg = s[0] == '-';
  const std::size_t ePos = s.find('e');
  std::string digits;
  for (std::size_t i = neg ? 1 : 0; i < ePos; ++i)
    if (s[i] != '.') digits.push_back(s[i]);
  int exp = 0;
  const char* ep = s.data() + ePos + 1;
  if (*ep == '+') ++ep;
  std::from_chars(ep, s.data() + s.size(), exp);
  const int nd = static_cast<int>(digits.size());
  const int decimals = nd - 1 - exp;
  if (decimals > kMaxMmDecimals) {
    const int fewer = nd - (decimals - kMaxMmDecimals);
    if (fewer >= 1) return fixedText(v, fewer);
    const auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::fixed, kMaxMmDecimals);
    return stripZeros(std::string(buf, r.ptr));
  }
  const int intDigits = exp + 1;  // digits before the point
  std::string out;
  if (intDigits <= 0)
    out = "0." + std::string(static_cast<std::size_t>(-intDigits), '0') + digits;
  else if (intDigits >= nd)
    out = digits + std::string(static_cast<std::size_t>(intDigits - nd), '0');
  else
    out = digits.substr(0, static_cast<std::size_t>(intDigits)) + "." +
          digits.substr(static_cast<std::size_t>(intDigits));
  return stripZeros(neg ? "-" + out : out);
}

double readBack(const std::string& t) {
  double v = 0;
  std::from_chars(t.data(), t.data() + t.size(), v);
  return v;
}

/// Lengths in user messages: mm, four significant figures, fixed notation.
std::string mm(double metres) { return fixedText(metres * 1e3 + 0.0, 4); }

/// A value that breaks a limit and the limit itself, as mm texts at one shared figure count.
struct MmPast {
  std::string value, limit;
  int sig = 4;  // the shared count of significant figures the two texts settled on
};

/// `value` breaks `limit` (both m) from below (`above` false) or from above (`above` true). Both
/// print at one shared count of significant figures: the fewest, from four up, at which (1) the
/// value's text reads strictly on the failing side of the limit's text, and (2) the limit's text
/// is not past the limit on the failing side by more than kLengthTolerance, so the limit as printed
/// passes the rule when entered. Formatting the two together matters for a derived limit (the
/// width N channels need, w + 1 mm, a suggested length or height): its four-figure text can round
/// toward the value, and then no count of the value's figures alone reads on the failing side.
/// At 17 figures (or kMaxMmDecimals decimals) each text reads back within 5e-16 mm of its double,
/// and a rule fails only by more than kLengthTolerance, so the loop ends there at the latest.
/// A length within kLengthTolerance of zero prints as "0": a derived quantity that is zero in
/// decimal (height 9 mm less depth 6 mm and cover 3 mm) is binary rounding noise of a few 1e-16
/// mm in double, and the rules already treat lengths that close as equal.
MmPast mmPast(double value, double limit, bool above) {
  const double slack = kLengthTolerance * 1e3;
  const auto snap = [slack](double x) { return std::fabs(x) < slack ? 0.0 : x + 0.0; };
  const double v = snap(value * 1e3);
  const double l = snap(limit * 1e3);
  MmPast out;
  for (int sig = 4; sig <= 17; ++sig) {
    out.sig = sig;
    out.value = fixedText(v, sig);
    out.limit = fixedText(l, sig);
    const double rv = readBack(out.value);
    const double rl = readBack(out.limit);
    const bool ordered = above ? rv > rl : rv < rl;
    const bool limitHolds = above ? rl <= l + slack : rl >= l - slack;
    if (ordered && limitHolds) break;
  }
  return out;
}
MmPast mmBelow(double value, double limit) { return mmPast(value, limit, false); }
MmPast mmAbove(double value, double limit) { return mmPast(value, limit, true); }

/// A length that enters a derived limit (the channel width in "one 4.0004 mm channel ... at least
/// 5.0004 mm"), in mm at the fewest significant figures, from four up to `maxSig` (the count the
/// limit printed at), that read back within kLengthTolerance of it. The message's arithmetic then
/// adds up at the limit's precision without printing a field's binary noise.
std::string mmUpTo(double metres, int maxSig) {
  const double v = metres * 1e3 + 0.0;
  const double slack = kLengthTolerance * 1e3;
  for (int sig = 4; sig < maxSig; ++sig) {
    const std::string t = fixedText(v, sig);
    if (std::fabs(readBack(t) - v) <= slack) return t;
  }
  return fixedText(v, std::max(maxSig, 4));
}

const char* fieldLabel(ColdPlateField f) {
  switch (f) {
    case ColdPlateField::LengthX: return "Length";
    case ColdPlateField::WidthY: return "Width";
    case ColdPlateField::HeightZ: return "Height";
    case ColdPlateField::ChannelWidth: return "Channel width";
    case ColdPlateField::ChannelDepth: return "Channel depth";
    case ColdPlateField::FinThickness: return "Fin thickness";
    case ColdPlateField::CoverThickness: return "Cover thickness";
    case ColdPlateField::EndWall: return "End wall";
    case ColdPlateField::PortDiameter: return "Port diameter";
    case ColdPlateField::Version: return "Version";
    case ColdPlateField::Pattern: return "Pattern";
    case ColdPlateField::ChannelCount: return "Channel count";
    case ColdPlateField::InletEnd: return "Inlet end";
    case ColdPlateField::FirstPass: return "First pass";
  }
  return "Field";
}

ColdPlateSpecError makeError(ColdPlateSpecErrorKind kind, ColdPlateField field, std::string message) {
  return ColdPlateSpecError{kind, field, std::move(message)};
}

bool belowFloor(double value, double floor) { return value < floor - kLengthTolerance; }

/// Side wall for n channels; the same expression deriveColdPlate uses.
double sideWallFor(const ColdPlateSpec& s, int n) {
  const double nd = static_cast<double>(n);
  return (s.widthY - (nd * s.channelWidth + (nd - 1.0) * s.finThickness)) / 2.0;
}

/// The largest channel count whose side walls clear kMinGeneratedWall (0 when none fits).
int maxChannelsThatFit(const ColdPlateSpec& s, int limit) {
  const double pitch = s.channelWidth + s.finThickness;
  double estimate = std::floor((s.widthY - 2.0 * kMinGeneratedWall + s.finThickness) / pitch);
  if (!(estimate >= 0)) estimate = 0;
  int n = estimate > static_cast<double>(limit) ? limit : static_cast<int>(estimate);
  while (n > 0 && belowFloor(sideWallFor(s, n), kMinGeneratedWall)) --n;
  while (n < limit && !belowFloor(sideWallFor(s, n + 1), kMinGeneratedWall)) ++n;
  return n;
}

const char* patternText(ColdPlatePattern p) {
  return p == ColdPlatePattern::Serpentine ? "serpentine" : "parallel";
}
const char* inletEndText(ColdPlateInletEnd e) { return e == ColdPlateInletEnd::XMax ? "xMax" : "xMin"; }
const char* firstPassText(ColdPlateFirstPass f) {
  return f == ColdPlateFirstPass::YMax ? "yMax" : "yMin";
}

// ---- emission --------------------------------------------------------------------------------

using F3 = std::array<float, 3>;

/// sample.cpp's quad(): (a,b,c,d) counter-clockwise seen from outside the solid, emitted as the
/// triangles (a,b,c),(a,c,d). Coordinates are already float.
void quad(std::vector<float>& out, const F3& a, const F3& b, const F3& c, const F3& d) {
  for (const F3* p : {&a, &b, &c, &a, &c, &d}) {
    out.push_back((*p)[0]);
    out.push_back((*p)[1]);
    out.push_back((*p)[2]);
  }
}

/// A cavity rectangle in plan, float-narrowed.
struct Rect {
  float x0, y0, x1, y1;
};

std::vector<float> sortedBreakpoints(const std::vector<Rect>& rects, bool xAxis) {
  std::vector<float> v;
  v.reserve(rects.size() * 2);
  for (const Rect& r : rects) {
    v.push_back(xAxis ? r.x0 : r.y0);
    v.push_back(xAxis ? r.x1 : r.y1);
  }
  std::sort(v.begin(), v.end());
  v.erase(std::unique(v.begin(), v.end()), v.end());
  return v;
}

/// Plan-view breakpoint grid of the cavity: cell (i, j) spans [xs[i], xs[i+1]] x [ys[j], ys[j+1]]
/// and is inside when one rectangle covers it. Breakpoints come from the rectangles, so a cell is
/// either wholly inside a rectangle or outside all of them.
struct CavityGrid {
  std::vector<float> xs, ys;
  std::vector<std::uint8_t> inside;  // nx * ny, i fastest
  std::size_t nx() const { return xs.size() - 1; }
  std::size_t ny() const { return ys.size() - 1; }
  bool at(std::size_t i, std::size_t j) const { return inside[i + nx() * j] != 0; }
};

CavityGrid buildGrid(const std::vector<Rect>& rects) {
  CavityGrid g;
  g.xs = sortedBreakpoints(rects, true);
  g.ys = sortedBreakpoints(rects, false);
  g.inside.assign(g.nx() * g.ny(), 0);
  for (std::size_t j = 0; j < g.ny(); ++j)
    for (std::size_t i = 0; i < g.nx(); ++i)
      for (const Rect& r : rects)
        if (r.x0 <= g.xs[i] && g.xs[i + 1] <= r.x1 && r.y0 <= g.ys[j] && g.ys[j + 1] <= r.y1) {
          g.inside[i + g.nx() * j] = 1;
          break;
        }
  return g;
}

void emitBox(std::vector<float>& t, float x1, float y1, float z1) {
  // makeBoxMesh({0,0,0},{x1,y1,z1}) quad for quad: -z, +z, -y, +y, -x, +x.
  const float o = 0.0f;
  quad(t, {o, o, o}, {o, y1, o}, {x1, y1, o}, {x1, o, o});
  quad(t, {o, o, z1}, {x1, o, z1}, {x1, y1, z1}, {o, y1, z1});
  quad(t, {o, o, o}, {x1, o, o}, {x1, o, z1}, {o, o, z1});
  quad(t, {o, y1, o}, {o, y1, z1}, {x1, y1, z1}, {x1, y1, o});
  quad(t, {o, o, o}, {o, o, z1}, {o, y1, z1}, {o, y1, o});
  quad(t, {x1, o, o}, {x1, y1, o}, {x1, y1, z1}, {x1, o, z1});
}

/// The cavity faces, wound so the normal points into the cavity (out of the solid).
void emitCavity(std::vector<float>& t, const CavityGrid& g, float z0, float z1) {
  const std::size_t nx = g.nx(), ny = g.ny();
  // Floors (+z) then roofs (-z), one quad per inside cell.
  for (std::size_t j = 0; j < ny; ++j)
    for (std::size_t i = 0; i < nx; ++i) {
      if (!g.at(i, j)) continue;
      const float xa = g.xs[i], xb = g.xs[i + 1], ya = g.ys[j], yb = g.ys[j + 1];
      quad(t, {xa, ya, z0}, {xb, ya, z0}, {xb, yb, z0}, {xa, yb, z0});
    }
  for (std::size_t j = 0; j < ny; ++j)
    for (std::size_t i = 0; i < nx; ++i) {
      if (!g.at(i, j)) continue;
      const float xa = g.xs[i], xb = g.xs[i + 1], ya = g.ys[j], yb = g.ys[j + 1];
      quad(t, {xa, ya, z1}, {xa, yb, z1}, {xb, yb, z1}, {xb, ya, z1});
    }
  // Walls on the x grid lines, one quad per cell edge between inside and outside.
  for (std::size_t i = 0; i <= nx; ++i)
    for (std::size_t j = 0; j < ny; ++j) {
      const bool left = i > 0 && g.at(i - 1, j);
      const bool right = i < nx && g.at(i, j);
      if (left == right) continue;
      const float x = g.xs[i], ya = g.ys[j], yb = g.ys[j + 1];
      if (right)  // cavity at x > xs[i]: normal +x
        quad(t, {x, ya, z0}, {x, yb, z0}, {x, yb, z1}, {x, ya, z1});
      else  // cavity at x < xs[i]: normal -x
        quad(t, {x, ya, z0}, {x, ya, z1}, {x, yb, z1}, {x, yb, z0});
    }
  // Walls on the y grid lines.
  for (std::size_t j = 0; j <= ny; ++j)
    for (std::size_t i = 0; i < nx; ++i) {
      const bool below = j > 0 && g.at(i, j - 1);
      const bool above = j < ny && g.at(i, j);
      if (below == above) continue;
      const float y = g.ys[j], xa = g.xs[i], xb = g.xs[i + 1];
      if (above)  // cavity at y > ys[j]: normal +y
        quad(t, {xa, y, z0}, {xa, y, z1}, {xb, y, z1}, {xb, y, z0});
      else  // cavity at y < ys[j]: normal -y
        quad(t, {xa, y, z0}, {xb, y, z0}, {xb, y, z1}, {xa, y, z1});
    }
}

/// x extent of the port band at a mouth on the xMin (mouth at e0) or xMax (mouth at e1) end:
/// kBandIntoChannel into the channel, padded outward by kPortBandPad.
std::array<double, 2> bandX(bool atXMax, double e0, double e1) {
  if (atXMax) return {e1 - kBandIntoChannel - kPortBandPad, e1 + kPortBandPad};
  return {e0 - kPortBandPad, e0 + kBandIntoChannel + kPortBandPad};
}

// ---- JSON helpers ------------------------------------------------------------------------------

/// Reads an integer key into `out`; false (with `why` set) when absent, not an integer, or out of
/// int range.
bool readInt(const ojson& block, const char* key, int& out, std::string& why) {
  const auto it = block.find(key);
  if (it == block.end() || !it->is_number_integer()) {
    why = std::string("\"") + key + "\" is missing or not a whole number";
    return false;
  }
  if (it->is_number_unsigned()) {
    const std::uint64_t u = it->get<std::uint64_t>();
    if (u > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
      why = std::string("\"") + key + "\" is out of range";
      return false;
    }
    out = static_cast<int>(u);
    return true;
  }
  const std::int64_t v = it->get<std::int64_t>();
  if (v < std::numeric_limits<int>::min() || v > std::numeric_limits<int>::max()) {
    why = std::string("\"") + key + "\" is out of range";
    return false;
  }
  out = static_cast<int>(v);
  return true;
}

bool readNumber(const ojson& block, const char* key, double& out, std::string& why) {
  const auto it = block.find(key);
  if (it == block.end() || !it->is_number()) {
    why = std::string("\"") + key + "\" is missing or not a number";
    return false;
  }
  out = it->get<double>();
  return true;
}

/// Reads a string key that must equal `a` (returns 0) or `b` (returns 1); -1 otherwise.
int readChoice(const ojson& block, const char* key, const char* a, const char* b, std::string& why) {
  const auto it = block.find(key);
  if (it != block.end() && it->is_string()) {
    const std::string& s = it->get_ref<const std::string&>();
    if (s == a) return 0;
    if (s == b) return 1;
  }
  why = std::string("\"") + key + "\" must be \"" + a + "\" or \"" + b + "\"";
  return -1;
}

}  // namespace

ColdPlateDerived deriveColdPlate(const ColdPlateSpec& s) {
  ColdPlateDerived d;
  d.pitch = s.channelWidth + s.finThickness;
  d.floor = s.heightZ - s.channelDepth - s.coverThickness;
  d.sideWall = sideWallFor(s, s.channelCount);
  d.channelLength = s.lengthX - 2.0 * s.endWall;
  double m = std::min({d.floor, s.coverThickness, d.sideWall, s.endWall, s.channelWidth,
                       s.channelDepth});
  if (s.channelCount > 1) m = std::min(m, s.finThickness);
  d.minFeature = m;
  return d;
}

std::optional<ColdPlateSpecError> validateColdPlateSpec(const ColdPlateSpec& s) {
  using K = ColdPlateSpecErrorKind;
  using F = ColdPlateField;
  const std::string minWall = mm(kMinGeneratedWall);

  if (s.version != kColdPlateSpecVersion)
    return makeError(K::UnsupportedVersion, F::Version,
                     "These cold plate parameters are version " + std::to_string(s.version) +
                         "; this build reads version " + std::to_string(kColdPlateSpecVersion) +
                         ". They are read-only here: detach the generator to keep the mesh, or "
                         "create a new cold plate.");
  if (s.pattern != ColdPlatePattern::Parallel && s.pattern != ColdPlatePattern::Serpentine)
    return makeError(K::InvalidChoice, F::Pattern, "Choose Parallel or Serpentine.");
  if (s.inletEnd != ColdPlateInletEnd::XMin && s.inletEnd != ColdPlateInletEnd::XMax)
    return makeError(K::InvalidChoice, F::InletEnd, "Choose the x-min or the x-max end for the inlet.");
  if (s.firstPass != ColdPlateFirstPass::YMin && s.firstPass != ColdPlateFirstPass::YMax)
    return makeError(K::InvalidChoice, F::FirstPass,
                     "Choose the y-min or the y-max channel for the first pass.");

  const std::array<std::pair<F, double>, 9> lengths{{
      {F::LengthX, s.lengthX},
      {F::WidthY, s.widthY},
      {F::HeightZ, s.heightZ},
      {F::ChannelWidth, s.channelWidth},
      {F::ChannelDepth, s.channelDepth},
      {F::FinThickness, s.finThickness},
      {F::CoverThickness, s.coverThickness},
      {F::EndWall, s.endWall},
      {F::PortDiameter, s.portDiameter},
  }};
  for (const auto& [field, value] : lengths)
    if (!std::isfinite(value))
      return makeError(K::NotFinite, field,
                       std::string(fieldLabel(field)) + " is not a number. Enter a length in mm.");
  for (std::size_t i = 0; i < 3; ++i) {
    const auto& [field, value] = lengths[i];
    if (value > kMaxGeneratedExtent)
      return makeError(K::TooLarge, field,
                       std::string(fieldLabel(field)) + " is " + mmAbove(value, kMaxGeneratedExtent).value +
                           " mm; the generator builds plates up to " + mm(kMaxGeneratedExtent) +
                           " mm. Enter " + mm(kMaxGeneratedExtent) + " mm or less.");
  }
  if (s.channelCount < 1)
    return makeError(K::NoChannels, F::ChannelCount,
                     "Channel count is " + std::to_string(s.channelCount) +
                         "; a cold plate needs at least 1 channel.");
  if (belowFloor(s.channelWidth, kMinGeneratedWall))
    return makeError(K::ChannelTooSmall, F::ChannelWidth,
                     "Channel width is " + mmBelow(s.channelWidth, kMinGeneratedWall).value + " mm; the generator needs at least " +
                         minWall + " mm. Widen the channels to " + minWall + " mm or more.");
  if (belowFloor(s.channelDepth, kMinGeneratedWall))
    return makeError(K::ChannelTooSmall, F::ChannelDepth,
                     "Channel depth is " + mmBelow(s.channelDepth, kMinGeneratedWall).value + " mm; the generator needs at least " +
                         minWall + " mm. Deepen the channels to " + minWall + " mm or more.");
  if (s.channelCount > 1 && belowFloor(s.finThickness, kMinGeneratedWall))
    return makeError(K::WallTooThin, F::FinThickness,
                     "Fin thickness is " + mmBelow(s.finThickness, kMinGeneratedWall).value +
                         " mm; the generator needs at least " + minWall +
                         " mm of solid between channels. Increase the fin thickness to " + minWall +
                         " mm or more.");
  if (belowFloor(s.coverThickness, kMinGeneratedWall))
    return makeError(K::WallTooThin, F::CoverThickness,
                     "Cover thickness is " + mmBelow(s.coverThickness, kMinGeneratedWall).value +
                         " mm; the generator needs at least " + minWall +
                         " mm over the channels. Increase the cover thickness to " + minWall +
                         " mm or more.");
  if (belowFloor(s.endWall, kMinGeneratedWall))
    return makeError(K::WallTooThin, F::EndWall,
                     "End wall is " + mmBelow(s.endWall, kMinGeneratedWall).value + " mm; the generator needs at least " + minWall +
                         " mm at each end of the channels. Increase the end wall to " + minWall +
                         " mm or more.");
  const ColdPlateDerived d = deriveColdPlate(s);
  // A rule on a derived quantity also suggests a field value. The field's own value and the
  // suggestion are formatted together, like the quantity and its limit, so the suggestion never
  // reads at or below what the user entered.
  if (belowFloor(d.floor, kMinGeneratedWall)) {
    const MmPast floorText = mmBelow(d.floor, kMinGeneratedWall);
    const MmPast heightText =
        mmBelow(s.heightZ, s.channelDepth + s.coverThickness + kMinGeneratedWall);
    return makeError(K::WallTooThin, F::HeightZ,
                     "The floor under the channels is " + floorText.value + " mm (height " +
                         heightText.value + " mm less channel depth " + mm(s.channelDepth) +
                         " mm and cover " + mm(s.coverThickness) +
                         " mm); the generator needs at least " + minWall +
                         " mm. Increase the height to at least " + heightText.limit +
                         " mm, or reduce the channel depth or the cover.");
  }
  if (belowFloor(d.sideWall, kMinGeneratedWall)) {
    const int fit = maxChannelsThatFit(s, s.channelCount - 1);
    if (fit == 0) {
      const MmPast widthText = mmBelow(s.widthY, s.channelWidth + 2.0 * kMinGeneratedWall);
      return makeError(K::PlateTooNarrow, F::WidthY,
                       "Width is " + widthText.value + " mm, too narrow for one " +
                           mmUpTo(s.channelWidth, widthText.sig) + " mm channel with " + minWall +
                           " mm side walls. Widen the plate to at least " + widthText.limit +
                           " mm, or narrow the channels.");
    }
    const double needed = static_cast<double>(s.channelCount) * s.channelWidth +
                          static_cast<double>(s.channelCount - 1) * s.finThickness +
                          2.0 * kMinGeneratedWall;
    const MmPast widthText = mmBelow(s.widthY, needed);
    return makeError(K::TooManyChannels, F::ChannelCount,
                     std::to_string(s.channelCount) + " channels need " + widthText.limit +
                         " mm of width with " + minWall + " mm side walls, but the plate is " +
                         widthText.value + " mm wide. At most " + std::to_string(fit) +
                         " fit: reduce the channel count to " + std::to_string(fit) +
                         ", or widen the plate, or narrow the channels or fins.");
  }
  if (belowFloor(d.channelLength, kMinGeneratedChannelLength)) {
    const MmPast runText = mmBelow(d.channelLength, kMinGeneratedChannelLength);
    const MmPast lengthText = mmBelow(s.lengthX, 2.0 * s.endWall + kMinGeneratedChannelLength);
    return makeError(K::ChannelTooShort, F::LengthX,
                     "The channels are " + runText.value + " mm long (length " + lengthText.value +
                         " mm less two " + mm(s.endWall) +
                         " mm end walls); the generator needs at least " + runText.limit +
                         " mm so the inlet and outlet port bands do not overlap. Increase the "
                         "length to at least " +
                         lengthText.limit + " mm, or reduce the end walls.");
  }
  if (s.pattern == ColdPlatePattern::Serpentine && s.channelCount > 1) {
    // A turn reaches w into the channel run from one end; the port band at the other end of the
    // same pass reaches kBandIntoChannel (plus kPortBandPad). Keep kMinGeneratedWall of fin, less
    // that 1 micrometre pad, between the two.
    const double needed = s.channelWidth + kBandIntoChannel + kMinGeneratedWall;
    if (belowFloor(d.channelLength, needed)) {
      const MmPast runText = mmBelow(d.channelLength, needed);
      const MmPast lengthText = mmBelow(s.lengthX, 2.0 * s.endWall + needed);
      return makeError(K::TurnTooClose, F::LengthX,
                       "The serpentine channels are " + runText.value + " mm long and each " +
                           mmUpTo(s.channelWidth, lengthText.sig) + " mm turn would reach into a " +
                           mm(kBandIntoChannel) + " mm port band. Increase the length to at least " +
                           lengthText.limit + " mm, or narrow the channels.");
    }
  }
  if (!(s.portDiameter > 0))
    return makeError(K::BadPortDiameter, F::PortDiameter,
                     "Port diameter is " + mm(s.portDiameter) + " mm. Enter a diameter above 0 mm.");
  return std::nullopt;
}

GeneratedColdPlate generateColdPlate(const ColdPlateSpec& s) {
  GeneratedColdPlate out;
  if (auto error = validateColdPlateSpec(s)) {
    out.error = std::move(error);
    return out;
  }
  const ColdPlateDerived d = deriveColdPlate(s);
  const int n = s.channelCount;
  const double e0 = s.endWall;
  const double e1 = s.lengthX - s.endWall;
  const double pitch = d.pitch;

  std::vector<double> y0(static_cast<std::size_t>(n)), y1(static_cast<std::size_t>(n));
  for (int k = 0; k < n; ++k) {
    y0[static_cast<std::size_t>(k)] = d.sideWall + static_cast<double>(k) * pitch;
    y1[static_cast<std::size_t>(k)] = y0[static_cast<std::size_t>(k)] + s.channelWidth;
  }
  const auto f = [](double v) { return static_cast<float>(v); };

  // Cavity rectangles: the straight runs, then (serpentine) the turns in pass order.
  std::vector<Rect> rects;
  for (int k = 0; k < n; ++k)
    rects.push_back({f(e0), f(y0[static_cast<std::size_t>(k)]), f(e1), f(y1[static_cast<std::size_t>(k)])});

  const bool inletAtXMax = s.inletEnd == ColdPlateInletEnd::XMax;
  const bool serpentine = s.pattern == ColdPlatePattern::Serpentine;
  // Channel index of pass p.
  const auto passChannel = [&](int p) {
    return s.firstPass == ColdPlateFirstPass::YMin ? p : n - 1 - p;
  };
  if (serpentine) {
    for (int p = 0; p + 1 < n; ++p) {
      const std::size_t ka = static_cast<std::size_t>(passChannel(p));
      const std::size_t kb = static_cast<std::size_t>(passChannel(p + 1));
      const bool atInletEnd = (p % 2) == 1;
      const bool atXMax = atInletEnd ? inletAtXMax : !inletAtXMax;
      const double xa = atXMax ? e1 - s.channelWidth : e0;
      const double xb = atXMax ? e1 : e0 + s.channelWidth;
      rects.push_back({f(xa), f(std::min(y0[ka], y0[kb])), f(xb), f(std::max(y1[ka], y1[kb]))});
    }
  }

  const CavityGrid grid = buildGrid(rects);
  std::vector<float> t;
  emitBox(t, f(s.lengthX), f(s.widthY), f(s.heightZ));
  emitCavity(t, grid, f(d.floor), f(d.floor + s.channelDepth));
  out.mesh.positions = std::move(t);

  // Ports, plate-local (the bbox minimum is the origin).
  const bool outletAtXMax =
      serpentine ? ((n % 2 == 1) ? !inletAtXMax : inletAtXMax) : !inletAtXMax;
  const std::array<double, 2> inX = bandX(inletAtXMax, e0, e1);
  const std::array<double, 2> outX = bandX(outletAtXMax, e0, e1);
  // y: the channels each band feeds (all of them, or a serpentine's end pass); z: the channel
  // depth. Every bound padded outward by kPortBandPad (ruling 27).
  const std::size_t last = static_cast<std::size_t>(n - 1);
  std::array<double, 2> inY{y0[0], y1[last]}, outY{y0[0], y1[last]};
  if (serpentine && n > 1) {
    const std::size_t kin = static_cast<std::size_t>(passChannel(0));
    const std::size_t kout = static_cast<std::size_t>(passChannel(n - 1));
    inY = {y0[kin], y1[kin]};
    outY = {y0[kout], y1[kout]};
  }
  const double zLo = d.floor - kPortBandPad;
  const double zHi = d.floor + s.channelDepth + kPortBandPad;
  out.inlet = cryo::PortBox{{inX[0], inY[0] - kPortBandPad, zLo}, {inX[1], inY[1] + kPortBandPad, zHi}};
  out.outlet =
      cryo::PortBox{{outX[0], outY[0] - kPortBandPad, zLo}, {outX[1], outY[1] + kPortBandPad, zHi}};
  out.minFeature = d.minFeature;
  return out;
}

ColdPlateSpec defaultColdPlateSpec(ColdPlatePattern pattern) {
  ColdPlateSpec s;
  s.version = kColdPlateSpecVersion;
  s.pattern = pattern;
  s.lengthX = 0.08;
  s.widthY = 0.06;
  s.heightZ = 0.01;
  s.channelCount = 8;
  s.channelWidth = 0.004;
  s.channelDepth = 0.004;
  s.finThickness = 0.002;
  s.coverThickness = 0.003;
  s.endWall = 0.005;
  s.portDiameter = 0.004;
  s.inletEnd = ColdPlateInletEnd::XMin;
  s.firstPass = ColdPlateFirstPass::YMin;
  return s;
}

ColdPlateSpecParse parseColdPlateSpec(const ojson& block) {
  ColdPlateSpecParse out;
  const auto refuse = [&](const std::string& why) {
    out.spec.reset();
    out.verbatim = block.dump();
    out.error = "The cold plate parameters cannot be read: " + why +
                ". They are kept unchanged and are read-only; the embedded mesh is used.";
    return out;
  };
  if (!block.is_object()) return refuse("the generator block is not a JSON object");
  {
    const auto it = block.find("kind");
    if (it == block.end() || !it->is_string() || it->get_ref<const std::string&>() != "coldPlate")
      return refuse("\"kind\" is not \"coldPlate\"");
  }
  std::string why;
  ColdPlateSpec s;
  if (!readInt(block, "version", s.version, why)) return refuse(why);
  if (s.version != kColdPlateSpecVersion) {
    out.verbatim = block.dump();
    out.error = "These cold plate parameters are version " + std::to_string(s.version) +
                ", written by a newer Cryo Studio; this build reads version " +
                std::to_string(kColdPlateSpecVersion) +
                ". They are kept unchanged and are read-only; the embedded mesh is used.";
    return out;
  }
  const int pattern = readChoice(block, "pattern", "parallel", "serpentine", why);
  if (pattern < 0) return refuse(why);
  s.pattern = pattern == 1 ? ColdPlatePattern::Serpentine : ColdPlatePattern::Parallel;
  if (!readNumber(block, "lengthX", s.lengthX, why) ||
      !readNumber(block, "widthY", s.widthY, why) ||
      !readNumber(block, "heightZ", s.heightZ, why) ||
      !readInt(block, "channelCount", s.channelCount, why) ||
      !readNumber(block, "channelWidth", s.channelWidth, why) ||
      !readNumber(block, "channelDepth", s.channelDepth, why) ||
      !readNumber(block, "finThickness", s.finThickness, why) ||
      !readNumber(block, "coverThickness", s.coverThickness, why) ||
      !readNumber(block, "endWall", s.endWall, why) ||
      !readNumber(block, "portDiameter", s.portDiameter, why))
    return refuse(why);
  const int inletEnd = readChoice(block, "inletEnd", "xMin", "xMax", why);
  if (inletEnd < 0) return refuse(why);
  s.inletEnd = inletEnd == 1 ? ColdPlateInletEnd::XMax : ColdPlateInletEnd::XMin;
  if (s.pattern == ColdPlatePattern::Serpentine) {
    const int firstPass = readChoice(block, "firstPass", "yMin", "yMax", why);
    if (firstPass < 0) return refuse(why);
    s.firstPass = firstPass == 1 ? ColdPlateFirstPass::YMax : ColdPlateFirstPass::YMin;
  }
  out.spec = s;
  return out;
}

ojson writeColdPlateSpec(const ColdPlateSpec& s) {
  ojson j = ojson::object();
  j["kind"] = "coldPlate";
  j["version"] = s.version;
  j["pattern"] = patternText(s.pattern);
  j["lengthX"] = s.lengthX;
  j["widthY"] = s.widthY;
  j["heightZ"] = s.heightZ;
  j["channelCount"] = s.channelCount;
  j["channelWidth"] = s.channelWidth;
  j["channelDepth"] = s.channelDepth;
  j["finThickness"] = s.finThickness;
  j["coverThickness"] = s.coverThickness;
  j["endWall"] = s.endWall;
  j["portDiameter"] = s.portDiameter;
  j["inletEnd"] = inletEndText(s.inletEnd);
  if (s.pattern == ColdPlatePattern::Serpentine) j["firstPass"] = firstPassText(s.firstPass);
  return j;
}

}  // namespace cryo::plate
