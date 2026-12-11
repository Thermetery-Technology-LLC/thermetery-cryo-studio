// ============================================================================================
// ui/transient/transient_results_model.hpp — pure presentation of a finished transient march
// (NATIVE-ONLY; D-E9-12 transient results section). Own view-model — NOT a mirror of
// results_panel_model. Formatting reuses the shared cryo::app units helpers (fmtT/fmtQ/
// fmtTimeToDry/fmtChfRatio) so the numbers read identically to the steady Results panel; the
// row/tone TYPES are transient-local. ctest-pinned by tests/transient_results_model_test.cpp.
// ============================================================================================
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/csv_format.hpp"

namespace cryo::plate {
struct TransientResult;
}

namespace cryostudio::ui {

/// Adapter input — the scalar summary the shell derives from Lane B's TransientResult at the
/// controller seam (peak/limit/CHF diagnostics, energy ledger, march metadata). SI units.
struct TransientResultsSummary {
  double peakTjK{0.0};
  std::string peakSourceLabel;  ///< which designated source held the peak ("" ⇒ Tmax, no source)
  double peakTimeS{0.0};        ///< when the peak occurred

  bool hasJunctionLimit{false};
  double junctionLimitK{0.0};
  std::optional<double> timeToLimitS;    ///< absent ⇒ limit never reached
  std::optional<double> timeAboveLimitS; ///< absent ⇒ limit never reached (0 ⇒ touched, not held)
  std::optional<double> timeToCHFS;      ///< absent ⇒ CHF not approached (frozen-pool diagnostic)

  // Energy ledger (∫qin − ∫qout = ΣρcpV·ΔT — the transient analog of energyBalance).
  double energyInJ{0.0};
  double energyOutJ{0.0};
  double energyStoredJ{0.0};
  std::optional<double> waterHeatW;
  std::optional<double> tecElectricalW;
  std::optional<double> waterOutletK;

  // March metadata.
  int steps{0};
  double dtMinS{0.0};
  double dtMaxS{0.0};
  int keyframesKept{0};
  bool cancelled{false};  ///< a partial result captured at a cooperative cancel
  bool cancelledDuringSetup{false};  ///< no seed/step exists; show status + identity only

  // E9/β dynamic pool (D-E9β-9): whole-march pool readouts, shown IFF hasPool.
  bool hasPool{false};
  double poolPressure0Pa{0.0};
  double poolPressureEndPa{0.0};
  double poolPeakPressurePa{0.0};
  double poolTsat0K{0.0};
  double poolTsatEndK{0.0};
  double poolLevel0{0.0};
  double poolLevelEnd{0.0};
  double poolBoilOffKg{0.0};
  std::optional<double> loopCapacityW;              ///< stage-1 x (absent ⇒ sealed vessel)
  std::optional<double> capacityExceededEnterS;     ///< first overloaded window start
  std::optional<double> capacityExceededDurationS;  ///< Σ overloaded window lengths
  // F-1 (β+γ review): the pool energy books — unconditional on dynamic marches.
  std::optional<double> poolEnergyDefectJ;  ///< Σ Q_net·Δτ − (latent+sensible+wall); absent
                                            ///< on pre-F-1 results (row self-hides)
  double poolAbsNetJ{0.0};                  ///< Σ |Q_net|·Δτ — the defect's honesty scale

  // E9/γ (D-E9γ-7): EXPERIMENTAL readouts, shown IFF hasGamma (every row badged).
  bool hasGamma{false};
  std::optional<double> gammaFilmOnsetS;   ///< absent ⇒ no face ever left nucleate
  std::optional<double> gammaRewetS;       ///< end of the LAST film episode (F-2); absent ⇒
                                           ///< film persisted to the horizon (or no film)
  double gammaPeakFilmAreaFrac{0.0};       ///< peak submerged-area fraction in post-CHF
  double gammaDefectJ{0.0};                ///< energy-ledger stabilization residue

  // [QW-4] run identity echo, set by the shell at submit and carried onto the adopted summary:
  // wall-clock stamp + a one-line spec echo. Shown as March-stats rows (present-IFF non-empty)
  // and preserved by the previous-run retention so run N and N-1 stay attributable.
  std::string runStampText;  ///< e.g. "2026-07-23 14:02:11"; "" ⇒ row hidden
  std::string specEchoText;  ///< e.g. "dur 60.0 s · dt ≤ 1.000 s · frozen t=0 boundary"; "" ⇒ hidden
};

enum class TransientTone : std::uint8_t { Default, Hot, Ok, Warning, Critical };

struct TransientResultRow {
  std::string label;
  std::string value;
  TransientTone tone{TransientTone::Default};
  std::optional<std::string> tooltip;
  /// [QW-9] Visible one-line caption rendered UNDER the row (muted, wrapped) — for caveats too
  /// load-bearing to live hover-only (the cp-300K late-read caveat on the junction-limit rows;
  /// audit T1-F6). The tooltip keeps the fuller text; the caption is the promotion, never a
  /// replacement.
  std::optional<std::string> caption;
};

/// Energy formatter (J → J / kJ / MJ) — kept transient-local (units.ts has no energy helper) and
/// pinned by the ctest.
std::string formatTransientEnergy(double joules);

/// Build the display rows for a finished (or cancelled-partial) march. Rows the summary cannot
/// support (no junction limit ⇒ no time-to-limit rows; no CHF ⇒ no CHF row) are omitted.
std::vector<TransientResultRow> presentTransientResults(const TransientResultsSummary& summary);

/// [QW-4] One-line summary of a RETAINED previous march ("peak X @ t=Y, limit at Z s") — the
/// tweak-run-compare loop's memory, rendered as a single hint line under the current results
/// (and while the next march runs). Scalars only — the retention never keeps the field payload.
std::string previousMarchLine(const TransientResultsSummary& prev);

// --------------------------------------------------------------------------------------------
// [QW-5] CSV export of the march series, rebuilt for E17 1C.2 on cryo/app/csv_format.hpp (the
// only CSV writer; this file has no quoting or number formatting of its own). Pure text
// builder, deterministic: the stamp block (docs/export-formats.md, table id "transient_march"),
// then the header "t_s,<col>,..." and one row per step. Screen units with the unit in each
// header (D-E17-4): every temperature series is converted with toC and ends _C; the pool and
// film columns keep their names and SI units. Values print as %.17g; a non-finite value and a
// cell past the end of a short column are empty; headers with commas or quotes are RFC 4180
// quoted. The shell owns the file dialog and the binary write (std::ios::binary keeps the LF).
// --------------------------------------------------------------------------------------------
struct TransientCsvColumn {
  std::string header;         ///< raw header text, unit suffix included (writer quotes as needed)
  std::vector<double> values; ///< already in the header's unit; aligned to timeS, may be shorter
};

/// One chart series in kelvin, as the shell retains it (TjChartSeries without the ImGui include):
/// non-owning, must outlive the transientCsvColumns call only.
struct TransientCsvSeriesK {
  std::string label;                          ///< "T_max", a source label, "Pool T_sat"
  const std::vector<double>* valuesK{nullptr};
};

/// The columns of the march CSV: each series in degrees C (header = label + "_C"), then, when
/// `result` is non-null, the pool columns (pool_pressure_Pa, pool_level_frac,
/// pool_Qevap_pumped_W) IFF poolPressurePa is non-empty and gamma_film_area_frac_EXPERIMENTAL
/// IFF gammaFilmAreaFrac is non-empty. The columns own their values (a converted copy), so
/// nothing points into a temporary.
std::vector<TransientCsvColumn> transientCsvColumns(
    const std::vector<TransientCsvSeriesK>& seriesK, const cryo::plate::TransientResult* result);

/// stampLines: ordered key/value pairs, written first through writeStampLines (BOM first); the
/// caller builds them with export_stamp's stampLines(stamp, "transient_march").
std::string transientMarchCsv(const std::vector<double>& timeS,
                              const std::vector<TransientCsvColumn>& columns,
                              const cryo::app::CsvStampLines& stampLines);

/// E17 1C.7 (review finding X3): the stamp of a march the user cancelled. When `cancelled` is
/// true, appends one line after the stamp block's last line,
///   # cancelled: true; partial; reached_t_s=<v>; requested_duration_s=<v>
/// with both values in %.17g (csvNumber; a non-finite value is empty), so a reader sees that the
/// rows end where the march stopped, not where it was asked to end. When `cancelled` is false
/// `lines` is not touched, so every other export stays byte-identical (ruling 20: an additive
/// stamp line).
void appendTransientCancelledStamp(cryo::app::CsvStampLines& lines, bool cancelled,
                                   double reachedS, double requestedDurationS);

}  // namespace cryostudio::ui
